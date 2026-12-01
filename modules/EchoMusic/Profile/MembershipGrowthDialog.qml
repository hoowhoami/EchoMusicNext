pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Account
import EchoMusic.Controls
import EchoMusic.Theme

EchoDialog {
    id: dialog
    objectName: "profileMembershipGrowthDialog"
    required property AccountService account
    heading: qsTr("会员成长值")
    headingPixelSize: 16
    preferredWidth: 460
    windowHeightMargin: 96
    flushBody: true
    Connections {
        target: dialog.account
        function onSessionAdopted(): void {
            dialog.close();
        }
    }
    body: ProfileMembershipGrowth {
        account: dialog.account
        surface: dialog
        resourceActive: dialog.visible
    }
    footerContent: RowLayout {
        spacing: 12
        EchoSoftButton {
            objectName: "profileMembershipGrowthRefresh"
            text: qsTr("刷新")
            colors: Theme.floating
            enabled: !dialog.account.profileLoading
            onClicked: dialog.account.reloadProfile()
        }
        Item {
            Layout.fillWidth: true
        }
        EchoButton {
            text: qsTr("知道了")
            colors: Theme.floating
            onClicked: dialog.close()
        }
    }
}
