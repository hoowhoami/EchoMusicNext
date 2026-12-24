pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls

ColumnLayout {
    id: form
    required property var sections
    required property var values
    required property real uiScale
    property bool supportsWindowFrost: Theme.store.supportsWindowFrost
    property string windowAppearanceError: Theme.store.windowAppearanceError
    readonly property list<string> accentPresets: ["#0071e3", "#ef4444", "#ec4899", "#8b5cf6", "#6366f1", "#0ea5e9", "#14b8a6", "#22c55e", "#f59e0b", "#f97316"]
    readonly property color customColor: values.customAccent ?? "#0071e3"
    property string defaultMode: "system"
    readonly property list<string> accents: ["theme", "cover", "custom"]
    signal patched(var patch)
    property bool stacked: false
    spacing: stacked ? 10 : 12

    component Heading: Label {
        color: Theme.floatingText
        font: Theme.font(14, Theme.semiboldWeight)
    }
    component Choice: GridLayout {
        required property string title
        columns: form.stacked ? 1 : 2
        columnSpacing: 12
        rowSpacing: 6
        Heading {
            Layout.fillWidth: true
            text: parent.title
            wrapMode: Text.Wrap
        }
    }
    component Selector: EchoSelect {
        colors: Theme.floating
        Layout.fillWidth: form.stacked
        Layout.preferredWidth: 184
    }
    component FrostHint: Label {
        Layout.fillWidth: true
        visible: text !== ""
        text: !form.supportsWindowFrost ? qsTr("此设备暂不支持窗口毛玻璃。") : form.windowAppearanceError || (form.values.windowFrosted === true && form.values.transparency === 0 ? qsTr("提高透明度可看到窗口后方的模糊效果。") : "")
        color: Theme.floatingSecondaryText
        font: Theme.font(12, Theme.regularWeight)
        wrapMode: Text.Wrap
    }
    Repeater {
        model: form.sections
        delegate: ColumnLayout {
            id: section
            required property int index
            spacing: form.spacing
            required property var modelData
            readonly property string key: modelData.id
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            EchoDivider {
                visible: form.stacked && section.index > 0
                Layout.fillWidth: true
                lineColor: Theme.floating.surfaceOutline
            }
            Loader {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.minimumHeight: form.stacked ? 0 : 36
                sourceComponent: {
                    switch (section.key) {
                    case "solidColor":
                        return solid;
                    case "colorMode":
                        return mode;
                    case "accent":
                        return accent;
                    case "atmosphere":
                        return atmosphere;
                    case "backgroundShade":
                    case "panelOpacity":
                    case "transparency":
                        return range;
                    default:
                        return frost;
                    }
                }
            }
            Component {
                id: range
                EchoThemeAppearanceRange {
                    stacked: form.stacked
                    objectName: section.key === "transparency" ? "skinTransparencyControl" : section.key + "Control"
                    title: section.key === "backgroundShade" ? qsTr("背景遮罩") : section.key === "panelOpacity" ? qsTr("播放栏遮罩") : qsTr("窗口透明度")
                    minimum: section.modelData.min
                    maximum: section.modelData.max
                    value: form.values[section.key]
                    onMoved: nextValue => form.patched({
                            [section.key]: Math.round(nextValue)
                        })
                }
            }
            Component {
                id: frost
                ColumnLayout {
                    id: glass
                    readonly property bool windowFrost: section.key === "windowFrost"
                    readonly property string field: windowFrost ? "windowFrosted" : "floatingFrosted"
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        Heading {
                            id: title
                            Layout.fillWidth: true
                            text: glass.windowFrost ? qsTr("窗口毛玻璃") : qsTr("弹出层毛玻璃")
                        }
                        Label {
                            visible: !glass.windowFrost
                            text: qsTr("菜单、弹窗与抽屉")
                            color: Theme.floatingSecondaryText
                            font: Theme.font(12, Theme.regularWeight)
                        }
                        EchoSwitch {
                            objectName: section.key + "Control"
                            colors: Theme.floating
                            enabled: !glass.windowFrost || form.supportsWindowFrost
                            checked: form.values[glass.field]
                            Accessible.name: title.text
                            onToggled: form.patched({
                                [glass.field]: checked
                            })
                        }
                    }
                    FrostHint {
                        objectName: glass.windowFrost ? "windowFrostHint" : ""
                        visible: glass.windowFrost && text !== ""
                    }
                }
            }
        }
    }
    Component {
        id: solid
        EchoThemePaletteGallery {
            selectedColor: form.values.seedColor
            onPicked: color => form.patched({
                    seedColor: color
                })
            onCustomize: picker.open({
                seed: true
            })
        }
    }
    Component {
        id: mode
        Choice {
            title: qsTr("深浅色模式")
            Selector {
                objectName: "themeColorModeControl"
                options: {
                    const modes = [
                        {
                            label: qsTr("跟随软件设置"),
                            value: "inherit"
                        }
                    ];
                    if (form.defaultMode === "light" || form.defaultMode === "dark")
                        modes.push({
                            label: qsTr("主题默认"),
                            value: "default"
                        });
                    modes.push({
                        label: qsTr("跟随系统"),
                        value: "system"
                    }, {
                        label: qsTr("浅色"),
                        value: "light"
                    }, {
                        label: qsTr("深色"),
                        value: "dark"
                    });
                    return modes;
                }
                value: form.values.colorMode
                Accessible.name: qsTr("深浅色模式")
                onValueEdited: nextValue => form.patched({
                        colorMode: nextValue
                    })
            }
        }
    }
    Component {
        id: accent
        ColumnLayout {
            spacing: 10
            Choice {
                Layout.fillWidth: true
                title: qsTr("强调色")
                Selector {
                    objectName: "accentSourceControl"
                    model: [qsTr("跟随主题"), qsTr("歌曲封面取色"), qsTr("自选颜色")]
                    currentIndex: form.accents.indexOf(form.values.accentSource)
                    Accessible.name: qsTr("界面强调色来源")
                    onActivated: form.patched({
                        accentSource: form.accents[currentIndex]
                    })
                }
            }
            RowLayout {
                Layout.fillHeight: false
                visible: form.values.accentSource === "custom"
                Layout.alignment: form.stacked ? Qt.AlignLeft : Qt.AlignRight
                Layout.leftMargin: form.stacked ? 5 : 0
                Layout.rightMargin: 5
                Layout.topMargin: 3
                Layout.bottomMargin: 3
                spacing: 9
                Repeater {
                    model: 7
                    delegate: EchoActionButton {
                        id: preset
                        required property int index
                        readonly property color swatchColor: form.accentPresets[index]
                        implicitWidth: 24
                        implicitHeight: 24
                        Accessible.name: qsTr("强调色 ") + swatchColor
                        Accessible.role: Accessible.CheckBox
                        Accessible.checked: form.customColor === swatchColor
                        onClicked: form.patched({
                            customAccent: swatchColor.toString()
                        })
                        background: Rectangle {
                            radius: 12
                            color: preset.swatchColor
                            EchoDashedFrame {
                                anchors.fill: parent
                                solid: true
                                strokeColor: Theme.floatingBorder
                                radius: 12
                            }
                            EchoDashedFrame {
                                anchors.fill: parent
                                anchors.margins: -5
                                visible: form.customColor === preset.swatchColor || preset.visualFocus
                                radius: 17
                                solid: true
                                strokeColor: Theme.accent
                                thickness: 2
                            }
                        }
                    }
                }
                EchoIconButton {
                    objectName: "customAccentAction"
                    implicitWidth: 24
                    implicitHeight: 24
                    glyph: "plus"
                    text: qsTr("自定义强调色")
                    padding: 5
                    foreground: Theme.floatingText
                    onClicked: picker.open({
                        seed: false
                    })
                    background: Rectangle {
                        radius: 12
                        color: form.customColor
                        EchoDashedFrame {
                            anchors.fill: parent
                            solid: true
                            strokeColor: Theme.floatingBorder
                            radius: 12
                        }
                    }
                }
            }
        }
    }
    Component {
        id: atmosphere
        ColumnLayout {
            spacing: 10
            Choice {
                Layout.fillWidth: true
                title: qsTr("背景氛围")
                Selector {
                    objectName: "atmosphereSourceControl"
                    model: [qsTr("歌曲封面渐变"), qsTr("关闭")]
                    currentIndex: form.values.coverAtmosphere ? 0 : 1
                    Accessible.name: qsTr("背景氛围")
                    onActivated: form.patched({
                        coverAtmosphere: currentIndex === 0
                    })
                }
            }
            EchoThemeAppearanceRange {
                stacked: form.stacked
                objectName: "atmosphereHeightControl"
                Layout.fillWidth: true
                visible: form.values.coverAtmosphere
                title: qsTr("渐变范围")
                minimum: 20
                step: 5
                value: form.values.atmosphereHeight
                onMoved: nextValue => form.patched({
                        atmosphereHeight: Math.round(nextValue)
                    })
            }
            EchoThemeAppearanceRange {
                stacked: form.stacked
                objectName: "atmosphereStrengthControl"
                Layout.fillWidth: true
                visible: form.values.coverAtmosphere
                title: qsTr("渐变强度")
                minimum: 20
                maximum: 200
                step: 5
                value: form.values.atmosphereStrength
                onMoved: nextValue => form.patched({
                        atmosphereStrength: Math.round(nextValue)
                    })
            }
        }
    }
    EchoPopupLoader {
        id: picker
        hostItem: form
        objectName: "themeColorPickerOwner"
        sourceComponent: Component {
            EchoColorPickerDialog {
                required property bool seed
                objectName: seed ? "skinColorPicker" : "accentColorPicker"
                title: seed ? qsTr("皮肤颜色") : qsTr("强调色")
                uiScale: form.uiScale
                value: seed ? form.values.seedColor : form.customColor.toString()
                presets: seed ? ["#7da3ce", "#6eafb7", "#bd97bb", "#ce929c", "#bcaa81", "#87a793", "#9293bf", "#6b7180", ...form.accentPresets] : form.accentPresets
                onConfirmed: color => form.patched({
                        [seed ? "seedColor" : "customAccent"]: color.toString()
                    })
            }
        }
    }
}
