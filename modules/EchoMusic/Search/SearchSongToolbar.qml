pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Music
import EchoMusic.Search

Rectangle {
    id: toolbar
    property SearchModel service: null
    property int kind: service ? service.kind : SearchModel.Song
    property string objectNamePrefix: ""
    enabled: service !== null
    required property SongListGeometry geometry
    property bool showAlbum: true
    property bool showSongHeader: true
    readonly property bool songs: kind === SearchModel.Song || kind === SearchModel.Lyric
    readonly property list<int> kinds: [SearchModel.Song, SearchModel.Playlist, SearchModel.Album, SearchModel.Audiobook, SearchModel.Artist, SearchModel.Mv]
    signal returnRequested
    signal kindPicked(int kind)
    signal locateRequested
    implicitHeight: 56 + (showSongHeader && songs ? 44 : 0)
    // The sticky toolbar inherits the main panel background.
    // EchoPageScrollContainer clips list content below its separate header.
    color: "transparent"
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            id: actionsRow
            objectName: toolbar.objectNamePrefix + "searchSongActionsRow"
            Layout.fillHeight: false
            Layout.fillWidth: true
            Layout.preferredHeight: 56
            Layout.minimumHeight: 56
            Layout.maximumHeight: 56
            spacing: 8
            EchoDetailTabs {
                id: typeTabs
                onReturnRequested: toolbar.returnRequested()
                objectNamePrefix: toolbar.objectNamePrefix
                objectName: toolbar.objectNamePrefix + "searchTypeTabs"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: 56
                labels: [qsTr("单曲"), qsTr("歌单"), qsTr("专辑"), qsTr("有声"), qsTr("歌手"), qsTr("MV")]
                counts: toolbar.service ? toolbar.kinds.map(kind => kind === toolbar.kind && (toolbar.service.count > 0 || toolbar.service.state === SearchModel.Ready) ? String(toolbar.service.count) : "") : []
                currentIndex: toolbar.kinds.indexOf(toolbar.kind)
                // Keep the full category set beside the actions at narrow desktop widths.
                spacing: toolbar.width < 680 ? 16 : 32
                accessibleName: qsTr("搜索类型")
                onPicked: index => toolbar.kindPicked(toolbar.kinds[index])
            }
            EchoSoftButton {
                id: playButton
                objectName: toolbar.objectNamePrefix + "searchPlayAll"
                visible: toolbar.songs
                display: toolbar.width < 460 ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
                text: qsTr("播放")
                glyph: "play"
                accent: true
                enabled: toolbar.service !== null && toolbar.service.results.count > 0
                onClicked: if (toolbar.service)
                    toolbar.service.playAll()
            }
            EchoInputBackground {
                visible: toolbar.songs
                Layout.preferredWidth: Math.min(180, Math.max(112, toolbar.width - typeTabs.implicitWidth - playButton.implicitWidth - 36 - actionsRow.spacing * 4))
                Layout.minimumWidth: toolbar.width < 380 ? 80 : 112
                Layout.preferredHeight: 36
                radius: Theme.controlRadius
                focused: filter.activeFocus
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 6
                    spacing: 6
                    EchoIcon {
                        visible: toolbar.width >= 380
                        name: "search"
                        Layout.preferredWidth: 14
                        Layout.preferredHeight: 14
                        color: Theme.iconMain
                    }
                    EchoTextField {
                        id: filter
                        objectName: toolbar.objectNamePrefix + "searchResultFilter"
                        EchoInputFocus.boundary: parent.parent
                        Layout.fillWidth: true
                        padding: 0
                        leftPadding: 0
                        rightPadding: 0
                        font: Theme.font(12, Theme.regularWeight)
                        color: Theme.text
                        placeholderTextColor: Theme.secondaryText
                        placeholderText: toolbar.width < 380 ? qsTr("筛选") : qsTr("筛选当前结果")
                        background: null
                        selectionColor: Theme.accent
                        Accessible.name: qsTr("筛选当前搜索结果")
                        text: toolbar.service ? toolbar.service.results.query : ""
                        onTextEdited: if (toolbar.service)
                            toolbar.service.results.query = text
                    }
                    EchoIconButton {
                        glyph: "x"
                        text: qsTr("清除筛选")
                        visible: filter.text.length > 0
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 20
                        padding: 5
                        focusPolicy: Qt.NoFocus
                        onClicked: {
                            if (toolbar.service)
                                toolbar.service.results.query = "";
                            filter.forceActiveFocus();
                        }
                    }
                }
            }
            SongLocateButton {
                objectName: toolbar.objectNamePrefix + "searchLocate"
                visible: toolbar.songs
                enabled: toolbar.service !== null && toolbar.service.currentTrackId.length > 0 && toolbar.service.results.count > 0
                onClicked: toolbar.locateRequested()
            }
        }
        SongListHeader {
            objectNamePrefix: toolbar.objectNamePrefix
            visible: toolbar.showSongHeader && toolbar.songs
            geometry: toolbar.geometry
            Layout.fillWidth: true
            Layout.preferredHeight: 44
            Layout.minimumHeight: 44
            Layout.maximumHeight: 44
            showAlbum: toolbar.showAlbum
            sortField: toolbar.service ? toolbar.service.results.sortField : 0
            sortDirection: toolbar.service ? toolbar.service.results.sortDirection : 0
            onSortPicked: field => {
                if (toolbar.service)
                    toolbar.service.results.toggleSort(field);
            }
        }
    }
    EchoDivider {
        objectName: toolbar.objectNamePrefix + "searchSongActionsDivider"
        anchors.left: parent.left
        anchors.right: parent.right
        y: actionsRow.y + actionsRow.height - height
        lineColor: Theme.subtleBorder
    }
}
