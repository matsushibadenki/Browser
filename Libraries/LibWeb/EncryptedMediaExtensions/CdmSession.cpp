/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibIPC/Transport.h>
#include <LibIPC/TransportHandleFFI.h>
#include <LibWeb/EncryptedMediaExtensions/CdmSession.h>

#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
#    include <AK/HashMap.h>
#    include <AK/NeverDestroyed.h>
#    include <CdmSessionClientEndpoint.h>
#    include <CdmSessionServerEndpoint.h>
#    include <LibCore/Timer.h>
#    include <LibIPC/ConnectionToServer.h>
#    include <SessionProtocol.h>
#    if defined(AK_OS_MACOS)
#        include <LibCore/Environment.h>
#        include <LibGC/Weak.h>
#        include <LibWeb/DOM/Document.h>
#        include <LibWeb/DOM/ShadowRoot.h>
#        include <LibWeb/HTML/HTMLVideoElement.h>
#        include <LibWeb/HTML/LocalNavigable.h>
#        include <LibWeb/HTML/NavigableContainer.h>
#        include <LibWeb/Layout/Node.h>
#        include <LibWeb/Layout/RenderDocument.h>
#        include <LibWeb/Page/Page.h>
#        include <LibWeb/Painting/BoxViews.h>
#        include <LibWeb/Painting/HitTestQuery.h>
#        include <OutputRoute.h>
#    endif
#endif

namespace Web::EncryptedMediaExtensions {

#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
static NeverDestroyed<CdmTransportFactory> s_test_transport_factory;
#endif

void set_cdm_session_test_transport_factory(CdmTransportFactory factory)
{
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    *s_test_transport_factory = move(factory);
#else
    (void)factory;
#endif
}

// These views are borrowed until the Rust callback returns.
struct CdmKeyStatus {
    ReadonlyBytes id;
    u8 status;
};

using ReceiveEvent = void (*)(void*, u8 event, u32 request, u8 code, double seconds, ReadonlyBytes);
using ReceiveMediaTransport = void (*)(void*, LadybirdIPCTransportHandle);
using ReceiveKeyStatuses = void (*)(void*, Span<CdmKeyStatus const>);

extern "C" {
bool web_cdm_test_key_system_available();
void* web_cdm_session_connect(void* context, ReceiveEvent, ReceiveKeyStatuses);
bool web_cdm_session_submit(void* session, u8 operation, u32 request, ReadonlyBytes);
void web_cdm_session_disconnect(void* session);
void web_cdm_session_attach_media(void* session, void* element, void* context, ReceiveMediaTransport);
}

#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
using namespace ContentDecryptionModule;

class CdmSessionClient final : public IPC::ConnectionToServer<CdmSessionClientEndpoint, CdmSessionServerEndpoint> {
public:
    CdmSessionClient(NonnullOwnPtr<IPC::Transport> transport, void* context, ReceiveEvent receive_event, ReceiveKeyStatuses receive_keys)
        : IPC::ConnectionToServer<CdmSessionClientEndpoint, CdmSessionServerEndpoint>(*this, move(transport))
        , m_context(context)
        , m_receive_event(receive_event)
        , m_receive_keys(receive_keys)
        , m_deadline(Core::Timer::create_single_shot(AK::Duration::from_seconds(10), [this] { shutdown(); }))
    {
    }

    void detach()
    {
        stop_tracking();
        m_context = nullptr;
        m_deadline->stop();
        shutdown();
    }

    ErrorOr<void> attach_media([[maybe_unused]] void* element, void* context, ReceiveMediaTransport receive)
    {
        stop_tracking();
#    if defined(AK_OS_MACOS)
        m_element = static_cast<HTML::HTMLMediaElement*>(element);
        m_keys = m_element->media_keys_cell().ptr();
#    endif
        auto endpoints = TRY(IPC::TransportHandle::create_pair());
        TRY(post_message(Messages::CdmSessionServer::AttachMedia(move(endpoints.first))));
        return endpoints.second.hand_over_to_rust([&](auto handle) { receive(context, handle); });
    }

