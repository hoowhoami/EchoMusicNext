pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Plugins

EchoDialog {
    id: dialog
    objectName: "pluginFailureDialog"
    required property PluginRuntime runtime
    required property string installationId
    property int recordRevision: 0
    // Read projection invalidated by the native catalog, including callback failures.
    readonly property var failureRecord: recordRevision >= 0 ? runtime.record(installationId) : ({})
    readonly property var failure: failureRecord.failure || ({})
    readonly property string failureType: failure.reason || qsTr("运行异常")
    readonly property string failureSource: failure.source || (failureRecord.error ? qsTr("当前运行状态") : qsTr("最近一次插件异常"))
    readonly property string failureTime: failure.time ? new Date(failure.time).toLocaleString(Qt.locale(), "yyyy/M/d HH:mm:ss") : "—"
    readonly property string failureMessage: failure.message || failureRecord.error || ""

    function errorDetails(): string {
        if (!failureMessage && !failure.stack)
            return "";
        const lines = [];
        lines.push(qsTr("插件：%1").arg(failureRecord.name || "—"));
        lines.push(qsTr("插件 ID：%1").arg(failureRecord.id || "—"));
        lines.push(qsTr("插件版本：%1").arg(failureRecord.version || "—"));
        lines.push(qsTr("类型：%1").arg(failureType));
        lines.push(qsTr("位置：%1").arg(failureSource));
        lines.push(qsTr("时间：%1").arg(failureTime));
        if (failureMessage)
            lines.push("", qsTr("错误信息"), failureMessage);
        if (failure.stack)
            lines.push("", qsTr("调用栈"), failure.stack);
        return lines.join("\n");
    }
    Connections {
        target: dialog.runtime
        function onCatalogChanged() {
            ++dialog.recordRevision;
        }
    }
    heading: failureRecord.name && failure.reason ? failureRecord.name + " · " + failure.reason : qsTr("插件异常详情")
    preferredWidth: 560
    windowHeightMargin: 80
    flushBody: true
    body: Component {
        Flickable {
            id: viewport
            implicitHeight: detail.implicitHeight
            contentWidth: width
            contentHeight: detail.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: EchoPopupScrollBar {
                surface: dialog
                view: viewport
                resourceActive: dialog.visible
            }
            ColumnLayout {
                id: detail
                width: viewport.width - 24
                spacing: 14
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: detailsGrid.implicitHeight + 28
                    radius: Theme.controlRadius
                    color: Theme.floating.mutedSurface
                    border.color: Theme.floating.subtleBorder
                    GridLayout {
                        id: detailsGrid
                        x: 14
                        y: 14
                        width: parent.width - 28
                        columns: 2
                        columnSpacing: 14
                        rowSpacing: 8
                        Repeater {
                            model: [qsTr("类型"), dialog.failureType, qsTr("位置"), dialog.failureSource, qsTr("时间"), dialog.failureTime]
                            delegate: Label {
                                required property int index
                                required property string modelData
                                Layout.preferredWidth: index % 2 ? -1 : 64
                                Layout.fillWidth: index % 2 === 1
                                Layout.minimumWidth: 0
                                text: modelData
                                font: Theme.font(12, Theme.boldWeight)
                                color: index % 2 ? Theme.floatingText : Theme.floatingSecondaryText
                                wrapMode: Text.WrapAnywhere
                            }
                        }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: message.implicitHeight + 28
                    radius: Theme.controlRadius
                    color: Theme.floating.mutedSurface
                    border.color: Theme.floating.subtleBorder
                    ColumnLayout {
                        id: message
                        x: 14
                        y: 14
                        width: parent.width - 28
                        spacing: 8
                        Label {
                            text: qsTr("错误信息")
                            font: Theme.font(12, Theme.extraBoldWeight)
                            color: Theme.floatingText
                        }
                        TextEdit {
                            objectName: "pluginFailureText"
                            Layout.fillWidth: true
                            readOnly: true
                            selectByMouse: true
                            text: dialog.failureMessage
                            textFormat: TextEdit.PlainText
                            font: Theme.font(13, Theme.regularWeight)
                            color: Theme.floatingSecondaryText
                            wrapMode: TextEdit.WrapAnywhere
                        }
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: stackContent.implicitHeight + 28
                    visible: !!dialog.failure.stack
                    radius: Theme.controlRadius
                    color: Theme.floating.mutedSurface
                    border.color: Theme.floating.subtleBorder
                    ColumnLayout {
                        id: stackContent
                        x: 14
                        y: 14
                        width: parent.width - 28
                        spacing: 8
                        Label {
                            text: qsTr("调用栈")
                            font: Theme.font(12, Theme.extraBoldWeight)
                            color: Theme.floatingText
                        }
                        EchoTextArea {
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(220, implicitHeight)
                            readOnly: true
                            text: dialog.failure.stack || ""
                            font: Theme.font(11, Theme.regularWeight)
                            colors: Theme.floating
                            wrapMode: TextEdit.WrapAnywhere
                        }
                    }
                }
            }
        }
    }
    footerContent: Component {
        RowLayout {
            spacing: 12
            PluginActionButton {
                danger: true
                colors: Theme.floating
                objectName: "pluginClearFailure"
                text: qsTr("清除记录")
                visible: !dialog.failureRecord.error
                onClicked: {
                    dialog.runtime.clearFailure(dialog.installationId);
                    dialog.close();
                }
            }
            Item {
                Layout.fillWidth: true
            }
            EchoErrorCopyButton {
                objectName: "pluginFailureCopy"
                colors: Theme.floating
                details: dialog.errorDetails()
            }
            PluginActionButton {
                objectName: "pluginFailureClose"
                colors: Theme.floating
                text: qsTr("关闭")
                onClicked: dialog.close()
            }
        }
    }
}
