import QtQuick
import QtQuick.Layouts
import "."

// One package row in the author content list. The list arrives sorted by group, so a row
// draws the group title above itself when its group differs from the previous row's.
Item {
    id: row

    required property var modelData
    required property int index
    // AuthorContentScene: selection, labels and activation.
    property var page: null
    property bool showGroupHeader: false

    readonly property bool current: page !== null && modelData.id === page.selectedId
    readonly property bool listFocused: ListView.view ? ListView.view.activeFocus : false

    width: ListView.view ? ListView.view.width - HomeTheme.cardGridGap : 0
    height: column.implicitHeight

    ColumnLayout {
        id: column
        width: parent.width
        spacing: HomeTheme.cardTileTextGap

        CardSectionTitle {
            visible: row.showGroupHeader
            Layout.topMargin: row.index > 0 ? HomeTheme.cardSectionGap : 0
            text: row.page ? row.page.groupLabel(row.modelData.group) : ""
        }

        Rectangle {
            id: tile
            Layout.fillWidth: true
            implicitHeight: info.implicitHeight + HomeTheme.cardControlHPadding * 2
            radius: HomeTheme.cardControlRadius
            color: row.current ? HomeTheme.cardTileSelected
                 : tileMouse.containsMouse ? HomeTheme.cardTileHover : HomeTheme.cardTileFill
            border.width: row.current && row.listFocused
                          ? (row.page && row.page.highContrast ? HomeTheme.cardHighContrastFocusBorderWidth
                                                               : HomeTheme.cardFocusBorderWidth)
                          : row.current ? HomeTheme.cardSelectedBorderWidth : HomeTheme.cardBorderWidth
            border.color: row.current && row.listFocused ? HomeTheme.focusBorderHigh
                        : row.current ? HomeTheme.cardInteractive : HomeTheme.cardTileBorder
            Accessible.role: Accessible.ListItem
            Accessible.name: row.page ? row.modelData.displayName + " " + row.page.stateLabel(row.modelData.state)
                                      : row.modelData.displayName

            ColumnLayout {
                id: info
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: HomeTheme.cardControlHPadding
                anchors.rightMargin: HomeTheme.cardControlHPadding
                spacing: HomeTheme.cardHeaderTitleGap

                RowLayout {
                    Layout.fillWidth: true
                    spacing: HomeTheme.cardTileTextGap
                    Text {
                        Layout.fillWidth: true
                        text: row.modelData.displayName || ""
                        elide: Text.ElideRight
                        color: HomeTheme.cardTextPrimary
                        font.pixelSize: HomeTheme.cardTileTitleFontSize
                        font.bold: true
                    }
                    CardBadge {
                        visible: row.page !== null
                        text: row.page ? row.page.stateBadge(row.modelData.state) : ""
                        tone: row.page ? row.page.stateTone(row.modelData.state) : HomeTheme.cardBadgeNeutral
                    }
                    CardBadge {
                        visible: row.page !== null && !!row.modelData.riskLevel
                        text: row.page ? row.page.riskLabel(row.modelData.riskLevel) : ""
                        tone: row.page ? row.page.riskTone(row.modelData.riskLevel) : HomeTheme.cardBadgeNeutral
                    }
                }

                Text {
                    Layout.fillWidth: true
                    text: row.modelData.relativePath || ""
                    elide: Text.ElideMiddle
                    color: HomeTheme.cardTextMuted
                    font.pixelSize: HomeTheme.cardMetaFontSize
                }

                Text {
                    Layout.fillWidth: true
                    text: qsTranslate("AuthorContentScene", "SHA-256 %1 · %2")
                          .arg(row.modelData.sha256Short || "").arg(row.modelData.sizeText || "")
                    elide: Text.ElideRight
                    color: HomeTheme.cardTextMuted
                    font.family: row.page ? row.page.monoFamily : ""
                    font.pixelSize: HomeTheme.cardMetaFontSize
                }
            }

            MouseArea {
                id: tileMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: if (row.page) row.page.activateEntry(row.modelData.id)
            }
        }
    }
}
