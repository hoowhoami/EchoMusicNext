#pragma once
#include <QQmlExpression>
#include <QQmlEngine>
#include <QJSValue>
#include <QScopedValueRollback>
#include <functional>
namespace EchoMusic
{
// Let the QML engine collect property reads inside a script callback. Run
// through the normal scope.call error boundary, preserving JS return types.
class EchoPluginBinding final : public QObject
{
    Q_OBJECT
public:
    EchoPluginBinding(QQmlEngine &engine, QObject *owner, std::function<void()> refresh)
        : QObject(owner),
          m_expression(engine.rootContext(), this, QStringLiteral("evaluateCallback()"))
    {
        m_expression.setNotifyOnValueChanged(true);
        connect(&m_expression, &QQmlExpression::valueChanged, this,
                [this, refresh = std::move(refresh)] {
                    if (!std::exchange(m_dirty, true))
                        refresh();
                });
    }
    void invalidate()
    {
        m_dirty = true;
    }
    QJSValue read(std::function<QJSValue()> evaluate)
    {
        if (m_evaluate)
            return {};
        if (!std::exchange(m_dirty, false))
            return m_result;
        QScopedValueRollback guard(m_evaluate, std::move(evaluate));
        m_expression.evaluate();
        return m_result;
    }

    Q_INVOKABLE void evaluateCallback()
    {
        if (m_evaluate)
            m_result = m_evaluate();
    }

private:
    QQmlExpression m_expression;
    std::function<QJSValue()> m_evaluate;
    QJSValue m_result;
    bool m_dirty = true;
};
} // namespace EchoMusic
