pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

Item {
    id: wall
    objectName: "photoWallPlayback"
    required property PlaybackService playback
    required property ThemeColors colors
    required property real renderTime
    property Item tools
    property real controlsInset: 0
    property real topInset: 0
    property bool wallpaper: false
    property string surfaceKey: "photoWall"
    property string registeredKey: ""
    property bool expanded: true
    property int selection: -1
    property point selectedBlock: Qt.point(0, 0)
    property bool reflow: false
    readonly property bool usePortrait: playback.lyricAppearance.wallImages !== "covers"
    readonly property bool reading: expanded && selection < 0 && playback.lyrics.count > 0
    function focusPoster(index: int, open: bool, column: int, row: int): void {
        reflow = expanded !== open || selection !== index || selectedBlock !== Qt.point(column, row);
        selectedBlock = Qt.point(column, row);
        selection = index;
        expanded = open;
        let x = column * width;
        let y = row * height;
        if (index >= 0 && !camera.singlePage) {
            const slot = world.modulo(row, 3) * 3 + world.modulo(column, 3);
            const block = !column && !row ? originBlock : blocks.itemAt(slot) as PosterBlock;
            const box = block?.cells[index + (block.origin ? 1 : 0)];
            if (box) {
                x += box.x + (box.width - mosaic.width) / 2;
                y += box.y + (box.height - mosaic.height) / 2;
            }
        }
        camera.resetPull();
        camera.moveTo(x, y, true, index < 0 ? 1 : camera.inverseZoom);
        Qt.callLater(endReflow);
    }
    function home(): void {
        focusPoster(-1, true, 0, 0);
    }
    function endReflow(): void {
        reflow = false;
    }
    function registerSurface(): void {
        if (registeredKey && registeredKey !== surfaceKey)
            playback.portraits.setSurfaceActive(registeredKey, false);
        registeredKey = surfaceKey;
        playback.portraits.setSurfaceActive(registeredKey, usePortrait);
    }
    Component.onCompleted: registerSurface()
    onUsePortraitChanged: if (registeredKey)
        registerSurface()
    onSurfaceKeyChanged: if (registeredKey)
        registerSurface()
    Component.onDestruction: if (registeredKey && playback)
        playback.portraits.setSurfaceActive(registeredKey, false)

    PhotoWallModel {
        id: pictures
        objectName: "photoWallModel"
        playback: wall.playback
        capacity: grid.visible ? mosaic.capacity : 0
        onTrackChanged: wall.home()
        onItemsChanged: wall.selection = -1
    }
    Rectangle {
        id: grid
        objectName: "photoWallGrid"
        anchors.fill: parent
        color: "#101114"
        visible: width > 0 && height > 0
        clip: true
        PhotoWallLayout {
            id: mosaic
            width: grid.width
            height: Math.max(0, grid.height - wall.topInset - wall.controlsInset)
            count: pictures.tiles.length
            expanded: wall.expanded
            focusIndex: wall.selection >= 0 && wall.selectedBlock === Qt.point(0, 0) ? wall.selection + 1 : -1
        }
        PhotoWallCanvas {
            id: camera
            objectName: "photoWallCanvas"
            anchors.fill: parent
            appearance: wall.playback.lyricAppearance
            singlePage: pictures.pages <= 1
            topInset: wall.topInset
            controlsInset: wall.controlsInset
            lyricViewport: lyrics
            onZoomChanged: {
                Qt.callLater(world.updateRegion);
                if (interactive)
                    hideZoom.restart();
            }
            onPointerChanged: if (hasPointer && !held)
                hideZoom.restart()
            onNavigatingChanged: Qt.callLater(world.updateRegion)
            onPanXChanged: Qt.callLater(world.updateRegion)
            onPanYChanged: Qt.callLater(world.updateRegion)
            onDirectionXChanged: Qt.callLater(world.updateRegion)
            onDirectionYChanged: Qt.callLater(world.updateRegion)
            interactive: !wall.wallpaper && (mosaic.count > 0 || wall.playback.hasTrack)
            Item {
                anchors.fill: parent
                scale: camera.zoom
                Item {
                    id: world
                    // Move the scene node without notifying every cover's layout
                    // and device-pixel observers of two geometry changes per event.
                    transform: Translate {
                        x: -camera.panX
                        y: -camera.panY
                    }
                    width: camera.width
                    height: camera.height
                    // Move one scene subtree per frame. Revisit the visible set
                    // in coarse steps and keep an extra strip ready at the edges.
                    // Coalesce the two axes of a gesture before touching any
                    // delegate. A jump home retires the old blocks in batches.
                    property point region
                    // Remember both edges visited by a curved gesture until
                    // it settles. The cache bounds still cap live posters.
                    property int horizontalEdges: 0
                    property int verticalEdges: 0
                    function edge(side: real): int {
                        return side < 0 ? 1 : side > 0 ? 2 : 0;
                    }
                    property int retired: 0
                    visible: camera.shifted
                    function updateRegion(): void {
                        if (!camera.shifted && !camera.directionX && !camera.directionY) {
                            if (!camera.navigating)
                                retireBlocks.running = true;
                            return;
                        }
                        retireBlocks.running = false;
                        const x = Math.floor(camera.panX / 64);
                        const y = Math.floor(camera.panY / 64);
                        if (x !== region.x || y !== region.y)
                            region = Qt.point(x, y);
                        horizontalEdges = (camera.navigating ? horizontalEdges : 0) | edge(camera.directionX);
                        verticalEdges = (camera.navigating ? verticalEdges : 0) | edge(camera.directionY);
                        retired = 0;
                    }
                    FrameAnimation {
                        id: retireBlocks
                        running: false
                        onTriggered: {
                            while (world.retired < blocks.count) {
                                const block = blocks.itemAt(world.retired) as PosterBlock;
                                const loaded = block?.needed ?? false;
                                ++world.retired;
                                if (loaded)
                                    break;
                            }
                            if (world.retired === blocks.count) {
                                world.horizontalEdges = 0;
                                world.verticalEdges = 0;
                                running = false;
                            }
                        }
                    }
                    readonly property real paddingX: Math.ceil(Math.max(0, camera.inverseZoom - 1) * width / 128) * 64
                    readonly property real paddingY: Math.ceil(Math.max(0, camera.inverseZoom - 1) * height / 128) * 64
                    readonly property real cacheLeft: region.x * 64 - 80 - paddingX
                    readonly property real cacheTop: region.y * 64 - 80 - paddingY
                    readonly property real cacheRight: cacheLeft + width + 224 + paddingX * 2
                    readonly property real cacheBottom: cacheTop + height + 224 + paddingY * 2
                    readonly property int baseX: Math.round(region.x * 64 / Math.max(1, width))
                    readonly property int baseY: Math.round(region.y * 64 / Math.max(1, height))
                    function modulo(n: int, period: int): int {
                        return (n % period + period) % period;
                    }
                    function refresh(): void {
                        const pages = [];
                        for (let i = 0; i < blocks.count; ++i) {
                            const block = blocks.itemAt(i) as PosterBlock;
                            if (block && block.needed)
                                pages.push(block.page);
                        }
                        pictures.setNeighborhood(pages);
                    }
                    // QQmlEngine can have no incubation controller. Limit new
                    // poster trees even then, especially at a four-block corner.
                    property var waiting: []
                    function discard(slot: Loader): void {
                        const index = waiting.indexOf(slot);
                        if (index >= 0)
                            waiting.splice(index, 1);
                    }
                    function enqueue(slot: Loader): void {
                        waiting.push(slot);
                        buildPosters.running = true;
                    }
                    FrameAnimation {
                        id: buildPosters
                        running: false
                        onTriggered: {
                            let budget = 2;
                            while (world.waiting.length && budget > 0) {
                                const next = world.waiting.shift();
                                if (next && next.wanted && !next.active) {
                                    next.active = true;
                                    --budget;
                                }
                            }
                            if (!world.waiting.length)
                                running = false;
                        }
                    }
                    Repeater {
                        id: blocks
                        model: camera.singlePage ? 0 : 9
                        delegate: PosterBlock {}
                    }
                }
                // Retain exactly one home layout. Returning reuses its posters,
                // decoded covers and lyric rows even after a long excursion.
                Item {
                    id: homeSurface
                    width: camera.width
                    height: camera.height
                    transform: Translate {
                        x: camera.homeX
                        y: camera.homeY
                    }
                    Rectangle {
                        anchors.fill: parent
                        visible: camera.returning
                        color: grid.color
                    }
                    PosterBlock {
                        id: originBlock
                        index: -1
                    }
                    PhotoWallTile {
                        id: hero
                        z: floating ? 2 : 0
                        blockPosition: Qt.point(camera.homeX, camera.homeY)
                        homeButton: navigation
                        controlsInset: wall.controlsInset
                        contentHeight: mosaic.height
                        canvas: camera
                        titleInset: wall.topInset
                        objectName: "photoWallCurrent"
                        destination: mosaic.cells[0]
                        animateLayout: wall.reflow
                        current: true
                        enlarged: wall.expanded && wall.selection < 0
                        reading: wall.reading
                        songTitle: wall.playback.title
                        artist: wall.playback.artist
                        colors: wall.colors
                        photo: wall.usePortrait ? wall.playback.portraits.source : ""
                        cover: wall.playback.cover
                        interactive: !wall.wallpaper && wall.playback.hasTrack && (mosaic.count > 0 || !wall.expanded)
                        onPhotoFailed: source => wall.playback.portraits.imageFailed(source)
                        onClicked: wall.focusPoster(-1, !enlarged, 0, 0)
                    }
                    WallButton {
                        objectName: "photoWallExpandLyrics"
                        readonly property real screenY: camera.height / 2 + (y + camera.homeY - camera.height / 2) * camera.zoom
                        visible: !camera.returning && screenY >= wall.topInset && screenY + height * camera.zoom < grid.height - wall.controlsInset && wall.selection < 0 && !wall.wallpaper && !hero.moving && (mosaic.count > 0 || !wall.expanded)
                        x: (mosaic.cells[0]?.x ?? 0) + (mosaic.cells[0]?.width ?? 0) - width - 12
                        y: wall.topInset + (mosaic.cells[0]?.y ?? 0) + 12
                        glyph: hero.enlarged ? "arrows-minimize" : "arrows-maximize"
                        text: hero.enlarged ? qsTr("浏览照片墙") : qsTr("回到正在播放")
                        onClicked: wall.focusPoster(-1, !hero.enlarged, 0, 0)
                    }
                }
            }
        }
        // The lyric viewport belongs to the enlarged playing poster, never
        // to the preview of another song. Don't re-shape lines during reflow.
        Item {
            anchors.fill: parent
            anchors.topMargin: wall.topInset
            anchors.bottomMargin: wall.controlsInset
            z: 4
            clip: true
            PlaybackLyricViewport {
                id: lyrics
                objectName: "photoWallLyrics"
                // Put the lyric surface back in the scene before it reaches
                // the viewport. Do not seek to time zero at every crossing.
                visible: visibleArea && height > 0 && width > 0 && (camera.returning || (x < parent.width + 120 && x + width * scale > -120 && y < parent.height + 120 && y + height * scale > -120))
                dragToBrowse: false
                resourceActive: visibleArea
                scale: camera.zoom
                transformOrigin: Item.TopLeft
                x: grid.width / 2 + (hero.x + camera.homeX - grid.width / 2) * scale
                y: grid.height / 2 + (hero.y + camera.homeY + hero.headingHeight + 8 - grid.height / 2) * scale - wall.topInset
                width: visibleArea ? hero.width : 0
                height: visibleArea ? Math.max(0, hero.height - hero.footerHeight - hero.headingHeight - 8 - Math.max(hero.inset, status.visible ? status.height + 12 : 0)) : 0
                readonly property bool visibleArea: wall.reading && !hero.moving && hero.visible
                playback: wall.playback
                colors: wall.colors
                pageWidth: hero.width
                pageHeight: hero.height - hero.footerHeight
                renderTime: 0
                Binding on renderTime {
                    when: lyrics.visible
                    value: wall.renderTime
                    restoreMode: Binding.RestoreNone
                }
                fontSize: Math.max(16, Math.min(38, width * .077, height * .124)) * appearance.fontScale
                horizontalAlignment: Qt.AlignLeft
                focusPosition: .46
                edgeFade: Math.min(34, height * .12)
                pauseMotionWithPlayback: true
                onVisibleChanged: if (visible && browsing)
                    resumeFollow()
            }
        }
        Rectangle {
            width: parent.width
            height: wall.topInset
            z: 6
            visible: height > 0
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: Theme.withAlpha("black", .42)
                }
                GradientStop {
                    position: 1
                    color: "transparent"
                }
            }
        }
        Rectangle {
            anchors.bottom: parent.bottom
            width: grid.width
            height: wall.controlsInset * 1.35
            visible: height > 0
            z: 6
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: "transparent"
                }
                GradientStop {
                    position: .32
                    color: Theme.withAlpha("black", .40)
                }
                GradientStop {
                    position: 1
                    color: Theme.withAlpha("black", .56)
                }
            }
            MouseArea {
                anchors.bottom: parent.bottom
                width: parent.width
                height: wall.controlsInset
                hoverEnabled: true
                onWheel: event => event.accepted = true
            }
        }
        Timer {
            id: hideZoom
            interval: 1800
        }
        RowLayout {
            id: navigation
            z: 6
            visible: camera.interactive
            x: 12
            y: wall.topInset + 8
            spacing: 6
            WallButton {
                id: locate
                objectName: "photoWallHome"
                visible: camera.shifted || wall.selection >= 0
                glyph: "focus-centered"
                text: qsTr("回到正在播放")
                onClicked: wall.home()
            }
            Rectangle {
                id: controls
                visible: hideZoom.running || overControls.hovered || zoomRow.activeFocus
                implicitWidth: zoomRow.implicitWidth
                implicitHeight: zoomRow.implicitHeight
                radius: height / 2
                color: Theme.withAlpha("black", .58)
                HoverHandler {
                    id: overControls
                }
                RowLayout {
                    id: zoomRow
                    spacing: 0
                    WallButton {
                        objectName: "photoWallZoomOut"
                        glyph: "minus"
                        text: qsTr("缩小画布")
                        enabled: camera.targetZoom > camera.minimumZoom
                        background: null
                        onClicked: camera.zoomCenter(camera.targetZoom - .1)
                    }
                    EchoActionButton {
                        id: resetZoom
                        objectName: "photoWallZoomReset"
                        Accessible.name: qsTr("恢复画布原始比例")
                        text: Math.round(camera.zoom * 100) + "%"
                        implicitWidth: 52
                        implicitHeight: 34
                        padding: 0
                        background: null
                        contentItem: EchoTextLine {
                            color: "white"
                            horizontalAlignment: Text.AlignHCenter
                            fillTextWidth: true
                            text: resetZoom.text
                            font: Theme.font(13, Theme.mediumWeight)
                        }
                        onClicked: camera.zoomCenter(1)
                    }
                    WallButton {
                        objectName: "photoWallZoomIn"
                        glyph: "plus"
                        text: qsTr("放大画布")
                        enabled: camera.targetZoom < camera.maximumZoom
                        background: null
                        onClicked: camera.zoomCenter(camera.targetZoom + .1)
                    }
                }
            }
        }
        Rectangle {
            z: 4
            anchors.fill: status
            anchors.margins: -4
            visible: status.visible
            radius: Theme.controlRadius
            color: Theme.withAlpha("black", .6)
        }
        RowLayout {
            id: status
            z: 5
            visible: !wall.wallpaper && pictures.message.length > 0
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottomMargin: wall.controlsInset + 8
            width: Math.min(implicitWidth, grid.width * .85)
            EchoTextLine {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: pictures.message
                color: "white"
                font: Theme.font(13, Theme.mediumWeight)
            }
            EchoSoftButton {
                visible: pictures.failed
                text: qsTr("重试")
                colors: wall.colors
                onClicked: pictures.retry()
            }
        }
    }

    // Slots move by three blocks only after they have left the viewport.
    // Repeated coordinates share data but never share visual instances.
    component PosterBlock: Item {
        id: block
        required property int index
        readonly property int column: origin ? 0 : world.baseX + world.modulo(index % 3 - world.baseX + 1, 3) - 1
        readonly property int row: origin ? 0 : world.baseY + world.modulo(Math.floor(index / 3) - world.baseY + 1, 3) - 1
        readonly property point screenPosition: origin ? Qt.point(camera.homeX, camera.homeY) : Qt.point(x - camera.panX, y - camera.panY)
        readonly property bool origin: index === -1
        readonly property bool selected: wall.selection >= 0 && wall.selectedBlock === Qt.point(column, row)
        // Avoid fetching the opposite edge when first leaving home.
        readonly property bool leading: (column === 0 || (world.horizontalEdges & world.edge(column)) !== 0) && (row === 0 || (world.verticalEdges & world.edge(row)) !== 0)
        readonly property bool needed: origin || index >= world.retired && (column !== 0 || row !== 0) && (camera.zoom < 1 || leading) && x < world.cacheRight && x + width > world.cacheLeft && y < world.cacheBottom && y + height > world.cacheTop
        readonly property int stride: Math.max(1, Math.floor(Math.sqrt(pictures.pages)))
        readonly property int page: world.modulo(pictures.page + column + row * stride, Math.max(1, pictures.pages))
        readonly property PhotoWallModel dataBlock: !needed ? null : page === pictures.page ? pictures : pictures.neighbors[page] ?? null
        readonly property var entries: dataBlock?.tiles ?? []
        readonly property var baseCells: origin ? mosaic.baseCells : mosaic.partition(mosaic.width, mosaic.height, Math.max(0, entries.length - 1), false)
        readonly property var cells: origin ? mosaic.cells : selected ? mosaic.focus(baseCells, wall.selection) : baseCells
        z: 1
        x: column * width
        y: row * height
        width: world.width
        height: world.height
        onNeededChanged: Qt.callLater(world.refresh)
        onPageChanged: Qt.callLater(world.refresh)
        Repeater {
            model: block.entries.length
            delegate: Loader {
                id: slot
                required property int index
                readonly property int normal: index + (block.origin ? 1 : 0)
                readonly property bool preview: block.selected && wall.selection === index
                readonly property rect box: block.cells[normal] ?? Qt.rect(0, 0, 0, 0)
                readonly property bool wanted: block.origin || block.x + box.x < world.cacheRight && block.x + box.x + box.width > world.cacheLeft && block.y + box.y < world.cacheBottom && block.y + box.y + box.height + wall.topInset + wall.controlsInset > world.cacheTop
                active: false
                onWantedChanged: {
                    if (!wanted) {
                        if (!active)
                            world.discard(slot);
                        active = false;
                    } else if (block.origin && !camera.moving)
                        active = true;
                    else
                        world.enqueue(slot);
                }
                Component.onDestruction: if (wanted && !active && world)
                    world.discard(slot)
                asynchronous: true
                readonly property PhotoWallTile poster: item as PhotoWallTile
                z: preview ? 4 : poster?.emphasized ? 3 : poster?.floating ? 2 : 0
                sourceComponent: PhotoWallTile {
                    id: tile
                    blockPosition: block.screenPosition
                    homeButton: navigation
                    readonly property var entry: block.entries[slot.index]
                    objectName: block.origin ? "photoWallTile-" + slot.index : "photoWallTile-" + block.column + "-" + block.row + "-" + slot.index
                    titleInset: wall.topInset
                    controlsInset: wall.controlsInset
                    contentHeight: mosaic.height
                    canvas: camera
                    destination: slot.box
                    animateLayout: wall.reflow
                    songTitle: entry?.title || qsTr("未知歌曲")
                    artist: entry?.artist || qsTr("未知歌手")
                    photo: entry?.photo || ""
                    cover: entry?.cover || ""
                    colors: wall.colors
                    interactive: !wall.wallpaper
                    enlarged: slot.preview
                    dimmed: (block.origin && wall.expanded && wall.selection < 0) || (block.selected && !enlarged)
                    function preview(): void {
                        wall.focusPoster(slot.index, true, block.column, block.row);
                    }
                    clickPlay: wall.playback.lyricAppearance.wallClickPlay
                    onClicked: {
                        if (clickPlay)
                            playRequested();
                        else if (enlarged)
                            wall.home();
                        else
                            preview();
                    }
                    onPlayRequested: {
                        block.dataBlock?.play(slot.index);
                        wall.home();
                    }
                    Loader {
                        // Keep the action reachable when the poster is clipped
                        // by the viewport, transport or lyric controls.
                        readonly property point corner: active ? camera.logical(camera.width, camera.height - wall.controlsInset) : Qt.point(0, 0)
                        readonly property real rightEdge: Math.min(tile.width, corner.x - tile.blockPosition.x - tile.x)
                        readonly property real bottomEdge: Math.min(tile.height - tile.footerHeight, corner.y - tile.blockPosition.y - tile.y)
                        readonly property real buttonY: (tile.blockPosition.y + tile.y + y - camera.height / 2) * camera.zoom + camera.height / 2
                        readonly property bool besideTools: active && wall.tools && buttonY < wall.tools.y + wall.tools.height && buttonY + height * camera.zoom > wall.tools.y
                        readonly property real safeRight: besideTools ? Math.min(rightEdge, camera.logical(wall.tools.x, 0).x - tile.blockPosition.x - tile.x) : rightEdge
                        x: Math.max(0, tile.enlarged ? Math.min((tile.width - width) / 2, safeRight - width) : safeRight - width - tile.inset)
                        y: Math.max(0, tile.enlarged ? Math.min((tile.height - height) / 2, bottomEdge - height) : bottomEdge - height - tile.inset)
                        active: tile.interactive && !tile.moving && !camera.navigating && (tile.enlarged || tile.showPlay)
                        sourceComponent: EchoIconButton {
                            objectName: tile.enlarged ? "photoWallPlay" : "photoWallHoverPlay"
                            colors: wall.colors
                            foreground: "white"
                            text: qsTr("播放选中的歌曲")
                            glyph: "play"
                            background: Rectangle {
                                radius: width / 2
                                color: Theme.withAlpha("black", .62)
                            }
                            onClicked: tile.playRequested()
                        }
                    }
                }
            }
        }
    }
    component WallButton: EchoIconButton {
        id: action
        z: 5
        colors: wall.colors
        foreground: "white"
        background: Rectangle {
            radius: width / 2
            color: Theme.withAlpha("black", action.hovered ? .74 : .46)
        }
    }
}
