pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

EchoUiGrid {
    id: body
    partRole: "layout.playback"
    partKey: "cover"
    required property PlaybackService playback
    required property ThemeColors colors
    required property PlaybackPageMotion pageMotion
    required property bool resourceActive
    required property real pageWidth
    required property real pageHeight
    required property real renderTime
    property real controlsTopReserve: 0
    property real overlayRightReserve: 0
    readonly property alias cover: albumCover
    readonly property alias coverSlot: pressure
    readonly property bool narrow: pageWidth <= PlaybackCoverLayout.narrowWidth
    readonly property bool classic: PlaybackCoverLayout.classic(pageWidth)
    // The selected skin survives a narrow-window or missing-artwork fallback.
    readonly property LyricSkinStyle lyricStyle: Theme.store.extensions.selectedSkin === "fullCover" ? playback.lyricAppearance.fullCoverStyle : playback.lyricAppearance
    property bool fullCover: false
    property bool pointerAllowed: true
    readonly property bool coverInteraction: playback && playback.lyricAppearance.coverInteraction && Theme.store.extensions.selectedSkin === "cover"
    readonly property bool centered: !fullCover && playback.hasTrack && playback.lyricState === "empty" && playback.lyrics.count === 0
    readonly property real lyricReserve: Math.max(96, controlsTopReserve + 16)
    readonly property bool shortBody: centered ? height < 260 : height - lyricReserve < 400
    readonly property real narrowCover: shortBody ? Math.max(48, Math.min(140, centered ? height - 12 : height - lyricReserve - 128)) : 160
    columns: narrow || centered ? 1 : 2
    columnSpacing: classic ? 0 : 32
    rowSpacing: shortBody ? 6 : 16
    EchoUiColumn {
        id: coverSide
        // The metadata always takes the same space, even before the title arrives.
        readonly property real metadataHeight: 24 + 33 + 6 + 21 + 24
        readonly property real artworkSize: {
            if (body.narrow)
                return body.narrowCover;
            const available = body.height - metadataHeight;
            if (body.classic)
                return Math.max(48, Math.min(available, PlaybackCoverLayout.artworkSize(body.pageWidth, body.pageHeight)));
            return Math.max(48, Math.min(available - 24, 380, Math.max(220, width * .8)));
        }
        readonly property real metadataWidth: body.classic ? artworkSize - 16 : 348
        visible: !body.fullCover
        Layout.alignment: Qt.AlignHCenter | Qt.AlignVCenter
        partRole: "layout.playback"
        partKey: "coverSide"
        objectName: "playbackPageCoverSide"
        Layout.minimumWidth: 0
        Layout.maximumWidth: Layout.preferredWidth
        Layout.preferredWidth: body.narrow ? body.width : body.classic ? body.width * PlaybackCoverLayout.coverRatio : Math.max(280, Math.min((body.width + 64) * 0.35, 420))
        Layout.preferredHeight: body.narrow ? body.shortBody ? body.narrowCover + 6 : 260 : -1
        Layout.fillHeight: !body.narrow
        spacing: 0
        Item {
            visible: !body.narrow && !body.classic
            Layout.fillHeight: true
        }
        CoverInteraction {
            id: pressure
            containmentMask: EchoRoundedHitMask {
                target: pressure
                radius: albumCover.cornerRadius
            }
            objectName: "playbackCoverInteraction"
            interactive: body.coverInteraction && body.pointerAllowed && body.resourceActive && !body.fullCover && !body.pageMotion.coverFlight && body.pageMotion.hostOpacity === 1
            // Lift the square by 11% of window height within the classic stage.
            // Short windows keep the metadata above the transport.
            Layout.topMargin: {
                if (body.narrow)
                    return body.shortBody ? 6 : 16;
                if (!body.classic)
                    return 24;
                const stageHeight = body.pageHeight - PlaybackCoverLayout.topInset - 80;
                const preferred = (stageHeight - coverSide.artworkSize) / 2 - body.pageHeight * .11;
                return Math.max(0, Math.min(preferred, body.height - coverSide.artworkSize - coverSide.metadataHeight));
            }
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: coverSide.artworkSize
            Layout.preferredHeight: Layout.preferredWidth
            Item {
                id: coverSurface
                anchors.fill: parent
                opacity: body.pageMotion.hostOpacity
                transform: Matrix4x4 {
                    matrix: pressure.surfaceMatrix
                }
                PlaybackAlbumCover {
                    id: albumCover
                    objectName: "playbackPageCover"
                    anchors.fill: parent
                    allowVideo: Theme.store.extensions.selectedSkin !== "fullCover"
                    fixedDecodeSize: PlaybackCoverLayout.pageCoverPixels
                    artworkOpacity: body.pageMotion.coverFlight ? 0 : 1
                    playback: body.playback
                    colors: body.colors
                    placeholderColor: body.colors.mutedSurface
                    resourceActive: body.resourceActive && !body.fullCover
                    // Reuse the decoded bar image while the larger artwork is
                    // in flight. The preview belongs only to this page entry.
                    onSourceChanged: preview.active = false
                    onStatusChanged: if (status === Image.Error)
                        preview.active = false
                    onResourceActiveChanged: if (!resourceActive)
                        preview.active = false
                    Loader {
                        id: preview
                        anchors.fill: parent
                        active: false
                        visible: !body.pageMotion.coverFlight && !(albumCover.videoSurface as Item)?.visible
                        opacity: albumCover.hasArtwork ? 1 - albumCover.revealOpacity : 1
                        property url artwork
                        property size pixels
                        Connections {
                            target: body.pageMotion
                            function onPreviewAvailable(artwork: url, pixels: size): void {
                                preview.artwork = artwork;
                                preview.pixels = pixels;
                                preview.active = true;
                            }
                        }
                        sourceComponent: EchoRoundedImage {
                            objectName: "playbackCoverPreview"
                            image: cached
                            cornerRadius: albumCover.cornerRadius
                            Image {
                                id: cached
                                visible: false
                                asynchronous: true
                                source: preview.artwork
                                sourceSize: preview.pixels
                                fillMode: Image.PreserveAspectCrop
                            }
                            // Let Image.Ready start any reveal before retiring.
                            Timer {
                                interval: 0
                                running: albumCover.status === Image.Ready && albumCover.revealOpacity === 1
                                onTriggered: preview.active = false
                            }
                        }
                    }
                }
                // Keep a single material through the flight and landing. The
                // flight scales the completed square, never its texture budget.
                Loader {
                    id: glassOwner
                    z: 1
                    readonly property Item video: (albumCover.videoSurface as Item)?.visible ? albumCover.videoSurface as Item : null
                    readonly property bool flying: body.pageMotion.coverFlight
                    parent: flying && body.pageMotion.flightSurface ? body.pageMotion.flightSurface : coverSurface
                    anchors.fill: parent
                    active: body.coverInteraction && pressure.glassSupported && albumCover.resourceActive && (video !== null || albumCover.status === Image.Ready) && (!flying || !body.pageMotion.snapshotPlaceholder)
                    opacity: flying ? body.pageMotion.cornerBlend : albumCover.artworkOpacity
                    sourceComponent: CoverGlass {
                        slot: pressure
                        artwork: albumCover.transitionArtwork as Image
                        video: glassOwner.video
                        cornerRadius: albumCover.cornerRadius
                        pose: pressure.pose
                        glare: pressure.glare
                    }
                }
                EchoSurfaceShadow {
                    objectName: "playbackCoverShadow"
                    // One shadow follows the flight and remains in place
                    // on landing, without appearing as a new final layer.
                    x: body.pageMotion.coverFlight ? body.pageMotion.currentRect.x - body.pageMotion.largeRect.x : 0
                    y: body.pageMotion.coverFlight ? body.pageMotion.currentRect.y - body.pageMotion.largeRect.y : 0
                    width: parent.width
                    height: parent.height
                    surface: parent
                    z: -1
                    opacity: body.pageMotion.coverFlight ? body.pageMotion.cornerBlend : 1
                    radius: body.pageMotion.coverFlight ? body.pageMotion.smallRadius + (Theme.mediaRadius - body.pageMotion.smallRadius) * body.pageMotion.cornerBlend : Theme.mediaRadius
                    blur: 64 - 32 * Math.min(1, pressure.pressure)
                    offset: Qt.vector2d(0, 24 - 12 * Math.min(1, pressure.pressure))
                    color: Qt.rgba(0, 0, 0, 0.3 - 0.06 * Math.min(1, pressure.pressure))
                    transform: Scale {
                        xScale: body.pageMotion.coverFlight ? body.pageMotion.currentRect.width / Math.max(1, body.pageMotion.largeRect.width) : 1
                        yScale: body.pageMotion.coverFlight ? body.pageMotion.currentRect.height / Math.max(1, body.pageMotion.largeRect.height) : 1
                    }
                }
            }
        }
        EchoTextTagRow {
            objectName: "playbackPageTitle"
            visible: !body.narrow || !body.shortBody
            // Single-line metadata keeps its final line box even when
            // empty text has no Flow width during the first layout.
            Layout.preferredHeight: lineHeight
            opacity: body.pageMotion.hostOpacity * body.pageMotion.contentOpacity
            transform: Translate {
                y: body.pageMotion.contentOffset
            }
            fillTextWidth: true
            Layout.topMargin: 24
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.maximumWidth: coverSide.metadataWidth
            Layout.alignment: Qt.AlignHCenter
            text: body.playback.title
            horizontalAlignment: body.classic && !body.centered ? Text.AlignLeft : Text.AlignHCenter
            color: body.colors.text
            lineHeight: 33
            font: Theme.font(22, Theme.boldWeight)
        }
        EchoTextTagRow {
            objectName: "playbackPageArtist"
            visible: !body.narrow || !body.shortBody
            Layout.preferredHeight: lineHeight
            opacity: body.pageMotion.hostOpacity * body.pageMotion.contentOpacity
            transform: Translate {
                y: body.pageMotion.contentOffset
            }
            fillTextWidth: true
            Layout.topMargin: 6
            Layout.bottomMargin: body.narrow ? 0 : 24
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.maximumWidth: coverSide.metadataWidth
            Layout.alignment: Qt.AlignHCenter
            text: body.playback.artist
            horizontalAlignment: body.classic && !body.centered ? Text.AlignLeft : Text.AlignHCenter
            color: body.colors.secondaryText
            lineHeight: 21
            font: Theme.font(14, Theme.mediumWeight)
        }
        Item {
            visible: !body.narrow
            Layout.fillHeight: true
        }
    }
    Item {
        visible: body.fullCover
        Layout.preferredWidth: body.width * .46
        Layout.fillHeight: true
    }
    Item {
        id: lyricSide
        visible: !body.centered
        Layout.rightMargin: body.classic ? PlaybackCoverLayout.toolsInset : 0
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumWidth: 0
        Layout.minimumHeight: 0
        readonly property real textInset: Math.max(12, body.pageHeight * .045, body.pageWidth * .0225) * body.lyricStyle.fontScale
        EchoUiColumn {
            id: heading
            partRole: "layout.playback"
            partKey: "fullCoverHeading"
            visible: body.fullCover
            anchors.left: parent.left
            anchors.leftMargin: parent.textInset
            anchors.right: parent.right
            anchors.rightMargin: body.overlayRightReserve
            spacing: 4
            opacity: body.pageMotion.hostOpacity * body.pageMotion.contentOpacity
            EchoTextTagRow {
                objectName: "fullCoverTitle"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: lineHeight
                fillTextWidth: true
                text: body.playback.title
                color: body.colors.text
                lineHeight: 38
                font: Theme.font(28, Theme.boldWeight)
            }
            EchoTextTagRow {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: lineHeight
                fillTextWidth: true
                text: body.playback.artist
                color: body.colors.secondaryText
                lineHeight: 24
                font: Theme.font(16, Theme.mediumWeight)
            }
        }
        Loader {
            anchors.fill: parent
            anchors.topMargin: body.fullCover ? heading.height + 24 : 0
            // Keep the lower page clear without letting the reserve
            // alter the GridLayout row or the cover's geometry.
            anchors.bottomMargin: body.lyricReserve
            opacity: body.pageMotion.hostOpacity * body.pageMotion.contentOpacity
            transform: Translate {
                y: body.pageMotion.contentOffset
            }
            // Destroy the native delegate pool on close/minimize.
            active: body.resourceActive && !body.centered
            sourceComponent: PlaybackLyricViewport {
                objectName: "playbackLyricViewport"
                scaleDuringResize: true
                skinStyle: body.lyricStyle
                edgeFade: body.fullCover ? 36 : 0
                fontSize: body.fullCover ? lyricSide.textInset : defaultFontSize
                playback: body.playback
                colors: body.colors
                renderTime: body.renderTime
                resourceActive: body.resourceActive
                pageWidth: body.pageWidth
                pageHeight: body.pageHeight
                overlayRightReserve: body.classic ? Math.max(0, body.overlayRightReserve - PlaybackCoverLayout.toolsInset) : body.overlayRightReserve
            }
        }
    }
}
