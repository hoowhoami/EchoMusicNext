pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

// An image list belongs to the caller. Clipboard permissions and menus stay
// with the feature that owns the images.
EchoDialog {
    id: dialog
    objectName: "imagePreview"
    required property var images
    property int index: 0
    property bool menuVisible: false
    property bool copyEnabled: false
    property url fallbackSource
    signal copyRequested(string source)
    signal menuRequested(Item anchor, point position, string source)
    readonly property string current: images[index]?.url || ""
    preferredWidth: 860
    windowHeightMargin: 80
    function step(delta: int): void {
        index = (index + images.length + delta) % images.length;
    }
    Shortcut {
        sequences: [StandardKey.Copy]
        enabled: dialog.copyEnabled && dialog.opened && !dialog.menuVisible
        onActivated: dialog.copyRequested(dialog.current)
    }
    Shortcut {
        sequence: "Left"
        enabled: dialog.images.length > 1 && dialog.opened && !dialog.menuVisible
        onActivated: dialog.step(-1)
    }
    Shortcut {
        sequence: "Right"
        enabled: dialog.images.length > 1 && dialog.opened && !dialog.menuVisible
        onActivated: dialog.step(1)
    }
    body: Component {
        ColumnLayout {
            spacing: 12
            MouseArea {
                id: stage
                objectName: "imagePreviewStage"
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(0, Math.min(640, dialog.bodyHeightLimit - (nav.visible ? 44 : 0)))
                Layout.minimumHeight: 0
                clip: true
                acceptedButtons: Qt.LeftButton
                readonly property bool ready: picture.status === Image.Ready && dialog.opened && !dialog.menuVisible
                property real steps: 0
                readonly property real stepFactor: 1.2
                readonly property real zoom: Math.pow(stepFactor, steps)
                // PreserveAspectFit leaves margins. Only the actual painted image can pan.
                readonly property real limitX: Math.max(0, (picture.paintedWidth * zoom - width) / 2)
                readonly property real limitY: Math.max(0, (picture.paintedHeight * zoom - height) / 2)
                property bool panning: false
                property bool allowMomentum: false
                property point lastPoint
                cursorShape: panning ? Qt.ClosedHandCursor : ready && (limitX > 0 || limitY > 0) ? Qt.OpenHandCursor : Qt.ArrowCursor
                function resetView(): void {
                    panning = false;
                    allowMomentum = false;
                    steps = 0;
                    picture.x = 0;
                    picture.y = 0;
                }
                function pan(x: real, y: real): void {
                    picture.x = Math.max(-limitX, Math.min(limitX, x));
                    picture.y = Math.max(-limitY, Math.min(limitY, y));
                }
                function zoomBy(delta: real, x: real, y: real): void {
                    allowMomentum = false;
                    const next = Math.max(-4, Math.min(10, steps + delta));
                    const ratio = Math.pow(stepFactor, next - steps);
                    const dx = x - width / 2;
                    const dy = y - height / 2;
                    const offsetX = dx + (picture.x - dx) * ratio;
                    const offsetY = dy + (picture.y - dy) * ratio;
                    steps = Math.abs(next) < 0.000001 ? 0 : next;
                    if (steps <= 0)
                        panning = false;
                    pan(offsetX, offsetY);
                }
                onLimitXChanged: picture.x = Math.max(-limitX, Math.min(limitX, picture.x))
                onLimitYChanged: picture.y = Math.max(-limitY, Math.min(limitY, picture.y))
                onReadyChanged: if (!ready)
                    allowMomentum = false
                onWheel: event => {
                    event.accepted = true;
                    if (!ready || pinch.active || panning)
                        return;
                    const pixels = event.pixelDelta;
                    const angle = event.angleDelta;
                    // Cocoa can supply pixels for a notched wheel too. Respect the
                    // device and scroll phase before falling back to pixel-only input.
                    if (event.device?.type === PointerDevice.TouchPad || event.phase !== Qt.NoScrollPhase || (!angle.x && !angle.y)) {
                        // Use native inertia only for a pan that started on this image.
                        if (event.phase === Qt.ScrollMomentum && !allowMomentum)
                            return;
                        allowMomentum = event.phase !== Qt.ScrollEnd && (limitX > 0 || limitY > 0);
                        const movement = pixels.x || pixels.y ? pixels : angle;
                        // Wheel deltas are in window coordinates. The dialog scales its content.
                        pan(picture.x + movement.x / dialog.uiScale, picture.y + movement.y / dialog.uiScale);
                    } else if (angle.y) {
                        zoomBy(Math.max(-3, Math.min(3, angle.y / 120)), event.x, event.y);
                    }
                }
                onPressed: mouse => {
                    allowMomentum = false;
                    panning = ready && (limitX > 0 || limitY > 0);
                    lastPoint = Qt.point(mouse.x, mouse.y);
                }
                onPositionChanged: mouse => {
                    if (!panning)
                        return;
                    pan(picture.x + mouse.x - lastPoint.x, picture.y + mouse.y - lastPoint.y);
                    lastPoint = Qt.point(mouse.x, mouse.y);
                }
                onReleased: panning = false
                onCanceled: panning = false
                onDoubleClicked: resetView()
                ContextMenu.onRequested: position => dialog.menuRequested(stage, position, dialog.current)
                PinchHandler {
                    id: pinch
                    target: null
                    enabled: stage.ready
                    // Native pinches report a relative factor. Share the wheel's anchor and limits.
                    onScaleChanged: delta => {
                        if (active && delta > 0 && delta !== 1)
                            stage.zoomBy(Math.log(delta) / Math.log(stage.stepFactor), centroid.position.x, centroid.position.y);
                    }
                }
                Connections {
                    target: dialog
                    function onIndexChanged(): void {
                        picture.useFallback = false;
                        stage.resetView();
                    }
                    function onAboutToShow(): void {
                        stage.resetView();
                    }
                }
                Shortcut {
                    sequences: ["+", "="]
                    enabled: stage.ready
                    onActivated: stage.zoomBy(1, stage.width / 2, stage.height / 2)
                }
                Shortcut {
                    sequences: ["-", "_"]
                    enabled: stage.ready
                    onActivated: stage.zoomBy(-1, stage.width / 2, stage.height / 2)
                }
                Shortcut {
                    sequence: "0"
                    enabled: stage.ready
                    onActivated: stage.resetView()
                }
                Image {
                    id: picture
                    objectName: "imagePreviewImage"
                    width: stage.width
                    height: stage.height
                    property bool useFallback: false
                    source: useFallback ? dialog.fallbackSource : dialog.current
                    onStatusChanged: {
                        if (status === Image.Error && !useFallback && dialog.fallbackSource.toString() && source !== dialog.fallbackSource)
                            useFallback = true;
                    }
                    sourceSize: Qt.size(2048, 2048)
                    asynchronous: true
                    cache: false
                    fillMode: Image.PreserveAspectFit
                    scale: stage.zoom
                    Accessible.name: dialog.heading
                    Accessible.description: qsTr("双指捏合、滚轮或加减键缩放，放大后双指滑动或拖动平移，双击或按 0 还原")
                }
                Label {
                    objectName: "imagePreviewZoom"
                    visible: stage.zoom !== 1
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: 8
                    text: Math.round(stage.zoom * 100) + "%"
                    color: "white"
                    padding: 2
                    leftPadding: 8
                    rightPadding: 8
                    font: Theme.font(12, Theme.mediumWeight)
                    background: Rectangle {
                        radius: height / 2
                        color: "#a0000000"
                    }
                }
                EchoSpinner {
                    anchors.centerIn: parent
                    visible: picture.status === Image.Loading
                }
                Label {
                    anchors.centerIn: parent
                    visible: picture.status === Image.Error
                    text: qsTr("图片加载失败")
                    color: Theme.floatingSecondaryText
                }
            }
            RowLayout {
                id: nav
                Layout.alignment: Qt.AlignHCenter
                visible: dialog.images.length > 1
                spacing: 12
                EchoSoftButton {
                    text: qsTr("上一张")
                    onClicked: dialog.step(-1)
                }
                Label {
                    text: (dialog.index + 1) + " / " + dialog.images.length
                    color: Theme.floatingText
                    font: Theme.font(13, Theme.mediumWeight)
                }
                EchoSoftButton {
                    text: qsTr("下一张")
                    onClicked: dialog.step(1)
                }
            }
        }
    }
}
