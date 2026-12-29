pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Shell

EchoTextDialog {
    id: profile
    objectName: "artistProfileDialog"
    required property ArtistDetailContext detail
    required property RouteController router
    readonly property ArtistSection section: detail.profileSection
    readonly property bool resourceActive: visible
    readonly property var info: section.facts.info || ({})
    readonly property var author: section.facts.author || ({})
    readonly property var sections: {
        if (info.sections?.length)
            return info.sections;
        const text = info.profile || info.biography || detail.detail.description;
        return text && !section.loading ? [
            {
                title: qsTr("简介"),
                content: text
            }
        ] : [];
    }
    heading: qsTr("歌手介绍")
    preferredWidth: 740
    maximumHeight: 820
    windowHeightMargin: 80
    leadingContent: ColumnLayout {
        spacing: 18
        RowLayout {
            Layout.fillWidth: true
            spacing: 14
            EchoCover {
                Layout.preferredWidth: 60
                Layout.preferredHeight: 60
                source: profile.detail.detail.avatar_url || profile.info.avatar_url || ""
                circular: true
                placeholderGlyph: "user"
                resourceActive: profile.resourceActive
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                EchoTextLine {
                    Layout.fillWidth: true
                    text: profile.detail.detail.name || profile.info.name || ""
                    font: Theme.font(19, Theme.boldWeight)
                    color: Theme.floating.text
                }
                EchoTextLine {
                    Layout.fillWidth: true
                    objectName: "artistSummary"
                    text: [profile.author.nickname || profile.info.alias, profile.author.constellation, profile.author.debut].filter(Boolean).join("　")
                    visible: text.length > 0
                    color: Theme.floating.secondaryText
                    font: Theme.font(13, Theme.mediumWeight)
                    wrap: true
                }
            }
        }
        EchoSpinner {
            visible: profile.section.loading
            Layout.alignment: Qt.AlignHCenter
            resourceActive: profile.resourceActive
        }
        Loader {
            Layout.fillWidth: true
            active: profile.section.errorMessage.length > 0
            visible: active
            sourceComponent: EchoLoadError {
                message: profile.section.errorMessage
                onRetryRequested: profile.section.retry()
            }
        }
        Rectangle {
            Layout.fillWidth: true
            visible: !!profile.section.facts.info && (profile.info.monthly != null || profile.info.yearly != null || !!profile.info.listeners?.length)
            color: Theme.floating.mutedSurface
            radius: Theme.cardRadius
            implicitHeight: facts.implicitHeight + 32
            GridLayout {
                id: facts
                x: 18
                y: 16
                width: Math.max(0, parent.width - 36)
                columns: width >= 570 * Theme.store.globalFontSizeScale / 100 ? 4 : 2
                columnSpacing: 16
                rowSpacing: 12
                Repeater {
                    model: [
                        {
                            label: qsTr("月听众"),
                            count: profile.info.monthly
                        },
                        {
                            label: qsTr("年听众"),
                            count: profile.info.yearly
                        },
                        ...(profile.info.listeners || []).filter(item => item.identity_code !== 0 || item.count !== profile.info.monthly)]
                    delegate: ColumnLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 3
                        EchoTextLine {
                            Layout.fillWidth: true
                            text: parent.modelData.label || ""
                            color: Theme.floating.secondaryText
                            font: Theme.font(12, Theme.regularWeight)
                        }
                        EchoRollingNumber {
                            objectName: "artistListenerCount"
                            resourceActive: profile.resourceActive
                            color: Theme.floating.text
                            text: parent.modelData.count == null ? "—" : Number(parent.modelData.count).toLocaleString(Qt.locale(), "f", 0)
                            font: Theme.font(18, Theme.semiboldWeight)
                        }
                    }
                }
            }
        }
        EchoTextLine {
            Layout.fillWidth: true
            visible: text.length > 0
            text: profile.author.summary || ""
            font: Theme.font(13, Theme.regularWeight)
            color: Theme.floating.secondaryText
            wrap: true
        }
        EchoTextLine {
            Layout.fillWidth: true
            visible: partners.visible
            color: Theme.floating.text
            text: qsTr("合作歌手")
            font: Theme.font(14, Theme.boldWeight)
        }
        GridLayout {
            id: partners
            Layout.fillWidth: true
            visible: (profile.author.collaborators || []).length > 0
            columns: Math.max(1, Math.min(5, Math.floor((width + 12) / (140 * Theme.store.globalFontSizeScale / 100))))
            columnSpacing: 12
            rowSpacing: 8
            Repeater {
                model: profile.author.collaborators || []
                delegate: EchoCardButton {
                    id: partner
                    objectName: "artistCollaborator-" + String(modelData.id || "")
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredWidth: 128
                    padding: 6
                    Accessible.name: String(modelData.name || "")
                    enabled: modelData.id > 0
                    onClicked: {
                        profile.close();
                        profile.router.navigate("artist-detail", {}, String(modelData.id));
                    }
                    background: Rectangle {
                        radius: partner.cornerRadius
                        color: partner.hovered ? Theme.withAlpha(Theme.floating.accentText, .12) : Theme.floating.mutedSurface
                    }
                    contentItem: RowLayout {
                        spacing: 10
                        EchoCover {
                            Layout.preferredWidth: 42
                            Layout.preferredHeight: 42
                            source: partner.modelData.avatar_url || ""
                            circular: true
                            placeholderGlyph: "user"
                            resourceActive: profile.resourceActive
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            spacing: 2
                            EchoTextLine {
                                Layout.fillWidth: true
                                text: partner.modelData.name || ""
                                font: Theme.font(13, Theme.semiboldWeight)
                                color: partner.hovered ? Theme.floating.accentText : Theme.floating.text
                            }
                            EchoTextLine {
                                Layout.fillWidth: true
                                text: partner.modelData.songs == null ? "" : qsTr("合作 %1 首").arg(partner.modelData.songs)
                                color: Theme.floating.secondaryText
                                font: Theme.font(11, Theme.regularWeight)
                            }
                        }
                    }
                }
            }
        }
        Repeater {
            model: profile.sections
            delegate: ColumnLayout {
                id: chapter
                required property var modelData
                Layout.fillWidth: true
                spacing: 8
                EchoTextLine {
                    objectName: "artistIntroSectionTitle"
                    Layout.fillWidth: true
                    text: chapter.modelData.title || ""
                    visible: text.length > 0
                    font: Theme.font(15, Theme.boldWeight)
                    color: Theme.floating.text
                }
                Text {
                    Layout.fillWidth: true
                    text: chapter.modelData.content || ""
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: Theme.floating.secondaryText
                    font: Theme.font(14, Theme.regularWeight)
                    lineHeight: 1.55
                }
            }
        }
        EchoTextLine {
            visible: !profile.section.loading && !profile.section.errorMessage && !profile.sections.length && !profile.section.facts.info && !profile.author.summary && !partners.visible
            text: qsTr("暂无歌手资料")
            color: Theme.floating.secondaryText
            Layout.alignment: Qt.AlignHCenter
        }
    }
}
