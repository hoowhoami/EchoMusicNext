pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls

ColumnLayout {
    id: editor
    required property real uiScale
    required property size viewport
    required property bool pageActive
    readonly property bool resourceActive: pageActive && visible
    onResourceActiveChanged: {
        if (!resourceActive) {
            fileDialogOwner.close();
            textPickerOwner.close();
        }
    }
    readonly property EchoColorPickerDialog textColorDialog: textPickerOwner.item as EchoColorPickerDialog
    readonly property bool hasImage: Theme.store.backgroundImage.toString() !== ""
    spacing: 12
    Rectangle {
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumHeight: 140
        radius: Theme.mediaRadius
        color: Theme.floatingCard
        DropArea {
            anchors.fill: parent
            onDropped: drop => {
                if (editor.resourceActive && drop.hasUrls && drop.urls.length)
                    Theme.store.importBackground(drop.urls[0]);
            }
        }
        ThemeImageCropper {
            id: cropper
            anchors.fill: parent
            visible: editor.hasImage
            viewport: editor.viewport
        }
        ColumnLayout {
            visible: !editor.hasImage
            anchors.centerIn: parent
            width: parent.width - 24
            spacing: 12
            EchoIcon {
                name: "photo"
                Layout.preferredWidth: 32
                Layout.preferredHeight: 32
                Layout.alignment: Qt.AlignHCenter
                color: Theme.floatingSecondaryText
            }
            Label {
                text: Theme.store.imageImporting ? qsTr("正在加载图片…") : qsTr("选择背景图片")
                font: Theme.font(16, Theme.semiboldWeight)
                color: Theme.floatingText
                Layout.alignment: Qt.AlignHCenter
            }
            EchoButton {
                objectName: "importBackgroundAction"
                colors: Theme.floating
                accent: false
                size: EchoControlSize.Standard
                text: qsTr("选择本地图片")
                enabled: !Theme.store.imageImporting
                Layout.alignment: Qt.AlignHCenter
                onClicked: fileDialogOwner.open()
            }
            Label {
                text: qsTr("或拖入 JPG、PNG、WebP 图片，不超过 20 MB")
                color: Theme.floatingSecondaryText
                font: Theme.font(12, Theme.regularWeight)
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                Layout.fillWidth: true
            }
        }
    }
    GridLayout {
        id: toolbar
        visible: editor.hasImage
        Layout.fillWidth: true
        columnSpacing: 12
        rowSpacing: 8
        columns: width >= imageActions.implicitWidth + columnSpacing + 160 ? 2 : 1
        Label {
            objectName: "backgroundCropHint"
            text: qsTr("拖动选框或四角，选区将居中铺满窗口。")
            font: Theme.font(12, Theme.regularWeight)
            color: Theme.floatingSecondaryText
            wrapMode: Text.Wrap
            Layout.fillWidth: true
            Layout.minimumWidth: 0
        }
        RowLayout {
            id: imageActions
            readonly property real buttonWidth: Math.ceil(Math.max(whole.implicitWidth, reselect.implicitWidth))
            Layout.fillWidth: false
            Layout.alignment: Qt.AlignRight
            spacing: 10
            EchoButton {
                id: whole
                Layout.preferredWidth: imageActions.buttonWidth
                colors: Theme.floating
                accent: false
                size: EchoControlSize.Standard
                objectName: "selectWholeBackgroundAction"
                text: qsTr("选取整图")
                enabled: !Theme.store.imageImporting
                onClicked: cropper.selectWholeImage()
            }
            EchoButton {
                id: reselect
                Layout.preferredWidth: imageActions.buttonWidth
                colors: Theme.floating
                accent: false
                size: EchoControlSize.Standard
                objectName: "reselectBackgroundAction"
                text: Theme.store.imageImporting ? qsTr("正在导入…") : qsTr("重新选图")
                enabled: !Theme.store.imageImporting
                onClicked: fileDialogOwner.open()
            }
        }
    }
    readonly property Component imageSettings: Component {
        ColumnLayout {
            spacing: 10
            enabled: editor.hasImage && !Theme.store.imageImporting
            RowLayout {
                Layout.fillWidth: true
                Layout.minimumHeight: 36
                Label {
                    Layout.fillWidth: true
                    text: qsTr("文字颜色")
                    color: Theme.floatingText
                    font: Theme.font(14, Theme.semiboldWeight)
                }
                EchoButton {
                    colors: Theme.floating
                    accent: false
                    font: Theme.font(13, Theme.regularWeight)
                    background: null
                    objectName: "backgroundTextAction"
                    text: Theme.store.backgroundText.toString().toUpperCase()
                    foreground: Theme.floatingText
                    implicitHeight: 28
                    leftPadding: 32
                    rightPadding: 0
                    onClicked: textPickerOwner.open()
                    Rectangle {
                        x: 0
                        anchors.verticalCenter: parent.verticalCenter
                        width: 24
                        height: 24
                        radius: Theme.detailRadius
                        color: Theme.store.backgroundText
                        EchoDashedFrame {
                            anchors.fill: parent
                            solid: true
                            strokeColor: Theme.floatingBorder
                            radius: Theme.detailRadius
                        }
                    }
                }
            }
            EchoDivider {
                Layout.fillWidth: true
                lineColor: Theme.floating.surfaceOutline
            }
            EchoThemeAppearanceRange {
                stacked: true
                objectName: "backgroundShadeControl"
                Layout.fillWidth: true
                Layout.minimumHeight: 36
                title: qsTr("背景遮罩")
                maximum: 85
                value: Theme.store.backgroundShade
                onMoved: nextValue => Theme.store.setBackgroundShade(Math.round(nextValue))
            }
        }
    }
    Label {
        Layout.fillWidth: true
        visible: text !== ""
        text: Theme.store.imageError
        color: "#ef4444"
        font: Theme.font(12, Theme.regularWeight)
        wrapMode: Text.Wrap
        Accessible.role: Accessible.AlertMessage
    }
    function commitSelection(): void {
        cropper.commitSelection();
    }
    EchoFileDialogLoader {
        id: fileDialogOwner
        hostItem: editor
        sourceComponent: Component {
            EchoFileDialog {
                id: fileDialog
                title: qsTr("选择背景图片")
                nameFilters: [qsTr("背景图片 (*.jpg *.jpeg *.png *.webp)")]
                onAccepted: {
                    if (editor.resourceActive)
                        Theme.store.importBackground(selectedFile);
                }
            }
        }
    }
    EchoPopupLoader {
        id: textPickerOwner
        hostItem: editor
        sourceComponent: Component {
            EchoColorPickerDialog {
                id: textPicker
                title: qsTr("文字颜色")
                uiScale: editor.uiScale
                value: Theme.store.backgroundText.toString()
                presets: ["#ffffff", "#000000", "#eeeeee", "#cccccc", "#999999", "#555555", "#ffe3a3", "#ffb8c7", "#d2baff", "#acd8ff", "#a9e3db", "#c3e7af"]
                onConfirmed: color => {
                    if (editor.resourceActive)
                        Theme.store.setBackgroundText(color);
                }
            }
        }
    }
}
