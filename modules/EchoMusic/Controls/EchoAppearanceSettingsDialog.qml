pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls

EchoDialog {
    id: dialog
    objectName: "appearanceSettingsDialog"
    required property AppearanceEntry entry
    onEntryChanged: if (!entry && visible)
        requestDismiss()
    heading: entry ? qsTr("%1 设置").arg(entry.title) : qsTr("外观设置")
    readonly property bool standard: entry !== null && entry.settingsSections.length > 0
    readonly property bool pluginFirst: !entry || entry.settingsOrder === "pluginFirst"
    readonly property bool combined: standard && entry !== null && entry.hasSettingsComponent
    Connections {
        target: dialog.entry?.configuration ?? null
        function onChanged(): void {
            if (!dialog.entry?.configuration.active)
                dialog.requestDismiss();
        }
    }
    Component {
        id: standardForm
        EchoThemeStandardSettings {
            sections: dialog.entry?.settingsSections ?? []
            defaultMode: dialog.entry?.defaultMode ?? "system"
            values: dialog.entry?.configuration.values ?? ({})
            uiScale: dialog.uiScale
            onPatched: patch => dialog.entry?.configuration.patch(patch)
        }
    }
    preferredWidth: 640
    maximumHeight: 760
    windowHeightMargin: 120
    flushBody: true
    body: Component {
        Flickable {
            id: viewport
            implicitHeight: contentHeight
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
                // EchoDialog already owns the left inset; only reserve its right edge.
                width: Math.max(0, viewport.width - 24)
                spacing: 16
                Loader {
                    active: dialog.standard && !dialog.pluginFirst
                    visible: active
                    Layout.fillWidth: true
                    sourceComponent: standardForm
                }
                EchoDivider {
                    visible: dialog.combined && !dialog.pluginFirst
                    Layout.fillWidth: true
                    lineColor: Theme.floating.surfaceOutline
                }
                AppearanceHost {
                    id: form
                    visible: dialog.entry !== null && dialog.entry.hasSettingsComponent
                    objectName: "appearanceSettingsHost"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(1, implicitHeight)
                    entry: dialog.entry
                    placement: "settings"
                    resourceActive: dialog.visible
                }
                EchoDivider {
                    visible: dialog.combined && dialog.pluginFirst
                    Layout.fillWidth: true
                    lineColor: Theme.floating.surfaceOutline
                }
                Loader {
                    active: dialog.standard && dialog.pluginFirst
                    visible: active
                    Layout.fillWidth: true
                    sourceComponent: standardForm
                }
                Label {
                    Layout.fillWidth: true
                    visible: (!dialog.standard && !form.available) || dialog.entry && dialog.entry.errorMessage.length > 0
                    text: dialog.entry && dialog.entry.errorMessage.length ? dialog.entry.errorMessage : qsTr("此主题未提供专属设置")
                    color: Theme.floatingSecondaryText
                    font: Theme.font(13, Theme.regularWeight)
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    text: dialog.entry ? dialog.entry.configuration.errorMessage : ""
                    visible: text.length > 0
                    color: Theme.floating.dangerText
                    font: Theme.font(12, Theme.regularWeight)
                    wrapMode: Text.Wrap
                }
            }
        }
    }
    footerContent: Component {
        RowLayout {
            Item {
                Layout.fillWidth: true
            }
            EchoSoftButton {
                objectName: "appearanceSettingsReset"
                text: qsTr("恢复默认")
                colors: Theme.floating
                enabled: dialog.entry !== null && dialog.entry.configuration.active
                onClicked: dialog.entry.configuration.reset()
            }
            EchoButton {
                objectName: "applyExtensionTheme"
                colors: Theme.floating
                text: qsTr("应用此主题")
                visible: dialog.entry !== null && dialog.entry.kind === "theme" && Theme.store.extensions.selectedTheme !== dialog.entry.key
                onClicked: if (dialog.entry && Theme.store.extensions.chooseTheme(dialog.entry.key))
                    dialog.close()
            }
        }
    }
}
