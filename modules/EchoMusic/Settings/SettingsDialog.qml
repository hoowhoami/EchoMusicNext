pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Shell
import EchoMusic.Playback
import EchoMusic.Plugins
import EchoMusic.Settings

Popup {
    id: dialog
    EchoPopupMotion {
        id: appearance
        surface: dialog
        fromY: 0
        exitDuration: Theme.exitDuration
    }
    enter: appearance.enter
    exit: appearance.exit
    EchoPopupLifecycle {
        surface: dialog
        // Header controls are inset horizontally; the rectangular body viewport
        // starts below the top corners and ends above the bottom corners.
        contentPaintRegions: dialog.visible ? [Qt.rect(headerRow.x, headerRow.y, headerRow.width, headerRow.height), Qt.rect(bodyRow.x, bodyRow.y, bodyRow.width, bodyRow.height)] : []
    }
    objectName: "settingsDialog"
    required property ShellSettings settings
    required property WindowController windowService
    property PluginManager pluginManager: null
    property RouteController router: null
    property PlaybackService playback: null
    property NetworkPreferences network: null
    property LogService logging: null
    property RelaunchService relaunch: null
    property ShortcutService shortcuts: null
    property AboutService about: null
    property ExperimentalSettingsService experimental: null
    property SettingsDataService dataService: null
    readonly property SettingsCatalog catalog: navigation
    property bool searchExpanded: false
    property string initialSection: ""
    onInitialSectionChanged: {
        if (visible && initialSection.length) {
            navigation.select(initialSection);
            initialSection = "";
        }
    }
    function openSection(section) {
        initialSection = section;
        if (!visible)
            open();
    }
    readonly property real uiScale: settings.uiScale
    readonly property real overlayAvailableWidth: parent ? parent.width / uiScale : 820
    readonly property real overlayAvailableHeight: parent ? parent.height / uiScale : 620
    // Popup items live in the unscaled overlay; center the scaled item once.
    parent: Overlay.overlay
    scale: uiScale
    transformOrigin: Popup.TopLeft
    width: Math.min(820, Math.max(0, overlayAvailableWidth - (overlayAvailableWidth <= 640 ? 16 : 48)))
    height: Math.min(620, Math.max(0, overlayAvailableHeight - (overlayAvailableWidth <= 640 ? 32 : 96)))
    x: parent ? (parent.width - width * uiScale) / 2 : 0
    y: parent ? (parent.height - height * uiScale) / 2 : 0
    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onAboutToShow: {
        search.clear();
        navigation.reset();
        searchExpanded = false;
        if (initialSection.length) {
            navigation.select(initialSection);
            initialSection = "";
        }
    }
    onClosed: {
        search.clear();
        searchExpanded = false;
        navigation.reset();
    }
    background: EchoFloatingSurface {
        radius: Theme.popoverRadius
        border.width: 0
        dialogShadow: true
    }
    Overlay.modal: Rectangle {
        color: Theme.dark ? "#5c000000" : "#4d000000"
    }
    SettingsCatalog {
        id: navigation
        uiExtensions: sectionRoot._echoUiModelAdapter
        playbackAvailable: dialog.playback !== null
    }
    Connections {
        target: navigation
        function onChanged() {
            content.cancelFlick();
            content.contentY = 0;
        }
    }
    contentItem: ColumnLayout {
        id: sectionRoot
        readonly property string _echoUiModelKind: "settings"
        readonly property var _echoUiNativeModelKeys: dialog.catalog.nativeKeys
        property QtObject _echoUiModelAdapter: null
        spacing: 0
        RowLayout {
            id: headerRow
            Layout.fillWidth: true
            Layout.preferredHeight: 54
            Layout.leftMargin: 20
            Layout.rightMargin: 20
            spacing: 10
            Label {
                text: qsTr("偏好设置")
                font: Theme.font(18, Theme.boldWeight)
                color: Theme.floatingText
            }
            Label {
                visible: dialog.width > 640
                text: qsTr("全局设置")
                font: Theme.font(11, Theme.regularWeight)
                color: Theme.floatingSecondaryText
            }
            Item {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
            }
            Item {
                id: searchSlot
                objectName: "settingsSearchSlot"
                property real expansion: dialog.searchExpanded ? 1 : 0
                // Reserve the toolbar slot once. Animate only its right-anchored
                // field, so RowLayout's next polish cannot move the trigger.
                Layout.preferredWidth: Math.min(236, dialog.width / 3)
                Layout.minimumWidth: 30
                implicitHeight: 30
                clip: true
                EchoMotionScope {
                    id: searchMotion
                    target: dialog.parent
                    active: dialog.visible
                    animations: [searchExpansion]
                }
                Behavior on expansion {
                    enabled: searchMotion.allowed
                    NumberAnimation {
                        id: searchExpansion
                        duration: dialog.searchExpanded ? Theme.searchExpandDuration : Theme.searchCollapseDuration
                        easing.type: Easing.BezierSpline
                        easing.bezierCurve: Theme.easeSongRemove
                    }
                }
                EchoTextField {
                    id: search
                    objectName: "settingsSearchInput"
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: 30 + (searchSlot.width - 30) * searchSlot.expansion
                    height: parent.height
                    visible: dialog.searchExpanded || searchSlot.expansion > 0
                    opacity: searchSlot.expansion
                    clearable: true
                    font: Theme.font(12, Theme.mediumWeight)
                    colors: Theme.floating
                    placeholderText: qsTr("搜索设置")
                    Accessible.name: qsTr("搜索设置")
                    onTextChanged: navigation.filter = text
                    onActiveFocusChanged: {
                        if (!activeFocus && !text.trim().length)
                            dialog.searchExpanded = false;
                    }
                    Keys.onEscapePressed: event => {
                        text = "";
                        dialog.searchExpanded = false;
                        event.accepted = true;
                    }
                }
                EchoIconButton {
                    visible: !dialog.searchExpanded
                    objectName: "settingsSearchTrigger"
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: 30
                    height: 30
                    glyph: "search"
                    text: qsTr("搜索设置")
                    tooltipText: ""
                    colors: Theme.floating
                    padding: 6
                    onClicked: {
                        dialog.searchExpanded = true;
                        search.forceActiveFocus();
                    }
                }
            }
            EchoIconButton {
                objectName: "settingsClose"
                glyph: "x"
                text: qsTr("关闭设置")
                tooltipText: ""
                colors: Theme.floating
                implicitWidth: 30
                implicitHeight: 30
                padding: 6
                onClicked: dialog.close()
            }
        }
        GridLayout {
            id: bodyRow
            readonly property bool compact: dialog.width < 560
            columns: compact ? 1 : 2
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: dialog.width <= 640 ? 8 : 16
            Layout.topMargin: 4
            Layout.bottomMargin: dialog.width <= 640 ? 10 : 16
            columnSpacing: 0
            rowSpacing: 0
            Item {
                Layout.preferredWidth: bodyRow.compact ? 0 : dialog.width <= 640 ? 120 : 188
                Layout.fillWidth: bodyRow.compact
                Layout.preferredHeight: bodyRow.compact ? 46 : -1
                Layout.fillHeight: !bodyRow.compact
                EchoIconButton {
                    objectName: "settingsPreviousCategories"
                    visible: bodyRow.compact
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    glyph: "chevron-left"
                    text: qsTr("上一组设置")
                    enabled: !categories.atXBeginning
                    colors: Theme.floating
                    onClicked: categories.contentX = Math.max(categories.originX, categories.contentX - 119)
                }
                EchoIconButton {
                    objectName: "settingsNextCategories"
                    visible: bodyRow.compact
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    glyph: "chevron-right"
                    text: qsTr("下一组设置")
                    colors: Theme.floating
                    enabled: !categories.atXEnd
                    onClicked: categories.contentX = Math.min(categories.originX + categories.contentWidth - categories.width, categories.contentX + 119)
                }
                ListView {
                    id: categories
                    objectName: "settingsCategories"
                    anchors.fill: parent
                    anchors.leftMargin: bodyRow.compact ? 36 : 4
                    anchors.rightMargin: bodyRow.compact ? 44 : 16
                    anchors.topMargin: 4
                    anchors.bottomMargin: 4
                    clip: true
                    orientation: bodyRow.compact ? ListView.Horizontal : ListView.Vertical
                    model: navigation
                    currentIndex: navigation.currentIndex
                    highlightMoveDuration: 0
                    function revealSelection(): void {
                        if (currentIndex >= 0)
                            positionViewAtIndex(currentIndex, ListView.Contain);
                    }
                    onOrientationChanged: Qt.callLater(revealSelection)
                    onCurrentIndexChanged: Qt.callLater(revealSelection)
                    reuseItems: true
                    EchoViewPoolGuard {
                        targetView: categories
                    }
                    cacheBuffer: 41 * 2
                    spacing: 3
                    boundsBehavior: Flickable.StopAtBounds
                    delegate: EchoActionButton {
                        id: entry
                        required property int index
                        onActiveFocusChanged: if (activeFocus)
                            categories.positionViewAtIndex(index, ListView.Contain)
                        required property string sectionKey
                        required property string sectionLabel
                        required property string sectionGlyph
                        required property bool sectionAvailable
                        width: bodyRow.compact ? 116 : categories.width
                        height: 38
                        leftPadding: dialog.width <= 640 ? 8 : 12
                        rightPadding: leftPadding
                        enabled: sectionAvailable
                        hoverEnabled: true
                        Accessible.name: sectionLabel
                        onClicked: navigation.select(sectionKey)
                        contentItem: EchoButtonContent {
                            glyph: entry.sectionGlyph
                            text: entry.sectionLabel
                            glyphSize: 16
                            spacing: dialog.width <= 640 ? 6 : 10
                            horizontalAlignment: Qt.AlignLeft
                            color: navigation.current === entry.sectionKey ? Theme.floatingAccentText : entry.hovered ? Theme.floatingText : Theme.floatingSecondaryText
                            font: Theme.font(dialog.width <= 640 ? 12 : 13, Theme.semiboldWeight)
                            opacity: entry.enabled ? 1 : 0.35
                        }
                        background: Rectangle {
                            radius: Theme.store.liquidGlass ? Theme.buttonRadius(width, height) : Theme.itemRadius
                            EchoGlassButton {
                                anchors.fill: parent
                                presented: entry.enabled && (entry.hovered || entry.visualFocus || entry.down || navigation.current === entry.sectionKey)
                                pressed: entry.down
                                highlighted: entry.hovered || entry.visualFocus
                            }
                            color: navigation.current === entry.sectionKey ? Theme.withAlpha(Theme.accent, 0.14) : entry.hovered && entry.enabled ? Theme.floating.hover : "transparent"
                        }
                    }
                }
                EchoDivider {
                    anchors.right: parent.right
                    visible: !bodyRow.compact
                    height: parent.height
                    orientation: Qt.Vertical
                    lineColor: Theme.floating.subtleBorder
                }
            }
            Flickable {
                id: content
                objectName: "settingsContentViewport"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.fillHeight: true
                contentWidth: width
                contentHeight: Math.max(height, loader.y + loader.height + 20)
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                ScrollBar.vertical: EchoPopupScrollBar {
                    surface: dialog
                    view: content
                    resourceActive: dialog.visible
                }
                Loader {
                    id: loader
                    objectName: "settingsSectionLoader"
                    x: 18
                    y: 14
                    width: Math.max(0, content.width - 34)
                    height: item ? (item as Item).implicitHeight : 0
                    asynchronous: true
                    // Keep the unfinished section transparent and inert. Changing
                    // effective visibility from the incubator's Ready callback
                    // can start nested control Loaders while it is still retiring.
                    // Opacity presents all rows together without that reentrancy.
                    opacity: status === Loader.Ready ? 1 : 0
                    enabled: status === Loader.Ready
                    active: dialog.visible && (navigation.source.toString().length > 0 || navigation.extensionRecipe !== null)
                    // Inject typed service references before bindings evaluate.
                    // No section QML is instantiated until selected and visible.
                    onActiveChanged: reload()
                    Connections {
                        target: navigation
                        function onChanged() {
                            loader.reload();
                        }
                    }
                    readonly property Component extensionSection: Component {
                        EchoUiModelCell {
                            recipe: navigation.extensionRecipe
                            entryData: navigation.extensionEntry
                        }
                    }
                    function reload() {
                        if (active && navigation.extensionRecipe !== null) {
                            if (sourceComponent !== extensionSection) {
                                source = "";
                                sourceComponent = extensionSection;
                            }
                            return;
                        }
                        if (sourceComponent !== null)
                            sourceComponent = null;
                        const targetSource = active ? navigation.source : "";
                        // Navigation/filter notifications and Loader activation
                        // can arrive in the same frame. Reapplying setSource to
                        // an unchanged URL recreates even a loaded section and
                        // discards focus/drafts during unrelated notifications.
                        if (source.toString() === targetSource.toString())
                            return;
                        const properties = {
                            settings: dialog.settings,
                            windowService: dialog.windowService
                        };
                        if (["lyric", "audioDevice", "spatialAudio", "playback", "player", "cast"].indexOf(navigation.current) >= 0)
                            properties.playback = dialog.playback;
                        if (navigation.current === "cast")
                            properties.surface = dialog;
                        if (navigation.current === "plugins") {
                            properties.pluginManager = dialog.pluginManager;
                            properties.router = dialog.router;
                        }
                        if (navigation.current === "network")
                            properties.network = dialog.network;
                        if (navigation.current === "shortcuts")
                            properties.shortcuts = dialog.shortcuts;
                        if (navigation.current === "about")
                            properties.about = dialog.about;
                        if (navigation.current === "experimental") {
                            properties.dataService = dialog.dataService;
                            properties.logging = dialog.logging;
                            properties.relaunch = dialog.relaunch;
                            properties.experimental = dialog.experimental;
                        }
                        setSource(targetSource, properties);
                    }
                    Component.onCompleted: reload()
                }
                ColumnLayout {
                    anchors.centerIn: parent
                    visible: navigation.count === 0
                    spacing: 12
                    EchoIcon {
                        Layout.alignment: Qt.AlignHCenter
                        name: "search"
                        color: Theme.floatingSecondaryText
                        Layout.preferredWidth: 22
                        Layout.preferredHeight: 22
                    }
                    Label {
                        text: qsTr("没有找到匹配的设置")
                        font: Theme.font(13, Theme.mediumWeight)
                        color: Theme.floatingSecondaryText
                    }
                    EchoSoftButton {
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("清空搜索")
                        colors: Theme.floating
                        onClicked: search.clear()
                    }
                }
            }
        }
    }
}
