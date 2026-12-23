/*
 * Copyright (c) 2020-2024, Andreas Kling <andreas@ladybird.org>
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The object element, https://html.spec.whatwg.org/multipage/iframe-embed-object.html#the-object-element
//!
//! C++ fetches the resource of the element, see HTML/HTMLObjectElement.cpp.

use core::cell::{Cell, RefCell};
use core::ffi::c_void;
use core::ptr::NonNull;

use libgc_api::Trace;
use liburl_rust::{RustUrl, Url};
use libwebcommon_rust::mime_sniff::mime_type::MimeType;
use libwebcommon_rust::mime_sniff::resource::{SniffingContext, sniff};

use super::box_kinds;
use super::embed;
use super::event_loop::task::{TaskSource, queue_an_element_task, queue_an_element_task_with_discard_steps};
use super::image_provider::{ElementImage, absent_natural_size, shared_resource_request_for_url};
use super::link::code_points;
use super::navigable::{NavigateParams, NavigationHistoryBehavior, inclusive_ancestor_navigables_with_url};
use super::navigable_container::{
    self, can_load_document_with_type, content_navigable, content_navigable_completely_finished_loading,
    create_new_child_navigable, destroy_the_child_navigable, navigate_content_navigable, observe_document_activity,
    url_matches_about_blank,
};
use super::presentational_hints::{attribute, attribute_in_no_namespace, has_attribute};
use crate::css::style::bridge::ElementBoxKind;
use crate::css::style::element_facts::{ELEMENT_FACTS_BOX_KIND, record_element_facts};
use crate::dom::dispatch::{ERROR, LOAD, fire_an_event};
use crate::dom::document_load_event_delayer::DocumentLoadEventDelayer;
use crate::dom::element::{Element, as_element};
use crate::dom::element_objects::{PayloadClass, RustPayload, payload_class};
use crate::dom::hooks::{self, IsSubtreeRoot};
use crate::dom::node::NodeCell;
use crate::dom::node_class::NodeClassId;
use crate::dom::node_ref::{NodeRef, RawNodeRef};
use crate::dom::qualified_name::QualifiedNameImpl;
use crate::dom::strings::BorrowedString;
use crate::dom::trace::WrappableMember;
use crate::painting::host::FfiNaturalSize;
use crate::stage::MainThread;
use crate::svg::svg_image_element::ImageElementFetchEnd;

crate::stage::main_thread_ffi_entries!(without_host);

unsafe extern "C" {
    /// Fetches `url`, a URL::FFI::RustUrl, for `object`. Calls rust_html_object_element_resource_did_load(),
    /// rust_html_object_element_resource_did_fail() or rust_html_object_element_fetch_stopped() with `fetch_id`.
    fn web_html_object_element_fetch(object: RawNodeRef, url: *const c_void, fetch_id: u64) -> NonNull<c_void>;
    fn web_html_object_element_terminate_fetch(fetch_controller: NonNull<c_void>);
    /// Fetches `image_request`, the new HTML::SharedResourceRequest of `object`, if nothing has yet, and calls
    /// rust_html_object_element_image_fetch_ended() once the fetch ends.
    fn web_html_object_element_fetch_image(object: RawNodeRef, image_request: NonNull<c_void>, fetch_id: u64);
    /// Tells style and layout that `object` represents something else.
    fn web_html_object_element_representation_changed(object: RawNodeRef);
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Representation {
    Unknown,
    Image,
    ContentNavigable,
    Children,
}

/// The state of an object element.
pub(crate) struct ObjectCore {
    image: ElementImage,
    representation: Cell<Representation>,
    natural_size_of_content_document: Cell<FfiNaturalSize>,
    /// The C++ DOM::DocumentObserver, which is null only until the creation steps of the element ran.
    document_observer: WrappableMember,
    representation_task_queued: Cell<bool>,
    load_generation: Cell<u64>,
    fetch_controller: WrappableMember,
    /// The current generation delays load from the moment its task is queued through fetch and image decoding.
    load_event_delayer: RefCell<Option<DocumentLoadEventDelayer>>,
}

// SAFETY: Visits the image, the observer and the fetch controller in place. The delayer holds its document weakly.
unsafe impl Trace for ObjectCore {
    fn trace<'c>(&'c self, visitor: &mut libgc_api::Visitor<'c>) {
        self.image.trace(visitor);
        self.document_observer.trace(visitor);
        self.fetch_controller.trace(visitor);
    }
}

impl RustPayload for ObjectCore {
    const NAME: &'static str = "HTMLObjectElement";

    fn new() -> Self {
        Self {
            image: ElementImage::default(),
            representation: Cell::new(Representation::Unknown),
            natural_size_of_content_document: Cell::new(absent_natural_size()),
            document_observer: WrappableMember::null(),
            representation_task_queued: Cell::new(false),
            load_generation: Cell::new(0),
            fetch_controller: WrappableMember::null(),
            load_event_delayer: RefCell::default(),
        }
    }
}

/// The class of the object elements, whose state is an ObjectCore.
pub(crate) static PAYLOAD: PayloadClass = payload_class::<ObjectCore>();

#[inline(always)]
fn object_core(object: &NodeRef) -> &ObjectCore {
    assert!(object.class_id() == NodeClassId::HTMLObjectElement);
    // SAFETY: The payload of an object element is an ObjectCore.
    unsafe { object.payload::<ObjectCore>() }
}

/// The C++ HTML::SharedResourceRequest of the image that `object` shows, if it has one.
pub(crate) fn resource_request(object: NodeRef) -> Option<NonNull<c_void>> {
    object_core(&object).image.resource_request()
}

pub(crate) fn shows_fallback_content(object: NodeRef) -> bool {
    object_core(&object).representation.get() == Representation::Children
}

/// The natural size of the document that `object` shows in its content navigable, or none where it shows none.
pub(crate) fn natural_size_of_shown_content_document(object: NodeRef) -> Option<FfiNaturalSize> {
    let core = object_core(&object);
    (core.representation.get() == Representation::ContentNavigable).then(|| core.natural_size_of_content_document.get())
}

pub(crate) fn set_natural_size_of_content_document(object: NodeRef, natural_size: FfiNaturalSize) {
    object_core(&object).natural_size_of_content_document.set(natural_size);
}

pub(crate) fn creation_steps(main_thread: &mut MainThread<'_>, object: NodeRef) {
    navigable_container::creation_steps(main_thread, object);
    object_core(&object)
        .document_observer
        .set(observe_document_activity(main_thread, object));
}

pub(crate) fn finalize(object: NodeRef) {
    navigable_container::finalize(object);
    object_core(&object).image.unregister_client(object);
}

pub(crate) fn document_activity_changed(main_thread: &mut MainThread<'_>, object: NodeRef, became_active: bool) {
    // https://html.spec.whatwg.org/multipage/iframe-embed-object.html#the-object-element
    // Whenever one of the following conditions occur:
    // - the element's node document changes whether it is fully active,
    // ...the user agent must queue an element task on the DOM manipulation task source given the object element to run
    // the following steps to (re)determine what the object element represents.
    if became_active {
        queue_element_task_to_run_object_representation_steps(main_thread, object);
    } else {
        invalidate_load(object_core(&object));
    }
}

pub(crate) fn adopting_steps(_: &mut MainThread<'_>, object: NodeRef, _old_document: NodeRef) {
    let core = object_core(&object);
    invalidate_load(core);
    navigable_container::retarget_document_observer(object, &core.document_observer);
}

pub(crate) fn post_connection_steps(main_thread: &mut MainThread<'_>, object: NodeRef) {
    // The representation steps would fall back for a newly created, disconnected element.
    queue_element_task_to_run_object_representation_steps(main_thread, object);
}

pub(crate) fn attribute_change_steps(
    main_thread: &mut MainThread<'_>,
    object: NodeRef,
    name: &QualifiedNameImpl,
    _old_value: Option<BorrowedString>,
    _value_changed: bool,
) {
    if name.namespace().is_some() {
        return;
    }

    let name = name.local_name().raw_identity();
    let element = as_element(main_thread, object);
    let has_classid = has_attribute(element, ak::fly_string_raw!("classid"));
    let has_data = has_attribute(element, ak::fly_string_raw!("data"));

    // https://html.spec.whatwg.org/multipage/iframe-embed-object.html#the-object-element
    // Whenever one of the following conditions occur:
    if
    // - the element's classid attribute is set, changed, or removed,
    name == ak::fly_string_raw!("classid")
        // - the element's classid attribute is not present, and its data attribute is set, changed, or removed,
        || (!has_classid && name == ak::fly_string_raw!("data"))
        // - neither the element's classid attribute nor its data attribute are present, and its type attribute is set,
        //   changed, or removed,
        || (!has_classid && !has_data && name == ak::fly_string_raw!("type"))
    {
        // ...the user agent must queue an element task on the DOM manipulation task source given the object element to
        // run the following steps to (re)determine what the object element represents.
        queue_element_task_to_run_object_representation_steps(main_thread, object);
    }
}

pub(crate) fn removing_steps(
    main_thread: &mut MainThread<'_>,
    object: NodeRef,
    _is_subtree_root: IsSubtreeRoot,
    _old_ancestor: NodeRef,
    _old_root: NodeRef,
) {
    invalidate_load(object_core(&object));
    destroy_the_child_navigable(main_thread, object);
}

pub(crate) fn box_kind(element: Element<'_>) -> ElementBoxKind {
    let object = NodeRef::from(element.node());
    let core = object_core(&object);
    match core.representation.get() {
        Representation::Children => box_kinds::html_element(element),
        Representation::ContentNavigable => ElementBoxKind::NavigableContainerViewport,
        Representation::Image => {
            if core.image.image_data().is_some() {
                ElementBoxKind::Image
            } else {
                ElementBoxKind::NoBox
            }
        }
        // AD-HOC: Until it is known what the element represents, it takes the box of an empty content navigable, as it
        //         does in other engines, rather than none.
        Representation::Unknown => ElementBoxKind::NavigableContainerViewport,
    }
}

fn has_ancestor_media_element_or_object_element_not_showing_fallback_content(object: NodeRef) -> bool {
    object.ancestors().any(|ancestor| {
        ancestor.class_id().is_a(NodeClassId::HTMLMediaElement)
            || (ancestor.class_id() == NodeClassId::HTMLObjectElement && !shows_fallback_content(ancestor))
    })
}

fn terminate_fetch(core: &ObjectCore) {
    if let Some(controller) = core.fetch_controller.get() {
        core.fetch_controller.clear();
        // SAFETY: The controller is live, and C++ roots it for the call.
        unsafe { web_html_object_element_terminate_fetch(controller) };
    }
}

fn invalidate_load(core: &ObjectCore) {
    core.load_generation.set(core.load_generation.get() + 1);
    core.representation_task_queued.set(false);
    terminate_fetch(core);
    core.load_event_delayer.replace(None);
}

fn finish_load(core: &ObjectCore, generation: u64) {
    if core.load_generation.get() == generation {
        core.load_event_delayer.replace(None);
    }
}

/// https://html.spec.whatwg.org/multipage/iframe-embed-object.html#the-object-element:queue-an-element-task
fn queue_element_task_to_run_object_representation_steps(main_thread: &mut MainThread<'_>, object: NodeRef) {
    let document = object.document();
    if !object.is_connected() || !hooks::is_fully_active(main_thread, document) {
        return;
    }

    // OPTIMIZATION: A queued task that has not started yet reads the element's state when it runs, so another task
    //               would only repeat its work. It would also fetch the resource a second time.
    let core = object_core(&object);
    if core.representation_task_queued.replace(true) {
        return;
    }
    let generation = core.load_generation.get() + 1;
    core.load_generation.set(generation);

    // Install the new delay before releasing the old one.
    core.load_event_delayer
        .replace(Some(DocumentLoadEventDelayer::new(document)));
    terminate_fetch(core);
    queue_an_element_task_with_discard_steps(
        main_thread,
        object,
        TaskSource::DOMManipulation,
        move |main_thread, object| {
            let core = object_core(&object);
            if core.load_generation.get() == generation {
                core.representation_task_queued.set(false);
                run_object_representation_steps(main_thread, object, generation);
            }
        },
        move |_, object| {
            let core = object_core(&object);
            if core.load_generation.get() == generation {
                core.representation_task_queued.set(false);
                finish_load(core, generation);
            }
        },
    );
}

/// https://html.spec.whatwg.org/multipage/iframe-embed-object.html#the-object-element:queue-an-element-task
fn run_object_representation_steps(main_thread: &mut MainThread<'_>, object: NodeRef, generation: u64) {
    let core = object_core(&object);
    // FIXME: 1. If the user has indicated a preference that this object element's fallback content be shown instead of
    //           the element's usual behavior, then jump to the step below labeled fallback.

    // 2. If the element has an ancestor media element, or has an ancestor object element that is not showing its
    //    fallback content, or if the element is not in a document whose browsing context is non-null, or if the
    //    element's node document is not fully active, or if the element is still in the stack of open elements of
    //    an HTML parser or XML parser, or if the element is not being rendered, then jump to the step below labeled
    //    fallback.
    // FIXME: Handle the element being in the stack of open elements.
    // FIXME: Handle the element not being rendered.
    if !object.document_core().has_browsing_context()
        || !hooks::is_fully_active(main_thread, object.document())
        || has_ancestor_media_element_or_object_element_not_showing_fallback_content(object)
    {
        run_object_representation_fallback_steps(main_thread, object);
        finish_load(core, generation);
        return;
    }

    // 3. If the data attribute is present and its value is not the empty string:
    if let Some(data) = data_attribute(main_thread, object).filter(|data| !data.is_empty()) {
        // 1. If the type attribute is present and its value is not a type that the user agent supports, then the user
        //    agent may jump to the step below labeled fallback without fetching the content to examine its real type.

        // 2. Let url be the result of encoding-parsing a URL given the data attribute's value, relative to the
        //    element's node document.
        let url = hooks::encoding_parse_url(main_thread, object, &data);

        // 3. If url is failure, then fire an event named error at the element and jump to the step below labeled
        //    fallback.
        let Some(url) = url else {
            fire_an_event(main_thread, object, ERROR, 0);
            if core.load_generation.get() == generation {
                run_object_representation_fallback_steps(main_thread, object);
                finish_load(core, generation);
            }
            return;
        };

        // 4. Let request be a new request whose URL is url, client is the element's node document's relevant settings
        //    object, destination is "object", credentials mode is "include", mode is "navigate", initiator type is
        //    "object", and whose use-URL-credentials flag is set.
        // NB: C++ makes the request.

        // 5. Fetch request.
        let url = RustUrl::from_url(&url);
        // SAFETY: The element is live, and the URL lives for the call.
        let controller = unsafe { web_html_object_element_fetch(object, (&raw const url).cast(), generation) };
        core.fetch_controller.set(controller);

        //    Fetching the resource must delay the load event of the element's node document until the task that is
        //    queued by the networking task source once the resource has been fetched (defined next) has been run.
        // NB: Queueing the representation task already installed the delay.

        // 6. If the resource is not yet available (e.g. because the resource was not available in the cache, so that
        //    loading the resource required making a request over the network), then jump to the step below labeled
        //    fallback. The task that is queued by the networking task source once the resource is available must
        //    restart this algorithm from this step. Resources can load incrementally; user agents may opt to consider
        //    a resource "available" whenever enough data has been obtained to begin processing the resource.

        // NOTE: The request is always asynchronous, even if it is cached or succeeded/failed immediately. Allow the
        //       response callback to invoke the fallback steps. This prevents the fallback layout from flashing very
        //       briefly between here and the resource loading.
        return;
    }

    run_object_representation_fallback_steps(main_thread, object);
    finish_load(core, generation);
}

fn data_attribute(main_thread: &MainThread<'_>, object: NodeRef) -> Option<ak::Utf16String> {
    attribute(as_element(main_thread, object), ak::fly_string_raw!("data")).map(|value| value.to_utf16_string())
}

/// Clears the current resource fetch once. Older responses and stop callbacks leave the current load alone.
fn take_pending_fetch(core: &ObjectCore, generation: u64) -> bool {
    if core.load_generation.get() != generation || core.fetch_controller.get().is_none() {
        return false;
    }
    core.fetch_controller.clear();
    true
}

/// # Safety
///
/// `object` must be a live object element, and the call must be made on the main thread.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_html_object_element_fetch_stopped(object: &NodeCell, fetch_id: u64) {
    // SAFETY: Guaranteed by the caller.
    let (_, object) = unsafe { main_thread_and_node(object) };

    // AD-HOC: A stopped fetch, such as one of a document that was stopped, never processes its response. Stop
    //         delaying the load event on it then, as if the user agent had given up on loading it.
    let core = object_core(&object);
    if take_pending_fetch(core, fetch_id) {
        finish_load(core, fetch_id);
    }
}

/// https://html.spec.whatwg.org/multipage/iframe-embed-object.html#the-object-element:concept-event-fire-2
///
/// # Safety
///
/// As for [`rust_html_object_element_fetch_stopped`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_html_object_element_resource_did_fail(object: &NodeCell, fetch_id: u64) {
    // SAFETY: Guaranteed by the caller.
    let (mut main_thread, object) = unsafe { main_thread_and_node(object) };
    let core = object_core(&object);
    if !take_pending_fetch(core, fetch_id) {
        return;
    }

    // 3.7. If the load failed (e.g. there was an HTTP 404 error, there was a DNS error), fire an event named error at
    //      the element, then jump to the step below labeled fallback.
    fire_an_event(&mut main_thread, object, ERROR, 0);
    if core.load_generation.get() == fetch_id {
        run_object_representation_fallback_steps(&mut main_thread, object);
        finish_load(core, fetch_id);
    }
}

/// Runs the steps of `object` for the resource `data` of the fetch `fetch_id`, whose response has the URL
/// `response_url`, a URL::FFI::RustUrl or null, and `content_type`, the serialization of the MIME type extracted from
/// its header list, or empty on failure.
///
/// # Safety
///
/// As for [`rust_html_object_element_fetch_stopped`], and the caller must keep the URL alive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_html_object_element_resource_did_load(
    object: &NodeCell,
    fetch_id: u64,
    response_url: *const c_void,
    content_type: ak::Span<'_, u8>,
    data: ak::Span<'_, u8>,
) {
    // SAFETY: Guaranteed by the caller.
    let (mut main_thread, object) = unsafe { main_thread_and_node(object) };
    let core = object_core(&object);
    if !take_pending_fetch(core, fetch_id) {
        return;
    }

    let content_type = navigable_container::parse_lent_mime_type(content_type);
    let decoding_image = match determine_the_resource_type(&main_thread, object, content_type, data.as_slice()) {
        Some(resource_type) => {
            // SAFETY: Guaranteed by the caller.
            let response_url = unsafe { response_url.cast::<RustUrl>().as_ref().map(|url| url.to_url()) };
            run_object_representation_handler_steps(
                &mut main_thread,
                object,
                response_url.as_ref(),
                &resource_type,
                data.as_slice(),
                fetch_id,
            )
        }
        None => {
            run_object_representation_fallback_steps(&mut main_thread, object);
            false
        }
    };
    if !decoding_image {
        finish_load(core, fetch_id);
    }
}

/// https://html.spec.whatwg.org/multipage/iframe-embed-object.html#object-type-detection
fn determine_the_resource_type(
    main_thread: &MainThread<'_>,
    object: NodeRef,
    content_type: Option<MimeType>,
    data: &[u8],
) -> Option<MimeType> {
    // 3.8. Determine the resource type, as follows:

    // 1. Let the resource type be unknown.
    let mut resource_type = None;

    // FIXME: 2. If the user agent is configured to strictly obey Content-Type headers for this resource, and the
    //           resource has associated Content-Type metadata, then let the resource type be the type specified in the
    //           resource's Content-Type metadata, and jump to the step below labeled handler.

    // 3. Run the appropriate set of steps from the following list:
    let type_attribute = attribute_in_no_namespace(as_element(main_thread, object), ak::fly_string_raw!("type"))
        .map(|value| code_points(value.units()))
        .unwrap_or_default();

    // -> If the resource has associated Content-Type metadata
    if let Some(content_type) = content_type {
        // 1. Let binary be false.
        let mut binary = false;

        // 2. If the type specified in the resource's Content-Type metadata is "text/plain", and the result of applying
        //    the rules for distinguishing if a resource is text or binary to the resource is that the resource is not
        //    text/plain, then set binary to true.
        if content_type.essence().is("text/plain") {
            let computed_type = sniff(
                data,
                SniffingContext::TextOrBinary,
                "",
                Some(content_type.clone()),
                false,
            );
            if !computed_type.essence().is("text/plain") {
                binary = true;
            }
        }

        // 3. If the type specified in the resource's Content-Type metadata is "application/octet-stream", then set
        //    binary to true.
        if content_type.essence().is("application/octet-stream") {
            binary = true;
        }

        // 4. If binary is false, then let the resource type be the type specified in the resource's Content-Type
        //    metadata, and jump to the step below labeled handler.
        if !binary {
            return Some(content_type);
        }

        // 5. If there is a type attribute present on the object element, and its value is not application/octet-stream,
        //    then run the following steps:
        if !type_attribute.is_empty() && !type_attribute.iter().copied().eq("application/octet-stream".chars()) {
            // 1. If the attribute's value is a type that starts with "image/" that is not also an XML MIME type, then
            //    let the resource type be the type specified in that type attribute.
            if type_attribute.starts_with(&['i', 'm', 'a', 'g', 'e', '/']) {
                resource_type = MimeType::parse(&type_attribute).filter(|type_| !type_.essence().is_xml());
            }

            // 2. Jump to the step below labeled handler.
        }
    }
    // -> Otherwise, if the resource does not have associated Content-Type metadata
    else {
        // 1. If there is a type attribute present on the object element, then let the tentative type be the type
        //    specified in that type attribute.
        //    Otherwise, let tentative type be the computed type of the resource.
        let tentative_type = if type_attribute.is_empty() {
            Some(sniff(data, SniffingContext::None, "", None, false))
        } else {
            MimeType::parse(&type_attribute)
        };

        // 2. If tentative type is not application/octet-stream, then let resource type be tentative type and jump to
        //    the step below labeled handler.
        resource_type = tentative_type.filter(|type_| !type_.essence().is("application/octet-stream"));
    }

    resource_type
}

/// https://html.spec.whatwg.org/multipage/iframe-embed-object.html#the-object-element:xml-mime-type-2
/// Returns whether image decoding continues to delay the load event.
fn run_object_representation_handler_steps(
    main_thread: &mut MainThread<'_>,
    object: NodeRef,
    response_url: Option<&Url>,
    resource_type: &MimeType,
    data: &[u8],
    generation: u64,
) -> bool {
    let core = object_core(&object);
    // 3.9. Handler: Handle the content as given by the first of the following cases that matches:

    // -> If the resource type is an XML MIME type, or if the resource type does not start with "image/"
    if can_load_document_with_type(resource_type)
        && (resource_type.essence().is_xml() || !resource_type.essence().is_image())
    {
        let url_to_navigate_to = response_url.filter(|url| !url_matches_about_blank(url));

        // AD-HOC: The spec does not stop an object from embedding the document that contains it, so the nesting never
        //         ends and the load event never fires. Matching other engines, allow one level of self-reference and
        //         show the fallback content at the second.
        if let Some(url) = url_to_navigate_to
            && inclusive_ancestor_navigables_with_url(object, url) >= 2
        {
            run_object_representation_fallback_steps(main_thread, object);
            return false;
        }

        // If the object element's content navigable is null, then create a new child navigable for the element.
        // AD-HOC: The spec only gets here for an element "in a document", a legacy term that its use here hasn't been
        //         updated for shadow trees:
        //         https://dom.spec.whatwg.org/#in-a-document
        //         So an object in a shadow tree gets its navigable once it's connected, the same as one in the document
        //         tree.
        if content_navigable(object).is_none() && object.is_connected() {
            create_new_child_navigable(main_thread, object);
        }

        // NOTE: Creating a new nested browsing context can fail if the document is not attached to a browsing context
        if core.load_generation.get() != generation || content_navigable(object).is_none() {
            return false;
        }

        // Let response be the response from fetch.

        // If response's URL does not match about:blank, then navigate the element's content navigable to response's URL
        // using the element's node document, with historyHandling set to "replace".
        if let Some(url) = url_to_navigate_to {
            navigate_content_navigable(
                main_thread,
                object,
                url,
                &NavigateParams {
                    history_handling: NavigationHistoryBehavior::Replace,
                    ..NavigateParams::default()
                },
            );
        } else if response_url.is_some() {
            content_navigable_completely_finished_loading(main_thread, object);
        }

        // The object element represents its content navigable.
        if core.load_generation.get() == generation {
            run_object_representation_completed_steps(
                main_thread,
                object,
                Representation::ContentNavigable,
                generation,
            );
        }
    }
    // -> If the resource type starts with "image/", and support for images has not been disabled
    // FIXME: Handle disabling image support.
    else if resource_type.essence().is_image() {
        // Destroy a child navigable given the object element.
        destroy_the_child_navigable(main_thread, object);
        if core.load_generation.get() != generation {
            return false;
        }

        // Apply the image sniffing rules to determine the type of the image.
        // The object element represents the specified image.
        // If the image cannot be rendered, e.g. because it is malformed or in an unsupported format, jump to the step
        // below labeled fallback.
        // AD-HOC: The spec only jumps to fallback here. But an empty image is a resource that failed to load, so fire
        //         error first, as for any other.
        if data.is_empty() {
            fire_an_event(main_thread, object, ERROR, 0);
            if core.load_generation.get() == generation {
                run_object_representation_fallback_steps(main_thread, object);
            }
            return false;
        }

        return load_image(main_thread, object, generation);
    }
    // -> Otherwise
    else {
        // The given resource type is not supported. Jump to the step below labeled fallback.
        run_object_representation_fallback_steps(main_thread, object);
    }
    false
}

/// https://html.spec.whatwg.org/multipage/iframe-embed-object.html#the-object-element:the-object-element-15
fn run_object_representation_completed_steps(
    main_thread: &mut MainThread<'_>,
    object: NodeRef,
    representation: Representation,
    generation: u64,
) {
    // 3.10. The element's contents are not part of what the object element represents.

    // 3.11. If the object element does not represent its content navigable, then once the resource is completely
    //       loaded, queue an element task on the DOM manipulation task source given the object element to fire an event
    //       named load at the element.
    if representation != Representation::ContentNavigable {
        queue_an_element_task(
            main_thread,
            object,
            TaskSource::DOMManipulation,
            move |main_thread, object| {
                if object_core(&object).load_generation.get() == generation {
                    fire_an_event(main_thread, object, LOAD, 0);
                }
            },
        );
    }

    update_layout_and_child_objects(main_thread, object, representation);

    // 3.12. Return.
}

/// https://html.spec.whatwg.org/multipage/iframe-embed-object.html#the-object-element:the-object-element-18
fn run_object_representation_fallback_steps(main_thread: &mut MainThread<'_>, object: NodeRef) {
    // 4. Fallback: The object element represents the element's children. This is the element's fallback content.
    //    Destroy a child navigable given the element.
    let core = object_core(&object);
    let generation = core.load_generation.get();
    destroy_the_child_navigable(main_thread, object);

    if core.load_generation.get() == generation {
        update_layout_and_child_objects(main_thread, object, Representation::Children);
    }
}

fn load_image(main_thread: &mut MainThread<'_>, object: NodeRef, generation: u64) -> bool {
    // FIXME: This currently reloads the image instead of reusing the resource we've already downloaded.
    let data = data_attribute(main_thread, object).unwrap_or_default();
    let Some(url) = hooks::encoding_parse_url(main_thread, object, &data) else {
        run_object_representation_fallback_steps(main_thread, object);
        return false;
    };

    let core = object_core(&object);
    let request = shared_resource_request_for_url(object.document(), &url);
    core.image.set_resource_request(object, Some(request));
    // An image representation has a box only once the new request has image data.
    record_element_facts(main_thread, object, ELEMENT_FACTS_BOX_KIND);
    // SAFETY: The element is live, and keeps its resource request alive.
    unsafe { web_html_object_element_fetch_image(object, request, generation) };
    true
}

/// # Safety
///
/// As for [`rust_html_object_element_fetch_stopped`].
#[unsafe(no_mangle)]
pub unsafe extern "C" fn rust_html_object_element_image_fetch_ended(
    object: &NodeCell,
    generation: u64,
    fetch_end: ImageElementFetchEnd,
) {
    // SAFETY: Guaranteed by the caller.
    let (mut main_thread, object) = unsafe { main_thread_and_node(object) };
    let core = object_core(&object);
    if core.load_generation.get() != generation {
        return;
    }
    match fetch_end {
        ImageElementFetchEnd::Loaded => {
            core.image.register_client(object);
            run_object_representation_completed_steps(&mut main_thread, object, Representation::Image, generation);
        }
        ImageElementFetchEnd::Failed => run_object_representation_fallback_steps(&mut main_thread, object),
        ImageElementFetchEnd::Stopped => {}
    }
    finish_load(core, generation);
}

fn update_layout_and_child_objects(main_thread: &mut MainThread<'_>, object: NodeRef, representation: Representation) {
    let core = object_core(&object);
    if representation != Representation::Image {
        core.image.set_resource_request(object, None);
    }
    if representation == Representation::Children {
        for child in object.children() {
            if child.class_id() == NodeClassId::HTMLObjectElement {
                queue_element_task_to_run_object_representation_steps(main_thread, child);
            }
        }
        if core.representation.get() != Representation::Children {
            for descendant in object.descendants() {
                if descendant.class_id() == NodeClassId::HTMLEmbedElement {
                    embed::ancestor_object_started_showing_fallback_content(main_thread, descendant);
                }
            }
        }
    }

    core.representation.set(representation);
    // The representation decides which box the element asks for, and what that box is sized from.
    record_element_facts(main_thread, object, ELEMENT_FACTS_BOX_KIND);
    // SAFETY: The element is live.
    unsafe { web_html_object_element_representation_changed(object) };
}
