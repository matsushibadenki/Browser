/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <ContentDecryptionModule/OutputRoute.h>
#include <LibCore/System.h>
#include <QMouseEvent>
#include <QRegion>
#include <QSocketNotifier>
#include <QTimer>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/CdmFixtureWindow.h>
#include <UI/Qt/MacWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>
#include <fcntl.h>

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

@protocol CdmLayerHost <NSObject>
@property uint32_t contextId;
@end

namespace Ladybird {

using ContentDecryptionModule::FixtureWindowUpdate;

// A native child clips the remote layer without scaling the portion left on screen.
// Its parent is the originating tab's view, never the currently selected tab.
class FixtureOverlay final : public QWidget {
public:
    FixtureOverlay(WebContentView& view, Class host_class, u32 context)
        : QWidget(&view)
        , m_view(view)
    {
        setAttribute(Qt::WA_NativeWindow);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        m_host = [host_class layer];
        m_host.anchorPoint = CGPointZero;
        m_host.contextId = context;
        m_view.installEventFilter(this);

        // Only the local GUI test runner can drive these controls through stdin.
        if (qEnvironmentVariableIsSet("LADYBIRD_TEST_CDM_CONTROLS")) {
            auto* control = new QSocketNotifier(STDIN_FILENO, QSocketNotifier::Read, this);
            connect(control, &QSocketNotifier::activated, this, [this, control] {
                char command;
                if (::read(STDIN_FILENO, &command, 1) != 1) {
                    control->setEnabled(false);
                    return;
                }
                run_test_command(command);
            });
        }
    }

    bool update_rect(FixtureWindowUpdate const& update)
    {
        if (!m_host || m_host.contextId != update.context)
            return false;
        auto to_qrect = [](ContentDecryptionModule::FixtureWindowRect const& rect) {
            return QRect(rect.x, rect.y, rect.width, rect.height);
        };
        m_rect = to_qrect(update.image);
        m_clip = to_qrect(update.clip);
        m_controls = to_qrect(update.controls);
        m_uses_mask = update.uses_mask;
        memcpy(m_samples, update.mask, sizeof(m_samples));
        place();
        return true;
    }

private:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (object == &m_view) {
            if (event->type() == QEvent::Hide) {
                hide();
                dbgln("CDM overlay: view hidden");
            } else if (event->type() == QEvent::Resize || event->type() == QEvent::Show) {
                QTimer::singleShot(0, this, [this] { place(); });
            }
        }
        return false;
    }

    void place()
    {
        auto clip = m_rect.intersected(m_clip).intersected(m_view.rect());
        if (!m_view.isVisible() || clip.isEmpty()) {
            hide();
            dbgln("CDM overlay: hidden rect={},{},{},{}", m_rect.x(), m_rect.y(), m_rect.width(), m_rect.height());
            return;
        }
        setGeometry(clip);
        // Qt creates the AppKit view on first show and may replace it when reparented.
        show();
        auto* native = appkit_view_of(*this);
        if (!native)
            return;
        native.wantsLayer = YES;
        native.layer.masksToBounds = YES;
        if (m_host.superlayer != native.layer)
            [native.layer addSublayer:m_host];
        auto offset = m_rect.topLeft() - clip.topLeft();
        auto y = native.layer.geometryFlipped ? offset.y() : clip.height() - m_rect.height() - offset.y();
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        m_host.frame = CGRectMake(offset.x(), y, m_rect.width(), m_rect.height());
        // The web view paints the UA controls below the native child. Leave
        // those pixels to the web view while keeping the protected image in CA.
        auto controls = m_controls.intersected(clip);
        if (controls.isEmpty() && !m_uses_mask) {
            m_host.mask = nil;
        } else {
            auto* mask = [CAShapeLayer layer];
            auto path = CGPathCreateMutable();
            QRegion visibility(clip);
            if (m_uses_mask) {
                QRegion sampled;
                constexpr int side = ContentDecryptionModule::fixture_mask_side;
                auto shown = [&](int column, int row) {
                    auto bit = row * side + column;
                    return m_samples[bit / 8] & (1 << (bit % 8));
                };
                for (int row = 0; row < side; ++row) {
                    int start = 0;
                    while (start < side) {
                        if (!shown(start, row)) {
                            ++start;
                            continue;
                        }
                        int end = start + 1;
                        while (end < side && shown(end, row))
                            ++end;
                        int left = m_rect.x() + start * m_rect.width() / side;
                        int right = m_rect.x() + end * m_rect.width() / side;
                        int top = m_rect.y() + row * m_rect.height() / side;
                        int bottom = m_rect.y() + (row + 1) * m_rect.height() / side;
                        sampled += QRect(left, top, right - left, bottom - top);
                        start = end;
                    }
                }
                visibility &= sampled;
            }
            for (auto const& visible : visibility.subtracted(controls)) {
                auto local = visible.translated(-m_rect.topLeft());
                auto top = m_host.geometryFlipped ? local.y() : m_rect.height() - local.y() - local.height();
                CGPathAddRect(path, nullptr, CGRectMake(local.x(), top, local.width(), local.height()));
            }
            mask.path = path;
            CGPathRelease(path);
            mask.fillColor = NSColor.blackColor.CGColor;
            mask.frame = m_host.bounds;
            m_host.mask = mask;
        }
        [CATransaction commit];
        [CATransaction flush];
        if (native.window.isVisible && m_host.superlayer && isVisible() && geometry() == clip
            && CGRectEqualToRect(m_host.frame, CGRectMake(offset.x(), y, m_rect.width(), m_rect.height()))) {
            dbgln("CDM overlay: rect={},{},{},{} clip={},{},{},{} viewport={},{} fullscreen={}",
                m_rect.x(), m_rect.y(), m_rect.width(), m_rect.height(), x(), this->y(), width(), height(),
                m_view.width(), m_view.height(), m_view.window()->isFullScreen());
            if (m_uses_mask)
                dbgln("CDM overlay: shaped visibility applied");
            if (!controls.isEmpty() && m_host.mask)
                dbgln("CDM overlay: controls in front={},{},{},{}", controls.x(), controls.y(), controls.width(), controls.height());
            if (!m_attached) {
                dbgln("CDM window: attached video to visible browser view");
                m_attached = true;
            }
        }
    }

