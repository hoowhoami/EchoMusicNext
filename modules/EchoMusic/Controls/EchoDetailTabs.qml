pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme

// Detail-page underline tabs. Pages own routes and content; this control
// renders labels, badges and native interaction. The 36px tab box is centered
// in a 56px row; the short underline centers on the title.
Flickable {
    id: root
    contentWidth: tabRow.implicitWidth
    contentHeight: height
    interactive: contentWidth > width
    clip: interactive
    boundsBehavior: Flickable.StopAtBounds
    flickableDirection: Flickable.HorizontalFlick
    acceptedButtons: Qt.LeftButton
    function revealSelection(): void {
        const tab = activeTabItem;
        if (!tab || width <= 0)
            return;
        const left = Math.min(contentX, tab.x);
        contentX = Math.max(0, Math.min(contentWidth - width, Math.max(left, tab.x + tab.width - width)));
    }
    onActiveTabItemChanged: Qt.callLater(revealSelection)
    onWidthChanged: Qt.callLater(revealSelection)
    onContentWidthChanged: Qt.callLater(revealSelection)
    property string objectNamePrefix: ""
    readonly property string _echoUiModelKind: "tabs"
    property QtObject _echoUiModelAdapter: null
    readonly property var extensionEntries: _echoUiModelAdapter ? _echoUiModelAdapter.entries : []
    readonly property var displayedEntries: _echoUiModelAdapter ? _echoUiModelAdapter.displayEntries : []
    readonly property var shownLabels: _echoUiModelAdapter ? displayedEntries.map(entry => entry.label) : labels
    function nativeIndex(displayIndex: int): int {
        return _echoUiModelAdapter ? (displayedEntries[displayIndex]?.nativeIndex ?? -1) : displayIndex;
    }

    readonly property int shownIndex: !_echoUiModelAdapter ? currentIndex : _echoUiModelAdapter.selectedKey.length ? displayedEntries.findIndex(entry => entry.identity === _echoUiModelAdapter.selectedKey) : displayedEntries.findIndex(entry => entry.nativeIndex === currentIndex)
    readonly property Item _echoUiNativeFocusItem: tabs.count ? tabs.itemAt(shownIndex) : null
    function selectTab(index: int): void {
        const native = nativeIndex(index);
        if (native >= 0) {
            if (_echoUiModelAdapter)
                _echoUiModelAdapter.clearSelection();
            picked(native);
        } else if (_echoUiModelAdapter) {
            const entry = displayedEntries[index];
            _echoUiModelAdapter.selectEntry(extensionEntries.findIndex(value => value.identity === entry.identity));
        }
    }
    function available(index: int): bool {
        return index >= 0 && index < shownLabels.length && (nativeIndex(index) >= 0 || displayedEntries[index]?.enabled === true);
    }
    function echoUiSelectIndex(index: int): bool {
        if (!available(index))
            return false;
        selectTab(index);
        return true;
    }
    property list<string> labels: []
    // Numeric counts include zero. An empty string hides the badge.
    property list<var> counts: []
    property list<string> objectNames: []
    property int currentIndex: 0
    property string accessibleName: qsTr("详情选项卡")
    // Detail pages share the same label typography, including single-song tabs.
    property real labelPixelSize: Theme.detailTabPixelSize
    property int labelWeight: Theme.detailTabWeight
    implicitHeight: 56
    implicitWidth: tabRow.implicitWidth
    signal picked(int index)
    signal returnRequested
    Accessible.role: Accessible.PageTabList
    Accessible.name: root.accessibleName
    readonly property real tabBoxHeight: 36
    readonly property real tabBoxTop: (root.height - root.tabBoxHeight) / 2
    // Repeater.count can change before itemAt() returns the new delegate.
    // Track the actual delegate lifecycle so a route's initially selected tab
    // has an indicator without requiring a later user selection.
    component DetailTab: EchoActionButton {
        required property real titleCenter
    }
    property DetailTab activeTabItem: null
    onCurrentIndexChanged: {
        if (_echoUiModelAdapter)
            _echoUiModelAdapter.clearSelection();
    }
    onShownIndexChanged: {
        const next = tabs ? tabs.itemAt(shownIndex) : null;
        if (next && activeTabItem && next !== activeTabItem && selectionMotion.allowed && activeTabItem.width > 0) {
            // Preserve the current contour when a second selection interrupts a move.
            const bounds = Qt.rect(indicator.x, 0, indicator.width, 0);
            travel.stop();
            indicator.origin = bounds;
            travel.start();
        }
        activeTabItem = next;
    }
    function countVisible(index: int): bool {
        index = nativeIndex(index);
        if (index < 0 || index >= root.counts.length)
            return false;
        const value = root.counts[index];
        return value !== undefined && value !== null && value !== "";
    }
    EchoMotionScope {
        id: selectionMotion
        target: root
        animations: [travel]
    }
    NumberAnimation {
        id: travel
        target: indicator
        property: "progress"
        from: 0
        to: 1
        duration: Theme.panelDuration
        easing.type: Easing.BezierSpline
        easing.bezierCurve: Theme.easeStandard
    }
    EchoDivider {
        id: indicator
        objectName: root.objectNamePrefix + "detailTabIndicator"
        y: root.tabBoxTop + root.tabBoxHeight - thickness
        thickness: Theme.detailTabIndicatorHeight
        rounded: true
        lineColor: Theme.accent
        property real progress: 1
        property rect origin
        readonly property real targetX: root.activeTabItem ? root.activeTabItem.x + root.activeTabItem.titleCenter - targetWidth / 2 : 0
        readonly property real targetWidth: root.activeTabItem ? Theme.detailTabIndicatorWidth : 0
        readonly property real leftTravel: targetX - origin.x
        readonly property real rightTravel: targetX + targetWidth - origin.x - origin.width
        // Ease the leading edge ahead of the trailing edge. Limit each end
        // to half a tab height even when jumping across the entire strip.
        readonly property real stretch: progress * (1 - progress) * Math.min(2 * root.tabBoxHeight, Math.abs(leftTravel), Math.abs(rightTravel))
        x: targetX - leftTravel * (1 - progress) - stretch
        width: targetWidth + (origin.width - targetWidth) * (1 - progress) + 2 * stretch
    }
    RowLayout {
        id: tabRow
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: implicitWidth
        spacing: Theme.detailTabSpacing
        Repeater {
            id: tabs
            model: root.shownLabels
            onItemAdded: (index, item) => {
                if (index === root.shownIndex)
                    root.activeTabItem = item;
            }
            onItemRemoved: (index, item) => {
                if (root.activeTabItem === item)
                    root.activeTabItem = null;
            }
            delegate: DetailTab {
                id: tab
                titleCenter: contentItem.x + label.x + label.titleCenter
                required property int index
                required property string modelData
                readonly property string extensionGlyph: root.nativeIndex(index) < 0 ? (root.displayedEntries[index]?.glyph || "") : ""
                objectName: root.nativeIndex(tab.index) >= 0 && root.objectNames.length > root.nativeIndex(tab.index) ? root.objectNames[root.nativeIndex(tab.index)] : root.objectNamePrefix + "detailTab-" + tab.index
                enabled: root.available(tab.index)
                flat: true
                padding: 0
                leftPadding: 0
                rightPadding: 0
                hoverEnabled: true
                activeFocusOnTab: activeFocus || tab.index === root.shownIndex
                background: null
                implicitHeight: root.tabBoxHeight
                Layout.preferredHeight: root.tabBoxHeight
                Layout.fillHeight: false
                Layout.alignment: Qt.AlignVCenter
                Accessible.role: Accessible.PageTab
                Accessible.name: tab.modelData
                Accessible.selected: tab.index === root.shownIndex
                property bool selectedAtFirstPress: false
                property double firstPress: 0
                onPressed: {
                    const now = Date.now();
                    if (now - firstPress > Application.styleHints.mouseDoubleClickInterval) {
                        selectedAtFirstPress = index === root.shownIndex && root.nativeIndex(index) >= 0;
                        firstPress = now;
                    }
                }
                onDoubleClicked: {
                    if (selectedAtFirstPress && index === root.shownIndex)
                        root.returnRequested();
                    firstPress = 0;
                }
                onClicked: root.selectTab(tab.index)
                function select(next: int): void {
                    const item = tabs.itemAt(next);
                    if (!item)
                        return;
                    if (!root.available(next))
                        return;
                    root.selectTab(next);
                    item.forceActiveFocus();
                }
                function move(direction: int): void {
                    for (let i = 1; i <= root.shownLabels.length; ++i) {
                        const next = (tab.index + direction * i + root.shownLabels.length) % root.shownLabels.length;
                        if (root.available(next)) {
                            select(next);
                            return;
                        }
                    }
                }
                Keys.onRightPressed: move(1)
                Keys.onLeftPressed: move(-1)
                Keys.onPressed: event => {
                    if (event.key === Qt.Key_Home) {
                        select(0);
                        event.accepted = true;
                    } else if (event.key === Qt.Key_End) {
                        select(root.shownLabels.length - 1);
                        event.accepted = true;
                    }
                }
                contentItem: Item {
                    implicitWidth: label.implicitWidth + (glyphLoader.active ? 22 : 0)
                    implicitHeight: root.tabBoxHeight
                    Loader {
                        id: glyphLoader
                        active: tab.extensionGlyph.length > 0
                        width: active ? 14 : 0
                        height: 14
                        y: label.firstLineInkCenter - height / 2
                        sourceComponent: EchoIcon {
                            name: tab.extensionGlyph
                            color: label.color
                        }
                    }
                    EchoDetailTabLabel {
                        id: label
                        objectName: root.objectNamePrefix + "detailTabLabel-" + tab.index
                        anchors.left: parent.left
                        anchors.leftMargin: glyphLoader.active ? 22 : 0
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 4
                        text: tab.modelData
                        // Active and hovered labels use the main text color; the underline carries the accent.
                        font: Theme.font(root.labelPixelSize, root.labelWeight)
                        color: tab.index === root.shownIndex || tab.hovered ? Theme.text : Theme.secondaryText
                        badgeName: root.objectNamePrefix + "detailTabBadge-" + tab.index
                        count: root.countVisible(tab.index) ? root.counts[root.nativeIndex(tab.index)] : undefined
                        Behavior on color {
                            enabled: selectionMotion.allowed && Theme.colorFeedbackDuration > 0
                            ColorAnimation {
                                duration: Theme.colorFeedbackDuration
                                easing.type: Easing.BezierSpline
                                easing.bezierCurve: Theme.easeStandard
                            }
                        }
                    }
                }
            }
        }
    }
}
