pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Shapes
import EchoMusic.Account
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: facts
    required property AccountService account
    property bool resourceActive: false
    required property EchoDialog surface
    implicitHeight: gradeBody.implicitHeight
    Flickable {
        id: gradeView
        objectName: "profileGradeScrollView"
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: gradeBody.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: EchoPopupScrollBar {
            surface: facts.surface
            view: gradeView
            resourceActive: facts.resourceActive
        }
        ColumnLayout {
            id: gradeBody
            width: parent.width - 24
            spacing: 0
            Item {
                id: gradeCard
                objectName: "profileGradeCard"
                Layout.fillWidth: true
                implicitHeight: Math.max(176, card.implicitHeight + 42)
                Layout.minimumHeight: 176
                Shape {
                    anchors.fill: parent
                    preferredRendererType: Shape.CurveRenderer
                    ShapePath {
                        strokeWidth: 0
                        strokeColor: "transparent"
                        fillGradient: LinearGradient {
                            // Project the diagonal gradient onto the bounding rectangle
                            // so its direction is independent of the card aspect ratio.
                            x1: (gradeCard.width - (gradeCard.width + gradeCard.height) / 2) / 2
                            y1: (gradeCard.height - (gradeCard.width + gradeCard.height) / 2) / 2
                            x2: gradeCard.width - x1
                            y2: gradeCard.height - y1
                            GradientStop {
                                position: 0
                                color: Theme.withAlpha(Theme.accent, 0.14)
                            }
                            GradientStop {
                                position: 1
                                color: Theme.withAlpha(Theme.accent, 0.03)
                            }
                        }
                        PathRectangle {
                            width: gradeCard.width
                            height: gradeCard.height
                            radius: Theme.cardRadius
                        }
                    }
                }
                // CSS paints the gradient beneath a translucent border. A centered
                // Shape stroke protrudes/clips and does not cover the same border box.
                EchoDashedFrame {
                    objectName: "profileGradeCardOutline"
                    anchors.fill: parent
                    solid: true
                    strokeColor: Theme.floating.subtleBorder
                    radius: Theme.cardRadius
                }
                ColumnLayout {
                    id: card
                    x: 21
                    y: 23
                    width: parent.width - 42
                    spacing: 18
                    RowLayout {
                        Layout.fillHeight: false
                        Layout.fillWidth: true
                        spacing: 12
                        ColumnLayout {
                            Layout.fillHeight: false
                            Layout.fillWidth: true
                            Layout.maximumWidth: Number.POSITIVE_INFINITY
                            spacing: 4
                            Label {
                                text: qsTr("当前等级")
                                color: Theme.floatingSecondaryText
                                font: Theme.spacedFont(11, Theme.semiboldWeight, 0.88)
                            }
                            Label {
                                text: facts.account.gradeKnown ? "Lv." + facts.account.grade : "—"
                                color: Theme.floatingText
                                font: Theme.spacedFont(30, 800, -1.2)
                            }
                        }
                        GradePlanet {
                            objectName: "profileGradePlanet"
                            Layout.fillWidth: false
                            Layout.fillHeight: false
                            Layout.minimumWidth: 88
                            Layout.maximumWidth: 88
                            Layout.preferredHeight: 76
                        }
                    }
                    ColumnLayout {
                        visible: facts.account.gradeAvailable
                        Layout.fillWidth: true
                        spacing: 8
                        RowLayout {
                            Layout.fillHeight: false
                            spacing: 5
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("距 Lv.%1 还差 %2 经验").arg(facts.account.nextGrade).arg(Math.max(0, facts.account.nextGradePoints - facts.account.gradePoints).toLocaleString(Qt.locale(), 'f', 0))
                                color: Theme.floatingSecondaryText
                                font: Theme.font(12, Theme.regularWeight)
                                elide: Text.ElideRight
                            }
                            EchoRollingNumber {
                                text: facts.account.gradePoints.toLocaleString(Qt.locale(), 'f', 0) + " / " + facts.account.nextGradePoints.toLocaleString(Qt.locale(), 'f', 0)
                                resourceActive: facts.resourceActive
                                color: Theme.floatingSecondaryText
                                font: Theme.font(12, Theme.regularWeight)
                            }
                        }
                        Rectangle {
                            objectName: "profileGradeTrack"
                            Layout.fillWidth: true
                            implicitHeight: 5
                            radius: 99
                            color: Theme.floating.subtleBorder
                            Rectangle {
                                width: parent.width * Math.min(1, facts.account.gradeProgress)
                                height: parent.height
                                radius: 99
                                color: Theme.accent
                            }
                        }
                    }
                    Label {
                        visible: !facts.account.gradeAvailable
                        Layout.fillWidth: true
                        text: facts.account.gradeLoading ? qsTr("正在获取升级进度…") : qsTr("暂未获取到下一等级进度，请稍后刷新")
                        color: Theme.floatingSecondaryText
                        font: Theme.font(12, Theme.regularWeight)
                        wrapMode: Text.Wrap
                    }
                }
            }
            RowLayout {
                Layout.fillHeight: false
                Layout.fillWidth: true
                Layout.topMargin: 12
                spacing: 12
                Label {
                    visible: facts.account.listeningSpeed > 0
                    text: qsTr("%1× 听歌值").arg(facts.account.listeningSpeed)
                    color: Theme.accentText
                    font: Theme.font(12, Theme.semiboldWeight)
                }
                Item {
                    Layout.fillWidth: true
                }
                Label {
                    text: qsTr("累计听歌")
                    color: Theme.floatingSecondaryText
                    font: Theme.font(12, Theme.regularWeight)
                }
                Label {
                    text: facts.account.listeningDuration
                    color: Theme.floatingText
                    font: Theme.font(12, Theme.semiboldWeight)
                }
            }
            EchoDivider {
                Layout.fillWidth: true
                Layout.topMargin: 12
                Layout.bottomMargin: 12
                lineColor: Theme.floating.subtleBorder
            }
            Label {
                text: qsTr("会员成长")
                color: Theme.floatingText
                font: Theme.font(14, Theme.semiboldWeight)
                Layout.bottomMargin: 12
            }
            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: 16
                rowSpacing: 12
                Repeater {
                    model: [
                        {
                            label: qsTr("概念版会员等级"),
                            value: facts.account.membershipGrade >= 0 ? "Lv." + facts.account.membershipGrade : "—"
                        },
                        {
                            label: qsTr("成长值"),
                            value: facts.account.membershipScore >= 0 ? facts.account.membershipScore.toLocaleString(Qt.locale(), 'f', 0) : "—"
                        },
                        {
                            label: qsTr("主站年费类型"),
                            value: facts.account.annualMembershipType
                        },
                        {
                            label: qsTr("概念版会员"),
                            value: facts.account.conceptMembershipStatus
                        },
                        {
                            label: qsTr("每日听歌配额"),
                            value: facts.account.conceptDailyQuota >= 0 ? facts.account.conceptDailyQuota.toLocaleString(Qt.locale(), 'f', 0) : "—"
                        },
                        {
                            label: qsTr("乐龄"),
                            value: facts.account.accountAge
                        }
                    ]
                    delegate: RowLayout {
                        id: fact
                        required property var modelData
                        Layout.columnSpan: 2
                        Layout.fillWidth: true
                        spacing: 16
                        Label {
                            text: fact.modelData.label
                            color: Theme.floatingSecondaryText
                            font: Theme.font(12, Theme.regularWeight)
                        }
                        Item {
                            Layout.fillWidth: true
                        }
                        Label {
                            Layout.maximumWidth: facts.width * 0.6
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