    void run_test_command(char command)
    {
        auto* browser = qobject_cast<BrowserWindow*>(m_view.window());
        if (!browser || !isVisible() || !browser->current_tab() || &browser->view() != &m_view)
            return;
        if (command == 't') {
            auto* owner = browser->current_tab();
            browser->open_new_tab();
            QTimer::singleShot(450, this, [this, browser = QPointer<BrowserWindow>(browser), owner] {
                if (!browser || browser->tab_index(owner) < 0)
                    return;
                if (browser->current_tab() != owner && !isVisible() && !m_view.isVisible())
                    dbgln("CDM overlay: inactive tab hidden");
                browser->activate_tab(browser->tab_index(owner));
            });
        } else if (command == 'f' || command == 'p' || command == 'm') {
            auto center = geometry().center();
            if (command == 'p') {
                center = { m_rect.x() + 20, m_controls.bottom() - 12 };
                auto* mask = (CAShapeLayer*)m_host.mask;
                auto local = center - m_rect.topLeft();
                auto mask_y = m_host.geometryFlipped ? local.y() : m_rect.height() - local.y();
                if (!mask || !m_controls.contains(center) || !geometry().contains(center)
                    || CGPathContainsPoint(mask.path, nullptr, CGPointMake(local.x(), mask_y), false))
                    return;
                dbgln("CDM overlay: play button is outside the video mask");
            }
            if (command == 'm') {
                auto* mask = (CAShapeLayer*)m_host.mask;
                if (!mask || !m_uses_mask)
                    return;
                auto in_mask = [&](QPoint point) {
                    auto local = point - m_rect.topLeft();
                    auto mask_y = m_host.geometryFlipped ? local.y() : m_rect.height() - local.y();
                    return CGPathContainsPoint(mask.path, nullptr, CGPointMake(local.x(), mask_y), false);
                };
                if (in_mask(geometry().topLeft() + QPoint(4, 4)) || in_mask(center)
                    || !in_mask(center + QPoint(40, 0)))
                    return;
                dbgln("CDM overlay: path clips corner and leaves site play button in front");
            }
            for (auto type : { QEvent::MouseButtonPress, QEvent::MouseButtonRelease }) {
                auto buttons = type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton;
                QMouseEvent click(type, center, m_view.mapToGlobal(center), Qt::LeftButton, buttons, Qt::NoModifier);
                QApplication::sendEvent(&m_view, &click);
            }
        }
    }

    WebContentView& m_view;
    CALayer<CdmLayerHost>* m_host { nil };
    QRect m_rect;
    QRect m_clip;
    QRect m_controls;
    bool m_uses_mask { false };
    u8 m_samples[ContentDecryptionModule::fixture_mask_bytes] {};
    bool m_attached { false };
};

ErrorOr<Core::Handle> prepare_cdm_fixture_window(Application&)
{
    auto pipe = TRY(Core::System::pipe2(O_CLOEXEC | O_NONBLOCK));
    auto* notifier = new QSocketNotifier(pipe[0].fd(), QSocketNotifier::Read, qApp);
    QObject::connect(notifier, &QSocketNotifier::activated, notifier, [notifier, reader = move(pipe[0]), owner = QPointer<WebContentView> {}, overlay = QPointer<FixtureOverlay> {}, bound = false]() mutable {
        auto stop = [&] {
            if (overlay) {
                overlay->hide();
                overlay->deleteLater();
            }
            notifier->setEnabled(false);
            notifier->deleteLater();
        };
        if (!bound) {
            u64 id = 0;
            if (::read(reader.fd(), &id, sizeof(id)) != sizeof(id))
                return stop();
            auto* remote = RemoteView::find(id);
            if (!remote)
                return stop();
            for (auto* widget : QApplication::topLevelWidgets()) {
                if (auto* browser = qobject_cast<BrowserWindow*>(widget)) {
                    if (auto* tab = browser->tab_for_view(*remote)) {
                        owner = &tab->view();
                        break;
                    }
                }
            }
            bound = true;
        }
        if (!owner)
            return stop();
        FixtureWindowUpdate update {};
        for (;;) {
            auto count = ::read(reader.fd(), &update, sizeof(update));
            if (count < 0 && errno == EINTR)
                continue;
            if (count < 0 && errno == EAGAIN)
                return;
            if (count != sizeof(update) || !update.context)
                return stop();
            if (!overlay) {
                auto host_class = NSClassFromString(@"CALayerHost");
                if (![host_class isSubclassOfClass:CALayer.class] || ![host_class instancesRespondToSelector:@selector(setContextId:)])
                    return stop();
                overlay = new FixtureOverlay(*owner, host_class, update.context);
            }
            if (!overlay->update_rect(update))
                return stop();
        }
    });
    return move(pipe[1]);
}

}
