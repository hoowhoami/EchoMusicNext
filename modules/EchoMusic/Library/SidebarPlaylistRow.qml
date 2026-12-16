pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme

ItemDelegate {
    id: row
    EchoActionCursor {}
    objectName: "sidebarPlaylistRow"
    required property string title
    required property string coverUrl
    required property double cloudListId
    required property string globalId
    required property string creatorGlobalId
    required property string kind
    required property var defaultKind
    property bool collapsed: false
    property real collapseProgress: collapsed ? 1 : 0
    property bool selected: false
    property EchoGlassSurface glassBackdrop: null
    property bool resourceActive: true
    property bool busy: false
    signal openRequested(double cloudId)
    property bool playbackBusy: false
    signal playRequested(double cloudId)
    height: 40 + 2 * collapseProgress
    padding: Theme.sidebarRowPadding + (5 - Theme.sidebarRowPadding) * collapseProgress
    topPadding: 6 - collapseProgress
    bottomPadding: 6 - collapseProgress
    hoverEnabled: true
    Accessible.name: title
    onClicked: openRequested(cloudListId)
    background: Rectangle {
        height: Theme.store.liquidGlass ? row.height - 4 : row.height
        y: (row.height - height) / 2
        radius: Theme.store.liquidGlass ? Theme.buttonRadius(width, height) : Theme.cardRadius + (Theme.controlRadius - Theme.cardRadius) * row.collapseProgress
        EchoGlassButton {
            anchors.fill: parent
            backdrop: row.glassBackdrop
            presented: row.resourceActive
            pressed: row.down
            highlighted: row.hovered || row.selected
            fill: Theme.withAlpha(Theme.elevated, highlighted ? 0.22 : 0.025)
        }
        color: row.selected ? Theme.selected : row.hovered || row.visualFocus ? Theme.rowHover : "transparent"
    }
    contentItem: RowLayout {
        spacing: Theme.sidebarLeadingGap * (1 - row.collapseProgress)
        EchoCover {
            id: playlistCover
            objectName: "sidebarPlaylistCover"
            minimumDecodeSize: 32

            Layout.preferredWidth: 28 + 4 * row.collapseProgress
            Layout.preferredHeight: 28 + 4 * row.collapseProgress
            source: row.coverUrl
            placeholderOpacity: playAction.visible ? 0 : 0.3
            resourceActive: row.resourceActive
        }
        EchoTextLine {
            id: titleLabel
            objectName: "sidebarPlaylistTitle"
            visible: row.collapseProgress < 1
            opacity: Math.max(0, 1 - 2 * row.collapseProgress)
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.alignment: Qt.AlignVCenter
            text: row.title
            color: row.selected ? Theme.accentText : Theme.text
            font: Theme.font(14, row.selected ? Theme.semiboldWeight : Theme.regularWeight)
            fillTextWidth: true
            stableElisionBaseline: true
        }
    }
    EchoPlaybackButton {
        id: playAction
        objectName: "sidebarPlaylistPlay"
        parent: playlistCover
        visible: row.collapseProgress < 1 && (row.hovered || row.visualFocus || hovered || visualFocus || row.playbackBusy)
        opacity: Math.max(0, 1 - 2 * row.collapseProgress)
        enabled: !row.busy && !row.playbackBusy
        visualContentActive: row.resourceActive
        loading: row.playbackBusy
        anchors.fill: parent
        padding: 7
        foreground: hoverHighlighted || visualFocus ? Theme.accentText : "white"
        text: row.playbackBusy ? qsTr("正在读取歌单…") : qsTr("播放歌单")
        background: Rectangle {
            radius: playlistCover.cornerRadius
            color: Qt.rgba(0, 0, 0, playAction.down ? .6 : .45)
        }
        onClicked: row.playRequested(row.cloudListId)
    }
    // A disabled child button otherwise passes its click to the playlist row.
    MouseArea {
        cursorShape: Qt.ArrowCursor
        parent: playlistCover
        anchors.fill: playAction
        enabled: playAction.visible && !playAction.enabled
        acceptedButtons: Qt.LeftButton
    }
    EchoToolTip {
        parent: row
        // The row stays hovered over child actions; their own hints take priority.
        requestedVisible: row.hovered && !playAction.hovered && (row.collapsed || titleLabel.isTruncated())
        text: row.title
    }
}
