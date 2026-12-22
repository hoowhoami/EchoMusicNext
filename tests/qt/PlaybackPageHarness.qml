pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Playback
import EchoMusic.Shell

ApplicationWindow {
    id: window
    width: 1200
    height: 800
    visible: true
    required property PlaybackService playback
    required property ShellController controller
    required property RouteController router
    property real surfaceScale: 1
    readonly property real uiScale: surfaceScale
    readonly property alias page: playbackPage
    property bool ordinaryBar: false
    Loader {
        id: ordinary
        active: window.ordinaryBar
        width: window.width / window.uiScale
        anchors.bottom: parent.bottom
        scale: window.uiScale
        transformOrigin: Item.BottomLeft
        sourceComponent: PlayerBar {
            controller: window.controller
            router: window.router
            uiScale: window.uiScale
        }
    }
    readonly property PlayerBar currentBar: (ordinaryBar ? ordinary.item : playbackPage.controlsItem) as PlayerBar
    EchoPopupLoader {
        id: abOwner
        hostItem: window.contentItem
        sourceComponent: PlaybackAbLoopPopup {
            playback: window.playback
            uiScale: window.uiScale
            anchorItem: window.currentBar?.lastActionAnchor ?? null
            closePolicy: Popup.CloseOnEscape | (anchorItem instanceof ShellActionButton ? Popup.CloseOnPressOutsideParent : Popup.CloseOnPressOutside)
        }
    }
    EchoCover {
        id: smallCover
        objectName: "transitionSourceCover"
        x: 24
        y: window.height - 80
        width: 56
        height: 56
        fixedDecodeSize: PlaybackCoverLayout.barCoverPixels
        source: window.playback.cover
        opacity: playbackPage.coverMoving ? 0 : 1
    }
    PlaybackPage {
        id: playbackPage
        controlsTopReserve: (playbackPage.controlsItem as PlayerBar)?.aboveControlsHeight ?? 0
        sourceCover: smallCover
        playback: window.playback
        uiScale: window.surfaceScale
        controlsComponent: Component {
            PlayerBar {
                controller: window.controller
                router: window.router
                lyricStyle: true
                uiScale: window.surfaceScale
                colors: playbackPage.colors
            }
        }
    }
    EchoPopupLoader {
        id: volumeOwner
        hostItem: window.contentItem
        sourceComponent: PlaybackOptionsPopup {
            playback: window.playback
            uiScale: window.uiScale
            anchorItem: (playbackPage.controlsItem as PlayerBar)?.lastActionAnchor ?? null
        }
    }
    EchoPopupLoader {
        id: effectOwner
        hostItem: window.contentItem
        sourceComponent: PlaybackEffectPopup {
            playback: window.playback
            uiScale: window.uiScale
            anchorItem: (playbackPage.controlsItem as PlayerBar)?.lastActionAnchor ?? null
            closePolicy: Popup.CloseOnEscape | (anchorItem instanceof ShellActionButton ? Popup.CloseOnPressOutsideParent : Popup.CloseOnPressOutside)
        }
    }
    EchoPopupLoader {
        id: accompanimentOwner
        hostItem: window.contentItem
        sourceComponent: PlaybackAccompanimentPopup {
            playback: window.playback
            uiScale: window.uiScale
            anchorItem: (playbackPage.controlsItem as PlayerBar)?.lastActionAnchor ?? null
            closePolicy: Popup.CloseOnEscape | (anchorItem instanceof ShellActionButton ? Popup.CloseOnPressOutsideParent : Popup.CloseOnPressOutside)
        }
    }
    Connections {
        target: window.controller
        function onPlaybackPopupRequested(kind) {
            if (kind === "lyric-skins")
                playbackPage.openSkins();
            else if (kind === "ab-loop")
                abOwner.toggle();
            else if (kind === "accompaniment")
                accompanimentOwner.toggle();
            else if (kind === "volume")
                volumeOwner.toggle();
            else if (kind === "effect")
                effectOwner.toggle();
        }
    }
    Component.onCompleted: if (!ordinaryBar)
        playbackPage.open()
}
