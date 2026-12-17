pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Shell
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Music

// DiscoveryService owns the recommendation catalog and initial fetch.
// PlaybackService owns the shared discovery queue; this page presents and navigates it.
RoutePage {
    id: page
    objectName: "discoverFlowPage"
    required property DiscoveryService service
    readonly property SongCatalogModel collection: service.discoverFlow
    readonly property SongCatalogActions actions: service.actions(page.collection)
    // Named partState, not state: Item already owns the state-machine property.
    readonly property int partState: service.states[DiscoveryService.DiscoverFlow]
    readonly property bool loading: (page.partState === DiscoveryService.Loading || page.partState === DiscoveryService.Idle) && page.collection.count === 0
    readonly property bool loadingMore: page.partState === DiscoveryService.Loading && page.collection.count > 0 && !page.refreshPending
    readonly property string errorMessage: page.partState === DiscoveryService.Error ? service.errors[DiscoveryService.DiscoverFlow] : ""
    readonly property int activeIndex: Math.max(0, Math.min(m_activeIndex, Math.max(0, page.collection.count - 1)))
    // item() is a snapshot. A cold row already has its playback identity,
    // but its display roles arrive later through dataChanged, without a count change.
    property int presentationRevision: 0
    readonly property var currentItem: page.presentationRevision >= 0 && page.collection.count > 0 ? page.collection.item(page.activeIndex) : null
    // Keep the outgoing cover until the row resolves. A ready row without
    // artwork must still clear it, as must retiring the page.
    property string artworkUrl: ""
    function syncArtwork(): void {
        const item = page.currentItem;
        if (!page.resourcesActive || !item)
            page.artworkUrl = "";
        else if (item.presentationReady)
            page.artworkUrl = String(item.coverUrl || "");
    }
    onCurrentItemChanged: syncArtwork()
    onResourcesActiveChanged: syncArtwork()
    readonly property var qualityTags: page.currentItem && page.currentItem.qualityTags ? page.currentItem.qualityTags : []
    readonly property string progressLabel: page.collection.count > 0 ? (page.activeIndex + 1) + " / " + page.collection.count : "0 / 0"
    readonly property string currentId: page.currentItem ? String(page.currentItem.resourceId || "") : ""
    readonly property bool isCurrentTrack: page.service.discoverFlowActive && page.currentId.length > 0 && page.service.playback.trackId === page.currentId
    readonly property bool isCurrentPlaying: page.isCurrentTrack && page.service.playback.playing
    // favoriteRevision is read so the binding re-evaluates after a favorite
    // write (same pattern as CatalogSongList); isFavorite alone is an invokable.
    readonly property bool favorite: page.actions.favoriteRevision >= 0 && page.currentId.length > 0 && page.actions.isFavorite(page.currentId)
    readonly property bool canGoPrev: page.activeIndex > 0
    readonly property bool canGoNext: page.collection.count === 0 || page.activeIndex < page.collection.count - 1 || !page.loadingMore
    readonly property bool narrow: page.width <= 600
    readonly property bool short: page.height <= 420
    readonly property bool resourcesActive: page.pageActive && page.visible && page.Window.window !== null && page.Window.window.visible && page.Window.window.visibility !== Window.Minimized
    readonly property int presentationRow: page.resourcesActive && page.collection.count > 0 ? page.activeIndex : -1
    function syncPresentation(): void {
        page.collection.setPresentationWindow(page, page.presentationRow, page.presentationRow);
    }
    onPresentationRowChanged: syncPresentation()
    Component.onDestruction: if (page.collection)
        page.collection.clearPresentationWindow(page)
    clip: true
    // Follow the shared queue until an explicit refresh. A fresh preview list
    // must not be replaced by the still-playing previous track.
    property bool followActiveQueue: page.service.followDiscoverQueue
    property int m_activeIndex: 0
    EchoPageState.properties: ["m_activeIndex"]
    Component.onCompleted: {
        EchoPageState.restore();
        // Playback may have advanced while this view did not exist.
        if (page.service.followDiscoverQueue && page.service.discoverFlowActive) {
            const index = page.collection.indexOf(page.service.playback.trackId);
            if (index >= 0)
                page.m_activeIndex = index;
        }
        page.syncPresentation();
    }
    property bool actionBusy: false
    property bool playbackBusy: false
    property bool refreshPending: false
    property string busyTarget: ""
    property real lastWheelAt: -1
    // Bounded bottom-preload bookkeeping: advance only when rows actually grow.
    property int appendTarget: -1
    focus: page.pageActive
    activeFocusOnTab: false

    function goPrev(): void {
        page.appendTarget = -1;
        if (!page.canGoPrev)
            return;
        page.m_activeIndex -= 1;
        page.startCurrentPlayback();
    }
    function goNext(): void {
        if (page.activeIndex < page.collection.count - 1) {
            page.m_activeIndex += 1;
            page.startCurrentPlayback();
            return;
        }
        if (page.loadingMore)
            return;
        // At the last row, append a batch before advancing.
        page.appendTarget = page.collection.count;
        page.service.loadDiscoverFlow(true);
    }
    function startCurrentPlayback(): void {
        const item = page.currentItem;
        if (!item)
            return;
        if (item.catalogPlayable === false) {
            page.service.notify(qsTr("当前歌曲暂不可播放"), 2);
            return;
        }
        page.followActiveQueue = true;
        page.busyTarget = String(item.resourceId);
        page.playbackBusy = true;
        page.service.playDiscover(String(item.resourceId));
    }
    function playCurrent(): void {
        if (page.isCurrentTrack) {
            page.service.playback.toggle();
            return;
        }
        page.startCurrentPlayback();
    }
    function toggleFavorite(): void {
        if (!page.currentId.length || page.actionBusy)
            return;
        page.actionBusy = true;
        page.actions.toggleFavorite(page.currentId);
        page.actionBusy = false;
    }
    function refresh(): void {
        page.prepareSourceChange();
        page.service.loadDiscoverFlow(false);
    }
    function prepareSourceChange(): void {
        page.refreshPending = true;
        page.followActiveQueue = false;
        page.m_activeIndex = 0;
        page.appendTarget = -1;
    }

    onPageActiveChanged: page.followActiveQueue = page.service.followDiscoverQueue
    onPartStateChanged: {
        if (page.partState !== DiscoveryService.Loading)
            page.refreshPending = false;
    }
    // Clear the busy flag once playback either resolves to this row or fails.
    Connections {
        target: page.service.playback
        function onChanged(): void {
            if (page.playbackBusy && ((!page.service.playback.loading && page.service.playback.trackId === page.busyTarget) || page.service.playback.errorMessage.length > 0 || !page.service.discoverFlowActive)) {
                page.playbackBusy = false;
                page.busyTarget = "";
            }
            // Follow player-originated track changes without another request.
            if (!page.followActiveQueue || !page.service.discoverFlowActive)
                return;
            const index = page.collection.indexOf(page.service.playback.trackId);
            if (index >= 0 && index !== page.m_activeIndex)
                page.m_activeIndex = index;
        }
    }
    function finishAppend(): void {
        if (page.appendTarget < 0 || page.loadingMore)
            return;
        const target = page.appendTarget;
        page.appendTarget = -1;
        if (page.collection.count > target && page.activeIndex < page.collection.count - 1) {
            page.m_activeIndex += 1;
            page.startCurrentPlayback();
        }
    }
    // Reveal/advance exactly when a bottom preload actually added rows.
    Connections {
        target: page.collection
        function onDataChanged(topLeft, bottomRight) {
            if (topLeft.row <= page.presentationRow && page.presentationRow <= bottomRight.row)
                ++page.presentationRevision;
        }
        function onChanged(): void {
            page.followActiveQueue = page.service.followDiscoverQueue;
            page.finishAppend();
        }
    }
    Connections {
        target: page.service
        function onChanged(): void {
            if (page.service.listenMode === "classic")
                sceneOwner.close();
            page.finishAppend();
            if (page.followActiveQueue && page.service.followDiscoverQueue && page.service.discoverFlowActive) {
                const index = page.collection.indexOf(page.service.playback.trackId);
                if (index >= 0)
                    page.m_activeIndex = index;
            }
        }
    }

    // Shared route entrance; the info component owns its row out-in transition.
    EchoEnter {
        id: infoEnter
        target: info
        active: page.pageActive
    }

    DiscoverFlowBackdrop {
        id: backdrop
        objectName: "discoverFlowBackdrop"
        anchors.fill: parent
        source: page.artworkUrl
        materialOpacity: 1 - Theme.store.transparency / 100
        resourceActive: page.resourcesActive && materialOpacity > 0
    }

    // Only shade the bottom 300 logical pixels; the cover remains visible.
    Rectangle {
        objectName: "discoverFlowScrim"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: backdrop.scrim.x
        opacity: backdrop.materialOpacity
        bottomLeftRadius: Theme.shellRadius
        bottomRightRadius: Theme.shellRadius
        visible: page.currentItem !== null
        gradient: Gradient {
            GradientStop {
                position: 0
                color: Theme.withAlpha(Theme.main, 0)
            }
            GradientStop {
                position: 0.6
                color: Theme.withAlpha(Theme.main, backdrop.scrim.y)
            }
            GradientStop {
                position: 1
                color: Theme.withAlpha(Theme.main, backdrop.scrim.z)
            }
        }
    }

    // The shared titlebar owns normal page refresh.
    Item {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.topMargin: page.narrow ? 16 : 20
        anchors.leftMargin: page.narrow ? 18 : Theme.pageHorizontalInset
        anchors.rightMargin: page.narrow ? 18 : Theme.pageHorizontalInset
        height: 36
        RowLayout {
            anchors.fill: parent
            spacing: 12
            Text {
                objectName: "discoverFlowHeading"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                elide: Text.ElideRight
                text: qsTr("概念免费听")
                height: 25.2
                verticalAlignment: Text.AlignVCenter
                color: Theme.text
                font: Theme.font(18, Theme.boldWeight)
            }
            EchoFilterButton {
                objectName: "freeListenScenePickerButton"
                visible: page.service.listenMode === "standard"
                text: page.service.sceneLabel
                expanded: sceneOwner.item?.visible ?? false
                onClicked: sceneOwner.open()
            }
            EchoSelect {
                id: modeSelect
                objectName: "freeListenModeSelect"
                Layout.preferredWidth: 128
                value: page.service.listenMode
                options: [
                    {
                        label: qsTr("标准模式"),
                        value: "standard"
                    },
                    {
                        label: qsTr("经典模式"),
                        value: "classic"
                    }
                ]
                onValueEdited: nextValue => {
                    if (nextValue === page.service.listenMode)
                        return;
                    page.prepareSourceChange();
                    page.service.selectListenMode(String(nextValue));
                }
            }
        }
    }
    EchoPopupLoader {
        id: sceneOwner
        hostItem: page
        sourceComponent: EchoOptionPicker {
            objectName: "freeListenScenePicker"
            heading: qsTr("选择场景")
            preferredWidth: 500
            uiScale: page.settings.uiScale
            groups: [
                {
                    label: qsTr("场景"),
                    options: page.service.scenes.map(scene => ({
                                id: scene.id,
                                label: scene.name
                            }))
                }
            ]
            selectedId: page.service.sceneId
            onChosen: id => {
                if (id === page.service.sceneId) {
                    page.service.selectScene(id);
                    return;
                }
                page.prepareSourceChange();
                page.service.selectScene(id);
            }
        }
    }

    // Stage: info column + fixed action column.
    RowLayout {
        objectName: "discoverFlowStage"
        visible: page.currentItem !== null
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.topMargin: page.short ? 68 : page.narrow ? 76 : 88
        anchors.leftMargin: page.narrow ? 18 : Theme.pageHorizontalInset
        anchors.rightMargin: page.narrow ? 18 : Theme.pageHorizontalInset
        anchors.bottomMargin: page.short ? 28 : page.narrow ? 32 : 40
        spacing: page.narrow ? 20 : 32

        Item {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            DiscoverFlowInfo {
                id: info
                objectName: "discoverFlowInfo"
                width: Math.min(680, parent.width)
                height: parent.height
                anchors.bottom: parent.bottom
                item: page.currentItem
                qualityTags: page.qualityTags
                progressLabel: page.progressLabel
                narrow: page.narrow
                shortPage: page.short
                resourceActive: page.resourcesActive
            }
        }

        Item {
            Layout.preferredWidth: 52
            Layout.preferredHeight: actionColumn.implicitHeight
            Layout.alignment: Qt.AlignBottom
            ColumnLayout {
                id: actionColumn
                objectName: "discoverFlowActions"
                width: parent.width
                height: implicitHeight
                spacing: page.short ? 6 : 12
                EchoIconButton {
                    objectName: "discoverFlowPrev"
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: 36
                    implicitHeight: 36
                    padding: 7
                    hoverBackground: false
                    glyph: "chevron-up"
                    text: qsTr("上一首")
                    foreground: hoverHighlighted || visualFocus ? Theme.text : Theme.withAlpha(Theme.text, 0.8)
                    enabled: page.canGoPrev
                    onClicked: page.goPrev()
                }
                EchoIconButton {
                    objectName: "discoverFlowFavorite"
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: 36
                    implicitHeight: 36
                    padding: 7
                    hoverBackground: false
                    glyph: page.favorite ? "heart-filled" : "heart"
                    text: page.favorite ? qsTr("取消收藏") : qsTr("收藏")
                    tooltipText: text
                    foreground: page.favorite ? Theme.colors.danger : hoverHighlighted || visualFocus ? Theme.text : Theme.withAlpha(Theme.text, 0.8)
                    enabled: page.currentId.length > 0 && !page.actionBusy
                    onClicked: page.toggleFavorite()
                }
                EchoIconButton {
                    id: flowPlayButton
                    objectName: "discoverFlowPlay"
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: 52
                    implicitHeight: 52
                    padding: 13
                    hoverBackground: false
                    animatePlayPause: !page.playbackBusy
                    playbackAction: true
                    glyph: page.playbackBusy ? "" : page.isCurrentPlaying ? "pause" : "play"
                    text: page.isCurrentPlaying ? qsTr("暂停") : qsTr("播放")
                    foreground: Theme.text
                    enabled: page.currentItem !== null && !page.playbackBusy
                    onClicked: page.playCurrent()
                    EchoSpinner {
                        name: "loader-2"
                        rotationDuration: 900
                        anchors.centerIn: parent
                        implicitWidth: 26
                        implicitHeight: 26
                        visible: page.playbackBusy
                        opacity: flowPlayButton.enabled ? 1 : flowPlayButton.disabledOpacity
                        resourceActive: page.resourcesActive && page.playbackBusy
                        color: Theme.text
                    }
                }
                EchoIconButton {
                    objectName: "discoverFlowNext"
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: 36
                    implicitHeight: 36
                    padding: 7
                    hoverBackground: false
                    glyph: "chevron-down"
                    text: qsTr("下一首")
                    foreground: hoverHighlighted || visualFocus ? Theme.text : Theme.withAlpha(Theme.text, 0.8)
                    enabled: page.canGoNext
                    onClicked: page.goNext()
                }
            }
            Item {
                anchors.top: actionColumn.bottom
                anchors.topMargin: 6
                anchors.horizontalCenter: actionColumn.horizontalCenter
                width: 20
                height: 20
                EchoSpinner {
                    name: "loader-2"
                    rotationDuration: 900
                    anchors.centerIn: parent
                    implicitWidth: 16
                    implicitHeight: 16
                    visible: page.loadingMore
                    resourceActive: page.resourcesActive && page.loadingMore
                    color: Theme.withAlpha(Theme.text, 0.8)
                }
            }
        }
    }

    // Loading state (initial fetch).
    RowLayout {
        objectName: "discoverFlowLoading"
        anchors.centerIn: parent
        visible: page.loading
        spacing: 12
        EchoSpinner {
            name: "loader-2"
            rotationDuration: 900
            Layout.alignment: Qt.AlignHCenter
            implicitWidth: 24
            implicitHeight: 24
            resourceActive: page.loading && page.resourcesActive
        }
        Text {
            text: qsTr("正在获取推荐")
            color: Theme.secondaryText
            font: Theme.font(14, Theme.regularWeight)
        }
    }

    // Show the error state only when no content is available.
    ColumnLayout {
        objectName: "discoverFlowError"
        anchors.centerIn: parent
        width: Math.min(420, Math.max(0, parent.width - Theme.pageHorizontalInset * 2))
        visible: page.errorMessage.length > 0 && page.collection.count === 0
        spacing: 0
        EchoIcon {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: 34
            Layout.preferredHeight: 34
            name: "music"
            color: Theme.iconSecondary
        }
        Text {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 14
            text: qsTr("暂时无法加载推荐歌曲")
            color: Theme.text
            font: Theme.font(14, Theme.semiboldWeight)
        }
        Text {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 6
            Layout.fillWidth: true
            text: qsTr("内容还没能加载出来，请稍后重试。")
            color: Theme.secondaryText
            font: Theme.font(12, Theme.regularWeight)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
        }
        EchoSoftButton {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: 20
            text: qsTr("重新加载")
            glyph: "refresh"
            onClicked: page.refresh()
        }
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Down || event.key === Qt.Key_PageDown) {
            event.accepted = true;
            page.goNext();
        } else if (event.key === Qt.Key_Up || event.key === Qt.Key_PageUp) {
            event.accepted = true;
            page.goPrev();
        }
    }
    WheelHandler {
        onWheel: event => {
            if (Math.abs(event.angleDelta.y) < 24)
                return;
            const now = Date.now();
            // Throttle wheel navigation to one step per 420ms.
            if (page.lastWheelAt >= 0 && now - page.lastWheelAt < 420)
                return;
            page.lastWheelAt = now;
            if (event.angleDelta.y < 0)
                page.goNext();
            else
                page.goPrev();
        }
    }
}
