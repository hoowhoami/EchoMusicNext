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
    readonly property ListeningRankService ranks: account.listeningRank
    heading: qsTr("听歌等级")
    headingPixelSize: 16
    preferredWidth: 600
    maximumHeight: 760
    windowHeightMargin: 96
    topPadding: 24
    bottomPadding: 24
    flushBody: true
    onAboutToShow: ranks.activate()
    onAboutToHide: ranks.deactivate()
    Connections {
        target: dialog.account
        function onSessionAdopted(): void {
            dialog.close();
        }
    }
    body: ProfileListeningRanks {
        service: dialog.ranks
        surface: dialog
        resourceActive: dialog.visible
    }
    footerContent: RowLayout {
        spacing: 12
        EchoSoftButton {
            objectName: "profileGradeRefresh"
            text: qsTr("刷新")
            colors: Theme.floating
            enabled: !dialog.ranks.loading
            onClicked: dialog.ranks.refresh()
        }
        Item {
            Layout.fillWidth: true
        }
        RowLayout {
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
