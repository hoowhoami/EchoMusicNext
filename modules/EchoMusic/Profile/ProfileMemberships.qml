pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Account
import EchoMusic.Controls
import EchoMusic.Theme

ColumnLayout {
    id: memberships
    objectName: "profileMemberships"
    required property AccountService account
    property real uiScale: 1
    property Item expiryAnchor: null
    property var expiryMembership: null
    signal growthRequested
    spacing: 12
    function closePopups(): void {
        expiryClose.stop();
        expiryPopupOwner.close();
    }
    GridLayout {
        id: heading
        Layout.fillWidth: true
        columns: width >= 520 ? 2 : 1
        columnSpacing: 16
        rowSpacing: 4
        Label {
            Layout.fillWidth: true
            text: qsTr("会员权益")
            color: Theme.text
            font: Theme.font(16, Theme.semiboldWeight)
        }
        EchoActionButton {
            id: growth
            objectName: "profileMembershipGrowthTag"
            Layout.alignment: Qt.AlignRight
            Layout.maximumWidth: heading.width
            implicitHeight: 28
            padding: 0
            horizontalPadding: 0
            text: qsTr("概念版成长 %1 · %2 成长值").arg(memberships.account.membershipGrade >= 0 ? "Lv." + memberships.account.membershipGrade : "—").arg(memberships.account.membershipScore >= 0 ? memberships.account.membershipScore.toLocaleString(Qt.locale(), 'f', 0) : "—")
            onClicked: memberships.growthRequested()
            background: Item {}
            contentItem: EchoButtonContent {
                text: growth.text
                glyph: "chevron-right"
                glyphAfterText: true
                glyphSize: 12
                spacing: 4
                wrap: true
                color: growth.hovered ? Theme.accentText : Theme.secondaryText
                font: Theme.font(12, Theme.regularWeight)
            }
        }
    }
    GridLayout {
        id: grid
        objectName: "profileMembershipGrid"
        Layout.fillWidth: true
        columns: width >= 760 ? 4 : 2
        uniformCellWidths: true
        columnSpacing: 12
        rowSpacing: 12
        Repeater {
            model: [
                {
                    kind: "super",
                    label: qsTr("超级VIP")
                },
                {
                    kind: "deluxe",
                    label: qsTr("豪华VIP")
                },
                {
                    kind: "concept",
                    label: qsTr("概念会员")
                },
                {
                    kind: "music",
                    label: qsTr("畅听会员")
                }
            ]
            delegate: EchoCardButton {
                id: member
                required property var modelData
                required property int index
                objectName: "profileMembership-" + modelData.kind
                readonly property var membership: memberships.account.memberships.find(item => item.kind === member.modelData.kind)
                readonly property color tone: modelData.kind === "super" ? "#f97316" : modelData.kind === "deluxe" ? "#e8a317" : modelData.kind === "concept" ? "#8b5cf6" : "#10b981"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: 0
                Layout.preferredWidth: 0
                padding: 14
                horizontalPadding: 14
                enabled: !!membership
                Accessible.name: modelData.label + (membership ? " · " + membership.expires : qsTr(" · 未开通"))
                onClicked: {
                    memberships.expiryAnchor = expiryInfo;
                    memberships.expiryMembership = membership;
                    expiryPopupOwner.toggle({
                        triggerItem: member
                    });
                }
                background: Rectangle {
                    radius: member.cornerRadius
                    color: member.hovered ? Theme.withAlpha(Theme.secondaryText, 0.12) : Theme.mutedSurface
                    EchoDashedFrame {
                        anchors.fill: parent
                        solid: true
                        radius: member.cornerRadius
                        strokeColor: Theme.accent
                        visible: member.visualFocus
                    }
                }
                contentItem: Item {
                    objectName: "profileMembershipContent-" + member.modelData.kind
                    implicitHeight: cardBody.implicitHeight
                    ColumnLayout {
                        id: cardBody
                        anchors {
                            left: parent.left
                            right: parent.right
                            top: parent.top
                        }
                        spacing: 10
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            EchoIcon {
                                name: "diamond"
                                Layout.preferredWidth: 18
                                Layout.preferredHeight: 18
                                color: member.membership ? Qt.rgba(member.tone.r * 0.68 + Theme.text.r * 0.32, member.tone.g * 0.68 + Theme.text.g * 0.32, member.tone.b * 0.68 + Theme.text.b * 0.32, 1) : Theme.secondaryText
                            }
                            EchoTextTagRow {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: member.modelData.label
                                color: member.membership ? Theme.text : Theme.secondaryText
                                font: Theme.font(13, Theme.semiboldWeight)
                                wrap: true
                                spacing: 6
                                textTagSpacing: 6
                                EchoTag {
                                    objectName: "profileMembershipAnnual-" + member.modelData.kind
                                    visible: !!member.membership && member.membership.annual === true
                                    text: member.membership ? member.membership.annualLabel : ""
                                    tone: EchoTag.Custom
                                    customTone: "#e8a317"
                                    Accessible.name: member.modelData.label + qsTr("年费身份：") + text
                                }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label {
                                objectName: "profileMembershipExpiry-" + member.modelData.kind
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: member.membership ? member.membership.expires : qsTr("未开通")
                                color: Theme.secondaryText
                                font: Theme.font(12, Theme.regularWeight)
                                wrapMode: Text.NoWrap
                                elide: Text.ElideRight
                            }
                            EchoIconButton {
                                id: expiryInfo
                                objectName: "profileMembershipInfo-" + member.modelData.kind
                                visible: !!member.membership
                                glyph: "info-circle"
                                text: qsTr("查看%1到期时间").arg(member.modelData.label)
                                tooltipText: ""
                                implicitWidth: 20
                                implicitHeight: 20
                                padding: 3.5
                                hoverBackground: false
                                onHoveredChanged: {
                                    if (hovered) {
                                        expiryClose.stop();
                                        memberships.expiryAnchor = expiryInfo;
                                        memberships.expiryMembership = member.membership;
                                        expiryPopupOwner.open({
                                            triggerItem: member
                                        });
                                    } else {
                                        expiryClose.restart();
                                    }
                                }
                                onClicked: {
                                    memberships.expiryAnchor = expiryInfo;
                                    memberships.expiryMembership = member.membership;
                                    expiryPopupOwner.open({
                                        triggerItem: member
                                    });
                                }
                            }
                        }
                        Label {
                            objectName: "profileMembershipPaid-" + member.modelData.kind
                            Layout.fillWidth: true
                            visible: text.length > 0
                            text: member.membership ? member.membership.paidLabel : ""
                            color: Theme.secondaryText
                            font: Theme.font(11, Theme.regularWeight)
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }
        }
    }
    Timer {
        id: expiryClose
        interval: 150
        onTriggered: expiryPopupOwner.close()
    }
    EchoPopupLoader {
        id: expiryPopupOwner
        objectName: "profileMembershipDatesOwner"
        hostItem: memberships
        sourceComponent: Component {
            EchoAnchoredPopup {
                id: expiryPopup
                objectName: "profileMembershipDates"
                anchorItem: memberships.expiryAnchor
                uiScale: memberships.uiScale
                preferredWidth: Math.max(190, dateRows.implicitWidth) + leftPadding + rightPadding
                preferAbove: true
                contentAlign: "center"
                sideOffset: 6
                modal: false
                focus: false
                leftPadding: 14
                rightPadding: 14
                topPadding: 12
                bottomPadding: 12
                contentItem: ColumnLayout {
                    id: dateRows
                    spacing: 8
                    Repeater {
                        model: [
                            {
                                label: qsTr("开始时间"),
                                value: memberships.expiryMembership ? memberships.expiryMembership.beginsAt : "--"
                            },
                            {
                                label: qsTr("到期时间"),
                                value: memberships.expiryMembership ? memberships.expiryMembership.expiresAt : "--"
                            },
                            {
                                label: qsTr("年费身份"),
                                value: memberships.expiryMembership && memberships.expiryMembership.annualLabel ? memberships.expiryMembership.annualLabel : qsTr("未确认")
                            }
                        ]
                        delegate: RowLayout {
                            id: expiryRow
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 16
                            Label {
                                text: expiryRow.modelData.label
                                color: Theme.floatingSecondaryText
                                font: Theme.font(12, Theme.regularWeight)
                            }
                            Label {
                                Layout.fillWidth: true
                                text: expiryRow.modelData.value || "--"
                                horizontalAlignment: Text.AlignRight
                                color: Theme.floatingText
                                font: Theme.font(12, Theme.mediumWeight)
                            }
                        }
                    }
                    HoverHandler {
                        id: expiryHover
                        onHoveredChanged: {
                            if (hovered)
                                expiryClose.stop();
                            else
                                expiryClose.restart();
                        }
                    }
                }
            }
        }
    }
    onVisibleChanged: if (!visible) {
        expiryClose.stop();
        expiryPopupOwner.close();
    }
    Connections {
        target: memberships.account
        function onChanged(): void {
            expiryPopupOwner.close();
        }
    }
}
