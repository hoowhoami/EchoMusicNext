pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Account
import EchoMusic.Controls
import EchoMusic.Theme

Rectangle {
    id: growth
    objectName: "profileListeningGrowth"
    required property AccountService account
    property bool stacked: false
    signal gradeRequested
    implicitHeight: body.implicitHeight + 40
    topLeftRadius: 0
    topRightRadius: stacked ? 0 : Theme.cardRadius
    bottomLeftRadius: stacked ? Theme.cardRadius : 0
    bottomRightRadius: Theme.cardRadius
    gradient: Gradient {
        orientation: Gradient.Horizontal
        GradientStop {
            position: 0
            color: Theme.withAlpha(Theme.accent, 0.10)
        }
        GradientStop {
            position: 1
            color: Theme.withAlpha(Theme.accent, 0.025)
        }
    }
    ColumnLayout {
        id: body
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            margins: 20
        }
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                text: qsTr("听歌成长")
                color: Theme.text
                font: Theme.font(13, Theme.semiboldWeight)
            }
            Label {
                text: qsTr("主站")
                color: Theme.secondaryText
                font: Theme.font(11, Theme.regularWeight)
            }
            Item {
                Layout.fillWidth: true
            }
            EchoActionButton {
                id: details
                objectName: "profileGrowthDetails"
                implicitHeight: 28
                padding: 0
                horizontalPadding: 0
                text: qsTr("等级详情")
                onClicked: growth.gradeRequested()
                background: Item {}
                contentItem: EchoButtonContent {
                    text: details.text
                    glyph: "chevron-right"
                    glyphAfterText: true
                    glyphSize: 12
                    spacing: 3
                    color: details.hovered ? Theme.accentText : Theme.secondaryText
                    font: Theme.font(12, Theme.regularWeight)
                }
            }
        }
        GridLayout {
            Layout.fillWidth: true
            Layout.fillHeight: false
            columns: width < 230 ? 1 : 2
            columnSpacing: 12
            rowSpacing: 3
            Label {
                objectName: "profileGrowthLevel"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: growth.account.gradeKnown ? "Lv." + growth.account.grade : "—"
                color: Theme.accentText
                font: Theme.spacedFont(34, Theme.boldWeight, -1)
            }
            Label {
                visible: growth.account.gradeAvailable
                Layout.alignment: Qt.AlignBottom | Qt.AlignRight
                Layout.bottomMargin: 4
                text: growth.account.gradePoints.toLocaleString(Qt.locale(), 'f', 0) + " / " + growth.account.nextGradePoints.toLocaleString(Qt.locale(), 'f', 0)
                color: Theme.secondaryText
                font: Theme.font(11, Theme.regularWeight)
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 6
            radius: 3
            color: Theme.withAlpha(Theme.secondaryText, 0.18)
            Rectangle {
                objectName: "profileGrowthProgress"
                width: parent.width * growth.account.gradeProgress
                height: parent.height
                radius: 3
                color: Theme.accent
            }
        }
        Label {
            objectName: "profileGrowthRemaining"
            Layout.fillWidth: true
            text: growth.account.gradeAvailable ? qsTr("距 Lv.%1 还差 %2 听歌值").arg(growth.account.nextGrade).arg(Math.max(0, growth.account.nextGradePoints - growth.account.gradePoints).toLocaleString(Qt.locale(), 'f', 0)) : growth.account.gradeLoading ? qsTr("正在获取升级进度…") : qsTr("暂未获取到升级进度")
            color: Theme.secondaryText
            font: Theme.font(11, Theme.regularWeight)
            wrapMode: Text.Wrap
        }
        GridLayout {
            Layout.fillWidth: true
            Layout.topMargin: 6
            columns: 2
            uniformCellWidths: true
            columnSpacing: 14
            rowSpacing: 4
            Label {
                objectName: "profileGrowthDuration"
                Layout.fillWidth: true
                text: growth.account.listeningDuration || "—"
                color: Theme.text
                font: Theme.font(13, Theme.semiboldWeight)
                wrapMode: Text.Wrap
            }
            Label {
                objectName: "profileGrowthAge"
                Layout.fillWidth: true
                text: growth.account.accountAge
                color: Theme.text
                font: Theme.font(13, Theme.semiboldWeight)
                wrapMode: Text.Wrap
            }
            Label {
                text: qsTr("累计听歌")
                color: Theme.secondaryText
                font: Theme.font(11, Theme.regularWeight)
            }
            Label {
                text: qsTr("乐龄")
                color: Theme.secondaryText
                font: Theme.font(11, Theme.regularWeight)
            }
        }
    }
}
