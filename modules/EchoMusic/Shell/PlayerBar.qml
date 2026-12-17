pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Shell
import EchoMusic.Playback

EchoUiPartHost {
    id: bar
    AppearanceHost {
        anchors.fill: parent
        entry: Theme.store.extensions.theme
        placement: "playerbar"
        z: 0
    }
    partRole: "shell.playerbar"
    partKey: "shell.playerbar"
    objectName: "playerbar"
    required property ShellController controller
    required property RouteController router
    required property real uiScale
    signal playbackPageRequested
    signal metadataPageOpened
    readonly property alias coverItem: playerCover
    property Item lastActionAnchor: bar
    property EchoGlassSurface glassBackdrop: null
    property bool lyricStyle: false
    // Decorations above the bar occupy page space even though they render
    // outside its fixed control geometry. The composition root forwards this.
    readonly property real aboveControlsHeight: lyricStyle ? aboveControls.height : 0
    property bool manageCapacity: true
    property bool retiring: false
    property ThemeColors colors: Theme.colors
    readonly property PlaybackService playback: controller.playback as PlaybackService
    readonly property ShellActionModel actions: controller.playerbarActions
    // PlayerBar: flex 1 / 1.5 / 1 with capped sides. LyricPlayerControls:
    // minmax(0, 1fr) / intrinsic controls / minmax(0, 1fr), uncapped.
    readonly property real sideWidth: lyricStyle ? Math.max(0, (width - 56 - centerActions.implicitWidth) / 2) : Math.min(320, Math.max(120, (width - 60) / 3.5))
    // The compact bar uses the full upper edge for seeking and budgets
    // the actual button widths and gaps independently of the current count.
    readonly property bool compactBar: width < 560
    onWidthChanged: capacityUpdate.restart()
    readonly property bool constrainedCenter: compactBar || !lyricStyle
    readonly property real compactRight: width >= 382 ? 82 : 42
    readonly property real compactLeft: Math.max(0, Math.min(174, width - compactRight - 32 - 122))
    implicitHeight: 88
    function updateCapacity() {
        if (retiring || !manageCapacity || !visible || width <= 0)
            return;
        actions.setCapacity(ShellActionModel.Left, Math.max(0, Math.floor((metadata.width + 12) / 40)));
        // Bound the intrinsic lyric row independently of the current projection.
        const centerBudget = constrainedCenter ? center.width : width - 56 - 2 * 100;
        actions.setCapacity(ShellActionModel.Center, Math.max(0, Math.floor((centerBudget + centerActions.spacing - 2) / (36 + centerActions.spacing))));
        // This region already excludes the center. Reserve only the More button,
        // right inset and actual 4px strip gaps.
        actions.setCapacity(ShellActionModel.Right, Math.max(0, Math.floor((trailing.width - rightRow.anchors.rightMargin - more.implicitWidth) / (36 + rightActions.spacing))));
    }
    Component.onCompleted: {
        if (lyricStyle)
            controller.setLyricPageActive(visible);
        updateCapacity();
    }
    Component.onDestruction: {
        retiring = true;
        capacityUpdate.stop();
        if (lyricStyle)
            controller.setLyricPageActive(false);
    }
    onVisibleChanged: {
        if (retiring)
            return;
        if (lyricStyle)
            controller.setLyricPageActive(visible);
        capacityUpdate.restart();
    }
    onManageCapacityChanged: capacityUpdate.restart()
    PluginSurfaceHost {
        anchors.fill: parent
        model: bar.controller.pluginSurfaces
        target: "playerbar.background"
        visible: !bar.lyricStyle
        clip: true
    }
    PluginSurfaceHost {
        id: aboveControls
        objectName: "playerbarAboveControls"
        anchors.bottom: parent.top
        width: parent.width
        height: implicitHeight
        model: bar.controller.pluginSurfaces
        target: "lyrics.aboveControls"
        visible: bar.lyricStyle
    }
    PlaybackProgress {
        visible: bar.lyricStyle || bar.compactBar
        anchors.top: parent.top
        width: parent.width
        height: 16
        edgeToEdge: true
        colors: bar.colors
        playback: bar.playback
    }
    EchoUiRow {
        partRole: "layout.playerbar"
        partKey: "row1"
        anchors.fill: parent
        anchors.leftMargin: bar.compactBar ? 8 : bar.lyricStyle ? 16 : 18
        anchors.rightMargin: anchors.leftMargin
        anchors.topMargin: bar.lyricStyle || bar.compactBar ? 16 : 10
        anchors.bottomMargin: bar.lyricStyle || bar.compactBar ? 0 : 10
        spacing: bar.compactBar ? 8 : 12
        EchoUiRow {
            partRole: "layout.playerbar"
            partKey: "row2"
            objectName: "playerbarLeftArea"
            Layout.alignment: Qt.AlignVCenter
            Layout.fillHeight: false
            // Both side regions reserve equal space; Qt must not expand the
            // metadata layout and take width from the centered playback area.
            Layout.fillWidth: false
            Layout.preferredWidth: bar.compactBar ? bar.compactLeft : bar.sideWidth
            Layout.minimumWidth: bar.compactBar || bar.lyricStyle ? 0 : 120
            Layout.maximumWidth: bar.lyricStyle ? Infinity : 320
            spacing: bar.compactBar ? 6 : 12
            EchoCover {
                id: playerCover
                coverScope: "playerbar"
                visible: !bar.lyricStyle
                Layout.preferredWidth: bar.compactBar && bar.compactLeft < 120 ? 40 : 56
                Layout.preferredHeight: Layout.preferredWidth
                source: bar.playback ? bar.playback.cover : ""
                // The same current-track artwork supplies the playback-page
                // flight. Decode for its maximum 380 DIP destination once.
                minimumDecodeSize: 380
                colors: bar.colors
                placeholderColor: bar.colors.mutedSurface
                resourceActive: bar.visible
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("打开播放页")
                Accessible.onPressAction: bar.playbackPageRequested()
                EchoActionCursor {}
                TapHandler {
                    onTapped: bar.playbackPageRequested()
                }
            }
            Item {
                id: metadata
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: bar.lyricStyle ? 60 : 64
                onWidthChanged: capacityUpdate.restart()
                PlayerSongText {
                    objectName: "playerbarSongText"
                    resourceActive: bar.manageCapacity && !bar.retiring
                    y: 4
                    width: parent.width
                    height: bar.lyricStyle ? 20 : 24
                    playback: bar.playback
                    colors: bar.colors
                    lyricStyle: bar.lyricStyle
                    onArtistRequested: id => {
                        if (bar.router.navigate("artist-detail", {}, id) && bar.lyricStyle)
                            bar.metadataPageOpened();
                    }
                    onAlbumRequested: id => bar.router.navigate("album-detail", {}, id)
                    onCopyRequested: bar.controller.copyCurrentSongInfo()
                }
                PlayerActionStrip {
                    objectName: "playerbarLeftActions"
                    glassBackdrop: bar.glassBackdrop
                    y: bar.lyricStyle ? 28 : 34
                    width: implicitWidth
                    height: 28
                    compact: true
                    // Compact slots are 28 DIP with 20px glyphs (4px inset each
                    // side); the right strip's 36 DIP slots inset 8px. Matching
                    // the glyph-to-glyph gap of the right column (8 + 4 + 8)
                    // needs spacing 12 here: 4 + 12 + 4.
                    spacing: 12
                    colors: bar.colors
                    playbackLoading: bar.playback && bar.playback.loading
                    playback: bar.playback
                    lyricStyle: bar.lyricStyle
                    actions: bar.actions
                    zone: ShellActionModel.Left
                    onActionAboutToActivate: (id, anchor) => bar.lastActionAnchor = anchor
                }
            }
        }
        Item {
            id: center
            objectName: "playerbarCenterArea"
            Layout.fillWidth: bar.constrainedCenter
            Layout.preferredWidth: bar.constrainedCenter ? -1 : centerActions.implicitWidth
            Layout.minimumWidth: bar.compactBar ? 0 : bar.lyricStyle ? centerActions.implicitWidth : 150
            Layout.alignment: Qt.AlignVCenter
            Layout.preferredHeight: centerRows.implicitHeight
            onWidthChanged: capacityUpdate.restart()
            // The centered action strip can use adjacent reserved space;
            // its intrinsic width must not affect the capacity measurement.
            // Center the whole controls/progress group independently of the
            // metadata rows. The positioner owns the two children's vertical geometry.
            Column {
                id: centerRows
                width: parent.width
                spacing: 6
                PlayerActionStrip {
                    id: centerActions
                    objectName: "playerbarCenterActions"
                    glassBackdrop: bar.glassBackdrop
                    x: (center.width - width) / 2
                    width: implicitWidth
                    height: 40
                    colors: bar.colors
                    playbackLoading: bar.playback && bar.playback.loading
                    playback: bar.playback
                    lyricStyle: bar.lyricStyle
                    actions: bar.actions
                    zone: ShellActionModel.Center
                    onActionAboutToActivate: (id, anchor) => bar.lastActionAnchor = anchor
                }
                PlaybackProgress {
                    objectName: "playerbarProgressRow"
                    visible: !bar.lyricStyle && !bar.compactBar
                    x: (center.width - width) / 2
                    width: Math.max(0, Math.min(center.width, 480) - 8)
                    height: implicitHeight
                    colors: bar.colors
                    playback: bar.playback
                }
            }
        }
        Item {
            id: trailing
            objectName: "playerbarRightArea"
            Layout.alignment: Qt.AlignVCenter
            Layout.fillWidth: false
            Layout.preferredWidth: bar.compactBar ? bar.compactRight : bar.sideWidth
            Layout.minimumWidth: bar.compactBar ? bar.compactRight : bar.lyricStyle ? 0 : 120
            Layout.maximumWidth: bar.lyricStyle ? Infinity : 320
            Layout.preferredHeight: 40
            onWidthChanged: capacityUpdate.restart()
            EchoUiRow {
                id: rightRow
                partRole: "layout.playerbar"
                partKey: "rightRow"
                anchors.right: parent.right
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4
                PlayerActionStrip {
                    id: rightActions
                    trailingWidth: rightRow.spacing + more.width
                    glassBackdrop: bar.glassBackdrop
                    objectName: "playerbarRightActions"
                    Layout.preferredWidth: implicitWidth
                    Layout.preferredHeight: 40
                    spacing: 4
                    colors: bar.colors
                    playbackLoading: bar.playback && bar.playback.loading
                    playback: bar.playback
                    lyricStyle: bar.lyricStyle
                    actions: bar.actions
                    zone: ShellActionModel.Right
                    onActionAboutToActivate: (id, anchor) => bar.lastActionAnchor = anchor
                }
                EchoIconButton {
                    id: more
                    sharedGlass: rightActions.groupActive
                    glassBackdrop: bar.glassBackdrop
                    hoverBackground: false
                    objectName: "playerbarMoreAction"
                    colors: bar.colors
                    glyph: "dots"
                    text: qsTr("更多")
                    implicitWidth: 36
                    implicitHeight: 36
                    padding: 8
                    foreground: hovered || visualFocus ? bar.colors.accentText : bar.colors.iconMain
                    scaleFeedback: true
                    onClicked: {
                        bar.lastActionAnchor = more;
                        overflowOwner.toggle();
                    }
                }
            }
        }
    }
    Timer {
        id: capacityUpdate
        interval: 0
        onTriggered: bar.updateCapacity()
    }
    Connections {
        target: bar.actions
        function onLayoutChanged() {
            // A contribution can leave as the overlay's bar is detached. The
            // surviving visible owner restores capacity after Qt lays it out.
            if (!bar.retiring && bar.manageCapacity && bar.visible)
                capacityUpdate.restart();
        }
    }
    EchoPopupLoader {
        id: overflowOwner
        objectName: "playerbarMorePopupOwner"
        hostItem: bar
        sourceComponent: Component {
            PlayerBarMorePopup {
                id: overflow
                anchorItem: more
                actions: bar.actions
                lyricStyle: bar.lyricStyle
                uiScale: bar.uiScale
            }
        }
    }
    Connections {
        target: bar.router
        function onDismissOverlays() {
            overflowOwner.close();
        }
    }
}
