pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

Item {
    id: cloud
    required property ArtistSection section
    signal picked(int index)
    objectName: "artistWordCloud"
    readonly property real scaleFactor: Theme.store.globalFontSizeScale / 100
    readonly property int columns: width >= 740 * scaleFactor ? 7 : width >= 510 * scaleFactor ? 5 : 3
    // Keep provider indices intact. Place frequent words near the centre,
    // alternating the taller columns so a change of selection never reflows them.
    readonly property var groups: {
        const words = section.words;
        const entries = [];
        for (let i = 0; i < words.length; ++i) {
            if (words[i].word)
                entries.push({
                    source: i,
                    word: words[i].word,
                    count: words[i].frequency
                });
        }
        entries.sort((a, b) => Number(b.count || 0) - Number(a.count || 0));
        const low = entries[entries.length - 1]?.count || 0;
        const range = (entries[0]?.count || 0) - low;
        const result = [];
        const centre = Math.floor(columns / 2);
        for (let i = 0; i < columns; ++i)
            result.push([]);
        for (let i = 0; i < entries.length; ++i) {
            const entry = entries[i];
            entry.weight = range > 0 ? ((entry.count || 0) - low) / range : 0.4;
            const slot = i % columns;
            const step = Math.ceil(slot / 2);
            const distance = i < columns ? step : (step * 2 > centre ? columns - step * 2 : step * 2);
            const offset = slot % 2 === 1 ? -distance : distance;
            const column = result[centre + offset];
            if (offset > 0)
                column.unshift(entry);
            else
                column.push(entry);
        }
        return result.filter(group => group.length);
    }
    // Reserve the same clearance above and below when the corner is too
    // narrow. Changing the selection must not move the word hit targets.
    readonly property real contentWidth: Math.max(0, width - 36)
    readonly property real cornerWidth: (contentWidth - wordsRow.implicitWidth) / 2 - 8
    readonly property bool separateCaption: cornerWidth < 9 * caption.font.pixelSize
    implicitHeight: groups.length ? wordsRow.implicitHeight + 40 + (separateCaption ? 2 * (caption.lineHeight + 8) : 0) : 0
    Rectangle {
        objectName: "artistWordCard"
        anchors.fill: parent
        anchors.topMargin: 12
        radius: Theme.cardRadius
        color: Theme.mutedSurface
        EchoTextLine {
            id: caption
            objectName: "artistWordMatches"
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.topMargin: 14
            anchors.rightMargin: 18
            readonly property var entry: cloud.section.words[cloud.section.wordIndex]
            readonly property var total: cloud.section.facts.total
            readonly property real availableWidth: cloud.separateCaption ? cloud.contentWidth : cloud.cornerWidth
            width: Math.min(implicitWidth, availableWidth)
            text: fullLabel.advanceWidth <= availableWidth ? fullLabel.text : total != null ? qsTr("匹配 %1 首").arg(total) : ""
            font: Theme.font(12, Theme.mediumWeight)
            color: Theme.secondaryText
            TextMetrics {
                id: fullLabel
                font: caption.font
                text: caption.entry && caption.total != null ? qsTr("“%1” 匹配 %2 首").arg(caption.entry.word).arg(caption.total) : ""
            }
        }
        RowLayout {
            id: wordsRow
            anchors.centerIn: parent
            width: Math.min(cloud.contentWidth, implicitWidth)
            spacing: cloud.columns === 7 ? 14 : 8
            Repeater {
                model: cloud.groups
                delegate: ColumnLayout {
                    id: group
                    required property var modelData
                    Layout.minimumWidth: 0
                    Layout.fillWidth: true
                    spacing: 8
                    Repeater {
                        model: group.modelData
                        delegate: EchoActionButton {
                            id: word
                            required property var modelData
                            readonly property real weight: modelData.weight
                            readonly property bool selected: cloud.section.wordIndex === modelData.source
                            readonly property bool compact: cloud.width < 310 * cloud.scaleFactor
                            readonly property color ink: selected ? Theme.accentForeground : hovered || visualFocus ? Theme.accentText : Theme.mix(Theme.text, Theme.accentText, 0.25 + weight * 0.55)
                            objectName: "artistWord-" + modelData.source
                            Layout.alignment: Qt.AlignHCenter
                            Layout.minimumWidth: 0
                            horizontalPadding: compact ? 8 : 14
                            verticalPadding: 6
                            implicitHeight: Math.max(32, implicitContentHeight + verticalPadding * 2)
                            text: modelData.word
                            Accessible.name: modelData.count == null ? text : qsTr("%1，出现 %2 次").arg(text).arg(modelData.count)
                            Accessible.selected: selected
                            onClicked: cloud.picked(modelData.source)
                            background: Rectangle {
                                radius: height / 2
                                color: word.selected ? Theme.accent : word.down || word.hovered ? Theme.selected : Theme.withAlpha(Theme.accent, 0.055 + 0.065 * word.weight)
                                border.width: word.visualFocus ? 1 : 0
                                border.color: word.selected ? Theme.text : Theme.accentText
                            }
                            contentItem: RowLayout {
                                spacing: 6
                                EchoTextLine {
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: word.text
                                    font: Theme.font(Math.round(13 + 7 * word.weight), word.weight >= 0.5 ? Theme.boldWeight : Theme.semiboldWeight)
                                    color: word.ink
                                }
                                EchoTextLine {
                                    visible: !word.compact && word.modelData.count != null
                                    text: String(word.modelData.count ?? "")
                                    font: Theme.font(11, Theme.mediumWeight)
                                    color: word.selected ? Theme.accentForeground : Theme.secondaryText
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