    bool submit(u8 operation, u32 request, ReadonlyBytes bytes)
    {
        if (!is_open() || request == 0 || m_pending.contains(request) || m_pending.size() >= maximum_pending_operations
            || operation > to_underlying(SessionOperation::Close) || bytes.size() > maximum_license_bytes)
            return false;

        auto kind = static_cast<SessionOperation>(operation);
        auto data = ByteBuffer::copy(bytes);
        if (data.is_error())
            return false;
        ErrorOr<void> sent;
        switch (kind) {
        case SessionOperation::GenerateRequest:
            sent = post_message(Messages::CdmSessionServer::GenerateRequest(request, 0, data.release_value()));
            break;
        case SessionOperation::Update:
            sent = post_message(Messages::CdmSessionServer::Update(request, data.release_value()));
            break;
        case SessionOperation::Close:
            sent = post_message(Messages::CdmSessionServer::CloseSession(request));
            break;
        }
        if (sent.is_error())
            return false;

        m_pending.set(request, kind);
        if (kind == SessionOperation::Close)
            m_waiting_for_close_event = true;
        if (!m_deadline->is_active())
            m_deadline->start();
        return true;
    }

private:
    void receive(SessionEvent event, ReadonlyBytes bytes = {}, u32 request = 0, u8 code = 0, double seconds = 0)
    {
        // Resolving a promise or closing a session may let the binding release its last reference.
        RefPtr protector { *this };
        if (m_context)
            m_receive_event(m_context, to_underlying(event), request, code, seconds, bytes);
    }

    void operation_complete(u32 request, u8 status, ByteBuffer session_id) override
    {
        auto operation = m_pending.take(request);
        if (!operation.has_value() || status > to_underlying(SessionError::QuotaExceeded)
            || session_id.size() > maximum_session_id_bytes
            || (session_id.is_empty() != (*operation != SessionOperation::GenerateRequest || status != 0)))
            return shutdown();
        if (*operation == SessionOperation::Close && status != 0)
            m_waiting_for_close_event = false;
        stop_deadline_if_idle();
        receive(SessionEvent::OperationComplete, session_id.bytes(), request, status);
    }

    void license_message(u8 type, ByteBuffer message) override
    {
        if (type > 3 || message.is_empty() || message.size() > maximum_license_bytes)
            return shutdown();
        receive(SessionEvent::LicenseMessage, message.bytes(), 0, type);
    }

    void keys_changed(Vector<ByteBuffer> ids, Vector<u8> statuses) override
    {
        if (ids.size() != statuses.size() || ids.size() > maximum_key_count)
            return shutdown();
        Vector<CdmKeyStatus, 8> keys;
        for (size_t i = 0; i < ids.size(); ++i) {
            if (ids[i].is_empty() || ids[i].size() > maximum_key_id_bytes || statuses[i] > 6)
                return shutdown();
            keys.append({ ids[i].bytes(), statuses[i] });
        }
        RefPtr protector { *this };
        if (m_context)
            m_receive_keys(m_context, keys.span());
    }

    void expiration_changed(double expiry) override { receive(SessionEvent::ExpirationChanged, {}, 0, 0, expiry); }

    void stop_tracking()
    {
#    if defined(AK_OS_MACOS)
        if (s_window_client == this)
            s_window_client = nullptr;
        m_last_rect.clear();
        m_element = nullptr;
        m_keys = nullptr;
#    endif
    }

#    if defined(AK_OS_MACOS)
    struct VideoPlacement {
        Gfx::IntRect image;
        Gfx::IntRect clip;
        Gfx::IntRect controls;
        HTML::CrossProcessId root;
        u64 sink { 0 };
        ByteBuffer mask;
        bool operator==(VideoPlacement const&) const = default;
    };

