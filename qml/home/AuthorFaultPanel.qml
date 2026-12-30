pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

// Runtime fallback diagnostics: author skills the engine turned off after they threw during a game.
// Lists each faulted skill with its raw error, an expandable traceback and the recovery actions.
ColumnLayout {
    id: panel

    // AuthorContentScene: actions, reveal() and the fixed-width font.
    property var page: null
    property var entry: ({})
    // Skill names whose traceback is expanded; reassigned so bindings see the change.
    property var expandedSkills: []

    readonly property string entryId: entry.id || ""
    readonly property var faultedSkills: {
        var skills = entry.skills || []
        var out = []
        for (var i = 0; i < skills.length; ++i) {
            if (skills[i].state === "faulted")
                out.push(skills[i])
        }
        return out
    }
    readonly property bool anyExpanded: expandedSkills.length > 0
    readonly property bool canChange: page !== null && page.canChange

    visible: faultedSkills.length > 0
    Layout.fillWidth: true
    spacing: HomeTheme.cardDetailMetaGap

    onEntryIdChanged: expandedSkills = []

    function isExpanded(name) {
        return expandedSkills.indexOf(name) >= 0
    }

    function toggle(name) {
        var next = expandedSkills.slice()
        var at = next.indexOf(name)
        if (at >= 0)
            next.splice(at, 1)
        else
            next.push(name)
        expandedSkills = next
    }

    function collapseAll() {
        expandedSkills = []
    }

    component PanelButton: BAToolButton {
        id: panelButton
        implicitHeight: panel.page && panel.page.compact ? HomeTheme.compactTouch : HomeTheme.cardControlHeight
        opacity: enabled ? 1 : 0.5
        onActiveFocusChanged: if (activeFocus && panel.page) panel.page.reveal(panelButton)
    }

    CardSectionTitle {
        text: qsTranslate("AuthorContentScene", "Runtime faults")
        color: HomeTheme.cardDanger
    }

    AuthorNoticeBanner {
        tone: "danger"
        title: qsTranslate("AuthorContentScene", "Skills turned off after errors: %1")
               .arg(panel.entry.faultedSkillCount !== undefined ? panel.entry.faultedSkillCount
                                                                 : panel.faultedSkills.length)
        text: qsTranslate("AuthorContentScene", "Changes take effect in the next standalone game.")
    }

    Repeater {
        model: panel.faultedSkills

        Rectangle {
            id: faultCard
            required property var modelData
            readonly property bool expanded: panel.isExpanded(modelData.name)
            Layout.fillWidth: true
            implicitHeight: faultColumn.implicitHeight + HomeTheme.cardVariantRowPadding * 2
            radius: HomeTheme.cardVariantRowRadius
            color: HomeTheme.cardTileFill
            border.width: HomeTheme.cardBorderWidth
            border.color: HomeTheme.cardDanger

            ColumnLayout {
                id: faultColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: HomeTheme.cardVariantRowPadding
                anchors.rightMargin: HomeTheme.cardVariantRowPadding
                spacing: HomeTheme.cardDetailMetaGap

                RowLayout {
                    Layout.fillWidth: true
                    spacing: HomeTheme.cardTileTextGap
                    Text {
                        Layout.fillWidth: true
                        text: faultCard.modelData.displayName && faultCard.modelData.displayName !== faultCard.modelData.name
                              ? qsTranslate("AuthorContentScene", "%1 (%2)")
                                .arg(faultCard.modelData.displayName).arg(faultCard.modelData.name)
                              : faultCard.modelData.name
                        color: HomeTheme.cardTextPrimary
                        font.pixelSize: HomeTheme.cardDetailTypeFontSize
                        font.bold: true
                        wrapMode: Text.Wrap
                    }
                    CardBadge {
                        text: "× " + qsTranslate("AuthorContentScene", "Turned off after an error")
                        tone: HomeTheme.authorBadgeDanger
                    }
                }

                Text {
                    Layout.fillWidth: true
                    visible: !!faultCard.modelData.lastError
                    text: qsTranslate("AuthorContentScene", "Last error: %1").arg(faultCard.modelData.lastError || "")
                    color: HomeTheme.cardDanger
                    font.family: panel.page ? panel.page.monoFamily : ""
                    font.pixelSize: HomeTheme.authorCodeFontSize
                    wrapMode: Text.WrapAnywhere
                }

                Text {
                    Layout.fillWidth: true
                    text: qsTranslate("AuthorContentScene", "Occurred %1 times, last at %2")
                          .arg(faultCard.modelData.faultCount || 0).arg(faultCard.modelData.lastErrorAtText || "")
                    color: HomeTheme.cardTextMuted
                    font.pixelSize: HomeTheme.cardCaptionFontSize
                    wrapMode: Text.Wrap
                }

                Flow {
                    Layout.fillWidth: true
                    spacing: HomeTheme.compactGap

                    PanelButton {
                        text: faultCard.expanded ? qsTranslate("AuthorContentScene", "Hide traceback")
                                                 : qsTranslate("AuthorContentScene", "Show traceback")
                        onClicked: panel.toggle(faultCard.modelData.name)
                    }
                    PanelButton {
                        enabled: panel.canChange
                        text: qsTranslate("AuthorContentScene", "Re-enable skill")
                        onClicked: panel.page.resetFaults(faultCard.modelData.name)
                    }
                    PanelButton {
                        enabled: panel.page !== null && panel.page.library !== null
                        text: qsTranslate("AuthorContentScene", "Copy diagnostics")
                        onClicked: panel.page.copyDiagnostics(faultCard.modelData.name)
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    visible: faultCard.expanded
                    implicitHeight: Math.min(traceText.implicitHeight + HomeTheme.cardControlHPadding * 2,
                                             HomeTheme.authorTracebackMaxHeight)
                    radius: HomeTheme.cardControlRadius
                    color: HomeTheme.authorCodeFill
                    border.width: HomeTheme.cardBorderWidth
                    border.color: HomeTheme.cardTileBorder

                    Flickable {
                        id: traceView
                        anchors.fill: parent
                        anchors.margins: HomeTheme.cardControlHPadding
                        contentWidth: width
                        contentHeight: traceText.implicitHeight
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: HomeScrollBar { }

                        TextEdit {
                            id: traceText
                            width: traceView.width
                            readOnly: true
                            selectByMouse: true
                            wrapMode: TextEdit.WrapAnywhere
                            text: faultCard.modelData.traceback
                                  ? faultCard.modelData.traceback
                                  : qsTranslate("AuthorContentScene", "No traceback recorded.")
                            color: HomeTheme.authorCodeText
                            font.family: panel.page ? panel.page.monoFamily : ""
                            font.pixelSize: HomeTheme.authorCodeFontSize
                        }
                    }
                }
            }
        }
    }

    PanelButton {
        enabled: panel.canChange
        text: qsTranslate("AuthorContentScene", "Reset all faults")
        onClicked: panel.page.resetFaults("")
    }
}
