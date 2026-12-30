pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

// Manual review before an author package may run. Shows the source, the full SHA-256 and the
// detected capabilities, and submits the fingerprint the player actually saw so the back end can
// refuse a file that changed while the dialog was open.
Popup {
    id: dialog

    // AuthorContentScene: library access, labels and fingerprint formatting.
    property var page: null
    property string entryId: ""
    property var snapshot: ({})
    property string reviewedSha256: ""
    property string rejectionText: ""

    // SettingsCheckBox reads compact, highContrast and reveal() from its form.
    readonly property bool compact: page ? page.compact : false
    readonly property bool highContrast: page ? page.highContrast : false

    readonly property bool hasSnapshot: snapshot.id !== undefined
    readonly property bool changedReview: snapshot.state === "changed"
    readonly property bool reviewable: hasSnapshot
                                       && (snapshot.state === "unconfirmed" || snapshot.state === "changed")
    readonly property bool canConfirm: reviewable && ack.checked && page !== null && page.canChange
                                       && reviewedSha256 !== ""

    signal finished()

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent ? parent.width - HomeTheme.compactMargin * 2 : HomeTheme.authorDialogWidth,
                    HomeTheme.authorDialogWidth)
    height: Math.min(parent ? parent.height - HomeTheme.compactMargin * 2 : HomeTheme.authorDialogMaxHeight,
                     HomeTheme.authorDialogMaxHeight,
                     implicitContentHeight + topPadding + bottomPadding)
    modal: true
    focus: true
    padding: HomeTheme.cardPanelContentPadding
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Overlay.modal: Rectangle { color: HomeTheme.modalScrim }

    function openFor(id) {
        entryId = id
        rejectionText = ""
        reload()
        open()
    }

    function reload() {
        snapshot = page && page.library && entryId !== "" ? page.library.details(entryId) : ({})
        reviewedSha256 = snapshot.sha256 || ""
        ack.checked = false
        body.contentY = 0
    }

    // The package changed on disk or in the back end while the dialog was open.
    function entryUpdated(id) {
        if (!opened || id !== entryId || !page || !page.library)
            return
        var fresh = page.library.details(id)
        if ((fresh.sha256 || "") !== reviewedSha256) {
            rejectionText = qsTranslate("AuthorContentScene", "The file changed while this dialog was open. Review it again.")
            reload()
        } else {
            snapshot = fresh
        }
    }

    function reject(code) {
        rejectionText = code === "fingerprint_mismatch"
                ? qsTranslate("AuthorContentScene", "The file changed while this dialog was open. Review it again.")
                : page.reasonMessage(code)
        reload()
    }

    function accept() {
        if (!canConfirm)
            return
        rejectionText = ""
        if (page.library.confirmAndEnable(entryId, reviewedSha256))
            close()
    }

    function reveal(item) {
        var y = item.mapToItem(body.contentItem, 0, 0).y
        if (y < body.contentY)
            body.contentY = Math.max(0, y)
        else if (y + item.height > body.contentY + body.height)
            body.contentY = Math.min(body.contentHeight - body.height, y + item.height - body.height)
    }

    onOpened: cancelButton.forceActiveFocus()
    onClosed: finished()

    background: BASlantedPanel {
        slant: -0.03
        cornerRadius: HomeTheme.cardPanelRadius
        topColor: HomeTheme.cardPanelTop
        bottomColor: HomeTheme.cardPanelBottom
        borderColor: HomeTheme.cardPanelBorder
        shadowColor: HomeTheme.baDockShadow
        accentVisible: true
        accentColor: dialog.snapshot.riskLevel === "high" ? HomeTheme.cardDanger : HomeTheme.cardAccent
    }

    contentItem: ColumnLayout {
        spacing: HomeTheme.cardSectionGap

        // A modal review must not let the TV tab shortcuts switch the page underneath it.
        Keys.onShortcutOverride: function(event) {
            if (event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown)
                event.accepted = true
        }
        Keys.onPressed: function(event) {
            if (event.key === Qt.Key_Backspace) {
                dialog.close()
                event.accepted = true
            }
        }

        Text {
            Layout.fillWidth: true
            text: dialog.changedReview ? qsTranslate("AuthorContentScene", "Review changed author content")
                                       : qsTranslate("AuthorContentScene", "Review author content")
            color: HomeTheme.cardTextPrimary
            font.pixelSize: HomeTheme.cardSectionTitleFontSize
            font.bold: true
            wrapMode: Text.Wrap
        }

        Flickable {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: bodyColumn.implicitHeight
            contentWidth: width
            contentHeight: bodyColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: HomeScrollBar { }

            ColumnLayout {
                id: bodyColumn
                width: body.width - HomeTheme.cardGridGap
                spacing: HomeTheme.cardDetailMetaGap

                AuthorNoticeBanner {
                    visible: dialog.page !== null && !dialog.page.canChange
                    tone: dialog.page && dialog.page.sessionLocked ? "warning" : "danger"
                    text: dialog.page ? dialog.page.lockText() : ""
                }

                AuthorNoticeBanner {
                    visible: dialog.rejectionText !== ""
                    tone: "danger"
                    text: dialog.rejectionText
                }

                AuthorNoticeBanner {
                    visible: dialog.opened && !dialog.hasSnapshot
                    tone: "danger"
                    text: dialog.page ? dialog.page.reasonMessage("missing") : ""
                }

                Text {
                    Layout.fillWidth: true
                    text: qsTranslate("AuthorContentScene", "Only enable packages from authors you trust. Check that the source and fingerprint match what the author published.")
                    color: HomeTheme.cardTextSecondary
                    font.pixelSize: HomeTheme.cardBodyFontSize
                    wrapMode: Text.Wrap
                }

                CardSectionTitle { text: qsTranslate("AuthorContentScene", "Source") }

                Text {
                    Layout.fillWidth: true
                    text: dialog.snapshot.displayName || ""
                    color: HomeTheme.cardTextPrimary
                    font.pixelSize: HomeTheme.cardDetailTypeFontSize
                    font.bold: true
                    wrapMode: Text.Wrap
                }
                TextEdit {
                    Layout.fillWidth: true
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    text: dialog.snapshot.absolutePath || ""
                    color: HomeTheme.cardTextSecondary
                    font.pixelSize: HomeTheme.cardBodyFontSize
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTranslate("AuthorContentScene", "Size: %1").arg(dialog.snapshot.sizeText || "")
                    color: HomeTheme.cardTextMuted
                    font.pixelSize: HomeTheme.cardCaptionFontSize
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTranslate("AuthorContentScene", "Modified: %1").arg(dialog.snapshot.modifiedAtText || "")
                    color: HomeTheme.cardTextMuted
                    font.pixelSize: HomeTheme.cardCaptionFontSize
                }

                CardSectionTitle { text: qsTranslate("AuthorContentScene", "SHA-256 fingerprint") }

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: fingerprintText.implicitHeight + HomeTheme.cardControlHPadding * 2
                    radius: HomeTheme.cardControlRadius
                    color: HomeTheme.authorCodeFill
                    border.width: HomeTheme.cardBorderWidth
                    border.color: HomeTheme.cardTileBorder
                    TextEdit {
                        id: fingerprintText
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.margins: HomeTheme.cardControlHPadding
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.Wrap
                        text: dialog.page ? dialog.page.groupFingerprint(dialog.reviewedSha256) : ""
                        color: HomeTheme.authorCodeText
                        font.family: dialog.page ? dialog.page.monoFamily : ""
                        font.pixelSize: HomeTheme.authorCodeFontSize
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: dialog.changedReview && !!dialog.snapshot.confirmedSha256
                    text: qsTranslate("AuthorContentScene", "Previous fingerprint: %1")
                          .arg(dialog.page ? dialog.page.groupFingerprint(dialog.snapshot.confirmedSha256 || "") : "")
                    color: HomeTheme.cardTextMuted
                    font.family: dialog.page ? dialog.page.monoFamily : ""
                    font.pixelSize: HomeTheme.authorCodeFontSize
                    wrapMode: Text.Wrap
                }

                CardSectionTitle { text: qsTranslate("AuthorContentScene", "Capabilities and risks") }

                Flow {
                    Layout.fillWidth: true
                    spacing: HomeTheme.cardTileTextGap
                    CardBadge {
                        visible: !!dialog.snapshot.riskLevel
                        text: dialog.page ? dialog.page.riskLabel(dialog.snapshot.riskLevel) : ""
                        tone: dialog.page ? dialog.page.riskTone(dialog.snapshot.riskLevel) : HomeTheme.cardBadgeNeutral
                    }
                    Repeater {
                        model: dialog.snapshot.capabilities || []
                        CardBadge {
                            required property var modelData
                            text: dialog.page ? dialog.page.capabilityText(modelData) : ""
                            tone: dialog.page ? dialog.page.capabilityTone(modelData.level) : HomeTheme.cardBadgeInfo
                        }
                    }
                }
                Repeater {
                    model: dialog.snapshot.capabilities || []
                    Text {
                        required property var modelData
                        Layout.fillWidth: true
                        visible: !!modelData.evidence
                        text: qsTranslate("AuthorContentScene", "Evidence: %1").arg(modelData.evidence || "")
                        color: HomeTheme.cardTextMuted
                        font.family: dialog.page ? dialog.page.monoFamily : ""
                        font.pixelSize: HomeTheme.authorCodeFontSize
                        wrapMode: Text.WrapAnywhere
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: (dialog.snapshot.capabilities || []).length === 0
                    text: qsTranslate("AuthorContentScene", "No capabilities detected.")
                    color: HomeTheme.cardTextMuted
                    font.pixelSize: HomeTheme.cardBodyFontSize
                }
                Text {
                    Layout.fillWidth: true
                    visible: (dialog.snapshot.capabilityDelta || []).length > 0
                    text: qsTranslate("AuthorContentScene", "New capabilities since last confirmation")
                    color: HomeTheme.cardWarning
                    font.pixelSize: HomeTheme.cardBodyFontSize
                    font.bold: true
                    wrapMode: Text.Wrap
                }
                Flow {
                    Layout.fillWidth: true
                    visible: (dialog.snapshot.capabilityDelta || []).length > 0
                    spacing: HomeTheme.cardTileTextGap
                    Repeater {
                        model: dialog.snapshot.capabilityDelta || []
                        CardBadge {
                            required property var modelData
                            text: dialog.page ? dialog.page.capabilityLabel(modelData) : ""
                            tone: HomeTheme.authorBadgeWarning
                        }
                    }
                }

                CardSectionTitle { text: qsTranslate("AuthorContentScene", "What stays protected") }

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: protectedColumn.implicitHeight + HomeTheme.authorBannerPadding * 2
                    radius: HomeTheme.cardControlRadius
                    color: HomeTheme.authorBannerInfoFill
                    border.width: HomeTheme.cardBorderWidth
                    border.color: HomeTheme.cardInteractive

                    ColumnLayout {
                        id: protectedColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.margins: HomeTheme.authorBannerPadding
                        spacing: HomeTheme.cardDetailMetaGap
                        Repeater {
                            model: dialog.page ? dialog.page.protectionLines() : []
                            Text {
                                required property var modelData
                                Layout.fillWidth: true
                                text: "• " + modelData
                                color: HomeTheme.cardTextPrimary
                                font.pixelSize: HomeTheme.cardBodyFontSize
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                }

                SettingsCheckBox {
                    id: ack
                    form: dialog
                    enabled: dialog.reviewable && dialog.page !== null && dialog.page.canChange
                    text: qsTranslate("AuthorContentScene", "I have checked the source, fingerprint and capabilities of this package.")
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: HomeTheme.compactGap
            Item { Layout.fillWidth: true }
            BAToolButton {
                id: cancelButton
                text: qsTranslate("AuthorContentScene", "Cancel")
                onClicked: dialog.close()
            }
            BAToolButton {
                enabled: dialog.canConfirm
                opacity: enabled ? 1 : 0.5
                text: qsTranslate("AuthorContentScene", "Confirm and enable")
                onClicked: dialog.accept()
            }
        }
    }
}
