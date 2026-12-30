pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

// Author content: local author Lua packages found by the C++ authorContent library. Packages run
// only after the player reviews their source, SHA-256 and capabilities, only in standalone or
// loopback games, and never record cross-game growth. Built-in extensions are not listed here.
Item {
    id: root
    objectName: "authorContentScene"

    property bool compact: Config.responsiveUiEnabled && (width < 900 || height > width)
    // Portrait shows the list or the details pane, like the card catalog.
    property int compactPane: 0
    readonly property bool highContrast: homeController.visualMode === "highcontrast"

    readonly property var library: (typeof authorContent !== "undefined" && authorContent) ? authorContent : null
    readonly property var entries: library && library.entries ? library.entries : []
    readonly property var summary: library && library.summary ? library.summary : ({})
    readonly property var session: library && library.session ? library.session : ({})
    readonly property bool scanning: library !== null && library.scanning === true
    readonly property string lastScanError: library && library.lastScanError ? library.lastScanError : ""
    readonly property string monoFamily: library && library.fixedFontFamily ? library.fixedFontFamily : ""

    readonly property string phase: session.phase || "idle"
    readonly property bool sessionLocked: phase !== "idle"
    readonly property bool sessionAllowed: session.allowed === true
    readonly property bool libraryAvailable: library !== null && library.available === true
    // Every confirm, toggle, revoke and fault reset needs an available library and an allowed, idle session.
    readonly property bool canChange: libraryAvailable && sessionAllowed && !sessionLocked

    property string filter: "all"
    readonly property var shownEntries: filterEntries(entries, filter)
    readonly property int changedCount: filterEntries(entries, "changed").length
    readonly property int enabledCount: filterEntries(entries, "enabled").length
    readonly property bool canStart: canChange && !scanning && enabledCount > 0

    property string selectedId: ""
    property var entry: ({})
    readonly property bool hasEntry: entry.id !== undefined
    property bool fingerprintExpanded: false
    // A model swap resets the list's current index; ignore it while refresh() swaps the model.
    property bool syncing: false

    property string noticeText: ""
    property string noticeTone: "danger"

    readonly property string primaryAction: {
        if (!hasEntry)
            return ""
        switch (entry.state) {
        case "unconfirmed":
            return "review"
        case "changed":
            return "review_changes"
        case "load_error":
            return "rescan"
        default:
            return entry.enabled === true ? "disable" : "enable"
        }
    }

    // HomeScene keeps the TV tab shortcuts off while a modal popup is open.
    readonly property bool modalOpen: reviewDialog.opened || launchDialog.opened
    readonly property var navigationEntry: compact ? rescanButton : backButton
    readonly property var lastControl: compact && compactPane === 0
                                       ? (entryList.count > 0 ? entryList : emptyFolderButton)
                                       : openFolderButton
    readonly property var inspectorFirst: hasEntry ? fingerprintButton : openFolderButton
    signal navigationEndpointChanged()

    focus: true
    Keys.onEscapePressed: {
        if (fingerprintExpanded)
            fingerprintExpanded = false
        else if (faultPanel.anyExpanded)
            faultPanel.collapseAll()
        else if (compact && compactPane !== 0)
            showCompactPane(0)
        else
            homeController.openHome()
    }
    onNavigationEntryChanged: navigationEndpointChanged()
    onLastControlChanged: navigationEndpointChanged()
    onShownEntriesChanged: refresh()
    onVisibleChanged: if (visible && library) library.ensureScanned()
    Component.onCompleted: {
        if (library)
            library.ensureScanned()
        refresh()
    }

    function takeKeyboard() {
        if (compact && compactPane === 1)
            compactBar.detailButton.forceActiveFocus()
        else if (entryList.count > 0)
            entryList.forceActiveFocus()
        else
            rescanButton.forceActiveFocus()
    }

    function showCompactPane(pane) {
        compactPane = pane
        Qt.callLater(function() {
            if (pane === 0)
                (entryList.count > 0 ? entryList : rescanButton).forceActiveFocus()
            else
                (primaryActionButton.enabled ? primaryActionButton : compactBar.detailButton).forceActiveFocus()
        })
    }

    function filterEntries(list, key) {
        if (key === "all")
            return list
        var out = []
        for (var i = 0; i < list.length; ++i) {
            var s = list[i].state
            if ((key === "review" && (s === "unconfirmed" || s === "changed"))
                    || (key === "changed" && s === "changed")
                    || (key === "enabled" && list[i].enabled === true && (s === "enabled" || s === "runtime_faulted"))
                    || (key === "problems" && (s === "load_error" || s === "runtime_faulted")))
                out.push(list[i])
        }
        return out
    }

    function indexOfId(list, id) {
        for (var i = 0; i < list.length; ++i) {
            if (list[i].id === id)
                return i
        }
        return -1
    }

    function refresh() {
        var list = shownEntries
        var id = indexOfId(list, selectedId) >= 0 ? selectedId : list.length > 0 ? list[0].id : ""
        syncing = true
        entryList.model = list
        syncing = false
        select(id)
    }

    function select(id) {
        if (id !== selectedId)
            fingerprintExpanded = false
        selectedId = id
        entryList.currentIndex = indexOfId(shownEntries, id)
        entry = id !== "" && library ? library.details(id) : ({})
    }

    function activateEntry(id) {
        select(id)
        if (compact)
            showCompactPane(1)
        else
            entryList.forceActiveFocus()
    }

    function reveal(item) {
        if (!item || !inspector.visible)
            return
        var y = item.mapToItem(inspector.contentItem, 0, 0).y
        if (y < inspector.contentY)
            inspector.contentY = Math.max(0, y)
        else if (y + item.height > inspector.contentY + inspector.height)
            inspector.contentY = Math.min(inspector.contentHeight - inspector.height,
                                          y + item.height - inspector.height)
    }

    function showNotice(text, tone) {
        noticeText = text
        noticeTone = tone || "danger"
    }

    function clearNotice() {
        noticeText = ""
    }

    // Actions. Failures arrive through operationFailed and friends, so a false return is not reported twice.
    function rescan() {
        clearNotice()
        if (library)
            library.rescan()
    }

    function runPrimaryAction() {
        clearNotice()
        if (!library || !hasEntry)
            return
        switch (primaryAction) {
        case "review":
        case "review_changes":
            reviewDialog.openFor(selectedId)
            break
        case "rescan":
            library.rescan()
            break
        case "enable":
            library.setEnabled(selectedId, true)
            break
        case "disable":
            library.setEnabled(selectedId, false)
            break
        }
    }

    function revokeConfirmation() {
        clearNotice()
        if (library && hasEntry)
            library.revokeConfirmation(selectedId)
    }

    function resetFaults(skillName) {
        clearNotice()
        if (library && hasEntry)
            library.resetFaults(selectedId, skillName)
    }

    function copyDiagnostics(skillName) {
        clearNotice()
        if (library && hasEntry && library.copyDiagnostics(selectedId, skillName))
            showNotice(qsTranslate("AuthorContentScene", "Diagnostics copied."), "info")
    }

    // The library may open a file manager; let the click handler return first.
    function openFolder(id) {
        clearNotice()
        var lib = library
        if (lib)
            Qt.callLater(function() { lib.openSourceFolder(id) })
    }

    function startStandaloneTest() {
        clearNotice()
        var lib = library
        if (lib && canStart)
            Qt.callLater(function() { lib.startStandaloneTest() })
    }

    // Labels. Each string is a literal so lupdate can collect it.
    function stateLabel(state) {
        switch (state) {
        case "unconfirmed": return qsTranslate("AuthorContentScene", "Needs review")
        case "changed": return qsTranslate("AuthorContentScene", "Changed: review again")
        case "enabled": return qsTranslate("AuthorContentScene", "Enabled")
        case "disabled": return qsTranslate("AuthorContentScene", "Disabled")
        case "load_error": return qsTranslate("AuthorContentScene", "Load failed")
        case "runtime_faulted": return qsTranslate("AuthorContentScene", "Skill faulted")
        default: return state || ""
        }
    }

    // The leading mark keeps states distinguishable without colour (grayscale visual mode).
    function stateBadge(state) {
        var mark = state === "enabled" ? "✓ "
                 : state === "unconfirmed" || state === "changed" ? "! "
                 : state === "load_error" || state === "runtime_faulted" ? "× " : ""
        return mark + stateLabel(state)
    }

    function stateTone(state) {
        switch (state) {
        case "enabled": return HomeTheme.cardBadgePositive
        case "unconfirmed":
        case "changed": return HomeTheme.authorBadgeWarning
        case "load_error":
        case "runtime_faulted": return HomeTheme.authorBadgeDanger
        default: return HomeTheme.cardBadgeNeutral
        }
    }

    function groupLabel(group) {
        switch (group) {
        case "attention": return qsTranslate("AuthorContentScene", "Needs attention")
        case "enabled": return qsTranslate("AuthorContentScene", "Enabled")
        default: return qsTranslate("AuthorContentScene", "Disabled")
        }
    }

    function riskLabel(level) {
        switch (level) {
        case "high": return qsTranslate("AuthorContentScene", "High risk")
        case "medium": return qsTranslate("AuthorContentScene", "Medium risk")
        default: return qsTranslate("AuthorContentScene", "Low risk")
        }
    }

    function riskTone(level) {
        return level === "high" ? HomeTheme.authorBadgeDanger
             : level === "medium" ? HomeTheme.authorBadgeWarning : HomeTheme.cardBadgeInfo
    }

    function capabilityLabel(key) {
        switch (key) {
        case "skills": return qsTranslate("AuthorContentScene", "Defines skills")
        case "generals": return qsTranslate("AuthorContentScene", "Adds generals")
        case "cards": return qsTranslate("AuthorContentScene", "Adds cards")
        case "ai": return qsTranslate("AuthorContentScene", "Includes AI scripts")
        case "os_exec": return qsTranslate("AuthorContentScene", "Runs system commands")
        case "io_file": return qsTranslate("AuthorContentScene", "Reads or writes files")
        case "network": return qsTranslate("AuthorContentScene", "Network access")
        case "load_dynamic": return qsTranslate("AuthorContentScene", "Loads code dynamically")
        case "require_external": return qsTranslate("AuthorContentScene", "Requires outside modules")
        case "debug_lib": return qsTranslate("AuthorContentScene", "Uses the debug library")
        case "native_escape": return qsTranslate("AuthorContentScene", "Calls restricted native engine interfaces")
        default: return qsTranslate("AuthorContentScene", "Other capability: %1").arg(key || "")
        }
    }

    function capabilityText(capability) {
        var label = capabilityLabel(capability.key)
        return capability.blocked === true
                ? qsTranslate("AuthorContentScene", "%1 (blocked by guardrail)").arg(label) : label
    }

    function capabilityTone(level) {
        return level === "danger" ? HomeTheme.authorBadgeDanger
             : level === "warning" ? HomeTheme.authorBadgeWarning : HomeTheme.cardBadgeInfo
    }

    function sessionReasonLabel(code) {
        switch (code) {
        case "remote_server": return qsTranslate("AuthorContentScene", "Connected to a remote server")
        case "non_loopback_bind": return qsTranslate("AuthorContentScene", "Server bound to a non-loopback address")
        case "unknown_endpoint": return qsTranslate("AuthorContentScene", "Server address could not be identified")
        case "unsupported_host": return qsTranslate("AuthorContentScene", "Host address is not supported")
        case "unpaired_loopback": return qsTranslate("AuthorContentScene", "Loopback connection is not paired with this game")
        case "unsupported_transport": return qsTranslate("AuthorContentScene", "Connection type is not supported")
        case "":
        case undefined: return qsTranslate("AuthorContentScene", "Session not verified")
        default: return qsTranslate("AuthorContentScene", "Unknown reason (%1)").arg(code)
        }
    }

    function blockText() {
        return qsTranslate("AuthorContentScene", "Author content is blocked: this session is not standalone or loopback (%1). Packages stay off until you return to a standalone game.")
               .arg(sessionReasonLabel(session.reasonCode))
    }

    function phaseText() {
        switch (phase) {
        case "preparing": return qsTranslate("AuthorContentScene", "Author content is locked while a standalone game is starting. Changes are available again when it ends.")
        case "stopping": return qsTranslate("AuthorContentScene", "Author content is locked while a standalone game is stopping. Changes are available again when it ends.")
        default: return qsTranslate("AuthorContentScene", "Author content is locked while a standalone game is running. Changes are available again when it ends.")
        }
    }

    // Why changes are refused right now; the review dialog shows it too.
    function lockText() {
        if (!library)
            return ""
        return !sessionAllowed ? blockText() : sessionLocked ? phaseText() : ""
    }

    function reasonMessage(code) {
        switch (code) {
        case "fingerprint_mismatch": return qsTranslate("AuthorContentScene", "The file changed after it was reviewed. Review it again.")
        case "blocked": return qsTranslate("AuthorContentScene", "Author content is blocked in this session.")
        case "missing": return qsTranslate("AuthorContentScene", "The package file is missing. Rescan and try again.")
        case "load_error": return qsTranslate("AuthorContentScene", "The package failed to load and cannot be confirmed.")
        case "session_active": return qsTranslate("AuthorContentScene", "A game is in progress. Try again after it ends.")
        case "storage_error": return qsTranslate("AuthorContentScene", "Cannot save the author content records.")
        case "busy": return qsTranslate("AuthorContentScene", "Another game is already running.")
        case "no_enabled_entries": return qsTranslate("AuthorContentScene", "Enable at least one confirmed package first.")
        case "load_failed": return qsTranslate("AuthorContentScene", "An enabled package failed to load.")
        case "launch_failed": return qsTranslate("AuthorContentScene", "The local game could not be started.")
        case "unconfirmed": return qsTranslate("AuthorContentScene", "Review and confirm this package first.")
        case "clipboard_unavailable": return qsTranslate("AuthorContentScene", "The clipboard is unavailable.")
        case "open_failed": return qsTranslate("AuthorContentScene", "Cannot open the folder.")
        default: return qsTranslate("AuthorContentScene", "Unknown reason (%1)").arg(code || "")
        }
    }

    function activationText(e) {
        switch (e.state) {
        case "unconfirmed":
            return qsTranslate("AuthorContentScene", "This package has never been confirmed. It stays off until you review it.")
        case "changed":
            if (e.reconfirmReason === "capabilities_changed")
                return qsTranslate("AuthorContentScene", "The detected capabilities changed after you confirmed it. It stays off until you review it again.")
            if (e.reconfirmReason === "policy_changed")
                return qsTranslate("AuthorContentScene", "The safety policy changed after you confirmed it. It stays off until you review it again.")
            return qsTranslate("AuthorContentScene", "The file changed after you confirmed it. It stays off until you review it again.")
        case "enabled":
            return qsTranslate("AuthorContentScene", "Confirmed and enabled. It loads in your next standalone game.")
        case "runtime_faulted":
            return qsTranslate("AuthorContentScene", "Enabled, but some skills were turned off after errors. See Runtime faults below.")
        case "load_error":
            return qsTranslate("AuthorContentScene", "This package failed to load and cannot be enabled.")
        default:
            return qsTranslate("AuthorContentScene", "Confirmed but disabled.")
        }
    }

    function primaryActionText(action) {
        switch (action) {
        case "review": return qsTranslate("AuthorContentScene", "Review and enable...")
        case "review_changes": return qsTranslate("AuthorContentScene", "Review changes...")
        case "rescan": return qsTranslate("AuthorContentScene", "Rescan")
        case "disable": return qsTranslate("AuthorContentScene", "Disable")
        default: return qsTranslate("AuthorContentScene", "Enable")
        }
    }

    function protectionLines() {
        return [
            qsTranslate("AuthorContentScene", "Runs only in standalone or loopback games; remote and public servers are blocked."),
            qsTranslate("AuthorContentScene", "Unrelated system and file access is blocked for author Lua. Calls such as os.execute, io.open and loadlib fail safely instead of running."),
            qsTranslate("AuthorContentScene", "If one author skill throws an error during a game, only that skill is turned off and the game continues."),
            qsTranslate("AuthorContentScene", "While author content is enabled, games record no cross-game growth: nothing accumulates, binds, or is saved to Character Growth.")
        ]
    }

    // Groups of four hex digits read more reliably when comparing against a published fingerprint.
    function groupFingerprint(hex) {
        return String(hex || "").replace(/(.{4})/g, "$1 ").trim()
    }

    Connections {
        target: root.library
        ignoreUnknownSignals: true
        // A finished scan may have rehashed the selected file without reordering the list.
        function onScanFinished(ok, error) {
            if (root.selectedId !== "")
                root.entry = root.library.details(root.selectedId)
        }
        function onEntryChanged(id) {
            if (id === root.selectedId)
                root.entry = root.library.details(id)
            reviewDialog.entryUpdated(id)
        }
        function onSkillFaulted(id, skillName, message) {
            if (id === root.selectedId)
                root.entry = root.library.details(id)
        }
        function onConfirmationRejected(id, reasonCode) {
            if (reviewDialog.opened && reviewDialog.entryId === id)
                reviewDialog.reject(reasonCode)
            else
                root.showNotice(qsTranslate("AuthorContentScene", "Confirmation refused: %1")
                                .arg(root.reasonMessage(reasonCode)), "danger")
        }
        function onStandaloneLaunchFailed(reasonCode, detail) {
            var text = qsTranslate("AuthorContentScene", "Cannot start the standalone test: %1")
                       .arg(root.reasonMessage(reasonCode))
            if (detail)
                text += "\n" + qsTranslate("AuthorContentScene", "Details: %1").arg(detail)
            root.showNotice(text, "danger")
        }
        function onOperationFailed(id, operation, reasonCode) {
            root.showNotice(qsTranslate("AuthorContentScene", "Operation failed: %1")
                            .arg(root.reasonMessage(reasonCode)), "danger")
        }
    }

    component ActionButton: CardActionButton { compact: root.compact }

    component FilterButton: BAToolButton {
        id: filterButton
        property string key: ""
        implicitHeight: root.compact ? HomeTheme.compactTouch : HomeTheme.cardControlHeight
        opacity: root.filter === key ? 1 : 0.65
        Accessible.role: Accessible.RadioButton
        Accessible.checked: root.filter === key
        onClicked: root.filter = filterButton.key
    }

    component InspectorButton: BAToolButton {
        id: inspectorButton
        implicitHeight: root.compact ? HomeTheme.compactTouch : HomeTheme.cardControlHeight
        opacity: enabled ? 1 : 0.5
        onActiveFocusChanged: if (activeFocus) root.reveal(inspectorButton)
    }

    component BodyText: Text {
        Layout.fillWidth: true
        visible: text !== ""
        color: HomeTheme.cardTextSecondary
        font.pixelSize: HomeTheme.cardBodyFontSize
        wrapMode: Text.Wrap
    }

    component CodeText: TextEdit {
        Layout.fillWidth: true
        readOnly: true
        selectByMouse: true
        wrapMode: TextEdit.WrapAnywhere
        color: HomeTheme.cardTextSecondary
        font.family: root.monoFamily
        font.pixelSize: HomeTheme.authorCodeFontSize
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: root.compact ? 0 : HomeTheme.cardPageHMargin
        anchors.rightMargin: root.compact ? 0 : HomeTheme.cardPageHMargin
        anchors.topMargin: root.compact ? 0 : HomeTheme.cardPageTopMargin
        anchors.bottomMargin: HomeTheme.cardPageBottomMargin
        spacing: root.compact ? HomeTheme.compactGap : HomeTheme.cardPanelGap

        // Safety header: the page title, the two standing restrictions and the standalone entry.
        BASlantedPanel {
            Layout.fillWidth: true
            Layout.preferredHeight: root.compact ? headerGrid.implicitHeight + HomeTheme.compactMargin * 2
                                                 : Math.max(HomeTheme.cardHeaderHeight,
                                                            headerGrid.implicitHeight + HomeTheme.cardPanelContentPadding * 2)
            slant: -0.05
            cornerRadius: HomeTheme.cardPanelRadius
            shadowBlur: 0
            shadowOffset: 0
            topColor: HomeTheme.cardPanelTop
            bottomColor: HomeTheme.cardPanelBottom
            borderColor: HomeTheme.cardPanelBorder
            shadowColor: HomeTheme.baDockShadow
            accentVisible: true
            accentColor: HomeTheme.cardAccent

            GridLayout {
                id: headerGrid
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: root.compact ? HomeTheme.compactMargin : HomeTheme.cardHeaderPadding
                anchors.rightMargin: root.compact ? HomeTheme.compactMargin : HomeTheme.cardHeaderPadding
                columns: root.compact ? 3 : 5
                columnSpacing: root.compact ? HomeTheme.compactGap : HomeTheme.cardPanelGap
                rowSpacing: HomeTheme.compactGap

                BAToolButton {
                    id: backButton
                    visible: !root.compact
                    Layout.preferredWidth: HomeTheme.cardHeaderButtonWidth
                    Layout.preferredHeight: HomeTheme.cardActionButtonExtent
                    text: homeController.qtTranslate("CardScene", "Back")
                    onClicked: homeController.openHome()
                }

                ColumnLayout {
                    Layout.columnSpan: root.compact ? 3 : 1
                    Layout.fillWidth: true
                    spacing: HomeTheme.cardHeaderTitleGap
                    Text {
                        Layout.fillWidth: true
                        text: qsTranslate("HomeScene", "Author Content")
                        color: HomeTheme.cardTextPrimary
                        font.pixelSize: root.compact ? HomeTheme.cardSectionTitleFontSize : HomeTheme.cardTitleFontSize
                        font.bold: true
                        elide: Text.ElideRight
                    }
                    Text {
                        Layout.fillWidth: true
                        text: qsTranslate("AuthorContentScene", "Local author Lua packages. %1 built-in extensions skipped.")
                              .arg(root.summary.builtinCount || 0)
                        color: HomeTheme.cardTextSecondary
                        font.pixelSize: HomeTheme.cardCaptionFontSize
                        wrapMode: Text.Wrap
                    }
                }

                Flow {
                    id: badgeFlow
                    Layout.columnSpan: root.compact ? 3 : 1
                    Layout.fillWidth: root.compact
                    Layout.preferredWidth: root.compact ? -1
                                         : loopbackBadge.implicitWidth + growthBadge.implicitWidth + spacing
                                           + (scanBadge.visible ? scanBadge.implicitWidth + spacing : 0)
                    spacing: HomeTheme.cardTileTextGap

                    CardBadge {
                        id: loopbackBadge
                        text: qsTranslate("AuthorContentScene", "Standalone / loopback only")
                        tone: HomeTheme.cardBadgeInfo
                    }
                    CardBadge {
                        id: growthBadge
                        text: qsTranslate("AuthorContentScene", "Growth not recorded")
                        tone: HomeTheme.cardBadgePositive
                    }
                    CardBadge {
                        id: scanBadge
                        visible: root.scanning
                        text: qsTranslate("AuthorContentScene", "Scanning...")
                        tone: HomeTheme.cardBadgeNeutral
                    }
                }

                ActionButton {
                    id: rescanButton
                    enabled: root.library !== null && !root.scanning
                    text: qsTranslate("AuthorContentScene", "Rescan")
                    onClicked: root.rescan()
                }

                HomeMainButton {
                    id: standaloneButton
                    Layout.columnSpan: root.compact ? 2 : 1
                    Layout.fillWidth: root.compact
                    Layout.preferredWidth: root.compact ? -1 : HomeTheme.settingsFooterButtonWidth * 1.5
                    Layout.preferredHeight: root.compact ? HomeTheme.compactTouch : HomeTheme.cardActionButtonExtent
                    compact: true
                    primary: true
                    enabled: root.canStart
                    opacity: enabled ? 1 : 0.5
                    text: qsTranslate("AuthorContentScene", "Start standalone test")
                    iconSource: "qrc:/QSanguosha/Home/icons/quick-join.svg"
                    Accessible.description: root.canStart ? text
                                            : root.lockText() !== "" ? root.lockText()
                                            : root.reasonMessage("no_enabled_entries")
                    onClicked: launchDialog.open()
                }
            }
        }

        AuthorNoticeBanner {
            visible: root.library !== null && !root.sessionAllowed
            tone: "danger"
            text: root.blockText()
        }
        AuthorNoticeBanner {
            visible: root.library !== null && root.sessionAllowed && root.sessionLocked
            tone: "warning"
            text: root.phaseText()
        }
        AuthorNoticeBanner {
            visible: root.lastScanError !== ""
            tone: "danger"
            text: qsTranslate("AuthorContentScene", "Scan failed: %1").arg(root.lastScanError)
        }
        AuthorNoticeBanner {
            visible: root.noticeText !== ""
            tone: root.noticeTone
            text: root.noticeText
        }
        AuthorNoticeBanner {
            visible: root.changedCount > 0
            tone: "warning"
            text: qsTranslate("AuthorContentScene", "%1 packages changed since you last confirmed them. Review them again before they can run.")
                  .arg(root.changedCount)
        }
        AuthorNoticeBanner {
            visible: root.enabledCount > 0
            tone: "info"
            title: qsTranslate("AuthorContentScene", "Growth not recorded")
            text: qsTranslate("AuthorContentScene", "While author content is enabled, games record no cross-game growth: nothing accumulates, binds, or is saved to Character Growth.")
        }

        CatalogPaneBar {
            id: compactBar
            Layout.fillWidth: true
            visible: root.compact
            currentIndex: root.compactPane
            itemCount: root.shownEntries.length
            detailsEnabled: root.hasEntry
            filterButton.visible: false
            onActivated: function(index) { root.showCompactPane(index) }
        }

        GridLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            columns: root.compact ? 1 : 2
            columnSpacing: HomeTheme.cardPanelGap
            rowSpacing: HomeTheme.compactGap

            // Package list.
            BASlantedPanel {
                visible: !root.compact || root.compactPane === 0
                Layout.fillWidth: root.compact
                Layout.fillHeight: true
                Layout.preferredWidth: root.compact ? -1 : Math.round(root.width * HomeTheme.authorListShare)
                slant: 0
                cornerRadius: HomeTheme.cardPanelRadius
                shadowBlur: 0
                shadowOffset: 0
                topColor: HomeTheme.cardPanelTop
                bottomColor: HomeTheme.cardPanelBottom
                borderColor: HomeTheme.cardPanelBorder
                shadowColor: HomeTheme.baDockShadow

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: root.compact ? HomeTheme.compactGap : HomeTheme.cardGridGap
                    spacing: HomeTheme.cardTileTextGap

                    Flow {
                        Layout.fillWidth: true
                        spacing: HomeTheme.compactGap
                        FilterButton {
                            key: "all"
                            text: qsTranslate("AuthorContentScene", "All (%1)").arg(root.entries.length)
                        }
                        FilterButton {
                            key: "review"
                            text: qsTranslate("AuthorContentScene", "Needs review (%1)")
                                  .arg(root.filterEntries(root.entries, "review").length)
                        }
                        FilterButton {
                            key: "enabled"
                            text: qsTranslate("AuthorContentScene", "Enabled (%1)").arg(root.enabledCount)
                        }
                        FilterButton {
                            key: "problems"
                            text: qsTranslate("AuthorContentScene", "Problems (%1)")
                                  .arg(root.filterEntries(root.entries, "problems").length)
                        }
                    }

                    ListView {
                        id: entryList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: HomeTheme.cardTileTextGap
                        activeFocusOnTab: true
                        keyNavigationEnabled: true
                        boundsBehavior: Flickable.StopAtBounds
                        highlightMoveDuration: 0
                        Accessible.role: Accessible.List
                        Accessible.name: qsTranslate("AuthorContentScene", "Author content packages")
                        ScrollBar.vertical: HomeScrollBar { }
                        KeyNavigation.right: root.compact ? null : root.inspectorFirst
                        Keys.onReturnPressed: root.compact ? root.showCompactPane(1) : root.inspectorFirst.forceActiveFocus()
                        Keys.onEnterPressed: root.compact ? root.showCompactPane(1) : root.inspectorFirst.forceActiveFocus()
                        onCurrentIndexChanged: {
                            if (!root.syncing && currentIndex >= 0 && currentIndex < root.shownEntries.length
                                    && root.shownEntries[currentIndex].id !== root.selectedId)
                                root.select(root.shownEntries[currentIndex].id)
                        }

                        delegate: AuthorEntryDelegate {
                            page: root
                            showGroupHeader: index === 0
                                             || (entryList.model[index - 1] !== undefined
                                                 && entryList.model[index - 1].group !== modelData.group)
                        }
                    }

                    // Empty and scanning states.
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: entryList.count === 0
                        spacing: HomeTheme.cardDetailMetaGap

                        Text {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            text: root.scanning ? qsTranslate("AuthorContentScene", "Scanning...")
                                : root.entries.length === 0 ? qsTranslate("AuthorContentScene", "No author content found.")
                                : qsTranslate("AuthorContentScene", "No packages match this filter.")
                            color: HomeTheme.cardTextMuted
                            font.pixelSize: HomeTheme.cardEmptyFontSize
                            wrapMode: Text.Wrap
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: !root.scanning && root.entries.length === 0
                            horizontalAlignment: Text.AlignHCenter
                            text: qsTranslate("AuthorContentScene", "Put author .lua packages in %1, then choose Rescan.")
                                  .arg(root.library && root.library.extensionsRoot ? root.library.extensionsRoot : "")
                            color: HomeTheme.cardTextMuted
                            font.pixelSize: HomeTheme.cardBodyFontSize
                            wrapMode: Text.WrapAnywhere
                        }
                        ActionButton {
                            id: emptyFolderButton
                            Layout.alignment: Qt.AlignHCenter
                            visible: !root.scanning && root.entries.length === 0
                            enabled: root.library !== null
                            text: qsTranslate("AuthorContentScene", "Open author content folder")
                            onClicked: root.openFolder("")
                        }
                    }
                }
            }

            // Inspector.
            BASlantedPanel {
                visible: !root.compact || root.compactPane === 1
                Layout.fillWidth: true
                Layout.fillHeight: true
                slant: 0
                cornerRadius: HomeTheme.cardPanelRadius
                shadowBlur: 0
                shadowOffset: 0
                topColor: HomeTheme.cardPanelTop
                bottomColor: HomeTheme.cardPanelBottom
                borderColor: HomeTheme.cardPanelBorder
                shadowColor: HomeTheme.baDockShadow

                Text {
                    anchors.centerIn: parent
                    width: parent.width - HomeTheme.cardPanelContentPadding * 2
                    visible: !root.hasEntry
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTranslate("AuthorContentScene", "Select a package to view its source, fingerprint and capabilities.")
                    color: HomeTheme.cardTextMuted
                    font.pixelSize: HomeTheme.cardEmptyFontSize
                    wrapMode: Text.Wrap
                }

                Flickable {
                    id: inspector
                    anchors.fill: parent
                    anchors.margins: root.compact ? HomeTheme.compactMargin : HomeTheme.cardPanelContentPadding
                    visible: root.hasEntry
                    contentWidth: width
                    contentHeight: detail.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: HomeScrollBar { }

                    ColumnLayout {
                        id: detail
                        width: inspector.width - HomeTheme.cardGridGap
                        spacing: HomeTheme.cardDetailMetaGap

                        Text {
                            Layout.fillWidth: true
                            text: root.entry.displayName || ""
                            color: HomeTheme.cardTextPrimary
                            font.pixelSize: HomeTheme.cardDetailNameFontSize
                            font.bold: true
                            wrapMode: Text.Wrap
                        }

                        Flow {
                            Layout.fillWidth: true
                            spacing: HomeTheme.cardTileTextGap
                            CardBadge {
                                text: root.stateBadge(root.entry.state)
                                tone: root.stateTone(root.entry.state)
                            }
                            CardBadge {
                                visible: !!root.entry.riskLevel
                                text: root.riskLabel(root.entry.riskLevel)
                                tone: root.riskTone(root.entry.riskLevel)
                            }
                            CardBadge {
                                visible: root.entry.activeInSession === true
                                text: qsTranslate("AuthorContentScene", "Loaded in current game")
                                tone: HomeTheme.cardBadgeInfo
                            }
                        }

                        CardSectionTitle { text: qsTranslate("AuthorContentScene", "Source") }
                        CodeText { text: root.entry.absolutePath || "" }
                        BodyText {
                            text: qsTranslate("AuthorContentScene", "Size: %1").arg(root.entry.sizeText || "")
                            color: HomeTheme.cardTextMuted
                        }
                        BodyText {
                            text: qsTranslate("AuthorContentScene", "Modified: %1").arg(root.entry.modifiedAtText || "")
                            color: HomeTheme.cardTextMuted
                        }

                        CardSectionTitle { text: qsTranslate("AuthorContentScene", "SHA-256 fingerprint") }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: HomeTheme.cardPanelGap
                            Text {
                                Layout.fillWidth: true
                                text: root.entry.sha256Short || ""
                                color: HomeTheme.cardTextPrimary
                                font.family: root.monoFamily
                                font.pixelSize: HomeTheme.cardDetailTypeFontSize
                                elide: Text.ElideRight
                            }
                            InspectorButton {
                                id: fingerprintButton
                                text: root.fingerprintExpanded ? qsTranslate("AuthorContentScene", "Hide full fingerprint")
                                                               : qsTranslate("AuthorContentScene", "Show full fingerprint")
                                KeyNavigation.left: root.compact ? null : entryList
                                onClicked: root.fingerprintExpanded = !root.fingerprintExpanded
                            }
                        }
                        Rectangle {
                            Layout.fillWidth: true
                            visible: root.fingerprintExpanded
                            implicitHeight: fullFingerprint.implicitHeight + HomeTheme.cardControlHPadding * 2
                            radius: HomeTheme.cardControlRadius
                            color: HomeTheme.authorCodeFill
                            border.width: HomeTheme.cardBorderWidth
                            border.color: HomeTheme.cardTileBorder
                            TextEdit {
                                id: fullFingerprint
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.margins: HomeTheme.cardControlHPadding
                                readOnly: true
                                selectByMouse: true
                                wrapMode: TextEdit.Wrap
                                text: root.groupFingerprint(root.entry.sha256)
                                color: HomeTheme.authorCodeText
                                font.family: root.monoFamily
                                font.pixelSize: HomeTheme.authorCodeFontSize
                            }
                        }
                        BodyText {
                            visible: root.entry.state === "changed" && !!root.entry.confirmedSha256
                            text: qsTranslate("AuthorContentScene", "Confirmed fingerprint: %1")
                                  .arg(String(root.entry.confirmedSha256 || "").slice(0, 12))
                            color: HomeTheme.cardWarning
                            font.family: root.monoFamily
                        }
                        BodyText {
                            visible: root.entry.state === "changed" && !!root.entry.confirmedSha256
                            text: qsTranslate("AuthorContentScene", "Current fingerprint: %1").arg(root.entry.sha256Short || "")
                            color: HomeTheme.cardWarning
                            font.family: root.monoFamily
                        }

                        CardSectionTitle { text: qsTranslate("AuthorContentScene", "Capabilities and risks") }
                        Flow {
                            Layout.fillWidth: true
                            spacing: HomeTheme.cardTileTextGap
                            Repeater {
                                model: root.entry.capabilities || []
                                CardBadge {
                                    required property var modelData
                                    text: root.capabilityText(modelData)
                                    tone: root.capabilityTone(modelData.level)
                                }
                            }
                        }
                        Repeater {
                            model: root.entry.capabilities || []
                            BodyText {
                                required property var modelData
                                visible: !!modelData.evidence
                                text: qsTranslate("AuthorContentScene", "Evidence: %1").arg(modelData.evidence || "")
                                color: HomeTheme.cardTextMuted
                                font.family: root.monoFamily
                                font.pixelSize: HomeTheme.authorCodeFontSize
                                wrapMode: Text.WrapAnywhere
                            }
                        }
                        BodyText {
                            visible: (root.entry.capabilities || []).length === 0
                            text: qsTranslate("AuthorContentScene", "No capabilities detected.")
                            color: HomeTheme.cardTextMuted
                        }
                        AuthorNoticeBanner {
                            tone: "info"
                            title: qsTranslate("AuthorContentScene", "Guardrails in effect")
                            text: qsTranslate("AuthorContentScene", "Unrelated system and file access is blocked for author Lua. Calls such as os.execute, io.open and loadlib fail safely instead of running.")
                                  + "\n"
                                  + qsTranslate("AuthorContentScene", "If one author skill throws an error during a game, only that skill is turned off and the game continues.")
                        }

                        CardSectionTitle {
                            visible: (root.entry.warnings || []).length > 0
                            text: qsTranslate("AuthorContentScene", "Scan warnings")
                            color: HomeTheme.cardWarning
                        }
                        Repeater {
                            model: root.entry.warnings || []
                            BodyText {
                                required property var modelData
                                text: String(modelData)
                                color: HomeTheme.cardWarning
                                font.family: root.monoFamily
                                font.pixelSize: HomeTheme.authorCodeFontSize
                                wrapMode: Text.WrapAnywhere
                            }
                        }

                        CardSectionTitle {
                            visible: !!(root.entry.loadError && root.entry.loadError.message)
                            text: qsTranslate("AuthorContentScene", "Load error")
                            color: HomeTheme.cardDanger
                        }
                        BodyText {
                            visible: !!(root.entry.loadError && root.entry.loadError.message)
                            text: !root.entry.loadError || !root.entry.loadError.message ? ""
                                  : root.entry.loadError.line > 0
                                    ? qsTranslate("AuthorContentScene", "Line %1: %2")
                                      .arg(root.entry.loadError.line).arg(root.entry.loadError.message)
                                    : root.entry.loadError.message
                            color: HomeTheme.cardDanger
                            font.family: root.monoFamily
                            font.pixelSize: HomeTheme.authorCodeFontSize
                            wrapMode: Text.WrapAnywhere
                        }
                        BodyText {
                            visible: !!(root.entry.loadError && root.entry.loadError.message && root.entry.loadError.code)
                            text: root.entry.loadError && root.entry.loadError.code ? String(root.entry.loadError.code) : ""
                            color: HomeTheme.cardTextMuted
                            font.family: root.monoFamily
                            font.pixelSize: HomeTheme.authorCodeFontSize
                        }

                        CardSectionTitle { text: qsTranslate("AuthorContentScene", "Activation") }
                        BodyText {
                            text: root.hasEntry ? root.activationText(root.entry) : ""
                            color: HomeTheme.cardTextPrimary
                        }
                        BodyText {
                            text: root.entry.reasonCode ? root.reasonMessage(root.entry.reasonCode) : ""
                            color: HomeTheme.cardWarning
                        }

                        CardSectionTitle { text: qsTranslate("AuthorContentScene", "Skills") }
                        Repeater {
                            model: root.entry.skills || []
                            RowLayout {
                                id: skillRow
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: HomeTheme.cardTileTextGap
                                Text {
                                    Layout.fillWidth: true
                                    text: skillRow.modelData.displayName && skillRow.modelData.displayName !== skillRow.modelData.name
                                          ? qsTranslate("AuthorContentScene", "%1 (%2)")
                                            .arg(skillRow.modelData.displayName).arg(skillRow.modelData.name)
                                          : skillRow.modelData.name
                                    color: HomeTheme.cardTextPrimary
                                    font.pixelSize: HomeTheme.cardBodyFontSize
                                    wrapMode: Text.Wrap
                                }
                                CardBadge {
                                    text: skillRow.modelData.state === "faulted"
                                          ? "× " + qsTranslate("AuthorContentScene", "Turned off after an error")
                                          : "✓ " + qsTranslate("AuthorContentScene", "Working")
                                    tone: skillRow.modelData.state === "faulted" ? HomeTheme.authorBadgeDanger
                                                                                 : HomeTheme.cardBadgePositive
                                }
                            }
                        }
                        BodyText {
                            visible: (root.entry.skills || []).length === 0
                            text: qsTranslate("AuthorContentScene", "No skills detected.")
                            color: HomeTheme.cardTextMuted
                        }

                        AuthorFaultPanel {
                            id: faultPanel
                            page: root
                            entry: root.entry
                        }
                    }
                }
            }
        }

        // Actions for the selected package. The folder button stays enabled, so it closes the focus chain.
        GridLayout {
            visible: !root.compact || root.compactPane === 1
            Layout.fillWidth: true
            columns: root.compact ? 2 : 5
            columnSpacing: root.compact ? HomeTheme.compactGap : HomeTheme.cardPanelGap
            rowSpacing: HomeTheme.compactGap

            HomeMainButton {
                id: primaryActionButton
                Layout.columnSpan: root.compact ? 2 : 1
                Layout.fillWidth: root.compact
                Layout.preferredWidth: root.compact ? -1 : HomeTheme.settingsFooterButtonWidth * 1.3
                implicitHeight: HomeTheme.settingsFooterButtonHeight
                compact: true
                primary: true
                enabled: root.hasEntry && (root.primaryAction === "rescan"
                                           ? root.library !== null && !root.scanning : root.canChange)
                opacity: enabled ? 1 : 0.5
                text: root.hasEntry ? root.primaryActionText(root.primaryAction)
                                    : qsTranslate("AuthorContentScene", "Enable")
                iconSource: "qrc:/QSanguosha/Home/icons/quick-join.svg"
                Accessible.description: enabled ? text : root.lockText()
                onClicked: root.runPrimaryAction()
            }
            ActionButton {
                id: revokeButton
                visible: root.hasEntry && !!root.entry.confirmedSha256
                enabled: root.canChange
                text: qsTranslate("AuthorContentScene", "Revoke confirmation")
                onClicked: root.revokeConfirmation()
            }
            ActionButton {
                id: copyButton
                enabled: root.hasEntry && root.library !== null
                text: qsTranslate("AuthorContentScene", "Copy diagnostics")
                onClicked: root.copyDiagnostics("")
            }
            Item {
                visible: !root.compact
                Layout.fillWidth: true
            }
            ActionButton {
                id: openFolderButton
                Layout.columnSpan: root.compact ? 2 : 1
                enabled: root.library !== null
                text: qsTranslate("AuthorContentScene", "Open author content folder")
                onClicked: root.openFolder(root.selectedId)
            }
        }
    }

    AuthorReviewDialog {
        id: reviewDialog
        page: root
        onFinished: primaryActionButton.enabled ? primaryActionButton.forceActiveFocus()
                                                : openFolderButton.forceActiveFocus()
    }

    Popup {
        id: launchDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent ? parent.width - HomeTheme.compactMargin * 2 : 520, 520)
        modal: true
        focus: true
        padding: HomeTheme.cardPanelContentPadding
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        Overlay.modal: Rectangle { color: HomeTheme.modalScrim }
        onOpened: cancelLaunchButton.forceActiveFocus()
        onClosed: standaloneButton.enabled ? standaloneButton.forceActiveFocus() : rescanButton.forceActiveFocus()
        background: BASlantedPanel {
            slant: -0.03
            cornerRadius: HomeTheme.cardPanelRadius
            topColor: HomeTheme.cardPanelTop
            bottomColor: HomeTheme.cardPanelBottom
            borderColor: HomeTheme.cardPanelBorder
            shadowColor: HomeTheme.baDockShadow
            accentVisible: true
            accentColor: HomeTheme.cardAccent
        }
        contentItem: ColumnLayout {
            spacing: HomeTheme.cardSectionGap
            // A modal confirmation must not let the TV tab shortcuts switch the page underneath it.
            Keys.onShortcutOverride: function(event) {
                if (event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown)
                    event.accepted = true
            }
            Keys.onPressed: function(event) {
                if (event.key === Qt.Key_Backspace) {
                    launchDialog.close()
                    event.accepted = true
                }
            }
            Text {
                Layout.fillWidth: true
                text: qsTranslate("AuthorContentScene", "Start standalone test")
                color: HomeTheme.cardTextPrimary
                font.pixelSize: HomeTheme.cardSectionTitleFontSize
                font.bold: true
                wrapMode: Text.Wrap
            }
            Text {
                Layout.fillWidth: true
                text: qsTranslate("AuthorContentScene", "Starts a local game on 127.0.0.1 with %1 enabled author packages. No other players can join, and no cross-game growth is recorded.")
                      .arg(root.enabledCount)
                color: HomeTheme.cardTextSecondary
                font.pixelSize: HomeTheme.cardBodyFontSize
                wrapMode: Text.Wrap
            }
            AuthorNoticeBanner {
                visible: !root.canStart
                tone: root.sessionLocked ? "warning" : "danger"
                text: root.lockText() !== "" ? root.lockText() : root.reasonMessage("no_enabled_entries")
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: HomeTheme.compactGap
                Item { Layout.fillWidth: true }
                BAToolButton {
                    id: cancelLaunchButton
                    text: qsTranslate("AuthorContentScene", "Cancel")
                    onClicked: launchDialog.close()
                }
                BAToolButton {
                    enabled: root.canStart
                    opacity: enabled ? 1 : 0.5
                    text: qsTranslate("AuthorContentScene", "Start")
                    onClicked: {
                        launchDialog.close()
                        root.startStandaloneTest()
                    }
                }
            }
        }
    }
}
