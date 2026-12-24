pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Theme

// A page viewport, not another scrolling view. ListView/GridView keep their
// own viewport, delegate pool and attached scrollbar connection.
EchoWheelForwarder {
    id: page
    default property alias contentData: contentSurface.data
    property string publicScrollKey: objectName.length > 0 ? objectName : "page-scroll"
    // The Loader's independent route scope survives destruction of this view.
    readonly property string savedScrollKey: "scroll:" + publicScrollKey
    // Optional view-specific stable-row anchor. Controls never reads a business
    // model: the view supplies/consumes only an ID and a local pixel offset.
    property var capturedAnchor: ({})
    property bool anchorRestored: false
    signal captureAnchorRequested
    signal restoreAnchorRequested(var anchor)
    function waitForPresentation(): void {
        if (state.completed && state.hasPositionSnapshot && state.recovering && pageActive && !state.suspended && !state.waitingPresentation) {
            if (state.presentation)
                state.waitingPresentation = state.presentation.waitFor(page);
        }
    }
    function releasePresentation(): void {
        if (state.waitingPresentation && state.presentation)
            state.presentation.release(page);
        state.waitingPresentation = false;
    }
    function loadPositionSnapshot(): void {
        const saved = EchoPageState.load(savedScrollKey);
        state.hasPositionSnapshot = saved.group !== undefined && saved.independent !== undefined;
        if (state.hasPositionSnapshot) {
            state.groupOffset = saved.group;
            state.independentOffset = saved.independent;
            state.pendingAnchor = saved.anchor || null;
            state.recovering = true;
            state.restoringView = true;
        }
    }
    EchoUiPart {
        target: page
        role: "scroll.container"
        key: page.publicScrollKey
        active: page.viewportActive && page.scrollView !== null
        actions: ["scrollTo", "scrollBy", "top", "bottom"]
        state: observed ? ({
                position: page.scrollTop,
                minimum: 0,
                maximum: page.scrollView ? Math.max(0, page.lastY(page.scrollView) - page.firstY(page.scrollView)) : 0,
                viewportHeight: page.height,
                contentHeight: page.scrollView ? page.scrollView.contentHeight : 0,
                moving: page.scrollView ? page.scrollView.moving : false,
                atTop: page.scrollView ? page.scrollView.atYBeginning : true,
                atBottom: page.scrollView ? page.scrollView.atYEnd : true
            }) : ({})
        onActionRequested: (action, args) => {
            if (action === "scrollTo")
                page.scrollTo(args.position);
            else if (action === "scrollBy")
                page.scrollBy(args.position);
            else if (action === "top")
                page.scrollTo(0);
            else if (action === "bottom" && page.scrollView)
                page.scrollTo(page.lastY(page.scrollView) - page.firstY(page.scrollView));
        }
    }
    property Flickable scrollView: null
    property bool pageActive: true
    // A covering playback page hides the route without changing its lifetime.
    // Hidden views may detach their models and report temporary empty extents.
    readonly property bool viewportActive: pageActive && visible
    // Asynchronous table extents opt out of clamping until their first measured
    // body is available. Extent readiness resumes the existing owned restore.
    // A data source may regenerate its disposable records while the route
    // stays mounted. Keep the last value/row anchor through transient extents.
    property bool dataRecovering: false
    onDataRecoveringChanged: {
        if (dataRecovering) {
            state.pendingAnchor = null;
            capturedAnchor = ({});
            captureAnchorRequested();
            state.pendingAnchor = capturedAnchor;
            state.recovering = true;
            state.restoringView = true;
        } else {
            scheduleRestore();
        }
    }
    property bool extentReady: true
    onExtentReadyChanged: if (extentReady)
        scheduleRestore()
    // Extend delegate painting only for the active route’s glass surfaces.
    // Do not enlarge the viewport or change its scroll range and hit area.
    readonly property real playerUnderlap: Theme.store.liquidGlass && viewportActive && state.route !== null && scrollView !== null && scrollView.visible && Theme.store.transparency === 0 && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized && GraphicsInfo.shaderType === GraphicsInfo.RhiShader && GraphicsInfo.api !== GraphicsInfo.Null ? Theme.playerExtent : 0
    property bool hideScrollbar: false
    function returnToTop(): void {
        backToTop.returnToTop();
    }
    property bool hideBackToTop: false
    property real backToTopThreshold: 300
    // Views in this group represent alternate presentations of the same page.
    // Other views (e.g. loading/discovery) retain their independent positions.
    property list<Flickable> coordinatedViews: []
    // Additional presentations to reset together (loading/discovery). They do
    // not participate in the results group's shared scrolling offset.
    property list<Flickable> resetViews: []
    property list<EchoPageStickyHeader> stickyHeaders: []
    readonly property alias stickyLayer: stickySurface
    readonly property alias flowHeaderLayer: flowHeaderSurface
    readonly property alias scrollbarLayer: scrollbarSurface
    readonly property real scrollTop: scrollView ? viewOffset(scrollView) : 0
    readonly property real occlusionHeight: {
        let bottom = 0;
        for (const header of stickyHeaders)
            if (header.visible)
                bottom = Math.max(bottom, header.y + header.height);
        return Math.max(0, Math.min(height, bottom));
    }
    // Scrolling header content belongs below the pinned headers as well.
    // Transparent theme materials cannot hide it with an opaque background.
    readonly property real pinnedOcclusionHeight: {
        let bottom = 0;
        for (const header of stickyHeaders)
            // A later sticky toolbar must not clip preceding normal-flow
            // headings before that toolbar has reached its pinned position.
            if (header.visible && header.sticky && header.y <= header.stickyTop)
                bottom = Math.max(bottom, header.y + header.height);
        return Math.max(0, Math.min(height, bottom));
    }
    signal scrolled
    signal positionCommitted
    clip: true
    wheelView: scrollView
    forwardOutsideViewOnly: true
    forwardingEnabled: viewportActive
    Binding {
        target: page.scrollView ? page.scrollView.EchoWheelScroll : null
        property: "enabled"
        value: page.viewportActive
    }
    Binding {
        target: page.scrollView ? page.scrollView.EchoWheelScroll : null
        property: "motionEnabled"
        value: Theme.store.motionEnabled
    }

    function firstY(view: Flickable): real {
        return view.originY - view.topMargin;
    }
    function viewOffset(view: Flickable): real {
        return Math.max(0, view.contentY - firstY(view));
    }
    function isCoordinated(view: Flickable): bool {
        return coordinatedViews.indexOf(view) >= 0;
    }
    function lastY(view: Flickable): real {
        return Math.max(firstY(view), view.originY + view.contentHeight - view.height + view.bottomMargin);
    }
    function capturePosition() {
        // Child models can reset during an ancestor hide before the derived
        // viewportActive binding is notified. Read effective visibility here.
        if (!state.completed || (state.presentation && !state.presentation.loaded) || state.recovering || !pageActive || !visible || dataRecovering || !extentReady || state.adjusting || state.restoringView || !scrollView || state.boundView !== scrollView)
            return;
        // Signal handlers can run before the derived scrollTop binding updates.
        // Read the source properties to avoid caching the preceding frame.
        if (isCoordinated(scrollView))
            state.groupOffset = viewOffset(scrollView);
        else
            state.independentOffset = viewOffset(scrollView);
        capturedAnchor = ({});
        captureAnchorRequested();
        EchoPageState.save(savedScrollKey, {
            group: state.groupOffset,
            independent: state.independentOffset,
            anchor: capturedAnchor
        });
        scrolled();
    }
    function restorePosition() {
        if (!state.completed || (state.presentation && !state.presentation.loaded) || !pageActive || state.suspended || dataRecovering || !extentReady || !scrollView || state.adjusting)
            return;
        // Extent changes (e.g. a responsive sidebar animation) can schedule a
        // restore during user movement. Qt owns that movement and its bounds;
        // refreshing the cache must not overwrite/cancel the active timeline.
        if (scrollView.moving || scrollView.EchoWheelScroll.running) {
            state.recovering = false;
            state.pendingAnchor = null;
            state.restoringView = false;
            capturePosition();
            releasePresentation();
            return;
        }
        state.adjusting = true;
        const anchor = {
            id: state.pendingAnchor?.id || "",
            delta: state.pendingAnchor?.delta || 0
        };
        anchorRestored = false;
        if (anchor.id)
            restoreAnchorRequested(anchor);
        const anchored = anchorRestored;
        // Anchor positioning lays out the destination itself. Avoid building
        // the initial viewport first just to discard it for a distant anchor.
        // TableView retains its own asynchronous extent lifecycle.
        if (state.restoringView && !anchored) {
            const list = scrollView as ListView;
            const grid = scrollView as GridView;
            if (list)
                list.forceLayout();
            else if (grid)
                grid.forceLayout();
        }
        state.pendingAnchor = null;
        const offset = anchored ? viewOffset(scrollView) : isCoordinated(scrollView) ? state.groupOffset : state.independentOffset;
        const position = Math.max(firstY(scrollView), Math.min(lastY(scrollView), firstY(scrollView) + offset));
        // Qt's setContentY resets its movement timeline even for the same
        // value. A no-op layout/extent restore must not cancel native scrolling.
        if (Math.abs(scrollView.contentY - position) > 0.001)
            scrollView.contentY = position;
        state.adjusting = false;
        state.restoringView = false;
        state.recovering = false;
        capturePosition();
        releasePresentation();
    }
    function scheduleRestore() {
        restoreTask.restart();
    }
    // Coalesce extent notifications within this viewport's lifetime. A queued
    // JS function can outlive the QML creation context of a loading Loader;
    // an owned Timer retires the callback together with the viewport.
    Timer {
        id: restoreTask
        interval: 0
        repeat: false
        onTriggered: page.restorePosition()
    }
    // Qt can adjust contentY synchronously inside setTopMargin, before emitting
    // topMarginChanged. Preserve the offset around the complete header change.
    function preservePosition(change) {
        if (state.adjusting)
            return;
        const offset = scrollView ? viewOffset(scrollView) : 0;
        state.adjusting = true;
        try {
            change();
            if (scrollView)
                scrollView.contentY = firstY(scrollView) + offset;
        } finally {
            state.adjusting = false;
        }
        state.restoringView = state.recovering || !pageActive || !visible;
        capturePosition();
        scheduleRestore();
    }
    // Inline item-view headers can change height without a model change. Qt
    // moves originY with them but leaves contentY behind for a frame. Preserve
    // the header edge without publishing that transient offset as scroll state.
    function preserveOrigin(delta: real): void {
        if (!scrollView || !delta || state.adjusting)
            return;
        state.adjusting = true;
        try {
            scrollView.contentY -= delta;
        } finally {
            state.adjusting = false;
        }
        state.restoringView = state.recovering || !pageActive || !visible;
        capturePosition();
        scheduleRestore();
    }
    function userScrolled(): void {
        // An immediate wheel step can finish before a queued restore sees moving.
        restoreTask.stop();
        if (state.restoringView || state.recovering || state.waitingPresentation)
            commitPosition();
        else
            positionCommitted();
    }
    // Explicit native positioning (locate/back-to-top) wins over a pending
    // view restore just like scrollTo; ordinary layout notifications do not.
    function commitPosition(): void {
        state.recovering = false;
        state.pendingAnchor = null;
        state.restoringView = false;
        capturePosition();
        releasePresentation();
        positionCommitted();
    }
    function scrollTo(position: real) {
        if (!pageActive || !visible || !scrollView)
            return;
        state.restoringView = false;
        state.recovering = false;
        state.pendingAnchor = null;
        scrollView.cancelFlick();
        scrollView.contentY = Math.max(firstY(scrollView), Math.min(lastY(scrollView), firstY(scrollView) + position));
        capturePosition();
        releasePresentation();
        positionCommitted();
    }
    function scrollBy(distance: real) {
        if (scrollView)
            scrollTo(viewOffset(scrollView) + distance);
    }
    function resetPosition() {
        state.adjusting = true;
        state.restoringView = false;
        state.recovering = false;
        state.groupOffset = 0;
        state.independentOffset = 0;
        state.pendingAnchor = null;
        for (const view of coordinatedViews) {
            view.cancelFlick();
            view.contentY = firstY(view);
        }
        for (const view of resetViews) {
            view.cancelFlick();
            view.contentY = firstY(view);
        }
        if (scrollView) {
            scrollView.cancelFlick();
            scrollView.contentY = firstY(scrollView);
        }
        state.adjusting = false;
        scheduleRestore();
    }
    onScrollViewChanged: {
        // A fresh ListView may still report contentY=0 before laying out its
        // positive topMargin. That is not a user scroll; initial offset is zero.
        const hadView = state.hasBoundView;
        const wasAdjusting = state.adjusting;
        state.adjusting = true;
        state.restoringView = hadView;
        if (scrollView)
            state.hasBoundView = true;
        try {
            if (state.boundView && state.boundView !== scrollView)
                state.boundView.cancelFlick();
            state.boundView = scrollView;
            // Switching to a non-coordinated view does not consume the results cache.
            if (hadView && !state.recovering && pageActive && visible && scrollView && !isCoordinated(scrollView))
                state.independentOffset = viewOffset(scrollView);
        } finally {
            state.adjusting = wasAdjusting;
        }
        // Destruction, model attachment and initial fixups can emit contentY
        // before this deferred restore. They must not overwrite the saved offset.
        scheduleRestore();
    }
    onViewportActiveChanged: {
        if (!viewportActive) {
            if (state.completed)
                state.suspended = true;
            // Freeze before model/visibility fixups; on return, only a layout
            // restore may publish a new position from the reattached model.
            state.restoringView = true;
            restoreTask.stop();
            // A custom exit may still own this view. Keep unfinished recovery
            // pending for a rapid return; destruction cancels the claim.
            if (scrollView)
                scrollView.cancelFlick();
            for (const view of coordinatedViews)
                view.cancelFlick();
            for (const view of resetViews)
                view.cancelFlick();
        } else {
            state.suspended = false;
            // An explicitly customized exit may reuse the view on a rapid
            // return. Rebase its saved row anchor after background edits too.
            if (state.completed)
                loadPositionSnapshot();
            waitForPresentation();
            scheduleRestore();
        }
    }
    Component.onCompleted: {
        state.presentation = EchoPageState.presentation;
        loadPositionSnapshot();
        state.completed = true;
        waitForPresentation();
        scheduleRestore();
    }
    Component.onDestruction: releasePresentation()

    // Explicit data keeps implementation layers outside the public content slot.
    data: [
        QtObject {
            id: state
            property bool completed: false
            property bool suspended: false
            // Fresh views can paint their header/loading presentation while
            // data arrives. Only a real saved position gates the first frame.
            property bool hasPositionSnapshot: false
            property bool recovering: false
            property EchoPagePresentation presentation: null
            readonly property EchoRoutePresentation route: presentation as EchoRoutePresentation
            property bool waitingPresentation: false
            property var pendingAnchor: null
            property bool adjusting: false
            property bool restoringView: false
            property bool hasBoundView: false
            property Flickable boundView: null
            property real groupOffset: 0
            property real independentOffset: 0
        },
        Binding {
            target: state.route
            property: "playerView"
            when: page.playerUnderlap > 0
            value: page.scrollView
        },
        Binding {
            target: page.scrollView
            property: "displayMarginBeginning"
            when: page.playerUnderlap > 0 && (page.scrollView instanceof ListView || page.scrollView instanceof GridView)
            value: Theme.titlebarHeight
        },
        Binding {
            target: page.scrollView
            property: "displayMarginEnd"
            when: page.playerUnderlap > 0 && (page.scrollView instanceof ListView || page.scrollView instanceof GridView)
            value: page.playerUnderlap
        },
        Item {
            objectName: "pageContentClip"
            y: page.occlusionHeight
            width: page.width
            height: Math.max(0, page.height - y)
            clip: true
            Item {
                id: contentSurface
                y: -page.occlusionHeight
                width: page.width
                height: page.height
            }
        },
        Item {
            objectName: "pageFlowHeaderClip"
            y: page.pinnedOcclusionHeight
            width: page.width
            height: Math.max(0, page.height - y)
            z: 100
            clip: true
            Item {
                id: flowHeaderSurface
                y: -page.pinnedOcclusionHeight
                width: page.width
                height: page.height
            }
        },
        Item {
            id: stickySurface
            objectName: "pageStickyLayer"
            anchors.fill: parent
            z: 150
            clip: true
            EchoWheelForwarder {
                objectName: "pageHeaderWheelRegion"
                width: page.width
                height: page.occlusionHeight
                wheelView: page.scrollView
                forwardingEnabled: page.viewportActive
            }
        },
        Item {
            id: scrollbarSurface
            objectName: "pageScrollbarLayer"
            anchors.fill: parent
            z: 160
        },
        EchoBackToTop {
            id: backToTop
            objectName: "pageBackToTop"
            anchors.fill: parent
            z: 50
            scrollView: page.scrollView
            viewActive: page.viewportActive && !page.hideBackToTop
            threshold: page.backToTopThreshold
            onReturnedToTop: page.commitPosition()
        },
        Connections {
            target: state.presentation
            function onRestoreRequested(): void {
                restoreTask.stop();
                page.restorePosition();
            }
        },
        Connections {
            target: page.scrollView ? page.scrollView.EchoWheelScroll : null
            enabled: page.viewportActive
            function onDiscreteWheelHandled(): void {
                page.userScrolled();
            }
        },
        Connections {
            target: page.scrollView
            enabled: page.viewportActive
            function onMovementStarted(): void {
                page.userScrolled();
            }
            function onContentYChanged() {
                page.capturePosition();
            }
            function onContentHeightChanged() {
                page.scheduleRestore();
            }
            function onTopMarginChanged() {
                page.scheduleRestore();
            }
            function onBottomMarginChanged() {
                page.scheduleRestore();
            }
            function onHeightChanged() {
                page.scheduleRestore();
            }
        }
    ]
}
