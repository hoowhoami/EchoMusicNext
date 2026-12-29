pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: card
    objectName: "resumeCard"
    required property var record
    required property var router
    required property var resume
    readonly property string kind: record.kind
    readonly property string label: kind === "playlist" ? qsTr("歌单") : kind === "artist" ? qsTr("歌手") : kind === "audiobook" ? qsTr("有声") : qsTr("专辑")
    implicitHeight: 82
    implicitWidth: 348
    function open(): void {
        const route = (kind === "audiobook" ? "album" : kind) + "-detail";
        const id = record.key.slice(("queue:" + kind + ":").length);
        const key = record.key;
        const owner = resume;
        if (router.current?.name === route && router.current.resourceId === id && (kind !== "audiobook" || router.current.query.category === "2")) {
            if (router.current.query.tab !== "songs")
                router.replaceQuery(Object.assign({}, router.current.query, {
                    tab: "songs"
                }));
        } else if (!router.navigate(route, kind === "audiobook" ? {
            category: "2"
        } : {}, id))
            return;
        owner.locate(key);
    }
    Rectangle {
        anchors.fill: parent
        // This card can sit directly over list text without a backdrop layer.
        readonly property color baseColor: Theme.withAlpha(Theme.floating.elevated, 1)
        color: openButton.hovered ? Qt.tint(baseColor, Theme.floating.hover) : baseColor
        radius: Theme.mediaRadius
        border.color: Theme.floating.border
    }
    AbstractButton {
        id: openButton
        containmentMask: EchoRoundedHitMask {
            target: openButton
            radius: Theme.mediaRadius
            bounds: Qt.rect(0, 0, card.width, card.height)
        }
        anchors.fill: parent
        anchors.rightMargin: 42
        hoverEnabled: true
        Accessible.name: qsTr("定位到 %1 · %2").arg(card.record.name).arg(card.record.title)
        onClicked: card.open()
        HoverHandler {
            cursorShape: Qt.PointingHandCursor
        }
    }
    RowLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 10
        EchoCover {
            Layout.preferredWidth: 54
            Layout.preferredHeight: 54
            source: card.record.cover
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Text {
                Layout.fillWidth: true
                elide: Text.ElideRight
                color: Theme.floating.text
                font: Theme.font(14, Font.DemiBold)
                text: card.label + " · " + card.record.name
                textFormat: Text.PlainText
            }
            Text {
                Layout.fillWidth: true
                elide: Text.ElideRight
                color: Theme.floating.secondaryText
                font: Theme.font(12, Font.Normal)
                text: card.record.title
                textFormat: Text.PlainText
            }
            Text {
                Layout.fillWidth: true
                color: Theme.floating.secondaryText
                font: Theme.font(12, Font.Normal)
                text: qsTr("上次听到 %1 / %2").arg(Theme.duration(Math.floor(card.record.position / 1000), false)).arg(Theme.duration(Math.floor(card.record.duration / 1000), false))
            }
        }
        EchoIconButton {
            colors: Theme.floating
            glyph: "trash"
            Accessible.name: qsTr("删除这条续播记录")
            onClicked: card.resume.forget(card.record.key)
        }
    }
}
