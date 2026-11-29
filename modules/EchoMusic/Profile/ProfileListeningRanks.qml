pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Account
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: panel
    required property ListeningRankService service
    required property EchoDialog surface
    property bool resourceActive: false
    property int displayedPage: service.page
    implicitHeight: 520
    ColumnLayout {
        anchors.fill: parent
        spacing: 12
        ListView {
            id: list
            objectName: "profileListeningRankList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            clip: true
            reuseItems: panel.resourceActive
            cacheBuffer: panel.resourceActive ? 64 : 0
            boundsBehavior: Flickable.StopAtBounds
            spacing: 2
            model: panel.resourceActive && width > 0 && height > 0 ? panel.service.entries : null
            Connections {
                target: panel.service
                function onChanged(): void {
                    if (panel.service.error.length > 0 || panel.displayedPage !== panel.service.page) {
                        panel.displayedPage = panel.service.page;
                        list.positionViewAtBeginning();
                    }
                }
            }
            EchoViewPoolGuard {
                targetView: list
            }
            ScrollBar.vertical: EchoPopupScrollBar {
                surface: panel.surface
                view: list
                resourceActive: panel.resourceActive
            }
            header: ColumnLayout {
                width: list.width - 24
                spacing: 12
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: growth.implicitHeight + 32
                    radius: Theme.cardRadius
                    color: Theme.withAlpha(Theme.accent, 0.09)
                    ColumnLayout {
                        id: growth
                        anchors {
                            left: parent.left
                            right: parent.right
                            top: parent.top
                            margins: 16
                        }
                        spacing: 10
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("概念版听歌等级")
                                color: Theme.floatingSecondaryText
                                font: Theme.font(12, Theme.semiboldWeight)
                            }
                            EchoTag {
                                objectName: "profileConceptSpeed"
                                visible: text.length > 0
                                text: panel.service.growth.speed ? (panel.service.growth.boosted ? qsTr("%1 加速中") : qsTr("%1 听歌值")).arg(panel.service.growth.speed) : ""
                                colors: Theme.floating
                                tone: EchoTag.Accent
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                objectName: "profileConceptGrade"
                                Layout.fillWidth: true
                                text: panel.service.growth.level || "—"
                                color: Theme.floating.accentText
                                font: Theme.spacedFont(30, Theme.boldWeight, -1)
                            }
                            Label {
                                objectName: "profileConceptPoints"
                                text: panel.service.growth.points || "— / —"
                                color: Theme.floatingSecondaryText
                                font: Theme.font(12, Theme.regularWeight)
                            }
                        }
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: 5
                            radius: 3
                            color: Theme.withAlpha(Theme.floatingSecondaryText, 0.16)
                            Rectangle {
                                objectName: "profileConceptProgress"
                                width: parent.width * (panel.service.growth.progress || 0)
                                height: parent.height
                                radius: 3
                                color: Theme.accent
                            }
                        }
                        Label {
                            objectName: "profileConceptRemaining"
                            Layout.fillWidth: true
                            text: panel.service.growth.remaining || (panel.service.loading ? qsTr("正在获取升级进度…") : qsTr("暂未提供升级进度"))
                            color: Theme.floatingSecondaryText
                            font: Theme.font(12, Theme.regularWeight)
                            wrapMode: Text.Wrap
                        }
                        GridLayout {
                            Layout.fillWidth: true
                            columns: width < 280 ? 1 : 2
                            uniformCellWidths: true
                            rowSpacing: 6
                            columnSpacing: 12
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("累计听歌  %1").arg(panel.service.growth.duration || "—")
                                color: Theme.floatingText
                                font: Theme.font(12, Theme.mediumWeight)
                                wrapMode: Text.Wrap
                            }
                            Label {
                                Layout.fillWidth: true
                                text: qsTr("乐龄  %1").arg(panel.service.growth.age || "—")
                                color: Theme.floatingText
                                font: Theme.font(12, Theme.mediumWeight)
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }
                EchoTabBar {
                    objectName: "profileListeningRankTabs"
                    Layout.fillWidth: true
                    compact: true
                    colors: Theme.floating
                    labels: panel.service.labels
                    currentIndex: panel.service.category
                    accessibleName: qsTr("听歌排行榜")
                    onPicked: index => {
                        panel.service.selectCategory(index);
                        list.positionViewAtBeginning();
                    }
                }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: own.implicitHeight + 20
                    radius: Theme.controlRadius
                    color: Theme.floating.mutedSurface
                    RowLayout {
                        id: own
                        anchors {
                            left: parent.left
                            right: parent.right
                            top: parent.top
                            margins: 10
                        }
                        spacing: 12
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 3
                            Label {
                                text: qsTr("我的排名")
                                font: Theme.font(11, Theme.regularWeight)
                                color: Theme.floatingSecondaryText
                            }
                            Label {
                                objectName: "profileListeningOwnRank"
                                text: panel.service.ownRank
                                font: Theme.font(16, Theme.boldWeight)
                                color: Theme.floating.accentText
                            }
                        }
                        ColumnLayout {
                            Layout.alignment: Qt.AlignRight
                            spacing: 3
                            Label {
                                Layout.alignment: Qt.AlignRight
                                text: qsTr("本期听歌值")
                                color: Theme.floatingSecondaryText
                                font: Theme.font(11, Theme.regularWeight)
                            }
                            Label {
                                objectName: "profileListeningOwnPoints"
                                Layout.alignment: Qt.AlignRight
                                text: panel.service.ownPoints
                                color: Theme.floatingText
                                font: Theme.font(14, Theme.semiboldWeight)
                            }
                        }
                    }
                }
                Loader {
                    Layout.fillWidth: true
                    active: panel.service.error.length > 0
                    sourceComponent: EchoLoadError {
                        message: panel.service.error
                        onRetryRequested: panel.service.retry()
                    }
                }
                Item {
                    implicitHeight: 2
                }
            }
            delegate: ProfileListeningRankRow {
                width: list.width - 24
                property bool pooled: false
                resourceActive: panel.resourceActive && !pooled && y + height > list.contentY && y < list.contentY + list.height
                ListView.onPooled: pooled = true
                ListView.onReused: pooled = false
            }
            footer: Item {
                width: list.width - 24
                height: panel.service.entries.count === 0 ? 90 : 0
                EchoSpinner {
                    anchors.centerIn: parent
                    width: 18
                    height: 18
                    visible: panel.service.loading && panel.service.entries.count === 0
                    resourceActive: panel.resourceActive && visible
                }
                Label {
                    anchors.centerIn: parent
                    visible: panel.service.loaded && !panel.service.loading && panel.service.error.length === 0 && panel.service.entries.count === 0
                    text: qsTr("本期暂无榜单数据")
                    color: Theme.floatingSecondaryText
                    font: Theme.font(12, Theme.regularWeight)
                }
            }
        }
    }
}
