pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQml.Models
import EchoMusic.Theme

// Domain references remain intact: complete names fit first, remaining artists
// are read/navigated through one disposable menu. Elide the first name when
// necessary so a counter never replaces the entire artist identity.
Item {
    id: links
    property var artists: []
    property var highlightedArtists: []
    property font font: Theme.font(12, Theme.mediumWeight)
    property color color: Theme.secondaryText
    property color hoverColor: Theme.accentText
    property real lineHeight: font.pixelSize * 1.5
    property string textObjectName: ""
    property real separatorSpacing: 4
    property bool requireCompleteName: false
    property bool resourceActive: true
    property bool componentReady: false
    Component.onCompleted: componentReady = true
    Component.onDestruction: componentReady = false
    // A caller may budget names independently of the compact rendered width.
    property real availableWidth: width
    readonly property var fitted: EchoTextPresentation.fitArtists(artists, font, availableWidth, separatorSpacing)
    readonly property real contentWidth: Math.max(0, Math.min(availableWidth, fitted.displayedWidth))
    readonly property int visibleCount: fitted.visibleCount
    readonly property int hiddenCount: fitted.hiddenCount
    readonly property bool overflowVisible: overflowOwner.visible
    readonly property bool truncated: fitted.naturalWidth > availableWidth
    signal artistRequested(string id)
    // Intrinsic width must not depend on allocated width: several callers bind
    // width to implicitWidth, while layouts allocate from this natural size.
    implicitWidth: EchoTextPresentation.fitArtists(artists, font, Number.MAX_VALUE, separatorSpacing).naturalWidth
    implicitHeight: lineHeight
    clip: true
    function navigable(artist: var): bool {
        return Number(artist.id) > 0 && String(artist.name).trim().length > 0;
    }
    function toggleOverflow(): void {
        if (!links.componentReady || !links.resourceActive)
            return;
        // Popup.Item dimensions live in the overlay, outside ancestor scaling.
        const origin = links.mapToItem(null, 0, 0);
        const unit = links.mapToItem(null, 1, 0);
        const density = Math.hypot(unit.x - origin.x, unit.y - origin.y);
        overflowOwner.togglePopup(overflowButton, 0, overflowButton.height, {
            uiScale: density
        });
    }
    onArtistsChanged: if (componentReady)
        overflowOwner.close()
    onResourceActiveChanged: if (componentReady && !resourceActive)
        overflowOwner.close()
    Row {
        id: names
        height: links.height
        spacing: links.separatorSpacing
        Repeater {
            model: links.visibleCount
            delegate: Row {
                id: entry
                required property int index
                readonly property var artist: links.artists[index] || ({
                        id: "",
                        name: ""
                    })
                height: links.height
                spacing: links.separatorSpacing
                Loader {
                    active: entry.index > 0
                    visible: active
                    height: links.height
                    sourceComponent: EchoTextLine {
                        objectName: "artistSeparator"
                        text: "/"
                        font: links.font
                        color: links.color
                        lineHeight: links.lineHeight
                    }
                }
                AbstractButton {
                    id: button
                    objectName: "artistLink-" + entry.index
                    text: entry.artist.name
                    width: entry.index === 0 ? Math.max(0, Math.min(implicitWidth, links.width, links.fitted.firstWidth)) : implicitWidth
                    height: links.height
                    implicitWidth: label.implicitWidth
                    enabled: links.navigable(entry.artist) && (!links.requireCompleteName || width >= implicitWidth)
                    focusPolicy: enabled ? Qt.StrongFocus : Qt.NoFocus
                    hoverEnabled: true
                    padding: 0
                    background: null
                    contentItem: EchoTextLine {
                        id: label
                        textItem.objectName: entry.index === 0 ? links.textObjectName : ""
                        text: button.text
                        highlightRanges: links.highlightedArtists.length > entry.index && links.highlightedArtists[entry.index].text === button.text ? links.highlightedArtists[entry.index].highlights : []
                        font: links.font
                        color: button.hovered || button.visualFocus ? links.hoverColor : links.color
                        highlightColor: links.hoverColor
                        lineHeight: links.lineHeight
                    }
                    EchoActionCursor {}
                    onClicked: links.artistRequested(String(entry.artist.id))
                }
            }
        }
        AbstractButton {
            id: overflowButton
            objectName: "artistOverflowButton"
            visible: links.hiddenCount > 0 && links.fitted.overflowWidth > 0
            enabled: links.resourceActive
            width: visible ? Math.min(links.width, implicitWidth) : 0
            height: links.height
            implicitWidth: overflowContent.implicitWidth
            text: "+" + links.hiddenCount
            Accessible.name: qsTr("查看全部 %1 位歌手").arg(links.artists.length)
            focusPolicy: Qt.StrongFocus
            hoverEnabled: true
            padding: 0
            background: null
            contentItem: EchoContentLoader {
                id: overflowContent
                active: overflowButton.visible
                sourceComponent: EchoTextLine {
                    objectName: "artistOverflowLabel"
                    text: overflowButton.text
                    font: links.font
                    color: overflowButton.hovered || overflowButton.visualFocus || overflowOwner.visible ? links.hoverColor : links.color
                    lineHeight: links.lineHeight
                }
            }
            EchoActionCursor {}
            onClicked: links.toggleOverflow()
        }
    }
    HoverHandler {
        id: hoverNames
    }
    EchoToolTip {
        parent: links
        requestedVisible: hoverNames.hovered && links.visibleCount === 1 && links.truncated
        text: requestedVisible ? links.artists.map(artist => artist.name).join(" / ") : ""
    }
    EchoPopupLoader {
        id: overflowOwner
        hostItem: links
        sourceComponent: Component {
            EchoMenu {
                id: artistMenu
                objectName: "artistOverflowMenu"
                // Keep long credits in a compact scrollable viewport.
                height: Math.min(implicitHeight, 320 * uiScale)
                popupType: Popup.Item
                Instantiator {
                    model: links.artists
                    delegate: EchoMenuEntry {
                        required property var modelData
                        required property int index
                        objectName: "artistOverflowEntry-" + index
                        text: modelData.name
                        uiScale: artistMenu.uiScale
                        enabled: links.navigable(modelData)
                        onTriggered: links.artistRequested(String(modelData.id))
                    }
                    onObjectAdded: (index, object) => artistMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => artistMenu.removeItem(object)
                }
            }
        }
    }
}
