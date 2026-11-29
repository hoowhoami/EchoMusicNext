pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Account
import EchoMusic.Controls
import EchoMusic.Theme

EchoDialog {
    id: dialog
    objectName: "profileGradeDialog"
    required property AccountService account
    property int currentSection: 0
    readonly property ListeningRankService ranks: account.listeningRank
    heading: qsTr("听歌等级")
    headingPixelSize: 16
    preferredWidth: 600
    maximumHeight: 760
    windowHeightMargin: 96
    topPadding: 24
    bottomPadding: 24
    flushBody: true
    onAboutToShow: if (currentSection === 0)
        ranks.activate()
    onAboutToHide: ranks.deactivate()
    onCurrentSectionChanged: if (visible) {
        if (currentSection === 0)
            ranks.activate();
        else
            ranks.deactivate();
    }
    Connections {
        target: dialog.account
        function onSessionAdopted(): void {
            dialog.close();
        }
    }
    body: ColumnLayout {
        spacing: 16
        EchoTabBar {
            objectName: "profileGradeSections"
            Layout.fillWidth: true
            Layout.rightMargin: 24
            compact: true
            colors: Theme.floating
            labels: [qsTr("概念版听歌"), qsTr("主站与会员")]
            currentIndex: dialog.currentSection
            accessibleName: qsTr("听歌成长体系")
            onPicked: index => dialog.currentSection = index
        }
        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            Layout.preferredHeight: dialog.currentSection === 0 || !item ? 520 : (item as Item).implicitHeight
            active: dialog.visible
            sourceComponent: dialog.currentSection === 0 ? concept : facts
        }
        Component {
            id: concept
            ProfileListeningRanks {
                service: dialog.ranks
                surface: dialog
                resourceActive: dialog.visible && dialog.currentSection === 0
            }
        }
        Component {
            id: facts
            ProfileGradeFacts {
                account: dialog.account
                surface: dialog
                resourceActive: dialog.visible && dialog.currentSection === 1
            }
        }
    }
    footerContent: RowLayout {
        spacing: 12
        EchoSoftButton {
            objectName: "profileGradeRefresh"
            text: qsTr("刷新")
            colors: Theme.floating
            enabled: dialog.currentSection === 0 ? !dialog.ranks.loading : !dialog.account.gradeLoading
            onClicked: dialog.currentSection === 0 ? dialog.ranks.refresh() : dialog.account.loadGrade()
        }
        Item {
            Layout.fillWidth: true
        }
        RowLayout {
            visible: dialog.currentSection === 0
            spacing: 8
            EchoIconButton {
                objectName: "profileListeningRankPrevious"
                glyph: "chevron-left"
                text: qsTr("上一页")
                colors: Theme.floating
                enabled: dialog.ranks.page > 1 && !dialog.ranks.loading
                onClicked: dialog.ranks.previousPage()
            }
            EchoSpinner {
                Layout.preferredWidth: 18
                Layout.preferredHeight: 18
                visible: dialog.ranks.loading && dialog.ranks.entries.count > 0
                resourceActive: dialog.visible && visible
            }
            Label {
                objectName: "profileListeningRankPage"
                text: dialog.ranks.page.toString()
                font: Theme.font(12, Theme.regularWeight)
                color: Theme.floatingSecondaryText
            }
            EchoIconButton {
                objectName: "profileListeningRankNext"
                glyph: "chevron-right"
                text: qsTr("下一页")
                colors: Theme.floating
                enabled: dialog.ranks.hasNext && !dialog.ranks.loading
                onClicked: dialog.ranks.nextPage()
            }
        }
        Item {
            Layout.fillWidth: true
        }
        EchoButton {
            text: qsTr("继续听歌")
            colors: Theme.floating
            onClicked: dialog.close()
        }
    }
}
