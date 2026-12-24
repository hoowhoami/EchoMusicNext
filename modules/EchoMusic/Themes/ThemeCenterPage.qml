pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Shell
import EchoMusic.Theme
import EchoMusic.Controls

RoutePage {
    id: page
    objectName: "themeCenterPage"
    property WindowController windowService: null
    Component.onDestruction: {
        Theme.store.endBackgroundPreview();
        Theme.store.extensions.cancelPreview();
    }
    onPageActiveChanged: {
        if (!pageActive) {
            Theme.store.endBackgroundPreview();
            Theme.store.extensions.cancelPreview();
            extensionSettingsOwner.close();
            builtinOwner.close();
        }
    }
    ColumnLayout {
        id: pageLayout
        anchors.fill: parent
        anchors.leftMargin: Theme.pageHorizontalInset
        anchors.rightMargin: Theme.pageHorizontalInset
        anchors.topMargin: 26
        readonly property int bottomInset: 20
        anchors.bottomMargin: bottomInset
        spacing: 0
        RowLayout {
            Layout.fillHeight: false
            objectName: "themeHeading"
            Layout.fillWidth: true
            Layout.bottomMargin: 20
            spacing: 16
            ColumnLayout {
                Layout.fillHeight: false
                Layout.fillWidth: false
                spacing: 8
                Label {
                    text: qsTr("个性主题")
                    color: Theme.text
                    font: Theme.spacedFont(28, Theme.strongWeight, -0.5)
                }
                RowLayout {
                    Layout.fillHeight: false
                    spacing: 6
                    Rectangle {
                        implicitWidth: 6
                        implicitHeight: 6
                        radius: 3
                        color: Theme.accent
                    }
                    Label {
                        text: ((Theme.store.backgroundPreview || Theme.store.extensions.previewing) ? qsTr("预览中 · ") : qsTr("正在使用 · ")) + (!Theme.store.backgroundPreview && Theme.store.extensions.theme ? Theme.store.extensions.theme.title : Theme.store.extensions.builtinTitle(Theme.store.themeKey))
                        color: Theme.secondaryText
                        font: Theme.font(12, Theme.regularWeight)
                    }
                }
            }
        }
        RowLayout {
            objectName: "temporaryAppearanceNotice"
            visible: Theme.store.temporaryAppearance.length > 0
            Layout.fillWidth: true
            Layout.bottomMargin: visible ? 16 : 0
            Label {
                Layout.fillWidth: true
                text: qsTr("插件外观覆盖：") + Theme.store.temporaryAppearance.map(row => row.pluginName).filter((name, index, all) => all.indexOf(name) === index).join("、")
                elide: Text.ElideRight
                color: Theme.secondaryText
                font: Theme.font(12, Theme.regularWeight)
            }
            EchoSoftButton {
                objectName: "manageTemporaryAppearance"
                text: qsTr("管理插件")
                glyph: "puzzle"
                onClicked: page.router.navigate("plugins")
            }
        }
        EchoPageScrollContainer {
            id: viewport
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: -Theme.pageHorizontalInset
            Layout.rightMargin: -Theme.pageHorizontalInset
            pageActive: page.pageActive
            scrollView: catalog
            resetViews: [catalog]
            Flickable {
                id: catalog
                objectName: "themeCatalogScroll"
                x: Theme.pageHorizontalInset
                y: 2
                width: Math.max(0, parent.width - Theme.pageHorizontalInset * 2)
                height: Math.max(0, parent.height - 2)
                interactive: visible && page.pageActive
                clip: true
                contentWidth: width
                contentHeight: groups.height
                boundsBehavior: Flickable.StopAtBounds
                Column {
                    id: groups
                    width: catalog.width
                    spacing: 24
                    Repeater {
                        model: ["default", "solid", "dynamic"]
                        delegate: Column {
                            id: group
                            required property string modelData
                            readonly property AppearanceListModel candidates: Theme.store.extensions.themeGroup(modelData)
                            width: groups.width
                            visible: candidates.count > 0
                            spacing: 14
                            RowLayout {
                                width: parent.width
                                spacing: 16
                                Label {
                                    text: group.modelData === "default" ? qsTr("静态") : group.modelData === "solid" ? qsTr("纯色") : qsTr("动态")
                                    color: Theme.text
                                    font: Theme.font(14, Theme.semiboldWeight)
                                }
                                EchoDivider {
                                    lineColor: Theme.subtleBorder
                                    Layout.fillWidth: true
                                }
                            }
                            EchoVirtualGridSection {
                                id: section
                                width: group.width + 18
                                columns: Math.max(1, Math.floor(width / 218))
                                cellHeight: (cellWidth - 38) / 1.6 + 20 + 10 + EchoControlSize.heightFor(EchoControlSize.Compact) + 4 + Theme.font(12, Theme.regularWeight).pixelSize * 1.6 * 2 + 24
                                scrollView: catalog
                                displayMarginEnd: viewport.playerUnderlap > 0 ? viewport.playerUnderlap + pageLayout.bottomInset : 0
                                contentTop: group.y + y
                                resourceActive: catalog.visible && page.pageActive
                                model: group.candidates
                                itemCount: group.candidates.count
                                onViewChanged: if (view)
                                    view.objectName = group.modelData === "default" ? "themeCatalog" : "themeCatalog-" + group.modelData
                                delegate: ThemeCatalogCard {
                                    required property string entryKey
                                    required property string title
                                    required property var model
                                    required property url preview
                                    required property AppearanceEntry entry
                                    width: section.cellWidth - 18
                                    description: model.description
                                    themeName: title
                                    previewSource: preview
                                    variants: model.variants || ({})
                                    extension: entry !== null
                                    objectName: "themeCard-" + entryKey
                                    hasSettings: model.hasSettings === true
                                    builtinKey: extension ? "" : entryKey
                                    selected: model.selected === true
                                    onChosen: {
                                        if (extension)
                                            Theme.store.extensions.chooseTheme(entryKey);
                                        else if (!Theme.store.selectBuiltinTheme(entryKey))
                                            builtinOwner.open({
                                                themeKey: entryKey
                                            });
                                    }
                                    onPreviewRequested: Theme.store.extensions.previewTheme(entryKey)
                                    onSettingsRequested: {
                                        if (extension)
                                            extensionSettingsOwner.open({
                                                entry: entry
                                            });
                                        else
                                            builtinOwner.open({
                                                themeKey: entryKey
                                            });
                                    }
                                }
                            }
                        }
                    }
                }
                ScrollBar.vertical: EchoPageScrollBar {
                    view: catalog
                    container: viewport
                    viewActive: catalog.visible
                }
            }
        }
    }
    EchoPopupLoader {
        id: builtinOwner
        objectName: "builtinThemeSettingsOwner"
        hostItem: page
        sourceComponent: Component {
            BuiltinThemeSettingsDialog {
                uiScale: page.settings.uiScale
            }
        }
    }
    EchoPopupLoader {
        id: extensionSettingsOwner
        hostItem: page
        sourceComponent: Component {
            EchoAppearanceSettingsDialog {
                uiScale: page.settings.uiScale
            }
        }
    }
}
