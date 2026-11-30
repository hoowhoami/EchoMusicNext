pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme

// Keep the intrinsic row centered inside the Control's available content box.
// Filling a short content box with RowLayout lets its minimum-height children
// overflow asymmetrically when padding/explicit height changes.
Item {
    id: content
    anchors.alignWhenCentered: false
    property string text: ""
    property string labelObjectName: "buttonLabel"
    // Optional continuous label retirement keeps icon/text geometry stable
    // while a containing navigation surface contracts to an icon rail.
    property real textOpacity: 1
    property real textExtent: 1
    property bool retainGlyphWhileLoading: false
    property string glyph: ""
    property string glyphObjectName: "buttonGlyph"
    property Component glyphContent: null
    property bool loading: false
    property color color: Theme.text
    property color iconColor: color
    property font font: Theme.font(12, Theme.semiboldWeight)
    property real glyphSize: 16
    property real glyphSlotWidth: glyphSize
    // Preserve explicit line boxes for icon and text rows beside tags.
    property real lineHeight: font.pixelSize * 1.5
    property real spacing: 8
    property int horizontalAlignment: Qt.AlignHCenter
    property bool glyphAfterText: false
    property bool wrap: false
    property bool glyphAtFirstLine: false
    readonly property bool truncated: label.isTruncated()
    implicitWidth: row.implicitWidth
    implicitHeight: row.implicitHeight
    RowLayout {
        id: row
        objectName: "buttonContentRow"
        x: content.horizontalAlignment === Qt.AlignLeft ? 0 : content.horizontalAlignment === Qt.AlignRight ? content.width - width : (content.width - width) / 2
        anchors.verticalCenter: parent.verticalCenter
        anchors.alignWhenCentered: false
        // Wrapped labels need the available width, not an intrinsic width
        // rounded down by RowLayout (which can wrap the final short glyph).
        width: Math.max(0, content.wrap ? content.width : Math.min(implicitWidth, content.width))
        height: implicitHeight
        spacing: content.spacing
        layoutDirection: content.glyphAfterText ? Qt.RightToLeft : Qt.LeftToRight
        Loader {
            active: content.loading && content.visible
            visible: content.loading
            Layout.preferredWidth: 16
            Layout.preferredHeight: 16
            Layout.fillHeight: true
            sourceComponent: Item {
                EchoSpinner {
                    objectName: "buttonSpinner"
                    anchors.centerIn: parent
                    anchors.alignWhenCentered: false
                    width: 16
                    height: 16
                    resourceActive: content.loading && content.visible
                    color: content.color
                }
            }
        }
        // RowLayout rounds direct-child positions to logical pixels. Keep its
        // sizing responsibility, but center the glyph inside the full-height
        // slot so half-pixel text line boxes retain the same visual center.
        Loader {
            active: (content.glyph.length > 0 || content.glyphContent !== null) && content.visible
            visible: content.glyph.length > 0 || content.glyphContent !== null
            Layout.preferredWidth: content.glyphSlotWidth
            Layout.preferredHeight: content.glyphSize
            Layout.fillHeight: true
            sourceComponent: content.glyphContent !== null ? content.glyphContent : defaultGlyph
        }
        Component {
            id: defaultGlyph
            Item {
                EchoIcon {
                    id: glyphIcon
                    objectName: content.glyphObjectName
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: content.glyphAtFirstLine && content.wrap ? label.y + label.firstLineInkCenter() - parent.y - glyphIcon.visualCenter().y : (parent.height - height) / 2
                    anchors.alignWhenCentered: false
                    width: content.glyphSize
                    height: content.glyphSize
                    name: content.glyph
                    retainWhileLoading: content.retainGlyphWhileLoading
                    color: content.iconColor
                }
            }
        }
        EchoTextLine {
            id: label
            objectName: content.labelObjectName
            visible: content.text.length > 0 && content.textExtent > 0
            opacity: content.textOpacity
            text: content.text
            color: content.color
            font: content.font
            lineHeight: content.lineHeight
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.maximumWidth: content.textExtent < 1 ? implicitWidth * content.textExtent : Infinity
            Layout.minimumWidth: 0
            fillTextWidth: true
            wrap: content.wrap
        }
    }
}