    static constexpr auto viewport_space = Layout::RustFFI::ViewportSpace::LayoutViewport;

    static bool can_show_in_document(DOM::Document const& document, DOM::Element const& element)
    {
        if (!document.is_fully_active() || document.visibility_state() != HTML::VisibilityState::Visible)
            return false;
        auto fullscreen = document.fullscreen_element();
        return !fullscreen || fullscreen->is_shadow_including_inclusive_ancestor_of(element);
    }

    static CSSPixelRect viewport_clip(Layout::Node const& node, CSSPixelRect rect)
    {
        rect.intersect({ {}, node.document().viewport_rect().size() });
        return Painting::visible_rect_in_containing_blocks(node, rect, viewport_space);
    }

    static CSSPixelRect native_controls_rect(HTML::HTMLMediaElement& video, Layout::BegunRead const& read)
    {
        CSSPixelRect rect;
        auto shadow = video.shadow_root();
        if (!shadow || !shadow->is_user_agent_internal())
            return rect;
        shadow->for_each_shadow_including_descendant([&](DOM::Node const& descendant) {
            auto* element = as_if<DOM::Element>(descendant);
            if (!element)
                return TraversalDecision::Continue;
            bool bar = element->has_class(u"controls"sv);
            bool timeline = !rect.is_empty() && element->has_class(u"timeline"sv);
            if (!bar && !timeline)
                return TraversalDecision::Continue;
            auto* node = element->layout_node(read);
            if (node && Painting::has_committed_box(*node) && (timeline || node->opacity() > 0)) {
                // The seek bar extends above its parent because of its negative margin.
                rect.unite(Painting::rect_to_viewport(*node, Painting::absolute_border_box_rect(*node), viewport_space));
            }
            return TraversalDecision::Continue;
        });
        return rect;
    }

    // Used by the opt-in GUI fixture. The hit test already incorporates
    // CSS path clips and paint order. Each cell is kept only if its center
    // and corners belong to the video. The bitmap contains no media pixels.
    ByteBuffer sample_visibility(HTML::HTMLMediaElement& video, Layout::BegunRead const& read, CSSPixelRect image, CSSPixelRect clip) const
    {
        if (!m_sample_visibility || image.is_empty() || clip.is_empty())
            return {};
        using ContentDecryptionModule::fixture_mask_bytes;
        using ContentDecryptionModule::fixture_mask_side;
        auto bitmap = MUST(ByteBuffer::create_zeroed(fixture_mask_bytes));
        auto query = video.document().prepare_hit_test_query(read);
        if (!query.has_value())
            return bitmap;
        auto left = image.x().to_double();
        auto top = image.y().to_double();
        auto dx = image.width().to_double() / fixture_mask_side;
        auto dy = image.height().to_double() / fixture_mask_side;
        auto shows_video_at = [&](double x, double y) {
            CSSPixelPoint point { CSSPixels::nearest_value_for(left + x * dx), CSSPixels::nearest_value_for(top + y * dy) };
            if (!clip.contains(point))
                return false;
            auto hit = query->hit_test(read, point);
            auto* node = hit.has_value() && !hit->is_scrollbar ? hit->dom_node() : nullptr;
            return node && video.is_shadow_including_inclusive_ancestor_of(*node);
        };
        // Share the samples at cell corners between neighboring cells.
        Array<bool, fixture_mask_side + 1> previous_row {};
        Array<bool, fixture_mask_side + 1> row {};
        for (size_t y = 0; y <= fixture_mask_side; ++y) {
            for (size_t x = 0; x <= fixture_mask_side; ++x)
                row[x] = shows_video_at(clamp(static_cast<double>(x), 0.01, fixture_mask_side - 0.01), clamp(static_cast<double>(y), 0.01, fixture_mask_side - 0.01));
            if (y) {
                for (size_t x = 0; x < fixture_mask_side; ++x) {
                    if (previous_row[x] && previous_row[x + 1] && row[x] && row[x + 1] && shows_video_at(x + 0.5, y - 0.5)) {
                        auto bit = (y - 1) * fixture_mask_side + x;
                        bitmap[bit / 8] |= 1 << (bit % 8);
                    }
                }
            }
            previous_row = row;
        }
        return bitmap;
    }

