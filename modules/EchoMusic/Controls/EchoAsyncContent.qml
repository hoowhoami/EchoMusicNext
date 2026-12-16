pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme

// One reveal boundary: construction and business loading never expose a
// partially created tree. The surrounding surface owns opening and closing.
Item {
    id: boundary
    property ThemeColors colors: Theme.colors
    property bool busy: false
    property string loadingText: qsTr("正在加载…")
    property string errorMessage: ""
    property string errorTitle: ""
    property url loadingSource: ""
    property Component loadingComponent: null
    property alias sourceComponent: content.sourceComponent
    property alias asynchronous: content.asynchronous
    readonly property string failureMessage: errorMessage.length > 0 ? errorMessage : content.status === Loader.Error || (content.status === Loader.Ready && !item) ? qsTr("内容加载失败") : ""
    readonly property bool customFeedbackReady: customFeedback.active && customFeedback.status === Loader.Ready && customFeedback.item instanceof Item
    readonly property Item item: content.item as Item
    readonly property bool componentReady: content.status === Loader.Ready && item !== null
    readonly property bool contentReady: (componentReady || (content.status === Loader.Null && content.source.toString().length === 0)) && !busy && failureMessage.length === 0
    signal loaded
    signal failed
    implicitHeight: contentReady && item ? item.implicitHeight : customFeedbackReady ? customFeedback.implicitHeight : feedback.implicitHeight
    function load(source: url, properties: var): void {
        if (loadingSource.toString().length > 0)
            customFeedback.setSource(loadingSource, properties);
        content.setSource(source, properties);
    }
    Loader {
        id: content
        objectName: "asyncContentLoader"
        width: parent.width
        height: parent.height
        asynchronous: true
        visible: boundary.componentReady
        opacity: boundary.contentReady ? 1 : 0
        enabled: boundary.contentReady
        onStatusChanged: {
            if (status === Loader.Error || (status === Loader.Ready && !(item instanceof Item)))
                boundary.failed();
            else if (status === Loader.Ready)
                boundary.loaded();
        }
    }
    Loader {
        id: customFeedback
        objectName: "asyncContentCustomFeedback"
        width: parent.width
        height: parent.height
        asynchronous: true
        active: !boundary.contentReady && boundary.failureMessage.length === 0
        sourceComponent: boundary.loadingComponent
        visible: boundary.customFeedbackReady
    }
    Loader {
        id: feedback
        anchors.fill: parent
        active: !boundary.contentReady && !boundary.customFeedbackReady
        sourceComponent: Component {
            Item {
                objectName: "asyncContentFeedback"
                implicitHeight: column.implicitHeight + 48
                ColumnLayout {
                    id: column
                    anchors.centerIn: parent
                    width: Math.max(0, parent.width - 32)
                    spacing: 12
                    Loader {
                        Layout.alignment: Qt.AlignHCenter
                        sourceComponent: boundary.failureMessage.length > 0 ? errorIcon : spinner
                    }
                    Label {
                        objectName: "asyncContentMessage"
                        visible: text.length > 0
                        Layout.fillWidth: true
                        text: boundary.failureMessage.length > 0 ? boundary.failureMessage : boundary.loadingText
                        textFormat: Text.PlainText
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: boundary.colors.secondaryText
                        font: Theme.font(12, Theme.regularWeight)
                    }
                    Loader {
                        Layout.alignment: Qt.AlignHCenter
                        active: boundary.failureMessage.length > 0
                        visible: active
                        sourceComponent: EchoErrorCopyButton {
                            objectName: "asyncErrorCopy"
                            colors: boundary.colors
                            details: [boundary.errorTitle, boundary.failureMessage].filter(Boolean).join("\n")
                        }
                    }
                }
            }
        }
    }
    Component {
        id: spinner
        EchoSpinner {
            width: 24
            height: 24
            color: boundary.colors.accentText
        }
    }
    Component {
        id: errorIcon
        EchoIcon {
            width: 24
            height: 24
            name: "alert-circle"
            color: boundary.colors.secondaryText
        }
    }
}
