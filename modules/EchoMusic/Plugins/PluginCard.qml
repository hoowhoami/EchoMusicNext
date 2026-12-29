pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Shapes
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Plugins

Item {
    id: card
    required property var record
    required property PluginManager manager
    property bool marketplace: false
    property bool resourceActive: true
    property bool highlighted: false
    signal uninstallRequested(string installation)
    signal settingsRequested(string installation)
    signal dataRequested(string installation)
    signal failureRequested(string installation)
    signal changelogRequested(var record)
    signal manageRequested(string pluginId)
    readonly property bool busy: !!record.busy || manager.busy
    readonly property bool currentFailure: !marketplace && !!record.compatible && !!record.error && !record.dependencyBlocked
    readonly property bool hasFailure: !marketplace && !!record.failure?.message
    readonly property bool historicalFailure: hasFailure && !currentFailure && !record.dependencyBlocked
    // One state decision feeds the badge, explanation and tone. Buttons express
    // action availability; platform metadata and an unavailable reason never repeat.
    readonly property var presentation: {
        if (!marketplace && record.needsReinstall)
            return {
                label: qsTr("需重新安装"),
                severity: "warning",
                detail: record.origin?.kind === "marketplace" ? qsTr("已安装的是 %1 版，请到插件市场重新安装适配版本").arg(record.platformLabel) : qsTr("已安装的是 %1 版，请重新安装适配当前系统和架构的本地包").arg(record.platformLabel)
            };
        if (!record.compatible)
            return {
                label: record.architectureIncompatible ? qsTr("架构不支持") : record.platformIncompatible ? qsTr("平台不支持") : record.versionIncompatible ? qsTr("版本不兼容") : qsTr("不可用"),
                severity: "warning",
                detail: record.platformIncompatible && record.platformLabel ? qsTr("仅支持 %1").arg(record.platformLabel) : record.error || qsTr("当前主程序无法加载此插件。")
            };
        if (record.dependencyBlocked)
            return {
                label: qsTr("待依赖"),
                severity: "warning",
                detail: record.error || qsTr("请先安装并启用所需依赖。")
            };
        if (currentFailure)
            return {
                label: qsTr("运行异常"),
                severity: "error",
                detail: record.error
            };
        if (record.busy)
            return {
                label: marketplace ? record.reinstallAvailable ? qsTr("重装中") : record.installed ? qsTr("更新中") : qsTr("安装中") : qsTr("处理中"),
                severity: "neutral",
                detail: ""
            };
        if (!marketplace && manager.runtime.safeMode && record.enabled && !record.active)
            return {
                label: qsTr("未加载"),
                severity: "warning",
                detail: qsTr("安全模式已暂停插件加载。")
            };
        if (marketplace && record.reinstallAvailable)
            return {
                label: qsTr("需重新安装"),
                severity: "warning",
                detail: qsTr("已安装的版本与当前系统或处理器架构不匹配")
            };
        if (record.stale)
            return {
                label: qsTr("来源离线"),
                severity: "warning",
                detail: qsTr("暂时无法刷新，显示上次获取的版本。")
            };
        if (marketplace)
            return {
                label: record.updateAvailable ? qsTr("有更新") : record.installed ? qsTr("已安装") : "",
                severity: record.updateAvailable ? "accent" : "neutral",
                detail: ""
            };
        return {
            label: !record.enabled ? qsTr("已停用") : record.active ? qsTr("运行中") : qsTr("待加载"),
            severity: record.active ? "accent" : "neutral",
            detail: ""
        };
    }
    readonly property bool warning: presentation.severity === "warning"
    readonly property bool managingInstalled: marketplace && !!record.installed && !record.updateAvailable
    readonly property string titleText: record.name || record.id || qsTr("无效插件")
    readonly property string changelogActionText: marketplace && record.updateAvailable ? qsTr("查看 v%1 更新公告").arg(record.version || "—") : qsTr("查看 v%1 更新日志").arg(record.version || "—")
    readonly property color pluginAccent: {
        const palette = ["#1a73e8", "#0f9d58", "#f29900", "#d93025", "#7b1fa2", "#00897b"];
        let sum = 0;
        for (const character of Array.from(record.id || ""))
            sum += character.charCodeAt(0);
        return palette[sum % palette.length];
    }
    readonly property var displayTags: Array.from(new Set(record.displayTags || record.tags || []))
    implicitHeight: content.implicitHeight + 34
    readonly property real radius: Theme.cardRadius
    containmentMask: EchoRoundedHitMask {
        target: card
        radius: card.radius
    }
    opacity: !marketplace && !record.enabled ? 0.72 : warning ? 0.9 : 1
    readonly property color color: warning ? Theme.withAlpha("#f59e0b", 0.1) : currentFailure ? Theme.withAlpha(Theme.colors.danger, 0.1) : Theme.mutedSurface
    // Keep the hit area stationary when the artwork rises under the pointer.
    Rectangle {
        id: surface
        anchors.fill: parent
        radius: card.radius
        color: card.color
        border.color: card.highlighted ? Theme.mix(Theme.subtleBorder, Theme.accent, 0.72) : card.warning ? Theme.mix(Theme.subtleBorder, "#f59e0b", 0.34) : card.currentFailure ? Theme.mix(Theme.subtleBorder, Theme.colors.danger, 0.3) : "transparent"
        Rectangle {
            objectName: "pluginCardLocateRing"
            anchors.fill: parent
            anchors.margins: -3
            radius: card.radius + 3
            color: "transparent"
            border.width: 3
            border.color: Theme.withAlpha(Theme.accent, 0.14)
            visible: card.highlighted
        }
        transform: Translate {
            y: card.resourceActive && hover.hovered && Theme.store.motionEnabled ? -1 : 0
            Behavior on y {
                enabled: motion.allowed
                NumberAnimation {
                    id: lift
                    objectName: "pluginCardLift"
                    duration: Theme.normalDuration
                    easing.type: Easing.BezierSpline
                    easing.bezierCurve: Theme.easeStandard
                }
            }
        }
    }
    HoverHandler {
        id: hover
        enabled: card.resourceActive
    }
    EchoMotionScope {
        id: motion
        target: card
        active: card.resourceActive
        animations: [lift]
    }
    ColumnLayout {
        id: content
        parent: surface
        x: 17
        y: 17
        width: card.width - 34
        height: card.height - 34
        spacing: 12
        RowLayout {
            Layout.fillHeight: false
            Layout.fillWidth: true
            spacing: 10
            Rectangle {
                Layout.preferredWidth: 44
                Layout.preferredHeight: 44
                radius: Theme.cardRadius
                color: image.status === Image.Ready ? "transparent" : Theme.main
                clip: true
                EchoDashedFrame {
                    anchors.fill: parent
                    solid: true
                    strokeColor: Theme.mix(Theme.subtleBorder, card.pluginAccent, 0.18)
                    radius: Theme.cardRadius
                    visible: image.status !== Image.Ready
                }
                Shape {
                    id: mediaGradient
                    anchors.fill: parent
                    anchors.margins: 1
                    visible: image.status !== Image.Ready
                    // CSS's 135-degree translucent gradient follows the rounded
                    // inner border; clipping an Item alone only clips a rectangle.
                    ShapePath {
                        strokeColor: "transparent"
                        fillGradient: LinearGradient {
                            x1: 0
                            y1: 0
                            x2: mediaGradient.width
                            y2: mediaGradient.height
                            GradientStop {
                                position: 0
                                color: Theme.withAlpha(card.pluginAccent, 0.18)
                            }
                            GradientStop {
                                position: 1
                                color: Theme.withAlpha(card.pluginAccent, 0.07)
                            }
                        }
                        startX: 9
                        startY: 0
                        PathLine {
                            x: mediaGradient.width - 9
                            y: 0
                        }
                        PathArc {
                            x: mediaGradient.width
                            y: 9
                            radiusX: 9
                            radiusY: 9
                        }
                        PathLine {
                            x: mediaGradient.width
                            y: mediaGradient.height - 9
                        }
                        PathArc {
                            x: mediaGradient.width - 9
                            y: mediaGradient.height
                            radiusX: 9
                            radiusY: 9
                        }
                        PathLine {
                            x: 9
                            y: mediaGradient.height
                        }
                        PathArc {
                            x: 0
                            y: mediaGradient.height - 9
                            radiusX: 9
                            radiusY: 9
                        }
                        PathLine {
                            x: 0
                            y: 9
                        }
                        PathArc {
                            x: 9
                            y: 0
                            radiusX: 9
                            radiusY: 9
                        }
                    }
                }
                PluginIconImage {
                    id: image
                    objectName: "pluginCardIcon"
                    anchors.fill: parent
                    manager: card.manager
                    resourceActive: card.resourceActive
                    iconSource: card.record.iconUrl || ""
                    cornerRadius: Theme.cardRadius
                    placeholderOpacity: 0
                    placeholderColor: "transparent"
                }
                Label {
                    objectName: "pluginCardIconFallback"
                    anchors.centerIn: parent
                    visible: image.status !== Image.Ready
                    text: (Array.from(card.titleText.trim())[0] || "E").toUpperCase()
                    font: Theme.font(21.6, Theme.extraBoldWeight)
                    color: card.pluginAccent
                }
            }
            ColumnLayout {
                Layout.fillHeight: false
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 5.6
                RowLayout {
                    Layout.fillHeight: false
                    Layout.fillWidth: true
                    Layout.minimumHeight: 22
                    spacing: 12
                    EchoTextTagRow {
                        id: title
                        objectName: "pluginCardTitle"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: card.titleText
                        font: Theme.font(14, Theme.boldWeight)
                        color: Theme.text
                        HoverHandler {
                            id: titleHover
                            parent: title
                        }
                        EchoToolTip {
                            parent: title
                            requestedVisible: titleHover.hovered && title.textItem.text !== title.text
                            text: card.titleText
                        }
                    }
                    EchoTag {
                        objectName: "pluginCardStatus"
                        visible: !!card.presentation.label
                        text: card.presentation.label
                        size: EchoTag.Small
                        tone: card.warning || card.currentFailure ? EchoTag.Custom : card.presentation.severity === "accent" ? EchoTag.Accent : EchoTag.Neutral
                        customTone: card.currentFailure && !card.warning ? Theme.colors.danger : "#f59e0b"
                    }
                }
                RowLayout {
                    Layout.fillHeight: false
                    Layout.fillWidth: true
                    // Let empty space absorb resizing so short text keeps
                    // its natural width and only elides once it has to.
                    spacing: 0
                    Label {
                        Layout.maximumWidth: Math.ceil(implicitWidth)
                        Layout.minimumWidth: 0
                        text: card.record.author || ""
                        font: Theme.font(12, Theme.regularWeight)
                        color: Theme.secondaryText
                        elide: Text.ElideRight
                    }
                    Item {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 8
                    }
                    Label {
                        id: versionLabel
                        objectName: "pluginCardChangelog"
                        Layout.maximumWidth: Math.min(Math.ceil(implicitWidth), card.width - 88)
                        Layout.minimumWidth: 0
                        text: card.marketplace && card.record.updateAvailable ? "v" + card.record.installedVersion + " → v" + card.record.version : "v" + (card.record.version || "—")
                        font: Theme.decoratedFont(11, Theme.regularWeight, 0, false, true)
                        color: activeFocus || versionTap.containsMouse || versionTap.pressed ? Theme.accent : Theme.secondaryText
                        elide: Text.ElideRight
                        activeFocusOnTab: card.resourceActive
                        Accessible.role: Accessible.Link
                        Accessible.focusable: card.resourceActive
                        Accessible.onPressAction: versionLabel.activate()
                        Keys.onReturnPressed: event => versionLabel.activate()
                        Keys.onEnterPressed: event => versionLabel.activate()
                        function activate(): void {
                            if (card.resourceActive && visible && enabled)
                                card.changelogRequested(card.record);
                        }
                        Accessible.name: card.changelogActionText
                        MouseArea {
                            id: versionTap
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: versionLabel.activate()
                        }
                        EchoToolTip {
                            parent: versionLabel
                            requestedVisible: versionTap.containsMouse
                            text: card.changelogActionText
                        }
                    }
                }
            }
        }
        Label {
            id: descriptionLabel
            Layout.fillWidth: true
            Layout.minimumHeight: lineHeight * 2
            Layout.preferredHeight: lineHeight * 2
            text: card.record.description || qsTr("暂无描述")
            font: Theme.font(13, Theme.regularWeight)
            color: Theme.secondaryText
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            lineHeightMode: Text.FixedHeight
            lineHeight: font.pixelSize * 1.6
            HoverHandler {
                id: descriptionHover
            }
            EchoToolTip {
                parent: descriptionLabel
                requestedVisible: descriptionHover.hovered && descriptionLabel.truncated
                text: descriptionLabel.text
            }
        }
        Item {
            objectName: "pluginCardInformation"
            Layout.fillWidth: true
            // Every state uses the same one-line box. Full reasons remain
            // available through the shared tooltip and accessibility text.
            Layout.minimumHeight: Math.max(20, warningRow.lineHeight)
            Layout.preferredHeight: Layout.minimumHeight
            Layout.maximumHeight: Layout.minimumHeight
            Label {
                objectName: "pluginCardPlatforms"
                width: visible ? Math.min(Math.ceil(implicitWidth), parent.width) : 0
                height: parent.height
                visible: !card.presentation.detail && !!card.record.platformLabel
                text: visible ? qsTr("平台：%1").arg(card.record.platformLabel) : ""
                font: Theme.font(12, Theme.regularWeight)
                color: Theme.secondaryText
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
            Item {
                id: reason
                objectName: "pluginCardWarning"
                width: visible ? parent.width : 0
                height: parent.height
                visible: !!card.presentation.detail
                EchoButtonContent {
                    id: warningRow
                    objectName: "pluginCardWarningContent"
                    anchors.fill: parent
                    spacing: 8
                    horizontalAlignment: Qt.AlignLeft
                    glyph: card.currentFailure ? "alert-circle" : "alert-triangle"
                    glyphSize: 14
                    text: card.presentation.detail
                    font: Theme.font(12, Theme.regularWeight)
                    color: card.currentFailure ? Theme.colors.danger : Theme.dark ? "#fbbf24" : "#b45309"
                }
                HoverHandler {
                    id: reasonHover
                }
                EchoToolTip {
                    parent: reason
                    requestedVisible: reasonHover.hovered && (warningRow.truncated || text !== card.presentation.detail)
                    text: card.record.error || card.presentation.detail
                }
            }
        }
        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            spacing: 8
            visible: !card.marketplace && (card.record.windows || []).length > 0
            Repeater {
                model: card.marketplace ? [] : card.record.windows || []
                delegate: EchoSoftButton {
                    required property var modelData
                    objectName: "pluginOpenWindow-" + modelData.id
                    text: modelData.title || modelData.id
                    enabled: card.record.active && !card.busy
                    onClicked: card.manager.runtime.openWindow(card.record.installationId, modelData.id)
                }
            }
        }
        Flow {

            Layout.fillWidth: true
            Layout.minimumHeight: 24
            Layout.preferredHeight: Math.max(24, implicitHeight)
            spacing: 6
            visible: card.displayTags.length > 0
            Repeater {
                model: card.displayTags
                delegate: EchoTag {
                    required property string modelData
                    width: Math.min(implicitWidth, 144)
                    text: modelData
                    size: EchoTag.Small
                }
            }
        }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitHeight: details.implicitHeight
            ColumnLayout {
                id: details
                width: parent.width
                anchors.bottom: parent.bottom
                spacing: 8
                RowLayout {
                    Layout.fillHeight: false
                    Layout.fillWidth: true
                    spacing: 0
                    Label {
                        id: idLabel
                        Layout.preferredHeight: 16.5
                        objectName: "pluginCardId"
                        Layout.maximumWidth: Math.ceil(implicitWidth)
                        Layout.minimumWidth: 0
                        text: "ID: " + (card.record.id || "")
                        font: Theme.font(11, Theme.regularWeight)
                        color: Theme.secondaryText
                        elide: Text.ElideRight
                        HoverHandler {
                            id: idHover
                        }
                        EchoToolTip {
                            parent: idLabel
                            requestedVisible: idHover.hovered && idLabel.truncated
                            text: idLabel.text
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 12
                    }
                    Label {
                        id: sourceLabel
                        Layout.preferredHeight: 18
                        objectName: "pluginCardSource"
                        Layout.maximumWidth: Math.min(Math.ceil(implicitWidth), content.width * 0.55)
                        text: (card.record.sourceConflict ? qsTr("来源冲突: ") : qsTr("来源: ")) + (card.marketplace && card.record.catalogSourceNames ? card.record.catalogSourceNames.join("、") : card.record.sourceName || qsTr("本地安装"))
                        font: Theme.font(12, Theme.regularWeight)
                        color: Theme.secondaryText
                        elide: Text.ElideRight
                        HoverHandler {
                            id: sourceHover
                        }
                        EchoToolTip {
                            parent: sourceLabel
                            requestedVisible: sourceHover.hovered && (sourceLabel.truncated || !!card.record.sourceConflict)
                            text: sourceLabel.text + (card.record.sourceConflictMessage ? "\n" + card.record.sourceConflictMessage : "")
                        }
                    }
                }
                Item {
                    id: heat
                    objectName: "pluginMarketHeat"
                    Layout.fillWidth: true
                    implicitHeight: 26
                    readonly property real stars: card.record.heatStars === undefined ? -1 : card.record.heatStars
                    readonly property bool known: stars >= 0
                    readonly property color starColor: Theme.dark ? "#fbbf24" : "#b77912"
                    readonly property string summary: qsTr("安装和更新总量：%1\n更新量：%2\n热度：%3").arg(known ? Number(card.record.stats.installCount + card.record.stats.updateCount).toLocaleString(Qt.locale("zh_CN"), "f", 0) : "—").arg(known ? Number(card.record.stats.updateCount).toLocaleString(Qt.locale("zh_CN"), "f", 0) : "—").arg(known ? Number(card.record.stats.score).toLocaleString(Qt.locale("zh_CN"), "f", card.record.stats.score % 1 ? 1 : 0) : "—")
                    Accessible.role: Accessible.StaticText
                    Accessible.name: known ? qsTr("热度 %1 星").arg(stars) : qsTr("热度暂无数据")
                    Accessible.description: summary
                    EchoButtonContent {
                        objectName: "pluginHeatContent"
                        width: Math.min(Math.ceil(implicitWidth), parent.width)
                        height: parent.height
                        text: qsTr("热度:")
                        font: Theme.font(12, Theme.regularWeight)
                        color: Theme.secondaryText
                        horizontalAlignment: Qt.AlignLeft
                        glyphAfterText: true
                        glyphSize: 16
                        glyphSlotWidth: 92
                        spacing: 2
                        glyphContent: Component {
                            Item {
                                Row {
                                    objectName: "pluginHeatStars"
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    y: parent.height / 2 - EchoIconSource.opticalCenter("star-filled", Qt.size(16, 16)).y
                                    anchors.alignWhenCentered: false
                                    spacing: 3
                                    Repeater {
                                        model: 5
                                        delegate: Item {
                                            id: star
                                            required property int index
                                            width: 16
                                            height: 16
                                            readonly property real fraction: Math.min(1, Math.max(0, heat.stars - index))
                                            EchoIcon {
                                                anchors.fill: parent
                                                name: "star"
                                                color: Theme.withAlpha(Theme.secondaryText, heat.known ? 0.45 : 0.28)
                                            }
                                            Item {
                                                width: star.width * star.fraction
                                                height: star.height
                                                clip: true
                                                visible: star.fraction > 0
                                                EchoIcon {
                                                    width: star.width
                                                    height: star.height
                                                    name: "star-filled"
                                                    color: heat.starColor
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    HoverHandler {
                        id: heatHover
                    }
                    EchoToolTip {
                        objectName: "pluginHeatToolTip"
                        parent: heat
                        requestedVisible: heatHover.hovered
                        text: qsTr("热度")
                        description: heat.summary + "\n\n" + qsTr("根据安装与更新活动换算，非用户评分。")
                    }
                }
            }
        }
        Item {
            objectName: "pluginCardActions"
            Layout.fillWidth: true
            implicitHeight: 47
            Layout.topMargin: 2
            EchoDivider {
                objectName: "pluginCardDivider"
                width: parent.width
                lineColor: Theme.subtleBorder
            }
            RowLayout {
                width: parent.width
                y: 11
                spacing: card.width < 340 ? 6 : 8
                PluginActionButton {
                    objectName: "pluginCardSettings"
                    tooltipText: card.marketplace ? "" : card.record.settingsAvailable ? qsTr("设置") : !card.record.compatible ? card.record.error || qsTr("当前环境无法加载插件设置") : !card.record.enabled ? qsTr("启用插件后可读取设置项") : card.manager.runtime.safeMode ? qsTr("安全模式下不会加载插件设置") : !card.record.active ? qsTr("插件运行后可读取设置项") : qsTr("该插件没有提供设置项")
                    iconOnly: !card.marketplace || card.width < 340
                    text: card.marketplace ? qsTr("分享") : qsTr("设置")
                    glyph: card.marketplace ? "share" : "settings"
                    foreground: !card.marketplace && !card.record.settingsAvailable ? Theme.withAlpha(Theme.secondaryText, 0.78) : colors.text
                    enabled: card.marketplace ? !card.busy : !card.record.busy && !!card.record.settingsAvailable
                    Accessible.description: tooltipText
                    onClicked: card.marketplace ? card.manager.share(card.record.key) : card.settingsRequested(card.record.installationId)
                }
                PluginActionButton {
                    visible: !card.marketplace
                    iconOnly: true
                    glyph: "database"
                    objectName: "pluginCardData"
                    text: qsTr("插件数据")
                    enabled: !card.record.busy && !!card.record.installationId
                    onClicked: card.dataRequested(card.record.installationId)
                }
                PluginActionButton {
                    visible: !card.marketplace
                    iconOnly: true
                    glyph: "folder-open"
                    text: qsTr("打开插件目录")
                    enabled: !card.record.busy
                    onClicked: card.manager.runtime.openPluginDirectory(card.record.installationId)
                }
                EchoIconButton {
                    id: failureButton
                    visible: card.hasFailure
                    implicitWidth: 36
                    implicitHeight: 36
                    padding: 11
                    glyph: "alert-triangle"
                    text: card.historicalFailure ? qsTr("查看插件历史异常") : qsTr("查看插件异常详情")
                    tooltipText: text
                    foreground: hovered ? "white" : card.historicalFailure || card.warning ? "#f59e0b" : Theme.colors.danger
                    background: Rectangle {
                        radius: Theme.controlRadius
                        color: failureButton.hovered ? card.historicalFailure || card.warning ? "#f59e0b" : Theme.colors.danger : Theme.withAlpha(card.historicalFailure || card.warning ? "#f59e0b" : Theme.colors.danger, 0.1)
                    }
                    onClicked: card.failureRequested(card.record.installationId)
                }
                PluginActionButton {
                    iconOnly: !card.marketplace || card.width < 340
                    text: card.marketplace ? qsTr("仓库") : qsTr("移除")
                    glyph: card.marketplace ? "external-link" : "trash"
                    danger: !card.marketplace
                    enabled: !card.busy
                    onClicked: card.marketplace ? card.manager.openRepository(card.record.key) : card.uninstallRequested(card.record.installationId)
                }
                Item {
                    Layout.fillWidth: true
                }
                PluginActionButton {
                    objectName: "pluginMarketplaceReplace"
                    visible: card.managingInstalled && !!card.record.compatible
                    text: card.record.reinstallAvailable ? qsTr("管理") : qsTr("覆盖安装")
                    enabled: card.record.reinstallAvailable || !card.busy && !card.manager.runtime.loading
                    onClicked: card.record.reinstallAvailable ? card.manageRequested(card.record.id) : card.manager.install(card.record.key)
                }
                PluginActionButton {
                    objectName: "pluginMarketplaceInstall"
                    visible: card.marketplace
                    implicitWidth: Math.max(64, Math.ceil(contentItem.implicitWidth + leftPadding + rightPadding))
                    Layout.minimumWidth: implicitWidth
                    accent: true
                    readonly property bool manage: card.managingInstalled && !card.record.reinstallAvailable
                    glyph: manage ? "adjustments-horizontal" : card.record.updateAvailable || card.record.reinstallAvailable ? "refresh" : "arrow-bar-to-down"
                    loading: !!card.record.busy
                    text: card.record.reinstallAvailable ? qsTr("重新安装") : manage ? qsTr("管理") : !card.record.compatible ? qsTr("不兼容") : card.record.updateAvailable ? qsTr("更新") : qsTr("安装")
                    enabled: manage || !card.busy && !!card.record.compatible && !card.manager.runtime.loading
                    onClicked: manage ? card.manageRequested(card.record.id) : card.manager.install(card.record.key)
                }
                EchoSwitch {
                    visible: !card.marketplace
                    checked: !!card.record.enabled
                    enabled: !!card.record.compatible && !card.busy && !card.manager.runtime.loading
                    Accessible.name: qsTr("启用 %1").arg(card.titleText)
                    onToggled: card.manager.runtime.setEnabled(card.record.installationId, checked)
                }
            }
        }
    }
}
