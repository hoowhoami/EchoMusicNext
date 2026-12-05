#pragma once

#include <QtQuickTemplates2/private/qquickpopup_p.h>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
// Popup.Window presentation without the interactive menu window's input grab.
// QML retains ownership, placement, transitions and complete instance teardown.
class EchoHintPopup : public QQuickPopup
{
    Q_OBJECT
    QML_ELEMENT
public:
    explicit EchoHintPopup(QObject *parent = nullptr);
};
} // namespace EchoMusic
