pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

Rectangle {
    id: card
    containmentMask: EchoRoundedHitMask {
        target: card
        radius: card.radius
    }
    required property var effect
    required property AudioEffectCatalog catalog
    required property int row
    property bool resourceActive: true
    readonly property string unavailable: effect.needs_validation ? "" : effect.unavailable_reason || ""
    readonly property string usage: {
        if (effect.needs_validation)
            return qsTr("本地缓存");
        const count = effect.user_count || 0;
        if (count <= 0)
            return "";
        return count >= 10000 ? (count / 10000).toFixed(count >= 100000 ? 0 : 1) + qsTr(" 万人使用") : count + qsTr(" 人使用");
    }
    readonly property string category: {
        if (effect.partial && !unavailable)
            return qsTr("仅使用 IR 卷积");
        return effect.source === "artist" ? qsTr("歌手音效") : effect.source === "headphone" ? qsTr("耳机音效") : qsTr("音效市场");
    }
    readonly property string details: {
        const lines = [];
        if (unavailable || effect.support_text)
            lines.push(unavailable || effect.support_text);
        if (effect.aliases?.length)
            lines.push(qsTr("适用型号：") + [effect.name].concat(Array.from(effect.aliases)).join(" / "));
        if (author.truncated)
            lines.push(author.text);
        return lines.join("\n");
    }
    implicitHeight: content.implicitHeight + content.anchors.topMargin + content.anchors.bottomMargin
    radius: Theme.cardRadius
    color: hovered.hovered || effect.active ? Theme.mix(Theme.floating.elevated, Theme.floating.accent, .06) : Theme.floating.mutedSurface
    EchoDashedFrame {
        anchors.fill: parent
        solid: true
        strokeColor: hovered.hovered || card.effect.active ? Theme.withAlpha(Theme.floating.accent, .5) : Theme.floating.controlBorder
        radius: Theme.cardRadius
    }
    HoverHandler {
        id: hovered
    }
    EchoToolTip {
        objectName: "effectCardToolTip"
        parent: card
        text: card.effect.name || ""
        description: card.details
        requestedVisible: hovered.hovered && (description.length > 0 || effectName.truncated)
    }
    RowLayout {
        id: content
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        anchors.topMargin: 5
        anchors.bottomMargin: 5
        spacing: 10
        EchoCover {
            objectName: "effectCardCover"
            Layout.preferredWidth: 40
            Layout.preferredHeight: 40
            Layout.maximumWidth: 40
            Layout.maximumHeight: 40
            Layout.fillWidth: false
            Layout.fillHeight: false
            colors: Theme.floating
            cornerRadius: circular ? width / 2 : Theme.controlRadius
            placeholderColor: Theme.floating.elevated
            placeholderGlyph: card.effect.source === "headphone" ? "headphones" : "music"
            circular: card.effect.source === "artist"
            source: card.effect.icon_url || ""
            resourceActive: card.resourceActive
        }
        ColumnLayout {
            Layout.fillHeight: false
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 3
            PlaybackEffectName {
                id: effectName
                objectName: "effectCardName"
                Layout.fillWidth: true
                text: card.effect.name || ""
                color: Theme.floating.text
            }
            EchoTextTagRow {
                id: author
                objectName: "effectCardAuthor"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: card.effect.author || qsTr("音效创作者")
                font: Theme.font(10, Theme.regularWeight)
                lineHeight: Math.max(14, font.pixelSize * 1.4)
                color: Theme.floating.secondaryText
                wrapTags: false
                textTagSpacing: 3
                EchoTextTagRow {
                    objectName: "effectCardMetadata"
                    text: "· " + card.category + (card.usage ? " · " + card.usage : "")
                    font: author.font
                    lineHeight: author.lineHeight
                    color: author.color
                }
            }
        }
        EchoSoftButton {
            objectName: "effectCardAction"
            Accessible.description: card.details
            Layout.fillWidth: false
            Layout.fillHeight: false
            Layout.maximumWidth: implicitWidth
            colors: Theme.floating
            implicitWidth: Math.max(58, contentItem.implicitWidth + 16)
            implicitHeight: 28
            leftPadding: 8
            rightPadding: 8
            font: Theme.font(10, 650)
            accent: !!card.effect.active
            enabled: !card.effect._loading && card.unavailable.length === 0 && !card.effect.active && !card.catalog.downloading
            glyph: card.effect.active ? "check" : card.effect.downloaded || card.unavailable.length > 0 ? "" : "cloud-download"
            text: card.effect.active ? qsTr("使用中") : card.unavailable.length > 0 ? qsTr("不可用") : card.effect.downloaded ? qsTr("使用") : card.effect.needs_validation ? qsTr("验证并下载") : qsTr("下载")
            onClicked: card.catalog.activateKey(card.effect.key || "")
        }
    }
}
