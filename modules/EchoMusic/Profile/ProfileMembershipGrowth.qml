pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Account
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: growth
    required property AccountService account
    required property EchoDialog surface
    property bool resourceActive: false
    implicitHeight: body.implicitHeight
    Flickable {
        id: growthView
        objectName: "profileMembershipGrowthScrollView"
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: body.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: EchoPopupScrollBar {
            surface: growth.surface
            view: growthView
            resourceActive: growth.resourceActive
        }
        ColumnLayout {
            id: body
            width: parent.width - 24
            spacing: 20
            Rectangle {
                objectName: "profileMembershipGrowthSummary"
                Layout.fillWidth: true
                implicitHeight: summary.implicitHeight + 40
                radius: Theme.cardRadius
                color: Theme.withAlpha(Theme.accent, 0.08)
                ColumnLayout {
                    id: summary
                    anchors {
                        left: parent.left
                        right: parent.right
                        top: parent.top
                        margins: 20
                    }
                    spacing: 12
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        Label {
                            Layout.fillWidth: true
                            text: qsTr("概念版会员成长")
                            color: Theme.floatingSecondaryText
                            font: Theme.font(12, Theme.regularWeight)
                            wrapMode: Text.Wrap
                        }
                        EchoTag {
                            objectName: "profileMembershipGrowthLevel"
                            text: growth.account.membershipGrade >= 0 ? "Lv." + growth.account.membershipGrade : qsTr("等级未知")
                            Accessible.name: qsTr("会员等级：") + text
                            tone: EchoTag.Accent
                            colors: Theme.floating
                        }
                    }
                    Label {
                        objectName: "profileMembershipGrowthScore"
                        Layout.fillWidth: true
                        text: growth.account.membershipScore >= 0 ? growth.account.membershipScore.toLocaleString(Qt.locale(), 'f', 0) : "—"
                        color: Theme.floating.accentText
                        font: Theme.spacedFont(36, Theme.boldWeight, -1)
                        wrapMode: Text.WrapAnywhere
                    }
                    Label {
                        text: qsTr("当前成长值")
                        color: Theme.floatingSecondaryText
                        font: Theme.font(12, Theme.regularWeight)
                    }
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 16
                Repeater {
                    model: [
                        {
                            label: qsTr("概念版会员"),
                            value: growth.account.conceptMembershipStatus
                        },
                        {
                            label: qsTr("每日听歌配额"),
                            value: growth.account.conceptDailyQuota >= 0 ? growth.account.conceptDailyQuota.toLocaleString(Qt.locale(), 'f', 0) : "—"
                        },
                        {
                            label: qsTr("主站年费类型"),
                            value: growth.account.annualMembershipType
                        }
                    ]
                    delegate: RowLayout {
                        id: fact
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 16
                        Label {
                            text: fact.modelData.label
                            color: Theme.floatingSecondaryText
                            font: Theme.font(12, Theme.regularWeight)
                        }
                        Label {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: fact.modelData.value
                            horizontalAlignment: Text.AlignRight
                            wrapMode: Text.Wrap
                            color: Theme.floatingText
                            font: Theme.font(12, Theme.semiboldWeight)
                        }
                    }
                }
            }
        }
    }
}
