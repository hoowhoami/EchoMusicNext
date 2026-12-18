#include "EchoPluginTouchpad.h"
#include "EchoPluginContext.h"
#include "EchoPluginScriptValue_p.h"
#include "PrecisionTouchpad.h"
#include "TouchpadGesture.h"
#include <QGuiApplication>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWindow>
#include <memory>
#include <utility>
#include <algorithm>
namespace EchoMusic
{
namespace
{
QVariantMap frameToMap(const TouchpadFrame &frame)
{
    QVariantList contacts;
    contacts.reserve(frame.contacts.size());
    for (const auto &contact : frame.contacts) {
        QVariantMap item;
        item.insert(QStringLiteral("id"), contact.id);
        item.insert(QStringLiteral("x"), contact.x);
        item.insert(QStringLiteral("y"), contact.y);
        item.insert(QStringLiteral("tip"), contact.tip);
        item.insert(QStringLiteral("confident"), contact.confident);
        contacts.append(item);
    }
    QVariantMap map;
    map.insert(QStringLiteral("contacts"), contacts);
    if (frame.widthMm > 0.0)
        map.insert(QStringLiteral("widthMm"), frame.widthMm);
    if (frame.heightMm > 0.0)
        map.insert(QStringLiteral("heightMm"), frame.heightMm);
    return map;
}
QWindow *windowForScope(EchoPluginContext &scope)
{
    if (auto *owner = scope.presentationOwner()) {
        if (auto *window = qobject_cast<QWindow *>(owner))
            return window;
        if (auto *item = qobject_cast<QQuickItem *>(owner))
            return item->window();
    }
    if (scope.host().mainWindow)
        return scope.host().mainWindow();
    return nullptr;
}
bool windowIsFocused(const QWindow *window)
{
    if (!window || !window->isVisible())
        return false;
    return window->visibility() != QWindow::Minimized && QGuiApplication::focusWindow() == window;
}
QVariantMap gestureToMap(const TouchpadGesture &gesture)
{
    static constexpr const char *names[] = {"begin", "update", "end", "cancel"};
    return {{QStringLiteral("phase"), QString::fromLatin1(names[gesture.phase])},
            {QStringLiteral("dx"), gesture.delta.x()},
            {QStringLiteral("dy"), gesture.delta.y()},
            {QStringLiteral("scale"), gesture.scale}};
}
QVariantMap deniedStatus(const QString &reason)
{
    return QVariantMap{
        {QStringLiteral("declared"), false},      {QStringLiteral("supported"), false},
        {QStringLiteral("devicePresent"), false}, {QStringLiteral("available"), false},
        {QStringLiteral("reading"), false},       {QStringLiteral("reason"), reason}};
}
} // namespace
EchoPluginTouchpad::EchoPluginTouchpad(EchoPluginContext &scope) : QObject(&scope), m_scope(scope)
{
}
QVariantMap EchoPluginTouchpad::getStatus() const
{
    if (!m_scope.package().capabilities.contains(QStringLiteral("nativeTouchpad")))
        return deniedStatus(QStringLiteral("CapabilityDenied: declare nativeTouchpad"));
    const auto *service = m_scope.host().touchpad;
    if (!service) {
        auto status = deniedStatus(QStringLiteral("Touchpad service is unavailable"));
        status.insert(QStringLiteral("declared"), true);
        return status;
    }
    const auto current = service->status();
    const bool available =
        m_scope.active() && current.supported && current.devicePresent && current.reason.isEmpty();
    QVariantMap out;
    out.insert(QStringLiteral("declared"), true);
    out.insert(QStringLiteral("supported"), current.supported);
    out.insert(QStringLiteral("devicePresent"), current.devicePresent);
    out.insert(QStringLiteral("available"), available);
    out.insert(QStringLiteral("reading"), current.reading);
    out.insert(QStringLiteral("reason"),
               m_scope.active() ? current.reason : QStringLiteral("Plugin activation is inactive"));
    return out;
}
EchoPluginRegistration *EchoPluginTouchpad::subscribe(const QJSValue &callback,
                                                      const QJSValue &options)
{
    return listen(callback, options, false);
}
EchoPluginRegistration *EchoPluginTouchpad::subscribeGesture(const QJSValue &callback,
                                                             const QJSValue &options)
{
    return listen(callback, options, true);
}
EchoPluginRegistration *EchoPluginTouchpad::listen(const QJSValue &callback,
                                                   const QJSValue &options, bool gestures)
{
    const auto onError =
        options.isObject() ? options.property(QStringLiteral("onError")) : QJSValue();
    const auto fail = [this, &onError](const QString &message) -> EchoPluginRegistration * {
        if (onError.isCallable())
            m_scope.call(onError, {QJSValue(message)});
        return nullptr;
    };
    if (!callback.isCallable())
        return fail(QStringLiteral("InvalidArgument: subscribe requires a callback function"));
    if (!m_scope.package().capabilities.contains(QStringLiteral("nativeTouchpad")))
        return fail(QStringLiteral("CapabilityDenied: declare nativeTouchpad capability"));
    if (!m_scope.active())
        return fail(QStringLiteral("ScopeClosed: plugin activation has ended"));
    auto *service = m_scope.host().touchpad;
    if (!service)
        return fail(QStringLiteral("Unavailable: touchpad service is unavailable"));
    const auto current = service->status();
    if (!current.supported)
        return fail(current.reason.isEmpty()
                        ? QStringLiteral("Unsupported: raw touchpad input is unavailable")
                        : QStringLiteral("Unsupported: ") + current.reason);
    if (!current.devicePresent || !current.reason.isEmpty())
        return fail(current.reason.isEmpty()
                        ? QStringLiteral("Unavailable: no precision touchpad is connected")
                        : QStringLiteral("Unavailable: ") + current.reason);
    auto *lease = m_scope.registration(QStringLiteral("touchpad"), QString::number(++m_sequence));
    if (!lease)
        return fail(QStringLiteral("Unavailable: touchpad subscription could not be created"));

    // A canvas can resubscribe on every hover. Do not retain disposed leases
    // (or their captured JS functions) until the activation ends.
    connect(lease, &EchoPluginRegistration::activeChanged, lease, &QObject::deleteLater);
    struct State
    {
        QPointer<QWindow> window;
        QMetaObject::Connection visibility;
        TouchpadGestureTracker tracker;
        bool touching = false;
        bool started = false;
    };
    auto state = std::make_shared<State>();
    const QPointer<EchoPluginContext> scope(&m_scope);
    const QPointer<EchoPluginRegistration> guard(lease);
    const auto deliver = [scope, guard, callback](const QVariantMap &event) {
        if (scope && guard && guard->active())
            scope->call(callback, {PluginScript::nativeValue(scope->engine(), event)});
    };
    const auto cancel = [state, deliver] {
        if (auto event = state->tracker.cancel())
            deliver(gestureToMap(*event));
        if (std::exchange(state->touching, false))
            deliver(frameToMap({}));
    };
    const auto reportError = [scope, guard, onError](const QString &reason) {
        if (scope && scope->active() && guard && guard->active() && onError.isCallable())
            scope->call(onError, {QJSValue(reason)});
    };
    lease->stage(
        [service, scope, guard, state, cancel, deliver, reportError, gestures] {
            if (!scope || !guard || !guard->active() || !scope->active())
                return false;
            QString reason;
            state->started = service->start(&reason);
            if (!state->started || !service->status().reading) {
                if (state->started) {
                    reason = service->status().reason;
                    state->started = false;
                    service->stop();
                }
                reportError(QStringLiteral("Unavailable: ") + reason);
                return false;
            }
            // Main windows can be created after activation. Re-evaluate ownership
            // on focus changes and before delivery, including reparented surfaces.
            const auto refresh = [scope, guard, state, cancel] {
                if (!scope || !guard || !scope->active() || !guard->active())
                    return;
                QWindow *next = windowForScope(*scope);
                if (state->window != next) {
                    QObject::disconnect(state->visibility);
                    state->window = next;
                    if (next)
                        state->visibility = QObject::connect(
                            next, &QWindow::visibilityChanged, guard.data(), [state, cancel] {
                                if (!windowIsFocused(state->window))
                                    cancel();
                            });
                    cancel();
                }
                if (!windowIsFocused(state->window))
                    cancel();
            };
            refresh();
            QObject::connect(qGuiApp, &QGuiApplication::focusWindowChanged, guard.data(), refresh);
            QObject::connect(service, &PrecisionTouchpad::interrupted, guard.data(), cancel);
            QObject::connect(service, &PrecisionTouchpad::inputError, guard.data(), reportError);
            QObject::connect(scope.data(), &EchoPluginContext::activeChanged, guard.data(), cancel);
            QObject::connect(scope.data(), &EchoPluginContext::sessionInvalidated, guard.data(),
                             [guard, cancel] {
                                 cancel();
                                 if (guard)
                                     guard->dispose();
                             });
            QObject::connect(
                service, &PrecisionTouchpad::frame, guard.data(),
                [scope, guard, state, gestures, refresh, deliver](const TouchpadFrame &frame) {
                    refresh();
                    if (!scope || !scope->active() || !guard || !guard->active() ||
                        !windowIsFocused(state->window))
                        return;
                    if (gestures) {
                        if (auto event = state->tracker.update(frame))
                            deliver(gestureToMap(*event));
                    } else {
                        state->touching =
                            std::any_of(frame.contacts.cbegin(), frame.contacts.cend(),
                                        [](const auto &contact) { return contact.tip; });
                        deliver(frameToMap(frame));
                    }
                });
            return true;
        },
        [service, scope, guard, state] {
            QObject::disconnect(state->visibility);
            if (guard) {
                QObject::disconnect(service, nullptr, guard.data(), nullptr);
                QObject::disconnect(qGuiApp, nullptr, guard.data(), nullptr);
                if (scope)
                    QObject::disconnect(scope.data(), nullptr, guard.data(), nullptr);
            }
            if (std::exchange(state->started, false))
                service->stop();
        });
    if (m_scope.committed() && !lease->commit()) {
        lease->dispose();
        return nullptr;
    }
    return lease;
}
} // namespace EchoMusic
