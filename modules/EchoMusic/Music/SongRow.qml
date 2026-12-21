pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls

ItemDelegate {
    id: row
    // The column set changes in steps, so total width alone cannot tell us
    // whether auxiliary labels would crowd out the song and artist names.
    readonly property bool tightRow: geometry.compactTrack(width, showAlbum)
    component RetainedTagLoader: Loader {
        required property bool needed
        active: false
        visible: needed
        onNeededChanged: if (needed)
            active = true
        Component.onCompleted: if (needed)
            active = true
    }
    component PrivilegeTag: EchoTag {
        required property int tagIndex
        readonly property var badge: (row.privilegeTags || [])[tagIndex] || ({})
        objectName: "songPrivilegeTag"
        visible: !row.tightRow && tagIndex < (row.privilegeTags || []).length
        text: badge.label || ""
        tone: EchoTag.Custom
        customTone: badge.color || "transparent"
    }
    EchoMotionScope {
        id: motionScope
        target: row
        active: row.resourceActive && (!row.ListView.view || row.y + row.height > row.ListView.view.contentY && row.y < row.ListView.view.contentY + row.ListView.view.height)
        animations: [removal, rowFill]
    }
    // Keep the departing delegate only for its finite native remove phase.
    // No business operation waits for the visual, including history deletion.
    Connections {
        target: row.ListView
        function onRemove(): void {
            if (motionScope.allowed) {
                row.ListView.delayRemove = true;
                removal.start();
            }
        }
        function onReused(): void {
            removal.stop();
            row.opacity = 1;
            row.scale = 1;
        }
    }
    ParallelAnimation {
        id: removal
        onStopped: row.ListView.delayRemove = false
        NumberAnimation {
            target: row
            property: "opacity"
            to: 0
            duration: Theme.songRemoveDuration
            easing.type: Easing.BezierSpline
            easing.bezierCurve: Theme.easeSongRemove
        }
        NumberAnimation {
            target: row
            property: "scale"
            to: 0.85
            duration: Theme.songRemoveDuration
            easing.type: Easing.BezierSpline
            easing.bezierCurve: Theme.easeSongRemove
        }
    }
    // Only project live delegate roles for an observed row. This does not
    // hydrate the catalog, retain playback snapshots or follow layout changes.
    EchoUiScope.modelContext: publicRow.observed && row.resourceActive ? ({
            song: {
                resourceId: row.resourceId,
                title: row.title,
                artist: row.artistText,
                album: row.albumText,
                albumId: row.albumId,
                durationText: row.durationText,
                favorite: row.favorite
            }
        }) : ({})
    EchoUiPart {
        id: publicRow
        target: row
        role: "song.row"
        key: row.resourceId
        active: row.resourceActive
        properties: ["foreground", "secondaryForeground", "background", "radius", "borderColor", "borderWidth", "font", "fontSize", "fontWeight", "letterSpacing"]
        actions: ["play", "details", "favorite", "album"]
        onActionRequested: (action, arguments) => {
            if (action === "play" && row.playbackAvailable && !row.pendingPlay)
                row.playRequested(row.resourceId);
            else if (action === "details")
                row.detailsRequested(row.resourceId);
            else if (action === "favorite" && row.actionsAvailable)
                row.favoriteRequested(row.resourceId);
            else if (action === "album" && row.albumId.length)
                row.albumRequested(row.albumId);
        }
    }
    objectName: "songDelegate"
    required property int index
    required property SongListGeometry geometry
    required property string title
    required property string artistText
    required property string albumText
    required property string coverUrl
    property string trailingText: durationText
    required property string durationText
    required property string extraText
    required property string resourceId
    property var searchPresentation: ({})
    readonly property var searchTitle: searchPresentation.title || ({})
    readonly property var searchSuffix: searchPresentation.suffix || ({})
    readonly property var searchAuxiliary: searchPresentation.auxiliary || ({})
    required property var artistLinks
    required property string albumId
    signal artistRequested(string id)
    signal albumRequested(string id)
    property bool showAlbum: true
    property bool resourceActive: true
    property bool playbackAvailable: false
    property bool actionsAvailable: false
    property bool favorite: false
    property bool active: false
    property bool playing: false
    property bool playbackLoading: false
    // Cached catalogs can wait for their first presentation before building
    // the content. Once created it remains owned by the native delegate pool.
    property bool presentationReady: true
    // Catalogs publish fixed shells before cold fields arrive. The native
    // window incubates the first real body; completed bodies stay in its pool.
    property bool deferContentUntilReady: false
    property bool contentRequested: true
    readonly property bool contentReady: rowContent.status === Loader.Ready
    property bool componentReady: false
    Component.onCompleted: componentReady = true
    readonly property bool pendingPlay: active && playbackLoading
    property bool catalogPlayable: true
    // The context target keeps a distinct background until its menu closes.
    // This fill takes precedence over the current-song selection background.
    property bool contextTarget: false
    property bool original: false
    property bool showOriginal: false
    property var privilegeTags: []
    property string qualityLabel: ""
    signal favoriteRequested(string id)
    signal detailsRequested(string id)
    signal commentsRequested(string id)
    signal mvRequested(string id)
    // Context menus support pointer, Menu and Shift+F10 invocation.
    // Inline icons keep the MV, comments and favorite order.
    signal moreRequested(string id, real sceneX, real sceneY)
    signal playRequested(string id)
    // Activation plays the row; the inline button may toggle the current song.
    signal activateRequested(string id)
    onDoubleClicked: if (resourceActive && playbackAvailable && !pendingPlay)
        activateRequested(resourceId)
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
            const point = row.mapToItem(null, row.width, row.height);
            row.moreRequested(row.resourceId, point.x, point.y);
            event.accepted = true;
        }
    }
    component RowAction: EchoIconButton {
        visualContentActive: row.resourceActive && row.visible && (opacity > 0 || activeFocus)
        foreground: hoverHighlighted || visualFocus ? Theme.accentText : Theme.secondaryText
        scaleFeedback: true
    }
    height: geometry.rowHeight
    padding: 0
    hoverEnabled: true
    highlighted: active
    Accessible.selected: active
    Accessible.name: (index + 1) + " " + title + " " + artistText
    background: Rectangle {
        radius: publicRow.value("radius", Theme.controlRadius)
        color: publicRow.value("background", row.contextTarget ? Theme.colors.hover : row.active ? Theme.selected : row.hovered || row.visualFocus ? Theme.rowHover : "transparent")
        border.color: publicRow.value("borderColor", "transparent")
        border.width: publicRow.value("borderWidth", 0)
        Behavior on color {
            enabled: motionScope.allowed && Theme.colorFeedbackDuration > 0
            ColorAnimation {
                id: rowFill
                duration: Theme.colorFeedbackDuration
                easing.type: Easing.BezierSpline
                easing.bezierCurve: Theme.easeStandard
            }
        }
    }
    contentItem: Loader {
        id: rowContent
        objectName: "songContentLoader"
        readonly property bool needed: row.componentReady && (!row.deferContentUntilReady || row.presentationReady && row.resourceActive && row.contentRequested)
        active: false
        asynchronous: row.deferContentUntilReady
        visible: status === Loader.Ready && (!row.deferContentUntilReady || row.presentationReady)
        onNeededChanged: {
            if (needed)
                active = true;
            else if (row.deferContentUntilReady && status === Loader.Loading)
                active = false;
        }
        Component.onCompleted: if (needed)
            active = true
        sourceComponent: RowLayout {
            EchoUiColumnGroup.controller: row.geometry
            EchoUiColumnGroup.keys: row.geometry.uiColumnKeys
            EchoUiColumnGroup.rowIndex: row.index
            EchoUiColumnGroup.active: row.resourceActive
            EchoUiColumnGroup.row: ({
                    resourceId: row.resourceId,
                    title: row.title,
                    artistText: row.artistText,
                    albumText: row.albumText,
                    albumId: row.albumId,
                    durationText: row.durationText,
                    coverUrl: row.coverUrl
                })
            spacing: 0
            Item {
                objectName: "songIndexColumn"
                Layout.preferredWidth: row.geometry.indexWidth
                Layout.minimumWidth: row.geometry.indexWidth
                Layout.maximumWidth: row.geometry.indexWidth
                Layout.fillHeight: true
                Text {
                    objectName: "songIndexText"
                    // Center ordinary ordinals on the reference's 16px play slot;
                    // long ordinals grow rightwards without crossing the row edge.
                    x: Math.max(0, row.geometry.indexCenter - implicitWidth / 2)
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.index + 1
                    textFormat: Text.PlainText
                    color: publicRow.value("secondaryForeground", Theme.secondaryText)
                    font: publicRow.styledFont(row.geometry.numberFont)
                    visible: !row.hovered && !row.visualFocus && !row.active
                }
                EchoPlaybackButton {
                    objectName: "songIndexPlay"
                    visualContentActive: row.resourceActive && visible
                    scaleFeedback: true
                    hoverBackground: false
                    x: row.geometry.indexCenter - width / 2
                    anchors.verticalCenter: parent.verticalCenter
                    width: 30
                    height: 30
                    padding: 8
                    playing: row.active && row.playing
                    loading: row.pendingPlay
                    foreground: row.active || hoverHighlighted || visualFocus ? Theme.accentText : Theme.iconMain
                    visible: row.hovered || row.visualFocus || row.active || row.pendingPlay
                    enabled: row.playbackAvailable && (row.active || row.catalogPlayable) && !loading
                    onClicked: row.playRequested(row.resourceId)
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: row.tightRow ? 6 : row.geometry.coverSpacing
                EchoCover {
                    coverScope: "song"
                    objectName: "songCover"
                    Layout.preferredWidth: row.geometry.coverSize
                    Layout.preferredHeight: row.geometry.coverSize
                    source: row.coverUrl
                    resourceActive: row.resourceActive
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: row.geometry.textSpacing
                    Item {
                        id: titleFrame
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        readonly property real suffixWidth: Math.max(0, width - titleLabel.implicitWidth - 6)
                        implicitWidth: titleLabel.implicitWidth + (suffixSlot.text.length > 0 ? suffixSlot.implicitWidth + 6 : 0)
                        implicitHeight: titleLabel.lineHeight
                        HoverHandler {
                            id: titleHover
                            parent: titleLabel.textItem
                        }
                        EchoToolTip {
                            objectName: "songTitleToolTip"
                            parent: titleLabel.textItem
                            requestedVisible: row.resourceActive && titleHover.hovered && titleLabel.truncated
                            text: titleLabel.text
                        }
                        RowLayout {
                            anchors.fill: parent
                            spacing: 0
                            EchoTextTagRow {
                                id: titleLabel
                                wrapTags: false
                                objectName: "songTitleRow"
                                textItem.objectName: "songTitleText"
                                Layout.maximumWidth: implicitWidth
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                text: row.searchTitle.text || row.title
                                highlightRanges: row.searchTitle.highlights || []
                                font: publicRow.styledFont(row.geometry.titleFont)
                                color: publicRow.value("foreground", row.active ? Theme.accentText : Theme.text)
                                spacing: 6
                                PrivilegeTag {
                                    tagIndex: 0
                                }
                                Repeater {
                                    model: Math.max(0, (row.privilegeTags || []).length - 1)
                                    delegate: PrivilegeTag {
                                        required property int index
                                        tagIndex: index + 1
                                    }
                                }
                                RetainedTagLoader {
                                    needed: !row.tightRow && row.qualityLabel.length > 0
                                    sourceComponent: EchoTag {
                                        objectName: "songQualityTag"
                                        text: row.qualityLabel
                                        tone: EchoTag.Custom
                                        customTone: "#06B6D4"
                                    }
                                }
                                RetainedTagLoader {
                                    needed: !row.tightRow && row.showOriginal && row.original
                                    sourceComponent: EchoTag {
                                        objectName: "songOriginalTag"
                                        text: qsTr("原唱")
                                        tone: EchoTag.Custom
                                        customTone: "#F59E0B"
                                    }
                                }
                            }
                            RetainedTagLoader {
                                id: suffixSlot
                                readonly property string text: row.searchSuffix.text || ""
                                needed: text.length > 0 && titleFrame.suffixWidth > 0
                                Layout.leftMargin: 6
                                Layout.preferredWidth: Math.min(Math.ceil(implicitWidth), titleFrame.suffixWidth)
                                Layout.minimumWidth: 0
                                sourceComponent: EchoTextLine {
                                    id: suffixLabel
                                    objectName: "songSearchSuffix"
                                    text: row.searchSuffix.text || ""
                                    highlightRanges: row.searchSuffix.highlights || []
                                    font: publicRow.styledFont(Theme.font(12, Theme.regularWeight))
                                    color: row.active ? Theme.accentText : Theme.secondaryText
                                    EchoToolTip {
                                        parent: suffixLabel
                                        requestedVisible: suffixHover.hovered && suffixLabel.isTruncated()
                                        text: suffixLabel.text
                                    }
                                    HoverHandler {
                                        id: suffixHover
                                    }
                                }
                            }
                            Item {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                            }
                        }
                    }
                    Item {
                        id: secondaryFrame
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        implicitWidth: artistNames.implicitWidth + (contextLabel.visible ? contextLabel.implicitWidth + 8 : 0)
                        implicitHeight: artistNames.implicitHeight
                        RowLayout {
                            id: secondaryRow
                            anchors.fill: parent
                            spacing: 0
                            EchoArtistLinks {
                                id: artistNames
                                objectName: "songArtistRow"
                                // Removed/rebound native delegates can briefly lose
                                // their var role before the next row is assigned.
                                visible: (row.artistLinks || []).length > 0
                                availableWidth: contextLabel.visible ? secondaryFrame.width * 0.4 : secondaryFrame.width
                                Layout.preferredWidth: Math.ceil(contentWidth)
                                Layout.maximumWidth: Math.ceil(contentWidth)
                                Layout.minimumWidth: 0
                                textObjectName: "songArtistText"
                                artists: row.artistLinks || []
                                highlightedArtists: row.searchPresentation.artists || []
                                resourceActive: row.resourceActive
                                onArtistRequested: id => row.artistRequested(id)
                                color: publicRow.value("secondaryForeground", row.active ? Theme.accentText : Theme.secondaryText)
                                font: publicRow.styledFont(row.geometry.artistFont)
                            }
                            RetainedTagLoader {
                                id: contextLabel
                                objectName: "songSearchContext"
                                Layout.leftMargin: artistNames.visible ? 8 : 0
                                needed: !row.tightRow && (row.searchAuxiliary.text || row.searchPresentation.tag_content || "").length > 0
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredHeight: artistNames.implicitHeight
                                Layout.maximumWidth: implicitWidth
                                sourceComponent: SongSearchContext {
                                    id: contextText
                                    objectName: "songSearchContextText"
                                    presentation: row.searchAuxiliary
                                    fallbackText: row.searchPresentation.tag_content || ""
                                    font: publicRow.styledFont(Theme.font(11, Theme.regularWeight))
                                    color: row.active ? Theme.accentText : Theme.secondaryText
                                    lineHeight: artistNames.lineHeight
                                }
                            }
                            Item {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                            }
                        }
                    }
                }
                RowLayout {
                    id: rowActions
                    readonly property bool focusWithin: mvAction.activeFocus || detailsAction.activeFocus || favoriteAction.activeFocus
                    Layout.rightMargin: row.tightRow ? 0 : 10
                    spacing: row.tightRow ? 0 : 6
                    RowAction {
                        id: mvAction
                        objectName: "songMvAction"
                        glyph: "brand-youtube"
                        text: qsTr("播放 MV")
                        tooltipText: text
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        padding: 6
                        hoverBackground: false
                        visible: Number(row.resourceId) > 0
                        opacity: row.hovered || row.visualFocus || rowActions.focusWithin ? 1 : 0
                        onClicked: row.mvRequested(row.resourceId)
                    }
                    RowAction {
                        id: detailsAction
                        objectName: "songDetailsAction"
                        glyph: "message-circle"
                        text: qsTr("评论")
                        tooltipText: text
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        padding: 6
                        hoverBackground: false
                        enabled: row.resourceId.length > 0
                        opacity: row.hovered || row.visualFocus || rowActions.focusWithin ? 1 : 0
                        onClicked: row.commentsRequested(row.resourceId)
                    }
                    RowAction {
                        id: favoriteAction
                        objectName: "songFavoriteAction"
                        glyph: row.favorite ? "heart-filled" : "heart"
                        text: row.favorite ? qsTr("取消收藏") : qsTr("收藏")
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        padding: 6
                        enabled: row.actionsAvailable
                        // The favorite heart stays red in both states, with a transparent hover surface.
                        foreground: hovered ? "#dc2626" : "#ef4444"
                        hoverBackground: false
                        onClicked: row.favoriteRequested(row.resourceId)
                    }
                }
            }
            AbstractButton {
                id: albumLink
                objectName: "songAlbumLink"
                visible: row.showAlbum && row.geometry.fitsAlbum(row.width)
                Layout.preferredWidth: row.geometry.albumWidth
                Layout.preferredHeight: albumLabel.implicitHeight
                text: row.albumText.trim().length ? row.albumText : "-"
                padding: 0
                rightPadding: 12
                enabled: row.albumId.length > 0 && row.albumText.trim().length > 0
                focusPolicy: enabled ? Qt.StrongFocus : Qt.NoFocus
                hoverEnabled: true
                background: null
                contentItem: EchoTextLine {
                    id: albumLabel
                    textItem.objectName: "songAlbumText"
                    text: albumLink.text
                    highlightRanges: row.searchPresentation.album && row.searchPresentation.album.text === text ? row.searchPresentation.album.highlights : []
                    color: publicRow.value("secondaryForeground", row.active || albumLink.hovered || albumLink.visualFocus ? Theme.accentText : Theme.secondaryText)
                    font: publicRow.styledFont(Theme.font(13, Theme.regularWeight))
                }
                EchoActionCursor {}
                onClicked: row.albumRequested(row.albumId)
            }
            Text {
                objectName: "songDurationText"
                visible: row.geometry.fitsDuration(row.width)
                Layout.preferredWidth: row.geometry.durationWidth
                leftPadding: 8
                text: row.trailingText
                color: publicRow.value("secondaryForeground", row.active ? Theme.accentText : Theme.secondaryText)
                font: publicRow.styledFont(Theme.font(12, Theme.regularWeight))
            }
        }
    }
}
