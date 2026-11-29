pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Account
import EchoMusic.Theme

Item {
    id: row
    objectName: "profileListeningRankRow"
    required property var entry
    property bool resourceActive: false
    implicitHeight: 56
    RowLayout {
        anchors {
            fill: parent
            leftMargin: 6
            rightMargin: 6
        }
        spacing: 10
        Label {
            Layout.preferredWidth: 28
            horizontalAlignment: Text.AlignHCenter
            text: row.entry.rank
            color: Number(text) <= 3 ? Theme.floating.accentText : Theme.floatingSecondaryText
            font: Theme.font(14, Theme.semiboldWeight)
        }
        AccountAvatar {
            Layout.preferredWidth: 36
            Layout.preferredHeight: 36
            source: row.entry.avatarUrl
            resourceActive: row.resourceActive
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 5
            Label {
                Layout.fillWidth: true
                text: row.entry.nickname
                elide: Text.ElideRight
                color: Theme.floatingText
                font: Theme.font(13, Theme.semiboldWeight)
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Label {
                    visible: row.entry.speed.length > 0
                    text: qsTr("%1 听歌值").arg(row.entry.speed)
                    color: Theme.floatingSecondaryText
                    font: Theme.font(11, Theme.regularWeight)
                }
                Item {
                    Layout.fillWidth: true
                }
            }
        }
        Label {
            text: row.entry.points
            color: Theme.floatingText
            font: Theme.font(13, Theme.mediumWeight)
        }
    }
}