    // Keep the destination and clip separate so frame and overflow clipping never scale the image.
    VideoPlacement video_placement() const
    {
        if (!m_element || !m_keys || m_element->media_keys_cell() != m_keys.ptr()
            || !is<HTML::HTMLVideoElement>(*m_element) || !m_element->is_connected())
            return {};
        auto& document = m_element->document();
        auto navigable = document.navigable();
        if (!navigable || !can_show_in_document(document, *m_element))
            return {};
        Layout::ForcedReadScope read { document };
        auto* node = m_element->layout_node(read);
        if (!node || !Painting::has_committed_box(*node) || !Painting::is_visible(*node) || node->opacity() == 0)
            return {};
        auto image = Painting::rect_to_viewport(*node, Painting::absolute_rect(*node), viewport_space);
        static bool const use_compositor = Core::Environment::get("LADYBIRD_TEST_CDM_COMPOSITOR"sv).value_or({}) == "1"sv;
        if (use_compositor) {
            auto sink = m_element->video_sink_handle();
            auto natural_size = static_cast<HTML::HTMLVideoElement const&>(*m_element).natural_media_size();
            if (!sink.has_value() || !natural_size.has_value() || natural_size->is_empty())
                return {};
            // Geometry and visibility of this video are determined by its display list.
            return { { {}, natural_size->to_type<int>() }, {}, {}, navigable->local_root()->id(), sink->value(), {} };
        }
        auto clip = viewport_clip(*node, image);
        auto controls = native_controls_rect(*m_element, read).intersected(clip);
        auto mask = sample_visibility(*m_element, read, image, clip);

        while (!navigable->is_local_root()) {
            auto frame = navigable->container();
            if (!frame || !can_show_in_document(frame->document(), *frame))
                return {};
            Layout::ForcedReadScope parent_read { frame->document() };
            auto* frame_node = frame->layout_node(parent_read);
            if (!frame_node || !Painting::is_navigable_container_viewport_paintable(*frame_node) || frame_node->opacity() == 0)
                return {};
            auto frame_content = Painting::absolute_rect(*frame_node);
            auto map_into_parent = [&](CSSPixelRect const& rect) -> CSSPixelRect {
                if (rect.is_empty())
                    return {};
                return Painting::rect_to_viewport(*frame_node, rect.translated(frame_content.location()), viewport_space);
            };
            image = map_into_parent(image);
            auto frame_clip = Painting::rect_to_viewport(*frame_node, frame_content, viewport_space);
            clip = viewport_clip(*frame_node, map_into_parent(clip).intersected(frame_clip));
            controls = map_into_parent(controls).intersected(clip);
            navigable = frame->document().navigable();
            if (!navigable)
                return {};
        }

        auto zoom = document.page().client().zoom_level();
        auto to_points = [zoom](CSSPixelRect const& rect) -> Gfx::IntRect {
            auto x = zoom * rect.x().to_double();
            auto y = zoom * rect.y().to_double();
            auto width = zoom * rect.width().to_double();
            auto height = zoom * rect.height().to_double();
            if (rect.is_empty() || !(fabs(x) <= 65536 && fabs(y) <= 65536 && width <= 16384 && height <= 16384))
                return {};
            return { static_cast<int>(round(x)), static_cast<int>(round(y)),
                static_cast<int>(round(x + width) - round(x)), static_cast<int>(round(y + height) - round(y)) };
        };
        return { to_points(image), to_points(clip), to_points(controls), navigable->id(), 0, move(mask) };
    }

