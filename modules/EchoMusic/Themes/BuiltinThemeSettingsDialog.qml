pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

EchoDialog {
    id: dialog
    objectName: "builtinThemeSettingsDialog"
    required property string themeKey
    readonly property bool custom: themeKey === "custom"
    readonly property var sections: Theme.store.builtinSections(themeKey)
    heading: qsTr("%1 设置").arg(Theme.store.extensions.builtinTitle(themeKey))
    preferredWidth: custom ? 980 : 520
    maximumHeight: 780
    windowHeightMargin: 80
    flushBody: true
    onAboutToShow: if (custom)
        Theme.store.previewBackground()
    onAboutToHide: if (custom)
        Theme.store.endBackgroundPreview()
    signal commitSelection
    body: Component {
        RowLayout {
            id: body
            readonly property real columnSpace: width - 24 - 2 * spacing - divider.implicitWidth
            readonly property real settingsMinimum: 266
            readonly property bool split: dialog.custom && columnSpace > settingsMinimum * 2 && dialog.bodyHeightLimit >= 300
            spacing: width < 800 ? 12 : 20

            Item {
                id: previewPane
                visible: body.split
                Layout.fillWidth: true
                Layout.fillHeight: true
                // Expanding the accent palette must not resize the crop canvas.
                Layout.preferredHeight: 540
                // Keep the crop selection and child dialogs alive while resizing.
                Loader {
                    id: imageLoader
                    parent: body.split ? previewPane : inlinePane
                    anchors.fill: parent
                    active: dialog.custom
                    sourceComponent: ThemeImageEditor {
                        id: editor
                        objectName: "themeImageEditor"
                        pageActive: dialog.visible
                        uiScale: dialog.uiScale
                        viewport: Qt.size(dialog.parent?.width ?? dialog.width, dialog.parent?.height ?? dialog.height)
                        Connections {
                            target: dialog
                            function onCommitSelection(): void {
                                editor.commitSelection();
                            }
                        }
                    }
                }
            }
            EchoDivider {
                id: divider
                objectName: "themeEditorDivider"
                visible: body.split
                orientation: Qt.Vertical
                Layout.fillHeight: true
                lineColor: Theme.floating.surfaceOutline
            }
            Flickable {
                id: viewport
                objectName: "builtinSettingsViewport"
                Layout.fillWidth: !body.split
                Layout.preferredWidth: body.split ? Math.max(body.settingsMinimum, body.columnSpace * 0.35) + 24 : implicitWidth
                Layout.fillHeight: true
                implicitHeight: body.split ? 0 : contentHeight
                contentWidth: width
                contentHeight: content.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                clip: true
                ScrollBar.vertical: EchoPopupScrollBar {
                    surface: dialog
                    view: viewport
                    resourceActive: dialog.visible
                }
                ColumnLayout {
                    id: content
                    width: Math.max(0, viewport.width - 24)
                    spacing: 10
                    Item {
                        id: inlinePane
                        visible: dialog.custom && !body.split
                        Layout.fillWidth: true
                        Layout.preferredHeight: 320
                    }
                    Loader {
                        Layout.fillWidth: true
                        visible: active
                        active: dialog.custom
                        sourceComponent: (imageLoader.item as ThemeImageEditor)?.imageSettings ?? null
                    }
                    EchoDivider {
                        visible: dialog.custom
                        Layout.fillWidth: true
                        lineColor: Theme.floating.surfaceOutline
                    }
                    EchoThemeStandardSettings {
                        stacked: dialog.custom
                        Layout.fillWidth: true
                        uiScale: dialog.uiScale
                        sections: dialog.sections
                        values: Theme.store.builtinProfiles[dialog.themeKey]
                        onPatched: patch => Theme.store.patchBuiltinProfile(dialog.themeKey, patch)
                    }
                }
            }
        }
    }
    footerContent: Component {
        RowLayout {
            spacing: 10
            Item {
                Layout.fillWidth: true
            }
            EchoSoftButton {
                objectName: dialog.custom ? "resetBackgroundAction" : "resetAppearanceAction"
                text: qsTr("恢复默认")
                colors: Theme.floating
                enabled: !dialog.custom || !Theme.store.imageImporting
                onClicked: {
                    Theme.store.resetBuiltinProfile(dialog.themeKey);
                    if (dialog.custom)
                        Theme.store.resetBackgroundAdjustments();
                }
            }
            EchoSoftButton {
                objectName: "revertBackgroundAction"
                visible: dialog.custom
                colors: Theme.floating
                text: qsTr("还原")
                enabled: Theme.store.backgroundPreview || Theme.store.imageImporting
                onClicked: Theme.store.cancelBackground(true)
            }
            EchoButton {
                objectName: dialog.custom ? "applyBackgroundAction" : "applyBuiltinTheme"
                text: dialog.custom ? qsTr("应用") : qsTr("应用此主题")
                colors: Theme.floating
                visible: dialog.custom || Theme.store.themeKey !== dialog.themeKey || Theme.store.extensions.theme !== null
                enabled: !dialog.custom || (!Theme.store.imageImporting && Theme.store.backgroundImage.toString() !== "")
                onClicked: {
                    if (dialog.custom)
                        dialog.commitSelection();
                    if (dialog.custom ? Theme.store.applyBackground() : Theme.store.selectBuiltinTheme(dialog.themeKey))
                        dialog.close();
                }
            }
        }
    }
}
