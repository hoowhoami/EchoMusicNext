pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Shell
import EchoMusic.PluginSdk
import EchoMusic.Plugins

Item {
    id: page
    required property PluginManager manager
    required property RouteController router
    required property RouteContext context
    required property ShellSettings settings
    readonly property bool compactLayout: width <= 720
    // Count unfiltered source records: refreshing retained content or filtering
    // to zero matches must not replace useful cards with placeholders.
    readonly property bool initialLoading: marketplace ? manager.catalogLoading && manager.catalogCount === 0 : manager.runtime.loading && manager.runtime.count === 0
    readonly property bool marketplace: context.query.view === "marketplace"
    readonly property bool filteredEmpty: marketplace && manager.catalogCount > 0 && (manager.search.trim().length > 0 || manager.sourceFilter.length > 0)
    property string uninstallId: ""
    property string failureId: ""
    property string settingsId: ""
    property EchoPluginContext settingsScope: null
    property string revealPluginId: ""
    property string highlightedPluginId: ""
    property string locateSourceId: ""
    property string locateSearch: ""
    readonly property bool presentationActive: context.active && context.name === "plugin-management" && visible && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
    objectName: "pluginManagementPage"
    function loadViewCatalog(reorder) {
        if (!context.active)
            return;
        if (marketplace)
            manager.refreshCatalog(false, !!reorder);
        else
            manager.refreshInstalled();
    }
    function requestLocate() {
        clearLocateHighlight();
        revealPluginId = context.query.highlightPluginId || "";
        locateSourceId = marketplace ? manager.sourceFilter : "";
        locateSearch = manager.search;
        Qt.callLater(revealTarget);
    }
    function requestVisibleLocate() {
        if (presentationActive)
            requestLocate();
    }
    function revealTarget() {
        if (!presentationActive || !revealPluginId)
            return;
        const pluginId = revealPluginId;
        const index = rows.rowForPlugin(pluginId);
        if (index >= 0) {
            // A query can replace the grid source before ListView applies its
            // pending model changes. Position against the current native view.
            list.forceLayout();
            if (index >= list.count || list.height <= 0)
                return;
            EchoListPositioning.positionIfNeeded(list, index, ListView.Contain, viewport);
            const target = list.itemAtIndex(index);
            // Repeater content can acquire its natural height after the row
            // is created. Its height notification completes this same request.
            if (!target || target.height <= 0)
                return;
            const top = target.mapToItem(list, 0, 0).y;
            if (top >= list.height || top + target.height <= 0)
                return;
            revealPluginId = "";
            highlightedPluginId = pluginId;
            locateHighlightTimer.restart();
        }
    }
    function clearLocateHighlight() {
        revealPluginId = "";
        highlightedPluginId = "";
        if (locateHighlightTimer)
            locateHighlightTimer.stop();
    }
    function openChangelog(record) {
        changelogOwner.open({
            pluginName: record.name || record.id || "",
            pluginId: record.id || "",
            publicationKey: page.marketplace ? record.key : "",
            version: record.version || "",
            previousVersion: page.marketplace && record.updateAvailable ? record.installedVersion || "" : "",
            changelog: page.marketplace ? "" : record.changelog || "",
            updateAnnouncement: page.marketplace && !!record.updateAvailable
        });
    }
    function closeDialogs() {
        inspectorOwner.close();
        sourcesOwner.close();
        uninstallOwner.close();
        failureOwner.close();
        changelogOwner.close();
        networkFailureOwner.close();
        pluginSettingsOwner.close();
        grantsOwner.close();
        dataOwner.close();
        packageFileOwner.close();
        settingsScope = null;
    }
    Component.onDestruction: closeDialogs()
    onMarketplaceChanged: {
        clearLocateHighlight();
        loadViewCatalog(true);
    }
    onPresentationActiveChanged: {
        if (!presentationActive) {
            clearLocateHighlight();
        } else
            Qt.callLater(revealTarget);
    }
    Timer {
        id: locateHighlightTimer
        objectName: "pluginLocateHighlightTimer"
        interval: 4200
        onTriggered: page.clearLocateHighlight()
    }
    Component.onCompleted: {
        loadViewCatalog(true);
        requestLocate();
    }
    Connections {
        target: page.context
        function onActiveChanged() {
            if (!page.context.active)
                page.closeDialogs();
            else
                page.loadViewCatalog(true);
        }
        function onQueryChanged() {
            Qt.callLater(page.requestVisibleLocate);
        }
    }
    Connections {
        target: page.manager
        function onChanged() {
            if (page.marketplace && (page.manager.sourceFilter !== page.locateSourceId || page.manager.search !== page.locateSearch))
                page.clearLocateHighlight();
            Qt.callLater(page.revealTarget);
            // A startup check only follows installed plugins. If this page was
            // opened during that request, finish loading the full market here.
            if (!page.manager.catalogLoading)
                page.loadViewCatalog();
        }
    }
    Connections {
        target: page.manager.runtime
        function onCatalogChanged() {
            if (page.highlightedPluginId && rows.rowForPlugin(page.highlightedPluginId) < 0)
                page.clearLocateHighlight();
            if (page.settingsScope && !page.settingsScope.active) {
                pluginSettingsOwner.close();
                page.settingsScope = null;
            }
            if (page.uninstallId && !page.manager.runtime.record(page.uninstallId).installationId)
                uninstallOwner.close();
        }
        function onLoadingChanged() {
            if (!page.marketplace)
                page.loadViewCatalog();
        }
        function onManagementFinished(installation, success, error) {
            if (installation === page.uninstallId) {
                uninstallOwner.close();
                page.uninstallId = "";
            }
        }
    }

    PluginGridModel {
        id: rows
        source: page.marketplace ? page.manager.catalog : page.manager.installed
        columns: Math.max(1, Math.floor((page.width - Theme.pageHorizontalInset * 2 + 14) / 314))
        onChanged: Qt.callLater(page.revealTarget)
    }
    Item {
        anchors.fill: parent
        PluginManagementHeader {
            id: fixedHeader
            width: parent.width
            directory: page.manager.runtime.directory
            marketplace: page.marketplace
            counts: [String(page.manager.runtime.count), page.manager.loaded || page.manager.catalogCount > 0 ? String(page.manager.catalogCount) : ""]
            busy: page.manager.busy
            runtimeLoading: page.manager.runtime.loading
            catalogLoading: page.manager.catalogLoading
            safeMode: page.manager.runtime.safeMode
            resourceActive: page.presentationActive
            onInspectRequested: inspectorOwner.open()
            onInstallRequested: packageFileOwner.open()
            onDataRequested: dataOwner.open({
                installationId: ""
            })
            onGrantsRequested: grantsOwner.open()
            onDirectoryRequested: page.manager.openDirectory()
            onRefreshRequested: {
                if (page.marketplace)
                    page.manager.refreshCatalog(true);
                else {
                    page.manager.refreshInstalled(true);
                    page.manager.runtime.refresh();
                }
            }
            onViewPicked: index => page.router.replaceQuery({
                    view: index === 1 ? "marketplace" : "installed"
                })
            onSafeModeEdited: checked => page.manager.runtime.setSafeMode(checked)
        }
        EchoPageScrollContainer {
            id: viewport
            anchors.top: fixedHeader.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            pageActive: page.context.active
            scrollView: list
            ListView {
                id: list
                objectName: "pluginCardList"
                anchors.fill: parent
                readonly property real cardWidth: Math.max(0, (list.width - Theme.pageHorizontalInset * 2 - (rows.columns - 1) * 14) / rows.columns)
                model: rows
                reuseItems: true
                onCountChanged: if (page.revealPluginId)
                    Qt.callLater(page.revealTarget)
                onHeightChanged: if (page.revealPluginId)
                    Qt.callLater(page.revealTarget)
                EchoViewPoolGuard {
                    targetView: list
                }
                cacheBuffer: 320
                spacing: 14
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                bottomMargin: 24
                ScrollBar.vertical: EchoPageScrollBar {
                    view: list
                    container: viewport
                    viewActive: page.context.active
                }
                header: Item {
                    id: pluginListHeader
                    width: list.width
                    height: headerContent.implicitHeight + 20 + (heading.visible ? 14 : 0)
                    property real previousHeight: 0
                    onHeightChanged: {
                        // Qt updates originY when an inline header changes size,
                        // but contentY stays behind for a frame. Keep a header
                        // that is still on screen anchored through the page
                        // scroll owner; a header scrolled offscreen follows the
                        // natural item movement.
                        if (list.headerItem === pluginListHeader && previousHeight > 0 && height !== previousHeight && list.contentY < list.originY + height)
                            viewport.preserveOrigin(height - previousHeight);
                        previousHeight = height;
                    }
                    ColumnLayout {
                        id: headerContent
                        x: Theme.pageHorizontalInset
                        y: 20
                        width: list.width - Theme.pageHorizontalInset * 2
                        spacing: 14
                        PluginManagementFilters {
                            Layout.fillWidth: true
                            visible: page.marketplace
                            compactLayout: page.compactLayout
                            searchText: page.manager.search
                            sourceOptions: page.manager.sourceOptions
                            sourceValue: page.manager.sourceFilter
                            updateVisible: page.manager.updateCount > 0 || page.manager.updatingAll
                            updating: page.manager.updatingAll
                            busy: page.manager.busy
                            catalogLoading: page.manager.catalogLoading
                            updateLabel: page.manager.updateAllLabel
                            onSearchEdited: text => page.manager.search = text
                            onSourceEdited: value => page.manager.sourceFilter = value
                            onSourcesRequested: sourcesOwner.open()
                            onUpdateRequested: page.manager.updateAll()
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: page.marketplace && page.manager.sourceError.length > 0
                            spacing: 8
                            Repeater {
                                model: page.manager.sources
                                delegate: Rectangle {
                                    id: sourceFailure
                                    required property var pluginRecord
                                    objectName: "pluginSourceFailure-" + pluginRecord.id
                                    Layout.fillWidth: true
                                    visible: !!pluginRecord.enabled && !!pluginRecord.lastError
                                    implicitHeight: Math.max(36, sourceErrorRow.implicitHeight + 16)
                                    radius: Theme.controlRadius
                                    color: Theme.withAlpha("#f59e0b", 0.08)
                                    border.color: Theme.withAlpha("#f59e0b", 0.22)
                                    RowLayout {
                                        id: sourceErrorRow
                                        x: 12
                                        y: 8
                                        width: parent.width - 24
                                        spacing: 8
                                        EchoIcon {
                                            name: "alert-triangle"
                                            Layout.preferredWidth: 15
                                            Layout.preferredHeight: 15
                                            color: Theme.dark ? "#fbbf24" : "#b45309"
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            text: sourceFailure.pluginRecord.name + "：" + sourceFailure.pluginRecord.lastError
                                            color: Theme.dark ? "#fbbf24" : "#b45309"
                                            font: Theme.font(12, Theme.semiboldWeight)
                                            wrapMode: Text.Wrap
                                        }
                                        PluginActionButton {
                                            objectName: "pluginSourceErrorDetailsAction"
                                            text: qsTr("详情")
                                            visible: !!sourceFailure.pluginRecord.lastErrorDetail
                                            onClicked: networkFailureOwner.open({
                                                failure: Object.assign({
                                                    sourceName: sourceFailure.pluginRecord.name
                                                }, sourceFailure.pluginRecord.lastErrorDetail)
                                            })
                                        }
                                    }
                                }
                            }
                        }
                        RowLayout {
                            id: heading
                            objectName: "pluginCatalogHeading"
                            Layout.fillHeight: false
                            Layout.fillWidth: true
                            Layout.preferredHeight: 21
                            visible: page.marketplace || page.manager.runtime.count > 0 || page.initialLoading
                            spacing: 16
                            Label {
                                text: page.marketplace ? qsTr("在线插件") : qsTr("已安装插件")
                                color: Theme.text
                                font: Theme.font(14, Theme.boldWeight)
                            }
                            Item {
                                Layout.fillWidth: true
                            }
                            Label {
                                Layout.minimumWidth: 0
                                Layout.fillWidth: page.compactLayout
                                horizontalAlignment: Text.AlignRight
                                text: page.marketplace ? qsTr("%1 个可浏览").arg(page.manager.catalog.count) + " · " + page.manager.sourceSummary + (page.manager.fetchedAt ? " · " + new Date(page.manager.fetchedAt).toLocaleString(Qt.locale(), "yyyy/M/d HH:mm:ss") : "") : qsTr("%1/%2 个已启用").arg(page.manager.runtime.enabledCount).arg(page.manager.runtime.count)
                                color: Theme.secondaryText
                                font: Theme.font(12, Theme.semiboldWeight)
                                wrapMode: Text.Wrap
                            }
                        }
                        Loader {
                            Layout.fillWidth: true
                            active: page.initialLoading && page.presentationActive
                            visible: active
                            Layout.preferredHeight: active && item ? (item as Item).implicitHeight : 0
                            sourceComponent: PluginMarketplaceSkeleton {
                                columns: rows.columns
                                marketplace: page.marketplace
                                resourceActive: page.presentationActive
                            }
                        }
                    }
                }
                delegate: Item {
                    id: row
                    required property int rowIndex
                    property bool pooled: false
                    property real measuredHeight: 0
                    ListView.onPooled: row.pooled = true
                    ListView.onReused: row.pooled = false
                    width: list.width
                    // Keep the bounded card tree in the native row pool. Its
                    // artwork/motion retires separately; reuse updates records.
                    height: cardLayout.implicitHeight > 0 ? cardLayout.implicitHeight : measuredHeight
                    onHeightChanged: {
                        if (height > 0)
                            measuredHeight = height;
                        if (page.revealPluginId)
                            Qt.callLater(page.revealTarget);
                    }
                    PluginCardRowModel {
                        id: cardRecords
                        source: rows.source
                        gridRow: row.rowIndex
                        limit: rows.columns
                    }
                    RowLayout {
                        id: cardLayout
                        x: Theme.pageHorizontalInset
                        spacing: 14
                        Repeater {
                            id: cardRepeater
                            model: cardRecords
                            delegate: PluginCard {
                                required property var pluginRecord
                                objectName: "pluginCard-" + (pluginRecord.id || "invalid")
                                Layout.preferredWidth: list.cardWidth
                                Layout.fillHeight: true
                                record: pluginRecord
                                marketplace: page.marketplace
                                manager: page.manager
                                resourceActive: page.presentationActive && !row.pooled
                                highlighted: page.highlightedPluginId === pluginRecord.id && (!page.marketplace || !page.locateSourceId || page.locateSourceId === pluginRecord.sourceId)
                                onManageRequested: pluginId => {
                                    page.router.replaceQuery({
                                        view: "installed",
                                        highlightPluginId: pluginId
                                    });
                                }
                                onDataRequested: installation => dataOwner.open({
                                        installationId: installation
                                    })
                                onUninstallRequested: installation => {
                                    page.uninstallId = installation;
                                    uninstallOwner.open();
                                }
                                onFailureRequested: installation => {
                                    page.failureId = installation;
                                    failureOwner.open();
                                }
                                onChangelogRequested: record => page.openChangelog(record)
                                onSettingsRequested: installation => {
                                    page.settingsId = installation;
                                    page.settingsScope = page.manager.requestSettings(installation);
                                    if (page.settingsScope)
                                        pluginSettingsOwner.open();
                                }
                            }
                        }
                    }
                }
                footer: Item {
                    width: list.width
                    height: rows.count === 0 && !page.initialLoading && !(page.marketplace && page.manager.catalogLoading) ? 245 : 0
                    ColumnLayout {
                        anchors.centerIn: parent
                        visible: parent.height > 0
                        spacing: 0
                        EchoIcon {
                            objectName: "pluginEmptyIcon"
                            Layout.alignment: Qt.AlignHCenter
                            name: page.marketplace ? "cloud" : "puzzle"
                            Layout.preferredWidth: 48
                            Layout.preferredHeight: 48
                            color: Theme.withAlpha(Theme.text, 0.2)
                        }
                        Label {
                            objectName: "pluginEmptyText"
                            text: page.filteredEmpty ? qsTr("未找到匹配插件") : page.marketplace ? qsTr("暂无在线插件") : qsTr("暂无插件")
                            Layout.topMargin: 16
                            font: Theme.font(16, Theme.mediumWeight)
                            color: Theme.secondaryText
                            Layout.alignment: Qt.AlignHCenter
                        }
                        Label {
                            Layout.topMargin: 8
                            Layout.maximumWidth: list.width - Theme.pageHorizontalInset * 2
                            wrapMode: Text.Wrap
                            horizontalAlignment: Text.AlignHCenter
                            text: page.filteredEmpty ? qsTr("试试其它关键词或切换插件源") : page.marketplace ? qsTr("添加插件源或刷新在线列表后再试") : qsTr("安装 .echomod 插件包，或放入上方目录后刷新")
                            font: Theme.font(14, Theme.regularWeight)
                            color: Theme.secondaryText
                        }
                    }
                }
            }
        }
    }
    DropArea {
        id: drop
        anchors.fill: parent
        enabled: page.context.active && !page.manager.busy
        keys: ["text/uri-list"]
        onDropped: event => {
            if (event.urls.length && page.manager.installLocalBatch(event.urls)) {
                event.acceptProposedAction();
            }
        }
    }
    EchoPopupLoader {
        id: dataOwner
        hostItem: page
        sourceComponent: PluginDataDialog {
            runtime: page.manager.runtime
            mutationBlocked: page.manager.busy
        }
    }
    EchoPopupLoader {
        id: deferredSurfaceOwner
        objectName: "pluginLocalInstallOverlayOwner"
        hostItem: page
        requestedVisible: page.context.active && page.visible && !page.manager.replacementRequest.requestId && (drop.containsDrag || page.manager.busy && !page.manager.installingKey.length)
        sourceComponent: Component {
            PluginLocalInstallOverlay {
                id: deferredSurface
                coveredItem: page
                uiScale: page.settings.uiScale
                resourceActive: page.context.active
                manager: page.manager
                dragging: drop.containsDrag
            }
        }
    }
    EchoPopupLoader {
        id: sourcesOwner
        objectName: "pluginSourceDialogOwner"
        hostItem: page
        sourceComponent: Component {
            PluginSourceDialog {
                id: sources
                manager: page.manager
                uiScale: page.settings.uiScale
                onNetworkSettingsRequested: page.router.navigate("settings", {
                    section: "network"
                })
            }
        }
    }
    EchoPopupLoader {
        id: uninstallOwner
        objectName: "pluginUninstallDialogOwner"
        hostItem: page
        sourceComponent: Component {
            PluginUninstallDialog {
                id: uninstall
                runtime: page.manager.runtime
                installationId: page.uninstallId
                uiScale: page.settings.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: failureOwner
        objectName: "pluginFailureDialogOwner"
        hostItem: page
        sourceComponent: Component {
            PluginFailureDialog {
                id: failure
                runtime: page.manager.runtime
                installationId: page.failureId
                uiScale: page.settings.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: changelogOwner
        objectName: "pluginChangelogDialogOwner"
        hostItem: page
        sourceComponent: Component {
            PluginChangelogDialog {
                manager: page.manager
                uiScale: page.settings.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: networkFailureOwner
        objectName: "pluginNetworkErrorDialogOwner"
        hostItem: page
        sourceComponent: PluginNetworkErrorDialog {
            uiScale: page.settings.uiScale
            onNetworkSettingsRequested: page.router.navigate("settings", {
                section: "network"
            })
        }
    }
    EchoPopupLoader {
        id: pluginSettingsOwner
        objectName: "pluginSettingsDialogOwner"
        hostItem: page
        sourceComponent: Component {
            PluginSettingsDialog {
                id: pluginSettings
                runtime: page.manager.runtime
                installationId: page.settingsId
                uiScale: page.settings.uiScale
                scope: page.settingsScope
                onClosed: page.settingsScope = null
            }
        }
    }
    EchoPopupLoader {
        id: grantsOwner
        hostItem: page
        sourceComponent: Component {
            PluginGrantsDialog {
                manager: page.manager
                uiScale: page.settings.uiScale
            }
        }
    }
    EchoFileDialogLoader {
        id: packageFileOwner
        hostItem: page
        sourceComponent: Component {
            EchoFileDialog {
                objectName: "pluginPackageFileDialog"
                title: qsTr("安装 EchoMusicNext 插件")
                fileMode: EchoFileDialog.OpenFiles
                nameFilters: [qsTr("EchoMusicNext 插件 (*.echomod)")]
                onAccepted: page.manager.installLocalBatch(selectedFiles)
                onVisibleChanged: if (visible)
                    EchoPopupCoordinator.popupOpening(null, page)
            }
        }
    }
    EchoPopupLoader {
        id: inspectorOwner
        hostItem: page
        sourceComponent: Component {
            PluginUiInspectorDialog {
                uiScale: page.settings.uiScale
            }
        }
    }
}