    GC::Weak<HTML::HTMLMediaElement> m_element;
    GC::Weak<GC::Cell> m_keys;
    // The Hub grants a single window pipe. detach(), die() and session_closed()
    // clear this non-owning registration on the WebContent main thread.
    static inline CdmSessionClient* s_window_client { nullptr };
    friend void sync_video_rect(DOM::Document const&);
    Optional<VideoPlacement> m_last_rect;
    bool m_sample_visibility { false };
#    endif

    void request_video_rect([[maybe_unused]] bool sample_visibility) override
    {
#    if defined(AK_OS_MACOS)
        if (!m_element || (s_window_client && s_window_client != this))
            return;
        s_window_client = this;
        m_sample_visibility = sample_visibility;
        m_element->document().page().client().request_frame();
#    endif
    }

    void session_closed() override
    {
        stop_tracking();
        m_waiting_for_close_event = false;
        stop_deadline_if_idle();
        receive(SessionEvent::Closed);
    }

    void die() override
    {
        stop_tracking();
        m_deadline->stop();
        receive(SessionEvent::Disconnected);
    }

    void stop_deadline_if_idle()
    {
        if (m_pending.is_empty() && !m_waiting_for_close_event)
            m_deadline->stop();
    }

    void* m_context;
    ReceiveEvent m_receive_event;
    ReceiveKeyStatuses m_receive_keys;
    NonnullRefPtr<Core::Timer> m_deadline;
    HashMap<u32, SessionOperation> m_pending;
    bool m_waiting_for_close_event { false };
};
#endif

void sync_video_rect([[maybe_unused]] DOM::Document const& document)
{
#if defined(AK_OS_MACOS) && defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    auto* client = CdmSessionClient::s_window_client;
    if (!client || !client->is_open())
        return;
    if (!document.navigable() || !document.navigable()->is_local_root())
        return;
    if (client->m_element) {
        auto navigable = client->m_element->document().navigable();
        if (navigable && navigable->local_root().ptr() != document.navigable().ptr())
            return;
    }
    auto placement = client->video_placement();
    if (client->m_last_rect != placement) {
        client->async_set_video_rect(placement.image, placement.clip, placement.controls,
            placement.root.namespace_id, placement.root.local_id, placement.sink, placement.mask);
        client->m_last_rect = move(placement);
    }
#endif
}

extern "C" bool web_cdm_test_key_system_available()
{
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    return !!*s_test_transport_factory;
#else
    return false;
#endif
}

extern "C" void* web_cdm_session_connect([[maybe_unused]] void* context, [[maybe_unused]] ReceiveEvent event, [[maybe_unused]] ReceiveKeyStatuses keys)
{
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    if (!*s_test_transport_factory)
        return nullptr;
    auto transport = (*s_test_transport_factory)();
    if (!transport.is_error())
        return new CdmSessionClient(transport.release_value(), context, event, keys);
#endif
    return nullptr;
}

extern "C" bool web_cdm_session_submit([[maybe_unused]] void* session, [[maybe_unused]] u8 operation, [[maybe_unused]] u32 request, [[maybe_unused]] ReadonlyBytes input)
{
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    return static_cast<CdmSessionClient*>(session)->submit(operation, request, input);
#else
    return false;
#endif
}

extern "C" void web_cdm_session_attach_media([[maybe_unused]] void* session, [[maybe_unused]] void* element, [[maybe_unused]] void* context, [[maybe_unused]] ReceiveMediaTransport receive)
{
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    (void)static_cast<CdmSessionClient*>(session)->attach_media(element, context, receive);
#endif
}

extern "C" void web_cdm_session_disconnect([[maybe_unused]] void* session)
{
#if defined(LADYBIRD_ENABLE_CDM_SESSION_TESTS)
    auto client = adopt_ref(*static_cast<CdmSessionClient*>(session));
    client->detach();
#endif
}

}
