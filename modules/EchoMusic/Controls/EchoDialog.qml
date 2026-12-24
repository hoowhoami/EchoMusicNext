pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

Dialog {
    id: dialog
    EchoPopupLifecycle {
        surface: dialog
        suspensionExempt: dialog.verificationSurface
    }
    // Only the active security verification dialog may bypass the input cover.
    property bool verificationSurface: false
    // Protected host-owned tools may opt out of plugin targeting.
    property string echoUiSurface: ""
    // Optional for a modeless dialog opened by a persistent button. Modal
    // dialogs keep their overlay parent and input-blocking semantics.
    property Item triggerItem: null
    readonly property Item placementItem: triggerItem && !modal ? triggerItem.Overlay.overlay : parent
    readonly property rect triggerRect: triggerGeometry.rect
    property real uiScale: 1
    property real preferredWidth: 420
    property int headingPixelSize: 18
    property int descriptionPixelSize: 14
    property alias descriptionTextFormat: descriptionLabel.textFormat
    property alias descriptionLineLimit: descriptionLabel.maximumLineCount
    property alias descriptionElide: descriptionLabel.elide
    property real descriptionSpacing: 8
    property string heading: ""
    property string headingGlyph: ""
    property string description: ""
    property int headingCount: -1
    property bool closable: true
    property bool managedDismiss: false
    property real windowHeightMargin: 240
    property real maximumHeight: Infinity
    signal dismissRequested
    function requestDismiss(): void {
        if (managedDismiss)
            dismissRequested();
        else
            close();
    }
    // Scroll-owning bodies reach the edge and supply their own 24px content inset.
    // Ordinary bodies receive that inset here.
    property bool flushBody: false
    property Component body
    property bool loading: false
    property string loadingText: qsTr("正在加载…")
    property Component loadingComponent: null
    property string errorMessage: ""
    readonly property Item bodyItem: bodyLoader.item
    readonly property bool bodyReady: bodyLoader.componentReady
    readonly property bool contentReady: bodyLoader.contentReady
    signal bodyLoaded
    signal bodyFailed
    // URL-based adapters share the same native reveal boundary as QML bodies.
    function loadBody(source: url, properties: var, loadingSource: url): void {
        bodyLoader.loadingSource = loadingSource;
        bodyLoader.load(source, properties);
    }
    property Component footerContent
    property Component headerActions
    // Entrances may name the control or refine its accessible label; layout,
    // hit target and dismissal stay owned by this shared dialog.
    readonly property alias closeButton: sharedClose
    readonly property real bodyHeightLimit: Math.max(0, (placementItem ? Math.min(maximumHeight, placementItem.height / uiScale - windowHeightMargin) : 600) - topPadding - bottomPadding - headingRow.implicitHeight - (descriptionLabel.visible ? descriptionLabel.implicitHeight + dialog.descriptionSpacing : 0) - footerLoader.implicitHeight - 24)
    parent: triggerItem && !modal ? triggerItem : Overlay.overlay
    scale: uiScale
    transformOrigin: Popup.TopLeft
    width: Math.min(preferredWidth, placementItem ? Math.max(0, placementItem.width / uiScale - 32) : preferredWidth)
    implicitHeight: content.implicitHeight + topPadding + bottomPadding
    height: Math.min(maximumHeight, implicitHeight, placementItem ? Math.max(120, placementItem.height / uiScale - windowHeightMargin) : implicitHeight)
    property real placementX: placementItem ? (placementItem.width - width * uiScale) / 2 : 0
    property real placementY: placementItem ? Math.max(12 * uiScale, placementItem.height * 0.46 - height * uiScale / 2) : 0
    readonly property point parentPosition: {
        const anchor = triggerGeometry.rect;
        return triggerItem && !modal && placementItem ? triggerItem.mapFromItem(placementItem, placementX, placementY) : Qt.point(placementX, placementY);
    }
    x: parentPosition.x
    y: parentPosition.y
    EchoPopupAnchor {
        id: triggerGeometry
        item: dialog.triggerItem && !dialog.modal ? dialog.triggerItem : null
        coordinateItem: dialog.placementItem
    }
    modal: true
    focus: true
    Shortcut {
        sequence: "Escape"
        enabled: dialog.enabled && dialog.visible && dialog.managedDismiss && dialog.closable && dialog.activeFocus
        onActivated: dialog.requestDismiss()
    }
    padding: 24
    rightPadding: 0
    header: null
    footer: null
    closePolicy: Popup.CloseOnEscape | (triggerItem && !modal ? Popup.CloseOnPressOutsideParent : Popup.CloseOnPressOutside)
    Overlay.modal: Rectangle {
        id: dimSurface
        readonly property string echoUiSurface: dialog.echoUiSurface
        color: Theme.dark ? "#5c000000" : "#4d000000"
        EchoPopupDismissGuard {
            overlay: dimSurface.parent
            dimmer: dimSurface
            enabled: dialog.enabled && dialog.visible && dialog.managedDismiss && dialog.closable
            onOutsidePressed: dialog.requestDismiss()
        }
    }
    background: EchoPopupSurface {
        readonly property string echoUiSurface: dialog.echoUiSurface
        radius: Theme.popoverRadius
        // Match anchored effect popovers in both light and dark palettes.
        border.width: 0
        dialogShadow: true
    }
    contentItem: ColumnLayout {
        id: content
        readonly property string echoUiSurface: dialog.echoUiSurface
        spacing: 8
        RowLayout {
            id: headingRow
            objectName: "dialogHeading"
            Layout.fillWidth: true
            Layout.fillHeight: false
            Layout.rightMargin: 24
            spacing: 12
            EchoButtonContent {
                visible: dialog.headingGlyph.length > 0
                Layout.alignment: Qt.AlignTop
                Layout.fillWidth: true
                Layout.fillHeight: false
                Layout.minimumWidth: 0
                Layout.topMargin: 2
                horizontalAlignment: Qt.AlignLeft
                text: dialog.heading
                glyph: dialog.headingGlyph
                glyphSize: 18
                spacing: 8
                lineHeight: 28
                color: Theme.floatingText
                iconColor: Theme.floating.accentText
                font: Theme.font(dialog.headingPixelSize, Theme.boldWeight)
            }
            EchoCountLabel {
                id: titleLabel
                badgeName: "dialogHeadingBadge"
                countEnabled: dialog.headingCount >= 0
                count: dialog.headingCount
                visible: dialog.headingGlyph.length === 0
                objectName: "dialogHeadingTitle"
                Layout.alignment: Qt.AlignTop
                Layout.fillWidth: true
                Layout.fillHeight: false
                Layout.minimumWidth: 0
                // Center the 28px title line against 32px controls.
                Layout.topMargin: 2
                text: dialog.heading
                color: Theme.floatingText
                font: Theme.font(dialog.headingPixelSize, Theme.boldWeight)
                lineHeight: 28
                wrap: true
                wrapTags: true
            }
            RowLayout {
                Layout.alignment: Qt.AlignTop
                Layout.fillWidth: false
                Layout.fillHeight: false
                spacing: 8
                Loader {
                    id: headerLoader
                    objectName: "dialogHeaderActions"
                    Layout.fillHeight: false
                    visible: dialog.headerActions !== null
                    sourceComponent: dialog.headerActions
                }
                EchoDialogCloseButton {
                    id: sharedClose
                    surface: dialog
                    visible: dialog.closable
                    objectName: "dialogCloseButton"
                    onClicked: dialog.requestDismiss()
                }
            }
        }
        Label {
            id: descriptionLabel
            visible: dialog.description.length > 0
            Layout.fillWidth: true
            Layout.rightMargin: 24
            text: dialog.description
            Layout.bottomMargin: dialog.descriptionSpacing - content.spacing
            color: Theme.floatingSecondaryText
            font: Theme.font(dialog.descriptionPixelSize, Theme.regularWeight)
            wrapMode: Text.Wrap
        }
        EchoAsyncContent {
            id: bodyLoader
            objectName: "dialogBody"
            Layout.fillWidth: true
            Layout.rightMargin: dialog.flushBody ? 0 : 24
            Layout.fillHeight: true
            Layout.preferredHeight: Math.min(implicitHeight, dialog.bodyHeightLimit)
            colors: Theme.floating
            sourceComponent: dialog.body
            busy: dialog.loading
            loadingText: dialog.loadingText
            loadingComponent: dialog.loadingComponent
            errorTitle: dialog.heading
            errorMessage: dialog.errorMessage
            onLoaded: dialog.bodyLoaded()
            onFailed: dialog.bodyFailed()
            clip: true
        }
        Loader {
            id: footerLoader
            objectName: "dialogFooter"
            visible: dialog.footerContent !== null
            Layout.fillWidth: true
            Layout.rightMargin: 24
            Layout.topMargin: visible ? 8 : 0
            Layout.preferredHeight: (item as Item) ? (item as Item).implicitHeight : 0
            sourceComponent: dialog.footerContent
        }
    }
    EchoPopupMotion {
        id: appearance
        surface: dialog
        fromY: 0
        exitDuration: Theme.exitDuration
    }
    enter: appearance.enter
    exit: appearance.exit
}
