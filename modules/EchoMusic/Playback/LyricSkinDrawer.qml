pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

EchoDrawer {
    id: drawer
    objectName: "lyricSkinDrawer"
    required property PlaybackService playback
    // Editing a skin must not change the playback selection or depend on a recycled card.
    property bool opaqueBackground: false
    property string settingsKey: Theme.store.extensions.selectedSkin
    property string settingsTitle: ""
    property AppearanceEntry settingsEntry: null
    property bool showSettings: false
    onShowSettingsChanged: if (!showSettings)
        settingsEntry = null
    Connections {
        target: drawer.settingsEntry
        function onChanged(): void {
            if (!drawer.settingsEntry?.configuration.active || drawer.settingsEntry.errorMessage.length > 0)
                drawer.showSettings = false;
        }
    }
    signal globalSettingsRequested
    preferredWidth: 360
    playerBottomInset: 88

    function openSkins(): void {
        showSettings = false;
        open();
    }
    headerContent: Component {
        ColumnLayout {
            spacing: 0
            EchoDrawerHeader {
                Layout.fillWidth: true
                heading: drawer.showSettings ? qsTr("皮肤设置") : qsTr("换肤")
                description: drawer.showSettings ? drawer.settingsTitle : ""
                headingFont: Theme.font(16, 800)
                closeLabel: qsTr("关闭皮肤设置")
                onCloseRequested: drawer.close()
                actions: Component {
                    RowLayout {
                        spacing: 8
                        EchoIconButton {
                            visible: drawer.showSettings
                            Layout.fillHeight: false
                            implicitWidth: 32
                            implicitHeight: 32
                            colors: Theme.floating
                            objectName: "lyricSkinSettingsBack"
                            glyph: "chevron-left"
                            text: qsTr("返回换肤")
                            onClicked: drawer.showSettings = false
                        }
                        EchoIconButton {
                            Layout.fillHeight: false
                            implicitWidth: 32
                            implicitHeight: 32
                            colors: Theme.floating
                            glyph: "settings"
                            text: qsTr("全局设置")
                            onClicked: {
                                drawer.close();
                                drawer.globalSettingsRequested();
                            }
                        }
                    }
                }
            }
            EchoDivider {
                objectName: "lyricSkinHeaderDivider"
                lineColor: Theme.floating.surfaceOutline
                Layout.fillWidth: true
            }
        }
    }
    body: Component {
        ColumnLayout {
            spacing: 0
            Connections {
                target: drawer
                function onAboutToHide(): void {
                    if (builtinSettings.item) {
                        if (drawer.settingsKey === "portrait")
                            (builtinSettings.item as PortraitSkinSettings).closePopups();
                        else if (drawer.settingsKey === "photoWall")
                            (builtinSettings.item as PhotoWallSettings).closePopups();
                        else
                            (builtinSettings.item as LyricSkinSettings).closePopups();
                    }
                }
            }
            LyricSkinSettingRow {
                visible: !drawer.showSettings && Theme.store.extensions.selectedSkin !== "portrait" && Theme.store.extensions.selectedSkin !== "ktv" && !Theme.store.extensions.skin
                Layout.leftMargin: 4
                Layout.rightMargin: 4
                hint: (actionItem as PlaybackBackgroundSelect)?.conflictHint ?? ""
                heading: qsTr("背景样式")
                action: Component {
                    PlaybackBackgroundSelect {
                        opaqueBackground: drawer.opaqueBackground
                        appearance: drawer.playback.lyricAppearance
                    }
                }
            }
            GridView {
                id: catalog
                objectName: "lyricSkinCatalog"
                visible: !drawer.showSettings
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.margins: 16
                clip: true
                reuseItems: true
                EchoViewPoolGuard {
                    targetView: catalog
                }
                cacheBuffer: height
                cellWidth: width / 2
                cellHeight: (cellWidth - 30) * 9 / 16 + 58
                model: Theme.store.extensions.skins
                delegate: LyricSkinCard {
                    required property AppearanceEntry entry
                    width: catalog.cellWidth - 8
                    onChosen: {
                        if (!selected)
                            Theme.store.extensions.chooseSkin(entryKey);
                        else if (hasSettings)
                            settingsRequested();
                    }
                    onSettingsRequested: {
                        drawer.settingsKey = entryKey;
                        drawer.settingsTitle = title;
                        drawer.settingsEntry = entry;
                        drawer.showSettings = true;
                        (scroll.contentItem as Flickable).contentY = 0;
                    }
                }
                ScrollBar.vertical: EchoPopupScrollBar {
                    surface: drawer
                    view: catalog
                    resourceActive: drawer.visible && catalog.visible
                }
            }
            ScrollView {
                id: scroll
                visible: drawer.showSettings
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 0
                contentWidth: availableWidth
                clip: true
                ScrollBar.vertical: EchoPopupScrollBar {
                    surface: drawer
                    view: scroll
                    resourceActive: drawer.visible && scroll.visible
                }
                ColumnLayout {
                    width: scroll.availableWidth
                    spacing: 12
                    Loader {
                        id: builtinSettings
                        active: drawer.showSettings && drawer.settingsEntry === null
                        Layout.fillWidth: true
                        Layout.preferredHeight: item ? (item as Item).implicitHeight : 0
                        Layout.margins: active ? 16 : 0
                        Layout.bottomMargin: active ? 24 : 0
                        sourceComponent: drawer.settingsKey === "photoWall" ? wallRecipe : drawer.settingsKey === "portrait" ? portraitRecipe : (drawer.settingsKey === "lyric" || drawer.settingsKey === "ktv") ? simpleRecipe : coverRecipe
                    }
                    Component {
                        id: wallRecipe
                        PhotoWallSettings {
                            coverColor: Theme.store.lyricAccent(drawer.playback.coverColor)
                            uiScale: drawer.uiScale
                            appearance: drawer.playback.lyricAppearance
                        }
                    }
                    Component {
                        id: coverRecipe
                        LyricSkinSettings {
                            appearance: drawer.playback.lyricAppearance
                            fullCover: drawer.settingsKey === "fullCover"
                            coverColor: Theme.store.lyricAccent(drawer.playback.coverColor)
                            uiScale: drawer.uiScale
                        }
                    }
                    Component {
                        id: simpleRecipe
                        LyricSkinSettings {
                            simpleMode: true
                            ktvMode: drawer.settingsKey === "ktv"
                            appearance: drawer.playback.lyricAppearance
                            coverColor: Theme.store.lyricAccent(drawer.playback.coverColor)
                            uiScale: drawer.uiScale
                        }
                    }
                    Component {
                        id: portraitRecipe
                        PortraitSkinSettings {
                            appearance: drawer.playback.lyricAppearance
                            coverColor: Theme.store.lyricAccent(drawer.playback.coverColor)
                            uiScale: drawer.uiScale
                        }
                    }
                    AppearanceHost {
                        id: skinSettingsHost
                        objectName: "pluginSkinSettingsHost"
                        visible: drawer.showSettings && drawer.settingsEntry !== null
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(1, implicitHeight)
                        Layout.margins: 16
                        entry: drawer.settingsEntry
                        placement: "settings"
                        resourceActive: drawer.visible && drawer.showSettings
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.margins: 16
                        visible: drawer.showSettings && drawer.settingsEntry !== null && !skinSettingsHost.available
                        text: qsTr("此皮肤未提供专属设置")
                        color: Theme.floatingSecondaryText
                        font: Theme.font(13, Theme.regularWeight)
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.margins: 16
                        text: drawer.settingsEntry ? drawer.settingsEntry.configuration.errorMessage : ""
                        visible: drawer.showSettings && text.length > 0
                        color: Theme.floating.dangerText
                        font: Theme.font(12, Theme.regularWeight)
                        wrapMode: Text.Wrap
                    }
                    EchoSoftButton {
                        visible: drawer.showSettings && drawer.settingsEntry !== null
                        Layout.margins: 16
                        text: qsTr("恢复默认")
                        onClicked: drawer.settingsEntry.configuration.reset()
                    }
                }
            }
        }
    }
}
