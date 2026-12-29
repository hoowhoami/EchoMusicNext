pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Account
import EchoMusic.Controls
import EchoMusic.Theme

Rectangle {
    id: overview
    objectName: "profileUnifiedOverview"
    required property AccountService account
    readonly property bool compact: width < 700
    property bool uploadingAvatar: false
    signal gradeRequested
    signal socialRequested(int tab)
    signal avatarRequested
    implicitHeight: content.implicitHeight
    color: Theme.mutedSurface
    radius: Theme.cardRadius
    GridLayout {
        id: content
        width: parent.width
        columns: overview.compact ? 1 : 2
        uniformCellWidths: true
        columnSpacing: 0
        rowSpacing: 0
        ColumnLayout {
            id: identity
            objectName: "profileIdentityArea"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: 1
            Layout.margins: 22
            spacing: 16
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: false
                spacing: 14
                EchoCardButton {
                    id: avatarButton
                    cornerRadius: width / 2
                    objectName: "profileChangeAvatar"
                    Layout.preferredWidth: 56
                    Layout.preferredHeight: 56
                    // The source avatar is shrink-0: name/tag pressure must
                    // never turn the circular image or its overlay into an oval.
                    Layout.minimumWidth: 56
                    Layout.maximumWidth: 56
                    Layout.minimumHeight: 56
                    Layout.maximumHeight: 56
                    padding: 0
                    // The button preserves Qt's extra horizontal padding;
                    // clear it here to keep the inner avatar exactly 56x56.
                    horizontalPadding: 0
                    enabled: !overview.uploadingAvatar
                    hoverEnabled: true
                    Accessible.name: qsTr("修改头像")
                    onClicked: overview.avatarRequested()
                    background: EchoDashedFrame {
                        x: -4
                        y: -4
                        width: avatarButton.width + 8
                        height: avatarButton.height + 8
                        radius: width / 2
                        solid: true
                        strokeColor: Theme.accent
                        thickness: 2
                        visible: avatarButton.visualFocus
                    }
                    contentItem: Item {
                        AccountAvatar {
                            objectName: "profileAccountAvatar"
                            anchors.fill: parent
                            source: overview.account.avatarUrl
                            identityIcon: overview.account.avatarIdentityIcon
                            identityLabel: overview.account.avatarIdentityLabel
                            identityInset: 3
                        }
                        Rectangle {
                            id: avatarOverlay
                            anchors.fill: parent
                            radius: width / 2
                            color: "#73000000"
                            opacity: avatarButton.hovered || avatarButton.visualFocus || overview.uploadingAvatar ? 1 : 0
                            visible: opacity > 0
                            Behavior on opacity {
                                NumberAnimation {
                                    duration: Theme.fastDuration
                                }
                            }
                            EchoIcon {
                                anchors.centerIn: parent
                                width: 20
                                height: 20
                                name: "pencil"
                                color: "white"
                                visible: !overview.uploadingAvatar
                            }
                            EchoSpinner {
                                anchors.centerIn: parent
                                width: 20
                                height: 20
                                visible: overview.uploadingAvatar
                                resourceActive: overview.visible && (!overview.Window.window || overview.Window.window.visible && overview.Window.window.visibility !== Window.Minimized)
                                color: "white"
                            }
                        }
                    }
                    EchoToolTip {
                        parent: avatarButton
                        requestedVisible: avatarButton.hovered && avatarButton.enabled
                        text: qsTr("修改头像")
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 6
                    EchoTextTagRow {
                        objectName: "profileNameTags"
                        Layout.fillWidth: true
                        spacing: 8
                        textTagSpacing: 12
                        lineHeight: 28
                        wrap: true
                        text: overview.account.nickname
                        color: Theme.text
                        font: Theme.font(20, Theme.boldWeight)
                        MembershipTag {
                            objectName: "profileMembershipTag"
                            visible: overview.account.memberships.length > 0
                            kind: overview.account.memberships.length ? overview.account.memberships[0].kind : "none"
                            text: overview.account.membershipLabel
                        }
                        EchoTag {
                            objectName: "profileRegionTag"
                            visible: overview.account.ipLocation.length > 0
                            text: overview.account.ipLocation
                            tone: EchoTag.Muted
                            Accessible.name: qsTr("地域：") + text
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: overview.account.biography
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        wrapMode: Text.WrapAnywhere
                        color: Theme.secondaryText
                        font: Theme.font(13, Theme.regularWeight)
                    }
                }
            }
            UserIdentitySummary {
                objectName: "profileIdentitySummary"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: 0
                horizontalAlignment: Qt.AlignLeft
                badges: overview.account.identityBadges
                tags: overview.account.identityTags
            }
            Item {
                Layout.fillHeight: true
                implicitHeight: 0
            }
            GridLayout {
                objectName: "profileStatistics"
                Layout.fillWidth: true
                Layout.fillHeight: false
                columns: 4
                uniformCellWidths: true
                columnSpacing: 8
                Repeater {
                    model: [qsTr("好友"), qsTr("关注"), qsTr("粉丝"), qsTr("访客")]
                    delegate: EchoActionButton {
                        id: stat
                        required property int index
                        required property string modelData
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.preferredWidth: 0
                        implicitHeight: 46
                        padding: 0
                        horizontalPadding: 0
                        Accessible.name: qsTr("查看") + modelData
                        onClicked: overview.socialRequested(index)
                        background: Item {}
                        contentItem: ColumnLayout {
                            spacing: 2
                            RowLayout {
                                objectName: "profileStatisticValue"
                                Layout.fillWidth: false
                                Layout.fillHeight: false
                                Layout.alignment: Qt.AlignHCenter
                                EchoRollingNumber {
                                    text: stat.index === 3 ? overview.account.visitors : overview.account.statistics.length > stat.index ? overview.account.statistics[stat.index].value : "—"
                                    color: stat.hovered ? Theme.accentText : Theme.text
                                    font: Theme.font(18, Theme.semiboldWeight)
                                }
                            }
                            Label {
                                objectName: "profileStatisticLabel"
                                Layout.alignment: Qt.AlignHCenter
                                text: stat.modelData
                                color: Theme.secondaryText
                                font: Theme.font(12, Theme.regularWeight)
                            }
                        }
                    }
                }
            }
        }
        ProfileListeningGrowth {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumWidth: 0
            Layout.preferredWidth: 1
            account: overview.account
            stacked: overview.compact
            onGradeRequested: overview.gradeRequested()
        }
    }
}
