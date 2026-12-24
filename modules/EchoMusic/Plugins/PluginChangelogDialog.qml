pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Plugins
import EchoMusic.Theme

EchoDialog {
    id: dialog
    objectName: "pluginChangelogDialog"
    required property PluginManager manager
    property string pluginId: ""
    property string publicationKey: ""
    property string pluginName: ""
    property string version: ""
    property string previousVersion: ""
    property string changelog: ""
    property bool updateAnnouncement: false
    readonly property bool hasChangelog: changelog.trim().length > 0
    heading: updateAnnouncement ? qsTr("更新公告") : qsTr("更新日志")
    description: previousVersion ? qsTr("%1 · v%2 → v%3").arg(pluginName).arg(previousVersion).arg(version) : qsTr("%1 · v%2").arg(pluginName).arg(version || "—")
    descriptionTextFormat: Text.PlainText
    descriptionLineLimit: 2
    descriptionElide: Text.ElideRight
    onAboutToShow: {
        errorMessage = "";
        loading = !!publicationKey;
        if (loading)
            manager.requestChangelog(publicationKey, pluginId, version, dialog);
    }
    Connections {
        target: dialog.manager
        function onChangelogReady(request: QtObject, text: string, error: string): void {
            if (request !== dialog)
                return;
            dialog.changelog = text;
            dialog.errorMessage = error;
            dialog.loading = false;
        }
    }
    preferredWidth: 520
    windowHeightMargin: 140
    flushBody: true
    body: Component {
        Item {
            implicitHeight: dialog.hasChangelog ? Math.min(320, dialog.parent ? dialog.parent.height / dialog.uiScale * 0.45 : 320, notes.contentHeight) : 132
            Rectangle {
                anchors.fill: parent
                anchors.rightMargin: 24
                radius: Theme.cardRadius
                color: Theme.floating.mutedSurface
            }
            Flickable {
                id: notes
                visible: dialog.hasChangelog
                anchors.fill: parent
                contentHeight: text.implicitHeight + 24
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                TextEdit {
                    id: text
                    objectName: "pluginChangelogText"
                    x: 16
                    y: 12
                    width: parent.width - 24 - 32
                    text: dialog.changelog
                    font: Theme.font(14, Theme.regularWeight)
                    textFormat: TextEdit.PlainText
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    color: Theme.floatingText
                    selectionColor: Theme.floating.accent
                }
                ScrollBar.vertical: EchoPopupScrollBar {
                    surface: dialog
                    view: notes
                }
            }
            Label {
                objectName: "pluginChangelogEmpty"
                visible: !dialog.hasChangelog
                anchors.centerIn: parent
                anchors.horizontalCenterOffset: -12
                text: dialog.updateAnnouncement ? qsTr("该版本暂无更新公告") : qsTr("该版本暂无更新日志")
                font: Theme.font(14, Theme.regularWeight)
                color: Theme.floating.secondaryText
            }
        }
    }
    footerContent: Component {
        RowLayout {
            Item {
                Layout.fillWidth: true
            }
            EchoSoftButton {
                objectName: "pluginChangelogClose"
                text: qsTr("关闭")
                colors: Theme.floating
                onClicked: dialog.close()
            }
        }
    }
}
