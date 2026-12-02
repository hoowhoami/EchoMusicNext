pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Shell
import EchoMusic.Controls
import EchoMusic.Music
import EchoMusic.Theme

RoutePage {
    id: page
    objectName: "artistRecommendationsPage"
    property string filterKind: "sex"
    required property ExploreService service
    readonly property bool initialLoading: service.loading && service.artists.totalCount === 0 && service.errorMessage.length === 0
    EchoPageScrollContainer {
        id: viewport
        anchors.fill: parent
        pageActive: page.pageActive
        dataRecovering: page.service.artists.cacheRecovering
        scrollView: page.initialLoading ? loadingArtists : directory
        stickyHeaders: [heading]
        ArtistDirectory {
            id: directory
            objectName: "exploreArtistDirectory"
            visible: !page.initialLoading
            x: Theme.pageHorizontalInset
            width: Math.max(0, parent.width - Theme.pageHorizontalInset * 2 + 20)
            height: parent.height
            topMargin: 168
            bottomMargin: 40
            collection: page.service.artists
            errorMessage: page.service.errorMessage
            avatarsOnly: true
            pageContainer: viewport
            pageActive: page.pageActive
            navigationAvailable: page.router.available("artist-detail")
            onOpenRequested: id => page.router.navigate("artist-detail", {}, id)
            navigationHeader: Component {
                Flickable {
                    height: 36
                    width: directory.width - 20
                    contentWidth: letters.implicitWidth
                    clip: true
                    Row {
                        id: letters
                        spacing: 2
                        Repeater {
                            model: [qsTr("全部")].concat(page.service.artistLetters)
                            delegate: EchoSoftButton {
                                required property string modelData
                                text: modelData
                                size: EchoControlSize.Small
                                accent: page.service.artistLetter === modelData
                                onClicked: page.service.selectLetter(modelData)
                            }
                        }
                    }
                }
            }
            emptyFooter: Component {
                ColumnLayout {
                    width: directory.width - 20
                    height: 220
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: page.service.loading ? qsTr("正在发现歌手…") : page.service.errorMessage || (page.service.sex !== "0" || page.service.artistType !== "0:0" || page.service.artists.totalCount > 0 ? qsTr("当前筛选下暂无歌手") : qsTr("暂无歌手"))
                        font: Theme.font(13, Theme.regularWeight)
                        color: Theme.secondaryText
                    }
                    EchoSoftButton {
                        Layout.alignment: Qt.AlignHCenter
                        visible: page.service.errorMessage.length > 0
                        text: qsTr("重试")
                        onClicked: page.service.retry()
                    }
                }
            }
        }
        ContentGrid {
            id: loadingArtists
            objectName: "exploreArtistLoading"
            visible: page.initialLoading
            x: directory.x
            width: directory.width
            height: parent.height
            topMargin: directory.topMargin
            bottomMargin: directory.bottomMargin
            artist: true
            pageActive: page.pageActive
            pageContainer: viewport
            loading: page.initialLoading
        }
        EchoPageStickyHeader {
            id: heading
            container: viewport
            flowPosition: 16
            height: 136
            ExploreHeader {
                anchors.fill: parent
                service: page.service
                expandedFilter: picker.item?.visible ? page.filterKind : ""
                onPickRequested: kind => {
                    page.filterKind = kind;
                    picker.open({
                        kind: kind
                    });
                }
            }
        }
    }
    EchoPopupLoader {
        id: picker
        hostItem: page
        sourceComponent: EchoOptionPicker {
            property string kind: "sex"
            uiScale: page.settings.uiScale
            heading: kind === "sex" ? qsTr("性别筛选") : qsTr("类型筛选")
            preferredWidth: 360
            groups: [
                {
                    label: "",
                    options: kind === "sex" ? page.service.sexFilters : page.service.typeFilters
                }
            ]
            selectedId: kind === "sex" ? page.service.sex : page.service.artistType
            onChosen: id => {
                if (kind === "sex")
                    page.service.selectSex(id);
                else
                    page.service.selectArtistType(id);
            }
        }
    }
}
