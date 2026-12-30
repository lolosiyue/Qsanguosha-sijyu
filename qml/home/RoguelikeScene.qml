pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

// Roguelike Expedition — the command tent.
// Visual language: lamp-lit tent cloth, ink-wash hills, hanging war banners for
// generals, paper dispatch orders for routes, sealed scrolls for upgrades,
// bronze-coin campaign track, jade magatama for HP, cinnabar seals for decisions.
// All artwork other than hero portraits is drawn here with Canvas.
// No game state lives in this file: it only reads roguelikeRun.state and calls
// the run's existing commands.
FocusScope {
    id: root

    // ------------------------------------------------------------------
    // Shell contract
    // ------------------------------------------------------------------
    property bool compact: false
    readonly property Item navigationEntry: backBtn
    readonly property Item lastControl: showAbandon ? abandonBtn : (showPrimary ? primaryBtn : backBtn)
    signal navigationEndpointChanged()
    onLastControlChanged: navigationEndpointChanged()
    focus: true
    clip: true

    // ------------------------------------------------------------------
    // Read-only view of the run (never recomputed or re-rolled here)
    // ------------------------------------------------------------------
    readonly property var home: typeof homeController !== "undefined" ? homeController : null
    readonly property var run: typeof roguelikeRun !== "undefined" ? roguelikeRun : null
    readonly property var runState: root.run && root.run.state ? root.run.state : ({})
    readonly property bool available: root.run !== null && root.home !== null && root.home.roguelikeAvailable === true
    readonly property string phase: root.runState.phase !== undefined ? String(root.runState.phase) : "idle"
    readonly property int stage: Math.max(1, Math.min(3, Number(root.runState.stage) || 1))
    readonly property bool modernRun: Number(root.runState.version) >= 2
    readonly property int victories: Number(root.runState.victories) || 0
    readonly property string heroId: root.runState.heroId ? String(root.runState.heroId) : ""
    readonly property string heroName: root.runState.heroName ? String(root.runState.heroName) : ""
    readonly property int hp: Number(root.runState.hp) || 0
    readonly property int maxHp: Number(root.runState.maxHp) || 0
    readonly property int bonusDraw: Number(root.runState.bonusDraw) || 0
    readonly property int openingDraw: Number(root.runState.openingDraw) || 0
    readonly property int bonusArmor: Number(root.runState.bonusArmor) || 0
    readonly property int eliteSupply: Number(root.runState.eliteSupply) || 0
    readonly property var upgrades: (root.modernRun ? root.runState.upgrades : root.runState.skills) || []
    readonly property var activeCombos: root.runState.activeCombos || []
    readonly property var options: root.runState.options ? root.runState.options : []
    readonly property string errorText: root.runState.error ? String(root.runState.error) : ""
    readonly property string seed: root.runState.seed ? String(root.runState.seed) : ""
    readonly property bool pendingVictory: root.runState.pendingVictory === true
    readonly property bool choosingUpgrade: phase === "camp" || phase === "reward"
    readonly property bool choosing: phase === "hero" || phase === "route" || choosingUpgrade
    readonly property bool runActive: choosing || phase === "battle"
    readonly property bool finished: phase === "victory" || phase === "defeat"
    readonly property bool showsStatus: heroName.length > 0 && phase !== "idle" && phase !== "hero"
    readonly property bool showsTrack: runActive || finished
    readonly property bool showPrimary: available && (phase === "idle" || phase === "battle" || finished)
    readonly property bool showAbandon: available && runActive
    readonly property bool showSeed: seed.length > 0
    readonly property bool stackStatus: compact || choosingUpgrade
    readonly property bool highContrast: root.home !== null && root.home.visualMode === "highcontrast"
    readonly property real pad: compact ? (HomeTheme.compactMargin || 12) : 28

    // ------------------------------------------------------------------
    // Palette: lamp-lit tent, lacquer, ink, paper, cinnabar, jade, bronze
    // ------------------------------------------------------------------
    readonly property color cLacquer: highContrast ? "#0a0807" : "#1d1410"
    readonly property color cCloth: highContrast ? "#0b0908" : "#1b1512"
    readonly property color cIvory: highContrast ? "#ffffff" : "#f0e5cc"
    readonly property color cIvoryDim: highContrast ? "#f2ead9" : "#c9ba9a"
    readonly property color cOchre: highContrast ? "#ffd27a" : "#c39a55"
    readonly property color cCinnabar: highContrast ? "#ff5a3c" : "#b3382a"
    readonly property color cCinnabarText: highContrast ? "#ff9a80" : "#e2735d"
    readonly property color cPaper: highContrast ? "#f7f0e0" : "#e1d1ad"
    readonly property color cPaperInk: highContrast ? "#000000" : "#1b140e"
    readonly property color cPaperInkSoft: highContrast ? "#1b140e" : "#46372a"
    readonly property color cFocus: highContrast ? "#ffff66" : "#f3d27a"
    readonly property color cBronze: highContrast ? "#e0b060" : "#a9824a"

    readonly property int fsBody: compact ? 14 : 15
    readonly property int fsSmall: 13
    readonly property string displayFont: {
        // Brush / Song faces that ship with the OS. Nothing is downloaded.
        var wanted = ["Kaiti TC", "Kaiti SC", "STKaiti", "KaiTi", "DFKai-SB", "BiauKai",
                      "AR PL UKai TW", "AR PL UKai CN", "Noto Serif CJK TC", "Noto Serif CJK SC",
                      "Source Han Serif TC", "Source Han Serif SC", "Songti TC", "Songti SC",
                      "PMingLiU", "SimSun", "Noto Serif", "Georgia"]
        var have = Qt.fontFamilies()
        for (var i = 0; i < wanted.length; ++i)
            if (have.indexOf(wanted[i]) >= 0)
                return wanted[i]
        return Application.font.family
    }

    function familyColor(family) {
        switch (family) {
        case "assault": return root.highContrast ? "#ff8a70" : "#d9654f"
        case "strategy": return root.highContrast ? "#9fd0ff" : "#7fa6c9"
        case "guard": return root.highContrast ? "#a8f0a0" : "#8db883"
        default: return root.cOchre
        }
    }
    function familyInk(family) {
        switch (family) {
        case "assault": return root.highContrast ? "#7a0f00" : "#8e2a1e"
        case "strategy": return root.highContrast ? "#00305e" : "#25496c"
        case "guard": return root.highContrast ? "#0d4010" : "#33592f"
        default: return root.cPaperInkSoft
        }
    }
    function plain(s) {
        return String(s || "").replace(/<[^>]*>/g, " ").replace(/&nbsp;/g, " ").replace(/\s+/g, " ").trim()
    }

    // ------------------------------------------------------------------
    // Copy (existing translation keys only)
    // ------------------------------------------------------------------
    readonly property string introText: qsTranslate("RoguelikeScene", "Choose a general and an opening upgrade. Clear three battles to finish the expedition.")
    readonly property string eyebrowText: {
        if (!available)
            return ""
        switch (phase) {
        case "route": return qsTranslate("RoguelikeScene", "Battle %1 of 3").arg(stage)
        case "battle": return qsTranslate("RoguelikeScene", "Battle %1 of 3").arg(stage)
        case "reward": return qsTranslate("RoguelikeScene", "Battle won")
        case "victory": return qsTranslate("RoguelikeScene", "Wins %1/3").arg(victories)
        default: return ""
        }
    }
    readonly property string headingText: {
        if (!available)
            return qsTranslate("RoguelikeScene", "Roguelike Expedition is unavailable.")
        switch (phase) {
        case "hero": return qsTranslate("RoguelikeScene", "Choose your general")
        case "camp": return qsTranslate("RoguelikeScene", "Choose an opening upgrade")
        case "reward": return modernRun ? qsTranslate("RoguelikeScene", "Choose an upgrade")
                                        : qsTranslate("RoguelikeScene", "Choose a reward")
        case "route": return stage === 3 ? qsTranslate("RoguelikeScene", "Final battle")
                                         : qsTranslate("RoguelikeScene", "Choose your route")
        case "battle":
            if (pendingVictory)
                return qsTranslate("RoguelikeScene", "Battle won")
            return stage === 3 ? qsTranslate("RoguelikeScene", "Boss battle in progress")
                               : qsTranslate("RoguelikeScene", "Battle in progress")
        case "victory": return qsTranslate("RoguelikeScene", "Expedition complete")
        case "defeat": return qsTranslate("RoguelikeScene", "Expedition failed")
        default: return ""
        }
    }
    readonly property string subtitleText: {
        if (!available)
            return ""
        switch (phase) {
        case "hero": return root.introText
        case "route": return qsTranslate("RoguelikeScene", "The battle starts as soon as you choose.")
        case "battle": return pendingVictory ? "" : qsTranslate("RoguelikeScene", "Resuming restarts this battle from its beginning.")
        case "defeat": return qsTranslate("RoguelikeScene", "Defeated in battle %1.").arg(stage)
        default: return ""
        }
    }
    readonly property string primaryLabel: {
        if (phase === "battle")
            return pendingVictory ? qsTranslate("RoguelikeScene", "Retry preparing upgrades")
                                  : qsTranslate("RoguelikeScene", "Resume battle")
        return finished ? qsTranslate("RoguelikeScene", "New expedition")
                        : qsTranslate("RoguelikeScene", "Start expedition")
    }
    readonly property var statLines: {
        var a = [qsTranslate("RoguelikeScene", "Wins %1/3").arg(victories)]
        if (modernRun) {
            if (openingDraw > 0)
                a.push(qsTranslate("RoguelikeScene", "Starting cards %1").arg(openingDraw))
            if (bonusArmor > 0)
                a.push(qsTranslate("RoguelikeScene", "Starting armor +%1").arg(bonusArmor))
        } else if (bonusDraw > 0) {
            a.push(qsTranslate("RoguelikeScene", "Extra draw +%1").arg(bonusDraw))
        }
        return a
    }

    // ------------------------------------------------------------------
    // Commands (guarded against double submission)
    // ------------------------------------------------------------------
    property bool pending: false
    property double lastSendAt: 0
    property int lastOptionIndex: 0
    property int committedIndex: -1
    property bool confirmOpen: false

    function canSend() {
        return root.run !== null && !root.pending && Date.now() - root.lastSendAt >= 350
    }
    function send(command) {
        var now = Date.now()
        if (!root.run || root.pending || now - root.lastSendAt < 350)
            return
        root.lastSendAt = now
        root.pending = true
        pendingTimer.restart()
        command()
    }
    function chooseOption(id, index) {
        root.lastOptionIndex = index
        if (phase === "hero")
            send(function() { root.run.chooseHero(id) })
        else if (phase === "route")
            send(function() { root.run.chooseRoute(id) })
        else if (root.choosingUpgrade)
            send(function() { root.run.chooseReward(id) })
    }
    function primaryAction() {
        if (phase === "battle")
            send(function() { root.run.resumeBattle() })
        else if (phase === "idle" || finished)
            send(function() { root.run.newRun() })
    }
    function abandonRun() {
        send(function() { root.run.abandonRun() })
    }
    function goHome() {
        if (root.home && typeof root.home.openHome === "function")
            root.home.openHome()
    }

    Timer {
        id: pendingTimer
        interval: 1500
        onTriggered: {
            root.pending = false
            root.committedIndex = -1
        }
    }
    onRunStateChanged: {
        pending = false
        committedIndex = -1
        pendingTimer.stop()
        Qt.callLater(root.repairFocus)
    }
    onPhaseChanged: {
        lastOptionIndex = 0
        flick.contentY = 0
        if (confirmOpen && !runActive)
            confirmLayer.close()
        if (root.visible && root.activeFocus)
            Qt.callLater(root.takeKeyboard)
    }
    onVisibleChanged: {
        if (!visible && confirmOpen)
            root.confirmOpen = false
    }
    onHighContrastChanged: backdrop.requestPaint()

    // ------------------------------------------------------------------
    // Keyboard and focus
    // ------------------------------------------------------------------
    function preferredFocusItem() {
        if (confirmOpen)
            return cancelBtn
        if (choosingUpgrade && orders.firstControl)
            return orders.firstControl
        if (choosing && optionRepeater.count > 0)
            return optionRepeater.itemAt(Math.max(0, Math.min(lastOptionIndex, optionRepeater.count - 1)))
        if (showPrimary)
            return primaryBtn
        return backBtn
    }
    property bool scrollLock: false
    function takeKeyboard() {
        root.forceActiveFocus()
        if (root.choosingUpgrade && !root.confirmOpen && orders.firstControl) {
            root.scrollLock = true
            orders.takeKeyboard()
            root.scrollLock = false
            return
        }
        var target = preferredFocusItem()
        if (target) {
            // Entering a phase should not jump past its heading.
            root.scrollLock = true
            target.forceActiveFocus()
            root.scrollLock = false
        }
    }
    function repairFocus() {
        if (!root.visible || !root.activeFocus)
            return
        var f = root.Window.activeFocusItem
        if (!f || f === root || !f.visible)
            takeKeyboard()
    }
    function ensureVisible(item) {
        if (root.scrollLock || !item || !item.visible)
            return
        var p = item.mapToItem(flick.contentItem, 0, 0)
        var top = p.y - 12
        var bottom = p.y + item.height + 12
        if (top < flick.contentY)
            flick.contentY = Math.max(0, top)
        else if (bottom > flick.contentY + flick.height)
            flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, Math.min(top, bottom - flick.height)))
    }
    function moveOption(from, delta) {
        var n = optionRepeater.count
        if (n === 0)
            return
        var next = Math.max(0, Math.min(n - 1, from + delta))
        var item = optionRepeater.itemAt(next)
        if (item)
            item.forceActiveFocus()
    }
    Keys.onEscapePressed: function(event) {
        event.accepted = true
        if (root.confirmOpen)
            confirmLayer.close()
        else
            root.goHome()
    }
    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_PageDown) {
            flick.contentY = Math.min(Math.max(0, flick.contentHeight - flick.height), flick.contentY + flick.height * 0.85)
            event.accepted = true
        } else if (event.key === Qt.Key_PageUp) {
            flick.contentY = Math.max(0, flick.contentY - flick.height * 0.85)
            event.accepted = true
        }
    }

    // ------------------------------------------------------------------
    // Drawing helpers for the backdrop
    // ------------------------------------------------------------------
    function rng(seedValue) {
        var s = seedValue >>> 0
        return function() {
            s = (s + 0x6D2B79F5) >>> 0
            var t = s
            t = Math.imul(t ^ (t >>> 15), t | 1)
            t ^= t + Math.imul(t ^ (t >>> 7), t | 61)
            return ((t ^ (t >>> 14)) >>> 0) / 4294967296
        }
    }
    function paintBackdrop(ctx, w, h) {
        ctx.reset()
        if (w < 2 || h < 2)
            return
        var hc = root.highContrast
        var g = ctx.createLinearGradient(0, 0, 0, h)
        g.addColorStop(0, hc ? "#0b0908" : "#22180f")
        g.addColorStop(0.55, hc ? "#070605" : "#150f0b")
        g.addColorStop(1, hc ? "#040303" : "#0a0705")
        ctx.fillStyle = g
        ctx.fillRect(0, 0, w, h)
        if (hc)
            return
        var r = root.rng(20261130)
        // lantern light from the tent ridge
        var lg = ctx.createRadialGradient(w * 0.5, -h * 0.08, 10, w * 0.5, -h * 0.08, Math.max(w, h) * 0.8)
        lg.addColorStop(0, "rgba(214,150,80,0.22)")
        lg.addColorStop(0.45, "rgba(150,92,46,0.07)")
        lg.addColorStop(1, "rgba(0,0,0,0)")
        ctx.fillStyle = lg
        ctx.fillRect(0, 0, w, h)
        // tent panels: folds, seams, stitching
        var panels = Math.max(3, Math.round(w / 320))
        var i, x, y
        for (i = 0; i <= panels; ++i) {
            x = i * w / panels
            var fg = ctx.createLinearGradient(x - 70, 0, x + 70, 0)
            fg.addColorStop(0, "rgba(0,0,0,0)")
            fg.addColorStop(0.5, "rgba(0,0,0,0.24)")
            fg.addColorStop(1, "rgba(0,0,0,0)")
            ctx.fillStyle = fg
            ctx.fillRect(x - 70, 0, 140, h)
        }
        ctx.lineWidth = 1
        ctx.strokeStyle = "rgba(200,156,96,0.08)"
        ctx.beginPath()
        for (i = 0; i <= panels; ++i) {
            x = Math.round(i * w / panels) + 0.5
            ctx.moveTo(x, 0)
            ctx.lineTo(x, h)
        }
        ctx.stroke()
        ctx.strokeStyle = "rgba(226,186,126,0.07)"
        ctx.beginPath()
        for (i = 0; i <= panels; ++i) {
            x = Math.round(i * w / panels) + 4.5
            for (y = 6; y < h; y += 14) {
                ctx.moveTo(x, y)
                ctx.lineTo(x, y + 6)
            }
        }
        ctx.stroke()
        // cloth weave
        ctx.strokeStyle = "rgba(255,230,190,0.02)"
        ctx.beginPath()
        for (y = 0; y < h; y += 3) {
            ctx.moveTo(0, y + 0.5)
            ctx.lineTo(w, y + 0.5)
        }
        ctx.stroke()
        // distant ink-wash ridges, painted on the far tent wall
        for (var layer = 0; layer < 3; ++layer) {
            var base = h * (0.8 + layer * 0.075)
            var amp = h * (0.17 - layer * 0.04)
            ctx.fillStyle = "rgba(" + (128 - layer * 30) + "," + (110 - layer * 26) + "," + (92 - layer * 22) + "," + (0.06 + layer * 0.04) + ")"
            ctx.beginPath()
            ctx.moveTo(0, h)
            ctx.lineTo(0, base - r() * amp * 0.4)
            var px = 0
            while (px < w) {
                var nx = px + w * (0.07 + r() * 0.12)
                ctx.quadraticCurveTo((px + nx) / 2, base - amp * (0.35 + r() * 0.65), nx, base - r() * amp * 0.25)
                px = nx
            }
            ctx.lineTo(w, h)
            ctx.closePath()
            ctx.fill()
        }
        var vg = ctx.createRadialGradient(w / 2, h * 0.42, Math.min(w, h) * 0.3, w / 2, h * 0.42, Math.max(w, h) * 0.85)
        vg.addColorStop(0, "rgba(0,0,0,0)")
        vg.addColorStop(1, "rgba(0,0,0,0.6)")
        ctx.fillStyle = vg
        ctx.fillRect(0, 0, w, h)
    }

    // ==================================================================
    // Inline visual components
    // ==================================================================

    // Ink emblems. Coordinates are drawn in a 100x100 box (map: 200x100).
    component Emblem: Canvas {
        id: em
        property string kind: "family"   // family | battle | victory | defeat | banner | coin | map
        property string family: ""
        property int variant: 0
        property color ink: "#1b140e"
        property color cut: "#e1d1ad"
        property color seal: "#b3382a"
        property color wash: "transparent"
        antialiasing: true
        onKindChanged: requestPaint()
        onFamilyChanged: requestPaint()
        onVariantChanged: requestPaint()
        onInkChanged: requestPaint()
        onCutChanged: requestPaint()
        onSealChanged: requestPaint()
        onWashChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()

        function css(c, a) {
            var al = a === undefined ? c.a : c.a * a
            return "rgba(" + Math.round(c.r * 255) + "," + Math.round(c.g * 255) + "," + Math.round(c.b * 255) + "," + al + ")"
        }
        function drawWash(ctx) {
            if (em.wash.a <= 0)
                return
            var g = ctx.createRadialGradient(0, 0, 4, 0, 0, 49)
            g.addColorStop(0, css(em.wash, 0.5))
            g.addColorStop(0.7, css(em.wash, 0.2))
            g.addColorStop(1, css(em.wash, 0))
            ctx.fillStyle = g
            ctx.beginPath()
            ctx.arc(0, 0, 49, 0, Math.PI * 2)
            ctx.fill()
            ctx.strokeStyle = css(em.wash, 0.75)
            for (var i = 0; i < 3; ++i) {
                ctx.lineWidth = 3.2 - i
                ctx.beginPath()
                ctx.arc(0.6 * i, -0.6 * i, 45 - i * 1.6, Math.PI * (0.18 + 0.05 * i), Math.PI * (1.86 - 0.06 * i), false)
                ctx.stroke()
            }
        }
        function spear(ctx, INK, SEAL, withJi) {
            ctx.strokeStyle = INK
            ctx.lineWidth = 4
            ctx.beginPath(); ctx.moveTo(0, 44); ctx.lineTo(0, -24); ctx.stroke()
            ctx.fillStyle = INK
            ctx.beginPath(); ctx.moveTo(0, -47); ctx.quadraticCurveTo(9, -36, 0, -23); ctx.quadraticCurveTo(-9, -36, 0, -47); ctx.closePath(); ctx.fill()
            if (withJi) {
                ctx.beginPath(); ctx.moveTo(1.5, -27); ctx.quadraticCurveTo(22, -31, 25, -13); ctx.quadraticCurveTo(15, -22, 1.5, -19); ctx.closePath(); ctx.fill()
                ctx.beginPath(); ctx.moveTo(-1.5, -26); ctx.lineTo(-13, -22); ctx.lineTo(-1.5, -19); ctx.closePath(); ctx.fill()
            }
            ctx.fillRect(-3.5, -24, 7, 4)
            ctx.strokeStyle = SEAL
            ctx.lineWidth = 1.7
            for (var k = 0; k < 5; ++k) {
                ctx.beginPath(); ctx.moveTo(-2, -20); ctx.quadraticCurveTo(-7 - k * 2, -13 + k, -6 - k * 2.6, -3 + k * 1.5); ctx.stroke()
            }
            ctx.fillStyle = INK
            ctx.beginPath(); ctx.moveTo(-2.5, 42); ctx.lineTo(0, 50); ctx.lineTo(2.5, 42); ctx.closePath(); ctx.fill()
        }
        function sword(ctx, INK, SEAL) {
            ctx.fillStyle = INK
            ctx.beginPath(); ctx.moveTo(0, -48); ctx.lineTo(3.2, -40); ctx.lineTo(3.2, 16); ctx.lineTo(-3.2, 16); ctx.lineTo(-3.2, -40); ctx.closePath(); ctx.fill()
            ctx.fillRect(-11, 16, 22, 4)
            ctx.fillRect(-2.2, 20, 4.4, 17)
            ctx.beginPath(); ctx.arc(0, 40, 4, 0, Math.PI * 2); ctx.fill()
            ctx.strokeStyle = SEAL
            ctx.lineWidth = 1.5
            for (var k = 0; k < 4; ++k) {
                ctx.beginPath(); ctx.moveTo(0, 43); ctx.quadraticCurveTo(3 + k * 1.5, 46, 1 + k * 2.2, 50); ctx.stroke()
            }
        }
        function fan(ctx, INK, CUT, SEAL) {
            ctx.fillStyle = INK
            ctx.beginPath(); ctx.moveTo(0, 18); ctx.bezierCurveTo(-34, 8, -32, -34, 0, -46); ctx.bezierCurveTo(32, -34, 34, 8, 0, 18); ctx.closePath(); ctx.fill()
            ctx.save()
            ctx.beginPath(); ctx.moveTo(0, 18); ctx.bezierCurveTo(-34, 8, -32, -34, 0, -46); ctx.bezierCurveTo(32, -34, 34, 8, 0, 18); ctx.closePath()
            ctx.clip()
            ctx.strokeStyle = CUT
            ctx.globalAlpha = 0.42
            ctx.lineWidth = 1.1
            for (var i = -7; i <= 7; ++i) {
                var a = -Math.PI / 2 + i * 0.18
                ctx.beginPath(); ctx.moveTo(0, 16); ctx.lineTo(Math.cos(a) * 80, 16 + Math.sin(a) * 80); ctx.stroke()
            }
            ctx.globalAlpha = 0.8
            ctx.lineWidth = 1.8
            ctx.beginPath(); ctx.moveTo(0, 16); ctx.lineTo(0, -46); ctx.stroke()
            ctx.restore()
            ctx.globalAlpha = 1
            ctx.fillStyle = INK
            ctx.beginPath(); ctx.arc(0, 19, 5, 0, Math.PI * 2); ctx.fill()
            ctx.fillStyle = CUT
            ctx.beginPath(); ctx.arc(0, 19, 2, 0, Math.PI * 2); ctx.fill()
            ctx.fillStyle = INK
            ctx.fillRect(-2.6, 23, 5.2, 20)
            ctx.fillRect(-4, 41, 8, 3)
            ctx.strokeStyle = SEAL
            ctx.lineWidth = 1.6
            for (var k = 0; k < 4; ++k) {
                ctx.beginPath(); ctx.moveTo(0, 44); ctx.quadraticCurveTo(-2 + k * 1.4, 47, -4 + k * 2.6, 51); ctx.stroke()
            }
        }
        function fortress(ctx, INK, CUT, SEAL) {
            ctx.fillStyle = INK
            ctx.fillRect(-42, 6, 84, 34)
            for (var i = 0; i < 7; ++i)
                ctx.fillRect(-42 + i * 13, -2, 7, 9)
            ctx.fillStyle = CUT
            ctx.beginPath(); ctx.moveTo(-10, 40); ctx.lineTo(-10, 27); ctx.arc(0, 27, 10, Math.PI, 0, false); ctx.lineTo(10, 40); ctx.closePath(); ctx.fill()
            ctx.fillStyle = INK
            ctx.fillRect(-18, -16, 36, 15)
            ctx.fillStyle = CUT
            ctx.fillRect(-11, -12, 5, 7)
            ctx.fillRect(6, -12, 5, 7)
            ctx.fillStyle = INK
            ctx.beginPath(); ctx.moveTo(-36, -13); ctx.quadraticCurveTo(-22, -17, -14, -28); ctx.lineTo(14, -28); ctx.quadraticCurveTo(22, -17, 36, -13); ctx.quadraticCurveTo(0, -19, -36, -13); ctx.closePath(); ctx.fill()
            ctx.fillRect(-11, -36, 22, 9)
            ctx.beginPath(); ctx.moveTo(-24, -34); ctx.quadraticCurveTo(-13, -37, -8, -45); ctx.lineTo(8, -45); ctx.quadraticCurveTo(13, -37, 24, -34); ctx.quadraticCurveTo(0, -38, -24, -34); ctx.closePath(); ctx.fill()
            ctx.strokeStyle = INK
            ctx.lineWidth = 1.8
            ctx.beginPath(); ctx.moveTo(32, -12); ctx.lineTo(32, -47); ctx.stroke()
            ctx.fillStyle = SEAL
            ctx.beginPath(); ctx.moveTo(32, -47); ctx.lineTo(46, -43); ctx.lineTo(32, -37); ctx.closePath(); ctx.fill()
        }
        function banner(ctx, INK, CUT, SEAL) {
            ctx.strokeStyle = INK
            ctx.lineWidth = 4
            ctx.beginPath(); ctx.moveTo(-22, 48); ctx.lineTo(-22, -44); ctx.stroke()
            ctx.fillStyle = INK
            ctx.beginPath(); ctx.moveTo(-22, -50); ctx.lineTo(-18, -43); ctx.lineTo(-26, -43); ctx.closePath(); ctx.fill()
            ctx.fillStyle = SEAL
            ctx.beginPath(); ctx.moveTo(-20, -40); ctx.quadraticCurveTo(6, -44, 32, -38); ctx.lineTo(20, -16); ctx.lineTo(34, 6); ctx.quadraticCurveTo(8, 2, -20, 8); ctx.closePath(); ctx.fill()
            ctx.strokeStyle = CUT
            ctx.globalAlpha = 0.8
            ctx.lineWidth = 2
            ctx.beginPath(); ctx.arc(2, -16, 9, 0, Math.PI * 2); ctx.stroke()
            ctx.beginPath(); ctx.moveTo(-4, -16); ctx.lineTo(8, -16); ctx.moveTo(2, -22); ctx.lineTo(2, -10); ctx.stroke()
            ctx.globalAlpha = 1
        }
        function coin(ctx, INK, CUT) {
            ctx.fillStyle = INK
            ctx.beginPath(); ctx.arc(0, 0, 46, 0, Math.PI * 2); ctx.fill()
            ctx.strokeStyle = CUT
            ctx.globalAlpha = 0.45
            ctx.lineWidth = 3
            ctx.beginPath(); ctx.arc(0, 0, 39, 0, Math.PI * 2); ctx.stroke()
            ctx.globalAlpha = 1
            ctx.fillStyle = CUT
            ctx.fillRect(-13, -13, 26, 26)
        }
        function pips(ctx, INK, n) {
            ctx.strokeStyle = INK
            ctx.lineWidth = 4
            ctx.beginPath(); ctx.arc(0, 0, 36, 0, Math.PI * 2); ctx.stroke()
            ctx.fillStyle = INK
            var pts = n <= 1 ? [[0, 0]] : (n === 2 ? [[-13, 0], [13, 0]] : [[0, -14], [-13, 9], [13, 9]])
            for (var i = 0; i < pts.length; ++i) {
                ctx.beginPath(); ctx.arc(pts[i][0], pts[i][1], 7, 0, Math.PI * 2); ctx.fill()
            }
        }
        function victory(ctx, SEAL, CUT) {
            var s = 7
            var r = function() { s = (s * 16807) % 2147483647; return s / 2147483647 }
            ctx.fillStyle = SEAL
            ctx.beginPath()
            ctx.moveTo(-42 + r() * 2, -42 + r() * 2)
            for (var x = -34; x <= 42; x += 8) ctx.lineTo(x, -42 + (r() - 0.5) * 2.4)
            for (var y = -34; y <= 42; y += 8) ctx.lineTo(42 + (r() - 0.5) * 2.4, y)
            for (x = 34; x >= -42; x -= 8) ctx.lineTo(x, 42 + (r() - 0.5) * 2.4)
            for (y = 34; y >= -42; y -= 8) ctx.lineTo(-42 + (r() - 0.5) * 2.4, y)
            ctx.closePath()
            ctx.fill()
            ctx.strokeStyle = CUT
            ctx.lineWidth = 3
            ctx.strokeRect(-33, -33, 66, 66)
            ctx.lineWidth = 3.5
            ctx.beginPath(); ctx.moveTo(-14, 25); ctx.lineTo(-14, -25); ctx.stroke()
            ctx.fillStyle = CUT
            ctx.beginPath(); ctx.moveTo(-12, -23); ctx.quadraticCurveTo(4, -26, 22, -21); ctx.lineTo(13, -9); ctx.lineTo(23, 3); ctx.quadraticCurveTo(4, 0, -12, 3); ctx.closePath(); ctx.fill()
            ctx.lineWidth = 2.5
            ctx.beginPath(); ctx.moveTo(-22, 25); ctx.lineTo(10, 25); ctx.stroke()
        }
        function defeat(ctx, INK, SEAL) {
            ctx.fillStyle = SEAL
            ctx.globalAlpha = 0.8
            ctx.beginPath(); ctx.moveTo(-44, 30); ctx.quadraticCurveTo(-12, 18, 22, 30); ctx.lineTo(13, 37); ctx.lineTo(26, 44); ctx.quadraticCurveTo(-10, 40, -44, 42); ctx.closePath(); ctx.fill()
            ctx.globalAlpha = 1
            ctx.strokeStyle = INK
            ctx.lineWidth = 4
            ctx.beginPath(); ctx.moveTo(-22, 46); ctx.lineTo(-4, -12); ctx.stroke()
            ctx.lineWidth = 2
            ctx.beginPath(); ctx.moveTo(-6.5, -9); ctx.lineTo(-3, -16); ctx.lineTo(-2, -10); ctx.lineTo(1, -15); ctx.stroke()
            ctx.lineWidth = 4
            ctx.beginPath(); ctx.moveTo(10, 24); ctx.lineTo(38, 12); ctx.stroke()
            ctx.save()
            ctx.translate(38, 12)
            ctx.rotate(Math.atan2(-12, 28) + Math.PI / 2)
            ctx.fillStyle = INK
            ctx.beginPath(); ctx.moveTo(0, -20); ctx.quadraticCurveTo(8, -10, 0, 0); ctx.quadraticCurveTo(-8, -10, 0, -20); ctx.closePath(); ctx.fill()
            ctx.restore()
        }
        function dashed(ctx, x1, y1, x2, y2, dash, gap) {
            var dx = x2 - x1, dy = y2 - y1
            var len = Math.sqrt(dx * dx + dy * dy)
            if (len <= 0)
                return
            var ux = dx / len, uy = dy / len
            ctx.beginPath()
            for (var d = 0; d < len; d += dash + gap) {
                var e = Math.min(len, d + dash)
                ctx.moveTo(x1 + ux * d, y1 + uy * d)
                ctx.lineTo(x1 + ux * e, y1 + uy * e)
            }
            ctx.stroke()
        }
        function mountain(ctx, x, base, half, height) {
            ctx.beginPath()
            ctx.moveTo(x - half, base)
            ctx.quadraticCurveTo(x - half * 0.3, base - height * 0.7, x, base - height)
            ctx.quadraticCurveTo(x + half * 0.35, base - height * 0.6, x + half, base)
            ctx.closePath()
            ctx.fill()
        }
        function map(ctx, INK, CUT, SEAL) {
            ctx.fillStyle = css(em.ink, 0.16)
            mountain(ctx, -64, 2, 30, 34); mountain(ctx, -40, 4, 22, 22)
            mountain(ctx, 28, -4, 34, 36); mountain(ctx, 58, -2, 24, 26); mountain(ctx, 86, 0, 18, 20)
            ctx.fillStyle = css(em.ink, 0.3)
            mountain(ctx, -64, 2, 10, 34); mountain(ctx, 28, -4, 12, 36)
            ctx.strokeStyle = css(em.wash.a > 0 ? em.wash : em.ink, 0.55)
            ctx.lineWidth = 3
            ctx.beginPath(); ctx.moveTo(-100, 38); ctx.bezierCurveTo(-60, 22, -30, 50, 10, 36); ctx.bezierCurveTo(40, 26, 70, 46, 100, 30); ctx.stroke()
            ctx.lineWidth = 1
            ctx.beginPath(); ctx.moveTo(-100, 43); ctx.bezierCurveTo(-60, 28, -30, 55, 10, 41); ctx.bezierCurveTo(40, 31, 70, 51, 100, 35); ctx.stroke()
            var pts = [[-84, 24], [-40, 6], [10, 20], [64, -4]]
            ctx.strokeStyle = SEAL
            ctx.lineWidth = 2
            for (var i = 0; i < 3; ++i)
                dashed(ctx, pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1], 4, 3)
            // camp tent
            ctx.fillStyle = INK
            ctx.beginPath(); ctx.moveTo(-92, 30); ctx.lineTo(-84, 16); ctx.lineTo(-76, 30); ctx.closePath(); ctx.fill()
            // battle marks
            for (i = 1; i < 3; ++i) {
                ctx.strokeStyle = INK
                ctx.lineWidth = 1.6
                ctx.beginPath(); ctx.arc(pts[i][0], pts[i][1], 6.5, 0, Math.PI * 2); ctx.stroke()
                ctx.strokeStyle = SEAL
                ctx.lineWidth = 2
                ctx.beginPath()
                ctx.moveTo(pts[i][0] - 3.5, pts[i][1] - 3.5); ctx.lineTo(pts[i][0] + 3.5, pts[i][1] + 3.5)
                ctx.moveTo(pts[i][0] + 3.5, pts[i][1] - 3.5); ctx.lineTo(pts[i][0] - 3.5, pts[i][1] + 3.5)
                ctx.stroke()
            }
            // final stronghold banner
            ctx.strokeStyle = INK
            ctx.lineWidth = 1.8
            ctx.beginPath(); ctx.moveTo(64, 2); ctx.lineTo(64, -22); ctx.stroke()
            ctx.fillStyle = SEAL
            ctx.beginPath(); ctx.moveTo(64, -22); ctx.lineTo(76, -19); ctx.lineTo(71, -14); ctx.lineTo(77, -9); ctx.lineTo(64, -10); ctx.closePath(); ctx.fill()
            ctx.fillStyle = INK
            ctx.fillRect(58, 0, 14, 5)
        }
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            var w = width, h = height
            if (w <= 1 || h <= 1)
                return
            var isMap = em.kind === "map"
            var s = isMap ? Math.min(w / 200, h / 100) : Math.min(w, h) / 100
            ctx.save()
            ctx.translate(w / 2, h / 2)
            ctx.scale(s, s)
            ctx.lineCap = "round"
            ctx.lineJoin = "round"
            var INK = css(em.ink), CUT = css(em.cut), SEAL = css(em.seal)
            if (!isMap && em.kind !== "coin" && em.kind !== "victory")
                drawWash(ctx)
            switch (em.kind) {
            case "battle":
                ctx.save(); ctx.rotate(-Math.PI * 0.22); spear(ctx, INK, SEAL, false); ctx.restore()
                ctx.save(); ctx.rotate(Math.PI * 0.22); sword(ctx, INK, SEAL); ctx.restore()
                break
            case "victory": victory(ctx, SEAL, CUT); break
            case "defeat": defeat(ctx, INK, SEAL); break
            case "banner": banner(ctx, INK, CUT, SEAL); break
            case "coin": coin(ctx, INK, CUT); break
            case "map": map(ctx, INK, CUT, SEAL); break
            default:
                if (em.family === "assault") {
                    ctx.save(); ctx.rotate(Math.PI * 0.2); spear(ctx, INK, SEAL, true); ctx.restore()
                } else if (em.family === "strategy") {
                    fan(ctx, INK, CUT, SEAL)
                } else if (em.family === "guard") {
                    fortress(ctx, INK, CUT, SEAL)
                } else {
                    pips(ctx, INK, em.variant + 1)
                }
            }
            ctx.restore()
        }
    }

    // Aged paper with fibres, stains and a torn edge.
    component PaperSheet: Canvas {
        id: paper
        property int seed: 1
        property bool hc: false
        property bool lit: false
        property color tone: hc ? "#f7f0e0" : "#e1d1ad"
        onSeedChanged: requestPaint()
        onHcChanged: requestPaint()
        onLitChanged: requestPaint()
        onToneChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        function css(c, a) {
            var al = a === undefined ? c.a : c.a * a
            return "rgba(" + Math.round(c.r * 255) + "," + Math.round(c.g * 255) + "," + Math.round(c.b * 255) + "," + al + ")"
        }
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            var w = width, h = height
            if (w < 20 || h < 20)
                return
            var s = paper.seed * 9301 + 49297
            var r = function() { s = (s * 16807) % 2147483647; return s / 2147483647 }
            var m = 7, rough = paper.hc ? 0 : 1.7, step = 22, pts = [], x, y
            pts.push([m + r() * rough, m + r() * rough])
            for (x = m + step; x < w - m - 4; x += step) pts.push([x, m + (r() - 0.5) * rough * 2])
            pts.push([w - m - r() * rough, m + r() * rough])
            for (y = m + step; y < h - m - 4; y += step) pts.push([w - m + (r() - 0.5) * rough * 2, y])
            pts.push([w - m - r() * rough, h - m - r() * rough])
            for (x = w - m - step; x > m + 4; x -= step) pts.push([x, h - m + (r() - 0.5) * rough * 2])
            pts.push([m + r() * rough, h - m - r() * rough])
            for (y = h - m - step; y > m + 4; y -= step) pts.push([m + (r() - 0.5) * rough * 2, y])
            var trace = function() {
                ctx.beginPath()
                ctx.moveTo(pts[0][0], pts[0][1])
                for (var i = 1; i < pts.length; ++i) ctx.lineTo(pts[i][0], pts[i][1])
                ctx.closePath()
            }
            var base = paper.lit ? Qt.lighter(paper.tone, 1.05) : paper.tone
            ctx.save()
            ctx.shadowColor = "rgba(0,0,0,0.6)"
            ctx.shadowBlur = paper.lit ? 7 : 5
            ctx.shadowOffsetY = paper.lit ? 4 : 2
            var g = ctx.createLinearGradient(0, 0, w * 0.35, h)
            g.addColorStop(0, css(Qt.lighter(base, 1.04)))
            g.addColorStop(1, css(Qt.darker(base, 1.07)))
            ctx.fillStyle = g
            trace()
            ctx.fill()
            ctx.restore()
            if (!paper.hc) {
                ctx.save()
                trace()
                ctx.clip()
                ctx.strokeStyle = "rgba(92,60,28,0.07)"
                ctx.lineWidth = 0.8
                ctx.beginPath()
                var n = Math.min(500, Math.round(w * h / 800))
                for (var k = 0; k < n; ++k) {
                    var fx = r() * w, fy = r() * h, fl = 3 + r() * 9, fa = r() * Math.PI
                    ctx.moveTo(fx, fy)
                    ctx.lineTo(fx + Math.cos(fa) * fl, fy + Math.sin(fa) * fl)
                }
                ctx.stroke()
                for (k = 0; k < 2; ++k) {
                    var sx = r() * w, sy = r() * h, sr = 30 + r() * Math.min(w, h) * 0.3
                    var sg = ctx.createRadialGradient(sx, sy, 2, sx, sy, sr)
                    sg.addColorStop(0, "rgba(120,80,30,0.07)")
                    sg.addColorStop(1, "rgba(120,80,30,0)")
                    ctx.fillStyle = sg
                    ctx.fillRect(0, 0, w, h)
                }
                ctx.strokeStyle = "rgba(96,58,22,0.13)"
                ctx.lineWidth = 12
                trace()
                ctx.stroke()
                ctx.strokeStyle = "rgba(96,58,22,0.2)"
                ctx.lineWidth = 4
                trace()
                ctx.stroke()
                ctx.restore()
            }
            ctx.strokeStyle = paper.hc ? "#000000" : "rgba(70,44,18,0.55)"
            ctx.lineWidth = paper.hc ? 2 : 1
            trace()
            ctx.stroke()
        }
    }

    // A hanging war banner: dark woven cloth, swallow-tail hem, coloured binding.
    component ClothBanner: Canvas {
        id: cloth
        property real notch: 20
        property bool hc: false
        property bool lit: false
        property color tone: hc ? "#0b0908" : "#1c1613"
        property color accent: "#b3382a"
        property color hem: hc ? "#ffd27a" : "#a17b40"
        onNotchChanged: requestPaint()
        onHcChanged: requestPaint()
        onLitChanged: requestPaint()
        onToneChanged: requestPaint()
        onAccentChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        function css(c, a) {
            var al = a === undefined ? c.a : c.a * a
            return "rgba(" + Math.round(c.r * 255) + "," + Math.round(c.g * 255) + "," + Math.round(c.b * 255) + "," + al + ")"
        }
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            var w = width, h = height, nt = cloth.notch
            if (w < 20 || h < nt + 20)
                return
            var shape = function(inset) {
                ctx.beginPath()
                ctx.moveTo(inset, inset)
                ctx.lineTo(w - inset, inset)
                ctx.lineTo(w - inset, h - inset)
                ctx.lineTo(w / 2, h - nt - inset * 0.6)
                ctx.lineTo(inset, h - inset)
                ctx.closePath()
            }
            ctx.save()
            ctx.shadowColor = "rgba(0,0,0,0.65)"
            ctx.shadowBlur = cloth.lit ? 14 : 9
            ctx.shadowOffsetY = cloth.lit ? 7 : 4
            var g = ctx.createLinearGradient(0, 0, 0, h)
            g.addColorStop(0, css(Qt.lighter(cloth.tone, cloth.lit ? 1.6 : 1.4)))
            g.addColorStop(1, css(cloth.tone))
            ctx.fillStyle = g
            shape(4)
            ctx.fill()
            ctx.restore()
            ctx.save()
            shape(4)
            ctx.clip()
            if (!cloth.hc) {
                ctx.strokeStyle = "rgba(255,236,200,0.03)"
                ctx.lineWidth = 1
                ctx.beginPath()
                for (var y = 4; y < h; y += 3) { ctx.moveTo(0, y + 0.5); ctx.lineTo(w, y + 0.5) }
                ctx.stroke()
                ctx.strokeStyle = "rgba(0,0,0,0.12)"
                ctx.beginPath()
                for (var x = 4; x < w; x += 4) { ctx.moveTo(x + 0.5, 0); ctx.lineTo(x + 0.5, h) }
                ctx.stroke()
            }
            ctx.fillStyle = css(cloth.accent, 0.9)
            ctx.fillRect(0, 0, w, 9)
            ctx.restore()
            ctx.strokeStyle = css(cloth.hem, cloth.lit ? 0.85 : 0.5)
            ctx.lineWidth = cloth.hc ? 2 : 1
            shape(10)
            ctx.stroke()
        }
    }

    // A cinnabar seal with optional carved text.
    component SealStamp: Item {
        id: stamp
        property string text: ""
        property string faceFont: ""
        property color fill: "#b3382a"
        property color cut: "#f3e6c9"
        property int pixelSize: 15
        implicitWidth: Math.max(36, sealLabel.implicitWidth + 18)
        implicitHeight: Math.max(36, sealLabel.implicitHeight + 12)
        Canvas {
            anchors.fill: parent
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint: {
                var ctx = getContext("2d")
                ctx.reset()
                var w = width, h = height
                if (w < 4 || h < 4)
                    return
                var s = 11
                var r = function() { s = (s * 16807) % 2147483647; return s / 2147483647 }
                var c = stamp.fill, k = stamp.cut
                ctx.fillStyle = "rgba(" + Math.round(c.r * 255) + "," + Math.round(c.g * 255) + "," + Math.round(c.b * 255) + ",0.94)"
                ctx.beginPath()
                ctx.moveTo(1 + r() * 2, 1 + r() * 2)
                ctx.lineTo(w - 1 - r() * 2, 1 + r() * 2)
                ctx.lineTo(w - 1 - r() * 2, h - 1 - r() * 2)
                ctx.lineTo(1 + r() * 2, h - 1 - r() * 2)
                ctx.closePath()
                ctx.fill()
                ctx.strokeStyle = "rgba(" + Math.round(k.r * 255) + "," + Math.round(k.g * 255) + "," + Math.round(k.b * 255) + ",0.85)"
                ctx.lineWidth = 1.5
                ctx.strokeRect(4.5, 4.5, w - 9, h - 9)
            }
        }
        Text {
            id: sealLabel
            anchors.centerIn: parent
            text: stamp.text
            visible: text.length > 0
            color: stamp.cut
            font.family: stamp.faceFont.length > 0 ? stamp.faceFont : Application.font.family
            font.pixelSize: stamp.pixelSize
            font.bold: true
            textFormat: Text.PlainText
        }
    }

    // Jade magatama, the traditional health marker.
    component HpBead: Canvas {
        id: bead
        property bool filled: true
        property bool hc: false
        implicitWidth: 18
        implicitHeight: 21
        onFilledChanged: requestPaint()
        onHcChanged: requestPaint()
        onWidthChanged: requestPaint()
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            ctx.save()
            ctx.scale(width / 22, height / 24)
            var shape = function() {
                ctx.beginPath()
                ctx.arc(11, 9, 7, Math.PI, 2 * Math.PI, false)
                ctx.quadraticCurveTo(18.5, 19, 6, 23)
                ctx.quadraticCurveTo(9.5, 16, 4, 9)
                ctx.closePath()
            }
            shape()
            if (bead.filled) {
                var g = ctx.createLinearGradient(4, 2, 18, 22)
                g.addColorStop(0, bead.hc ? "#b8ffd8" : "#9fdcb8")
                g.addColorStop(1, bead.hc ? "#2aa070" : "#2c7553")
                ctx.fillStyle = g
                ctx.fill()
                ctx.strokeStyle = "#123627"
                ctx.lineWidth = 1
                ctx.stroke()
                ctx.fillStyle = "rgba(10,25,18,0.9)"
                ctx.beginPath(); ctx.arc(11, 8.5, 2.1, 0, Math.PI * 2); ctx.fill()
                ctx.strokeStyle = "rgba(255,255,255,0.5)"
                ctx.beginPath(); ctx.arc(11, 9, 4.6, Math.PI * 1.1, Math.PI * 1.45, false); ctx.stroke()
            } else {
                ctx.fillStyle = "rgba(0,0,0,0.4)"
                ctx.fill()
                ctx.strokeStyle = bead.hc ? "#ffffff" : "rgba(214,196,160,0.6)"
                ctx.lineWidth = 1.2
                ctx.stroke()
            }
            ctx.restore()
        }
    }

    // A general's portrait. Prefers full art, falls back to card art, then to an ink emblem.
    component GeneralArt: Item {
        id: art
        property var home: null
        property string generalId: ""
        property bool preferFull: true
        property string family: ""
        property int variant: 0
        property color ink: "#d8c8a6"
        property color bg: "#15100c"
        property color wash: "transparent"
        property int vAlign: Image.AlignTop
        readonly property string fullUrl: {
            if (!art.preferFull || !art.home || art.generalId.length === 0 || typeof art.home.generalFullImage !== "function")
                return ""
            var u = art.home.generalFullImage(art.generalId)
            return u ? String(u) : ""
        }
        readonly property string cardUrl: {
            if (!art.home || art.generalId.length === 0 || typeof art.home.generalCardImage !== "function")
                return ""
            var u = art.home.generalCardImage(art.generalId)
            return u ? String(u) : ""
        }
        property bool fullFailed: false
        readonly property bool ready: pic.status === Image.Ready
        onGeneralIdChanged: fullFailed = false
        clip: true
        Rectangle {
            anchors.fill: parent
            color: art.bg
        }
        Emblem {
            anchors.centerIn: parent
            width: Math.min(parent.width, parent.height) * 0.62
            height: width
            visible: !art.ready
            family: art.family
            variant: art.variant
            ink: art.ink
            cut: art.bg
            wash: art.wash
            opacity: 0.85
        }
        Image {
            id: pic
            anchors.fill: parent
            source: (!art.fullFailed && art.fullUrl.length > 0) ? art.fullUrl : art.cardUrl
            fillMode: Image.PreserveAspectCrop
            verticalAlignment: art.vAlign
            horizontalAlignment: Image.AlignHCenter
            asynchronous: true
            smooth: true
            cache: true
            visible: art.ready
            onStatusChanged: {
                if (status === Image.Error && !art.fullFailed && art.fullUrl.length > 0)
                    art.fullFailed = true
            }
        }
    }

    // Buttons: cinnabar lacquer plaque, wooden tablet, or a quiet ink line.
    component InkButton: AbstractButton {
        id: btn
        property int tone: 1
        property bool hc: false
        property string glyph: ""
        property string faceFont: ""
        property int fontSize: 15
        readonly property color ivory: hc ? "#ffffff" : "#f1e6cd"
        readonly property color ivoryDim: hc ? "#f2ead9" : "#c9ba9a"
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        activeFocusOnTab: true
        implicitHeight: 44
        implicitWidth: Math.max(88, contentItem.implicitWidth + leftPadding + rightPadding)
        leftPadding: tone === 2 ? 10 : 20
        rightPadding: tone === 2 ? 10 : 20
        opacity: enabled ? 1 : 0.5
        scale: pressed ? 0.97 : 1
        Behavior on scale { NumberAnimation { duration: 90 } }
        Accessible.role: Accessible.Button
        Accessible.name: text
        Keys.onReturnPressed: function(event) { event.accepted = true; if (btn.enabled) btn.clicked() }
        Keys.onEnterPressed: function(event) { event.accepted = true; if (btn.enabled) btn.clicked() }
        contentItem: Item {
            implicitWidth: btnRow.implicitWidth
            implicitHeight: btnRow.implicitHeight
            Row {
                id: btnRow
                anchors.centerIn: parent
                spacing: 8
                Canvas {
                    width: 12
                    height: 14
                    visible: btn.glyph === "back"
                    anchors.verticalCenter: parent.verticalCenter
                    onPaint: {
                        var ctx = getContext("2d")
                        ctx.reset()
                        var c = btn.ivory
                        ctx.strokeStyle = "rgba(" + Math.round(c.r * 255) + "," + Math.round(c.g * 255) + "," + Math.round(c.b * 255) + ",0.95)"
                        ctx.lineWidth = 2.4
                        ctx.lineCap = "round"
                        ctx.beginPath()
                        ctx.moveTo(10, 2)
                        ctx.quadraticCurveTo(5, 6, 2.5, 7)
                        ctx.quadraticCurveTo(5, 8.5, 10, 12)
                        ctx.stroke()
                    }
                }
                Text {
                    text: btn.text
                    anchors.verticalCenter: parent.verticalCenter
                    color: btn.tone === 2 && !(btn.hovered || btn.activeFocus) ? btn.ivoryDim : btn.ivory
                    font.family: btn.faceFont.length > 0 ? btn.faceFont : Application.font.family
                    font.pixelSize: btn.fontSize
                    font.bold: btn.tone === 0
                    font.letterSpacing: btn.tone === 0 ? 1 : 0.3
                    textFormat: Text.PlainText
                }
            }
        }
        background: Item {
            implicitHeight: 44
            Rectangle {
                anchors.fill: parent
                visible: btn.tone !== 2
                radius: 2
                gradient: Gradient {
                    GradientStop { position: 0; color: btn.tone === 0 ? (btn.hovered ? "#c9432e" : "#b3382a") : (btn.hovered ? "#4b3320" : "#3a2717") }
                    GradientStop { position: 1; color: btn.tone === 0 ? "#83251a" : "#22160d" }
                }
                border.width: btn.hc ? 2 : 1
                border.color: btn.tone === 0 ? (btn.hc ? "#ffffff" : "#e08a6b") : (btn.hc ? "#f1e6cd" : "#9a6c40")
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 3
                    color: "transparent"
                    radius: 1
                    border.width: 1
                    border.color: Qt.rgba(1, 0.92, 0.78, btn.tone === 0 ? 0.3 : 0.14)
                }
                Repeater {
                    model: 2
                    delegate: Rectangle {
                        required property int index
                        width: 4
                        height: 4
                        radius: 2
                        color: btn.tone === 0 ? "#e9b77a" : "#b58a52"
                        x: index === 0 ? 7 : parent.width - 11
                        anchors.verticalCenter: parent.verticalCenter
                        opacity: 0.8
                    }
                }
            }
            Rectangle {
                visible: btn.tone === 2
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 7
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                height: 1
                color: btn.hovered || btn.activeFocus ? "#e2735d" : Qt.rgba(0.77, 0.6, 0.33, 0.6)
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: -4
                radius: 4
                color: "transparent"
                border.width: 2
                border.color: btn.hc ? "#ffff66" : "#f3d27a"
                visible: btn.activeFocus
            }
        }
    }

    // ==================================================================
    // Scene
    // ==================================================================
    Canvas {
        id: backdrop
        anchors.fill: parent
        onWidthChanged: backdropTimer.restart()
        onHeightChanged: backdropTimer.restart()
        onPaint: root.paintBackdrop(getContext("2d"), width, height)
        Timer {
            id: backdropTimer
            interval: 70
            onTriggered: backdrop.requestPaint()
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        contentWidth: width
        contentHeight: page.implicitHeight + root.pad * 2
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: !root.confirmOpen
        ScrollBar.vertical: ScrollBar {
            id: vbar
            policy: flick.contentHeight > flick.height + 1 ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
            background: Item {}
            contentItem: Rectangle {
                implicitWidth: 6
                radius: 3
                color: root.cOchre
                opacity: vbar.pressed ? 0.9 : (vbar.active ? 0.6 : 0.3)
            }
        }

        ColumnLayout {
            id: page
            width: Math.min(flick.width - root.pad * 2, 1520)
            x: Math.max(root.pad, (flick.width - width) / 2)
            y: root.pad
            spacing: root.compact ? 16 : 22

            // ---------------- header: back, title and the campaign track on one beam
            GridLayout {
                id: header
                Layout.fillWidth: true
                readonly property bool wide: page.width >= 1080
                columns: wide ? 3 : 2
                columnSpacing: 18
                rowSpacing: 12
                InkButton {
                    id: backBtn
                    text: qsTranslate("RoguelikeScene", "Back")
                    glyph: "back"
                    tone: 1
                    hc: root.highContrast
                    implicitHeight: root.compact ? 38 : 42
                    onClicked: root.goHome()
                    onActiveFocusChanged: if (activeFocus) root.ensureVisible(backBtn)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Text {
                        Layout.fillWidth: true
                        text: qsTranslate("RoguelikeScene", "Roguelike Expedition")
                        visible: !(root.phase === "idle" && root.available)
                        color: root.cIvory
                        font.family: root.displayFont
                        font.pixelSize: root.compact ? 20 : 24
                        font.letterSpacing: 2
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                    }
                    Rectangle {
                        visible: !(root.phase === "idle" && root.available)
                        Layout.preferredWidth: 72
                        Layout.preferredHeight: 2
                        color: root.cCinnabar
                        opacity: 0.85
                    }
                }

                // campaign track: two bronze coins and the war banner
                Item {
                    id: track
                    visible: root.showsTrack && root.available
                    Layout.columnSpan: header.wide ? 1 : 2
                    Layout.alignment: header.wide ? (Qt.AlignRight | Qt.AlignVCenter) : Qt.AlignHCenter
                    Layout.preferredWidth: header.wide ? Math.min(600, page.width * 0.42) : Math.min(page.width, 720)
                    implicitHeight: nodeSize + 38
                    readonly property real nodeSize: root.compact ? 36 : 44
                    readonly property real roadY: nodeSize / 2 + 4
                    function nodeX(i) { return nodeSize + i * (width - nodeSize * 2) / 2 }
                    Canvas {
                        id: road
                        anchors.fill: parent
                        property int done: Math.min(2, root.phase === "victory" ? 2 : root.victories)
                        onDoneChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onPaint: {
                            var ctx = getContext("2d")
                            ctx.reset()
                            var y = track.roadY
                            for (var i = 0; i < 2; ++i) {
                                var x1 = track.nodeX(i) + track.nodeSize * 0.6
                                var x2 = track.nodeX(i + 1) - track.nodeSize * (i === 1 ? 0.75 : 0.6)
                                var doneSeg = i < road.done
                                ctx.strokeStyle = doneSeg ? (root.highContrast ? "#ff5a3c" : "rgba(190,62,44,0.9)") : (root.highContrast ? "#ffd27a" : "rgba(195,154,85,0.45)")
                                ctx.lineWidth = doneSeg ? 3 : 2
                                ctx.lineCap = "round"
                                ctx.beginPath()
                                if (doneSeg) {
                                    ctx.moveTo(x1, y)
                                    ctx.quadraticCurveTo((x1 + x2) / 2, y - 3, x2, y)
                                } else {
                                    for (var d = x1; d < x2; d += 10) {
                                        ctx.moveTo(d, y)
                                        ctx.lineTo(Math.min(x2, d + 5), y)
                                    }
                                }
                                ctx.stroke()
                            }
                        }
                    }
                    Repeater {
                        model: 3
                        delegate: Item {
                            id: node
                            required property int index
                            readonly property bool isBoss: index === 2
                            readonly property bool done: root.victories > index || root.phase === "victory"
                            readonly property bool lost: root.phase === "defeat" && root.stage === index + 1
                            readonly property bool current: !done && !lost && root.runActive && root.stage === index + 1
                            width: track.nodeSize * (isBoss ? 1.25 : 1)
                            height: width
                            x: track.nodeX(index) - width / 2
                            y: track.roadY - height / 2
                            Rectangle {
                                anchors.fill: parent
                                anchors.margins: -7
                                radius: width / 2
                                color: "transparent"
                                border.width: 2
                                border.color: root.cFocus
                                visible: node.current
                                SequentialAnimation on opacity {
                                    running: node.current && root.visible
                                    loops: Animation.Infinite
                                    NumberAnimation { from: 0.95; to: 0.35; duration: 1100; easing.type: Easing.InOutSine }
                                    NumberAnimation { from: 0.35; to: 0.95; duration: 1100; easing.type: Easing.InOutSine }
                                }
                            }
                            Emblem {
                                anchors.fill: parent
                                kind: node.isBoss ? "banner" : "coin"
                                ink: node.isBoss ? root.cIvory : root.cBronze
                                cut: root.cLacquer
                                seal: root.cCinnabar
                                opacity: node.done || node.current || node.lost ? 1 : 0.5
                            }
                            SealStamp {
                                visible: node.done
                                width: node.width * 0.55
                                height: width
                                x: node.width * 0.55
                                y: node.height * 0.45
                                rotation: -10
                                fill: root.cCinnabar
                                cut: root.cIvory
                            }
                            Canvas {
                                visible: node.lost
                                anchors.fill: parent
                                onPaint: {
                                    var ctx = getContext("2d")
                                    ctx.reset()
                                    ctx.strokeStyle = root.highContrast ? "#ff5a3c" : "#d0442f"
                                    ctx.lineWidth = 4
                                    ctx.lineCap = "round"
                                    ctx.beginPath()
                                    ctx.moveTo(width * 0.15, height * 0.2); ctx.lineTo(width * 0.85, height * 0.85)
                                    ctx.moveTo(width * 0.82, height * 0.18); ctx.lineTo(width * 0.2, height * 0.8)
                                    ctx.stroke()
                                }
                            }
                            Text {
                                anchors.horizontalCenter: parent.horizontalCenter
                                y: parent.height + (node.current ? 9 : (node.isBoss ? 2 : 6))
                                text: node.isBoss ? qsTranslate("RoguelikeScene", "Boss")
                                                  : (node.current ? qsTranslate("RoguelikeScene", "Battle %1 of 3").arg(node.index + 1) : String(node.index + 1))
                                color: node.current ? root.cIvory : root.cIvoryDim
                                font.pixelSize: root.fsSmall
                                font.bold: node.current
                                textFormat: Text.PlainText
                            }
                        }
                    }
                }

            }

            // ---------------- body: dossier + orders
            GridLayout {
                id: body
                Layout.fillWidth: true
                columns: (root.showsStatus && !root.stackStatus && page.width >= 900) ? 2 : 1
                columnSpacing: 28
                rowSpacing: root.compact ? 16 : 22

                // ---- the general's dossier (status)
                Rectangle {
                    id: statusPanel
                    visible: root.showsStatus && root.available
                    Layout.alignment: Qt.AlignTop
                    Layout.fillWidth: body.columns === 1
                    Layout.preferredWidth: body.columns === 2 ? 310 : -1
                    implicitHeight: statusGrid.implicitHeight + statusPanel.inset * 2
                    readonly property real inset: root.compact ? 14 : 20
                    readonly property bool wide: root.stackStatus && !root.compact && statusPanel.width >= 760
                    color: root.cLacquer
                    radius: 2
                    border.width: root.highContrast ? 2 : 1
                    border.color: root.highContrast ? root.cIvory : Qt.rgba(0.6, 0.42, 0.25, 0.6)

                    Rectangle {
                        width: 7
                        height: parent.height
                        color: root.cCinnabar
                        Repeater {
                            model: Math.max(0, Math.floor((statusPanel.height - 12) / 16))
                            delegate: Rectangle {
                                required property int index
                                x: 3
                                y: 8 + index * 16
                                width: 1
                                height: 8
                                color: "#f0d9b0"
                                opacity: 0.55
                            }
                        }
                    }

                    GridLayout {
                        id: statusGrid
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: statusPanel.inset
                        anchors.leftMargin: statusPanel.inset + 8
                        columns: statusPanel.wide ? (root.eliteSupply > 0 ? 4 : 3) : 2
                        columnSpacing: 18
                        rowSpacing: 14

                        Rectangle {
                            id: portraitFrame
                            Layout.alignment: Qt.AlignTop
                            Layout.preferredWidth: root.compact ? 76 : 100
                            Layout.preferredHeight: Math.round(Layout.preferredWidth * 1.3)
                            color: "#0d0907"
                            border.width: 1
                            border.color: root.cOchre
                            GeneralArt {
                                anchors.fill: parent
                                anchors.margins: 3
                                home: root.home
                                generalId: root.heroId
                                preferFull: false
                                ink: root.cIvoryDim
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignTop
                            spacing: 8
                            Text {
                                Layout.fillWidth: true
                                text: root.heroName
                                color: root.cIvory
                                font.family: root.displayFont
                                font.pixelSize: root.compact ? 24 : 28
                                wrapMode: Text.Wrap
                                textFormat: Text.PlainText
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 4
                                visible: root.maxHp > 0
                                Repeater {
                                    model: Math.min(root.maxHp, 12)
                                    delegate: HpBead {
                                        required property int index
                                        filled: index < root.hp
                                        hc: root.highContrast
                                        width: root.compact ? 16 : 19
                                        height: root.compact ? 19 : 22
                                    }
                                }
                            }
                            Text {
                                visible: root.maxHp > 0
                                text: qsTranslate("RoguelikeScene", "HP %1/%2").arg(root.hp).arg(root.maxHp)
                                color: root.cIvory
                                font.pixelSize: root.fsBody
                                font.bold: true
                                textFormat: Text.PlainText
                            }
                            Repeater {
                                model: root.statLines
                                delegate: RowLayout {
                                    required property var modelData
                                    Layout.fillWidth: true
                                    spacing: 9
                                    Rectangle {
                                        Layout.preferredWidth: 6
                                        Layout.preferredHeight: 6
                                        rotation: 45
                                        color: root.cOchre
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: String(parent.modelData)
                                        color: root.cIvoryDim
                                        font.pixelSize: root.fsBody
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                    }
                                }
                            }
                        }

                        Rectangle {
                            visible: root.eliteSupply > 0
                            Layout.columnSpan: statusPanel.wide ? 1 : 2
                            Layout.alignment: Qt.AlignTop
                            Layout.preferredWidth: statusPanel.wide ? 260 : -1
                            Layout.fillWidth: !statusPanel.wide
                            implicitHeight: eliteText.implicitHeight + 14
                            color: Qt.rgba(0.7, 0.22, 0.16, 0.18)
                            border.width: 1
                            border.color: Qt.rgba(0.85, 0.35, 0.25, 0.55)
                            radius: 2
                            Text {
                                id: eliteText
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                text: qsTranslate("RoguelikeScene", "Includes elite supply +%1 for the next battle").arg(root.eliteSupply)
                                color: root.cCinnabarText
                                font.pixelSize: root.fsSmall + 1
                                wrapMode: Text.Wrap
                                textFormat: Text.PlainText
                            }
                        }

                        ColumnLayout {
                            Layout.columnSpan: statusPanel.wide ? 1 : 2
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignTop
                            Layout.preferredWidth: statusPanel.wide ? 340 : -1
                            visible: root.upgrades.length > 0 || root.activeCombos.length > 0
                            spacing: 8
                            Text {
                                text: root.modernRun ? qsTranslate("RoguelikeScene", "Selected upgrades")
                                                     : qsTranslate("RoguelikeScene", "Tactics")
                                color: root.cOchre
                                font.pixelSize: root.fsSmall
                                font.letterSpacing: 1.5
                                font.bold: true
                                textFormat: Text.PlainText
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 6
                                Repeater {
                                    model: root.upgrades
                                    delegate: Rectangle {
                                        id: slip
                                        required property var modelData
                                        width: Math.min(slipText.implicitWidth + 30, Math.max(120, statusGrid.width - 8))
                                        height: slipText.implicitHeight + 12
                                        radius: 2
                                        gradient: Gradient {
                                            orientation: Gradient.Horizontal
                                            GradientStop { position: 0; color: root.highContrast ? "#1a1410" : "#3d2b1b" }
                                            GradientStop { position: 0.5; color: root.highContrast ? "#1a1410" : "#4a3522" }
                                            GradientStop { position: 1; color: root.highContrast ? "#1a1410" : "#36261a" }
                                        }
                                        border.width: root.highContrast ? 1 : 0
                                        border.color: root.cIvory
                                        Rectangle { x: 5; width: 2; height: parent.height; color: "#1c120b"; opacity: 0.7 }
                                        Rectangle { x: parent.width - 7; width: 2; height: parent.height; color: "#1c120b"; opacity: 0.7 }
                                        Text {
                                            id: slipText
                                            anchors.centerIn: parent
                                            width: Math.min(implicitWidth, slip.width - 30)
                                            text: String(slip.modelData)
                                            color: root.cIvory
                                            font.pixelSize: root.fsSmall + 1
                                            elide: Text.ElideRight
                                            textFormat: Text.PlainText
                                        }
                                    }
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.topMargin: 6
                                spacing: 3
                                visible: root.activeCombos.length > 0
                                Accessible.role: Accessible.Grouping
                                Accessible.name: qsTranslate("RoguelikeScene", "Joint stratagems formed")

                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 1
                                    color: root.cOchre
                                    opacity: 0.4
                                    Accessible.ignored: true
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: qsTranslate("RoguelikeScene", "Joint stratagems formed")
                                    textFormat: Text.PlainText
                                    color: root.cOchre
                                    font.pixelSize: root.fsSmall
                                    font.bold: true
                                    font.letterSpacing: 2
                                    Accessible.ignored: true
                                }
                                Repeater {
                                    model: root.activeCombos
                                    delegate: RowLayout {
                                        id: comboLine
                                        required property string modelData
                                        Layout.fillWidth: true
                                        spacing: 4

                                        Text {
                                            text: "※"
                                            color: root.cOchre
                                            font.pixelSize: root.fsSmall
                                            Layout.alignment: Qt.AlignTop
                                            Accessible.ignored: true
                                        }
                                        Text {
                                            Layout.fillWidth: true
                                            text: comboLine.modelData
                                            textFormat: Text.PlainText
                                            color: root.cIvory
                                            font.pixelSize: root.fsSmall
                                            wrapMode: Text.Wrap
                                            Accessible.role: Accessible.StaticText
                                            Accessible.name: text
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // ---- the orders column
                ColumnLayout {
                    id: mainCol
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: root.compact ? 16 : 20

                    // Opening: an unrolled campaign scroll
                    Item {
                        id: openingScroll
                        visible: root.available && root.phase === "idle"
                        Layout.fillWidth: true
                        implicitHeight: scrollGrid.implicitHeight + (root.compact ? 56 : 80)
                        readonly property bool side: width >= 720

                        PaperSheet {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            seed: 3
                            hc: root.highContrast
                        }
                        Repeater {
                            model: 2
                            delegate: Rectangle {
                                required property int index
                                x: index === 0 ? 0 : openingScroll.width - width
                                y: -6
                                width: root.compact ? 16 : 20
                                height: openingScroll.height + 12
                                radius: width / 2
                                gradient: Gradient {
                                    orientation: Gradient.Horizontal
                                    GradientStop { position: 0; color: "#2a1a0e" }
                                    GradientStop { position: 0.45; color: "#7a5230" }
                                    GradientStop { position: 1; color: "#2a1a0e" }
                                }
                                Rectangle { anchors.horizontalCenter: parent.horizontalCenter; y: -4; width: parent.width + 6; height: 10; radius: 5; color: "#c39a55" }
                                Rectangle { anchors.horizontalCenter: parent.horizontalCenter; y: parent.height - 6; width: parent.width + 6; height: 10; radius: 5; color: "#c39a55" }
                            }
                        }
                        GridLayout {
                            id: scrollGrid
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: root.compact ? 34 : 56
                            anchors.rightMargin: root.compact ? 34 : 56
                            columns: openingScroll.side ? 2 : 1
                            columnSpacing: 36
                            rowSpacing: 14
                            Emblem {
                                kind: "map"
                                Layout.preferredWidth: openingScroll.side ? Math.min(440, openingScroll.width * 0.45) : -1
                                Layout.fillWidth: !openingScroll.side
                                Layout.preferredHeight: openingScroll.side ? Math.min(220, openingScroll.width * 0.225) : Math.max(130, (openingScroll.width - 70) * 0.45)
                                ink: root.cPaperInk
                                cut: root.cPaper
                                seal: root.cCinnabar
                                wash: root.familyInk("strategy")
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 12
                                Text {
                                    Layout.fillWidth: true
                                    text: qsTranslate("RoguelikeScene", "Roguelike Expedition")
                                    color: root.cPaperInk
                                    font.family: root.displayFont
                                    font.pixelSize: root.compact ? 32 : 44
                                    wrapMode: Text.Wrap
                                    textFormat: Text.PlainText
                                }
                                Rectangle {
                                    Layout.preferredWidth: 90
                                    Layout.preferredHeight: 3
                                    color: root.cCinnabar
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: root.introText
                                    color: root.cPaperInkSoft
                                    font.pixelSize: root.compact ? 15 : 17
                                    lineHeight: 1.2
                                    wrapMode: Text.Wrap
                                    textFormat: Text.PlainText
                                }
                            }
                        }
                    }

                    // Phase heading
                    ColumnLayout {
                        id: headingBlock
                        visible: root.headingText.length > 0 && !(root.phase === "idle" && root.available)
                        Layout.fillWidth: true
                        spacing: 6
                        Text {
                            visible: text.length > 0
                            Layout.fillWidth: true
                            text: root.eyebrowText
                            color: root.cCinnabarText
                            font.pixelSize: root.fsSmall + 1
                            font.letterSpacing: 2
                            font.bold: true
                            textFormat: Text.PlainText
                        }
                        Text {
                            Layout.fillWidth: true
                            text: root.headingText
                            color: root.cIvory
                            font.family: root.displayFont
                            font.pixelSize: root.compact ? 28 : 38
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                        }
                        Text {
                            visible: text.length > 0
                            Layout.fillWidth: true
                            text: root.subtitleText
                            color: root.cIvoryDim
                            font.pixelSize: root.compact ? 15 : 16
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                        }
                    }

                    // Error from the run
                    Rectangle {
                        visible: root.errorText.length > 0
                        Layout.fillWidth: true
                        implicitHeight: errText.implicitHeight + 22
                        color: Qt.rgba(0.45, 0.1, 0.07, 0.35)
                        border.width: 1
                        border.color: root.cCinnabar
                        radius: 2
                        Rectangle { width: 4; height: parent.height; color: root.cCinnabar }
                        Text {
                            id: errText
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.leftMargin: 18
                            anchors.rightMargin: 14
                            text: root.errorText
                            color: root.cIvory
                            font.pixelSize: root.fsBody
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                        }
                    }

                    // Battle / outcome emblem on the war table
                    Item {
                        visible: root.available && (root.phase === "battle" || root.finished)
                        Layout.fillWidth: true
                        implicitHeight: root.compact ? 170 : 230
                        Emblem {
                            anchors.centerIn: parent
                            width: parent.implicitHeight
                            height: width
                            kind: root.phase === "victory" ? "victory" : (root.phase === "defeat" ? "defeat" : "battle")
                            ink: root.cIvory
                            cut: root.cIvory
                            seal: root.cCinnabar
                            wash: root.phase === "victory" ? "transparent" : Qt.rgba(0.77, 0.55, 0.3, 0.45)
                        }
                    }

                    ExpeditionOrders {
                        id: orders
                        visible: root.available && root.choosingUpgrade && root.options.length > 0
                        Layout.fillWidth: true
                        offers: visible ? root.options : []
                        highContrast: root.highContrast
                        compact: root.compact
                        displayFont: root.displayFont
                        pending: root.pending
                        onPicked: (optionId, optionIndex) => root.chooseOption(optionId, optionIndex)
                        onRerollRequested: (optionId) => {
                            if (root.choosingUpgrade)
                                root.send(function() { root.run.rerollReward(optionId) })
                        }
                        onRequestReveal: (item) => root.ensureVisible(item)
                    }

                    // General banners and battle routes use the campaign artwork.
                    GridLayout {
                        id: optionGrid
                        visible: optionRepeater.count > 0
                        Layout.fillWidth: true
                        readonly property int gap: root.compact ? 16 : 24
                        readonly property real minCard: root.phase === "hero" ? 250 : (root.phase === "route" ? 290 : 230)
                        readonly property int count: optionRepeater.count
                        columns: {
                            // All choices side by side, or one per row: never an orphaned third.
                            var n = Math.max(1, Math.min(3, optionGrid.count))
                            return optionGrid.width >= n * minCard + (n - 1) * gap ? n : 1
                        }
                        columnSpacing: gap
                        rowSpacing: gap + 6

                        Repeater {
                            id: optionRepeater
                            model: root.phase === "hero" || root.phase === "route" ? root.options : []

                            delegate: Item {
                                id: card
                                required property var modelData
                                required property int index
                                readonly property string optId: modelData && modelData.id !== undefined ? String(modelData.id) : ""
                                readonly property string optTitle: modelData && modelData.title ? String(modelData.title) : ""
                                readonly property string optDesc: modelData && modelData.description ? String(modelData.description) : ""
                                readonly property string optDetail: modelData && modelData.detail ? String(modelData.detail) : ""
                                readonly property string optGeneral: modelData && modelData.generalId ? String(modelData.generalId) : ""
                                readonly property string optFamily: modelData && modelData.family ? String(modelData.family) : ""
                                readonly property string optFamilyLabel: modelData && modelData.familyLabel ? String(modelData.familyLabel) : ""
                                readonly property string kind: root.phase
                                readonly property bool hovered: hit.containsMouse
                                readonly property bool lit: (activeFocus || hovered) && !root.pending
                                readonly property bool committed: root.committedIndex === index
                                readonly property color famColor: root.familyColor(optFamily)
                                readonly property color famInk: root.familyInk(optFamily)

                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Layout.preferredWidth: 100
                                Layout.minimumWidth: 0
                                implicitHeight: face.implicitHeight
                                activeFocusOnTab: true
                                opacity: root.pending && !committed ? 0.55 : 1
                                Behavior on opacity { NumberAnimation { duration: 160 } }

                                Accessible.role: Accessible.Button
                                Accessible.name: optTitle + (optFamilyLabel.length > 0 ? ", " + optFamilyLabel : "")
                                Accessible.description: root.plain(optDesc)
                                Accessible.onPressAction: card.activate()

                                function activate() {
                                    if (!root.canSend() || card.optId.length === 0)
                                        return
                                    root.committedIndex = card.index
                                    root.chooseOption(card.optId, card.index)
                                }
                                onActiveFocusChanged: {
                                    if (activeFocus) {
                                        root.lastOptionIndex = card.index
                                        root.ensureVisible(card)
                                    }
                                }
                                Keys.onPressed: function(event) {
                                    switch (event.key) {
                                    case Qt.Key_Left:
                                    case Qt.Key_Up:
                                        root.moveOption(card.index, -1)
                                        event.accepted = true
                                        break
                                    case Qt.Key_Right:
                                    case Qt.Key_Down:
                                        root.moveOption(card.index, 1)
                                        event.accepted = true
                                        break
                                    case Qt.Key_Return:
                                    case Qt.Key_Enter:
                                    case Qt.Key_Space:
                                        if (!event.isAutoRepeat)
                                            card.activate()
                                        event.accepted = true
                                        break
                                    }
                                }

                                // Orders are laid down one after another; only position animates,
                                // so a stalled animation can never hide content.
                                property real settle
                                NumberAnimation on settle {
                                    from: 0
                                    to: 1
                                    duration: 240 + card.index * 90
                                    easing.type: Easing.OutCubic
                                }
                                transform: Translate {
                                    y: (card.lit ? -4 : 0) + (1 - card.settle) * 16
                                    Behavior on y { enabled: card.settle >= 1; NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
                                }

                                // ---------- general: a hanging war banner with full art
                                Component {
                                    id: heroFace
                                    Item {
                                        id: hf
                                        readonly property bool side: card.width >= 520 && optionGrid.columns === 1
                                        readonly property real notch: 22
                                        implicitHeight: 26 + heroGrid.implicitHeight + 20 + notch + 10
                                        ClothBanner {
                                            anchors.fill: parent
                                            anchors.topMargin: 2
                                            notch: hf.notch
                                            hc: root.highContrast
                                            lit: card.lit
                                            accent: card.famColor
                                        }
                                        Rectangle {
                                            x: -8
                                            y: -3
                                            width: parent.width + 16
                                            height: 10
                                            radius: 5
                                            gradient: Gradient {
                                                GradientStop { position: 0; color: "#8a5d36" }
                                                GradientStop { position: 0.5; color: "#5a3a22" }
                                                GradientStop { position: 1; color: "#2e1d12" }
                                            }
                                            Rectangle { x: -2; y: -2; width: 14; height: 14; radius: 7; color: "#c39a55" }
                                            Rectangle { x: parent.width - 12; y: -2; width: 14; height: 14; radius: 7; color: "#c39a55" }
                                        }
                                        GridLayout {
                                            id: heroGrid
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.leftMargin: 16
                                            anchors.rightMargin: 16
                                            anchors.topMargin: 26
                                            columns: hf.side ? 2 : 1
                                            columnSpacing: 20
                                            rowSpacing: 14

                                            Item {
                                                id: artBox
                                                Layout.alignment: Qt.AlignTop
                                                Layout.fillWidth: !hf.side
                                                Layout.preferredWidth: hf.side ? Math.round(hf.width * 0.42) : -1
                                                Layout.preferredHeight: hf.side ? Math.max(340, heroText.implicitHeight)
                                                                                : Math.round(Math.min(440, Math.max(300, (hf.width - 32) * 1.12)))
                                                clip: true
                                                GeneralArt {
                                                    anchors.fill: parent
                                                    home: root.home
                                                    generalId: card.optGeneral
                                                    preferFull: true
                                                    family: card.optFamily
                                                    variant: card.index
                                                    ink: root.cIvoryDim
                                                    bg: "#120d0a"
                                                    wash: card.famColor
                                                }
                                                Rectangle {
                                                    anchors.left: parent.left
                                                    anchors.right: parent.right
                                                    anchors.bottom: parent.bottom
                                                    height: Math.max(nameBlock.implicitHeight + 70, parent.height * 0.42)
                                                    gradient: Gradient {
                                                        GradientStop { position: 0; color: "transparent" }
                                                        GradientStop { position: 0.55; color: Qt.rgba(0.07, 0.05, 0.04, 0.82) }
                                                        GradientStop { position: 1; color: root.highContrast ? "#000000" : "#120d0a" }
                                                    }
                                                }
                                                Rectangle {
                                                    anchors.fill: parent
                                                    color: "transparent"
                                                    border.width: 1
                                                    border.color: Qt.rgba(0.77, 0.6, 0.33, card.lit ? 0.75 : 0.35)
                                                }
                                                ColumnLayout {
                                                    id: nameBlock
                                                    anchors.left: parent.left
                                                    anchors.right: parent.right
                                                    anchors.bottom: parent.bottom
                                                    anchors.margins: 14
                                                    spacing: 6
                                                    Text {
                                                        Layout.fillWidth: true
                                                        text: card.optTitle
                                                        color: root.cIvory
                                                        font.family: root.displayFont
                                                        font.pixelSize: root.compact ? 30 : 36
                                                        wrapMode: Text.Wrap
                                                        style: Text.Raised
                                                        styleColor: "#000000"
                                                        textFormat: Text.PlainText
                                                    }
                                                    RowLayout {
                                                        spacing: 8
                                                        visible: card.optFamilyLabel.length > 0
                                                        Emblem {
                                                            Layout.preferredWidth: 30
                                                            Layout.preferredHeight: 30
                                                            family: card.optFamily
                                                            variant: card.index
                                                            ink: card.famColor
                                                            cut: "#120d0a"
                                                            seal: root.cCinnabar
                                                        }
                                                        Text {
                                                            text: card.optFamilyLabel
                                                            color: card.famColor
                                                            font.pixelSize: root.fsBody
                                                            font.bold: true
                                                            font.letterSpacing: 1
                                                            textFormat: Text.PlainText
                                                        }
                                                    }
                                                }
                                            }
                                            ColumnLayout {
                                                id: heroText
                                                Layout.fillWidth: true
                                                Layout.alignment: Qt.AlignTop
                                                spacing: 10
                                                Text {
                                                    Layout.fillWidth: true
                                                    visible: text.length > 0
                                                    text: card.optDesc
                                                    color: root.cIvory
                                                    linkColor: root.cOchre
                                                    font.pixelSize: root.fsBody
                                                    lineHeight: 1.18
                                                    wrapMode: Text.Wrap
                                                    textFormat: Text.RichText
                                                }
                                                Rectangle {
                                                    visible: card.optDetail.length > 0
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 1
                                                    color: root.cOchre
                                                    opacity: 0.4
                                                }
                                                Text {
                                                    Layout.fillWidth: true
                                                    visible: card.optDetail.length > 0
                                                    text: card.optDetail
                                                    color: root.cIvoryDim
                                                    linkColor: root.cOchre
                                                    font.pixelSize: root.fsSmall + 1
                                                    lineHeight: 1.15
                                                    wrapMode: Text.Wrap
                                                    textFormat: Text.AutoText
                                                }
                                            }
                                        }
                                    }
                                }

                                // ---------- route: a dispatch order on paper, with the enemy's likeness
                                Component {
                                    id: routeFace
                                    Item {
                                        id: rf
                                        readonly property bool side: card.width >= 440
                                        implicitHeight: routeGrid.implicitHeight + 46
                                        PaperSheet {
                                            anchors.fill: parent
                                            seed: 31 + card.index * 7
                                            hc: root.highContrast
                                            lit: card.lit
                                        }
                                        Rectangle {
                                            x: 16
                                            y: 10
                                            width: parent.width - 32
                                            height: 3
                                            color: card.famInk
                                            opacity: 0.8
                                        }
                                        GridLayout {
                                            id: routeGrid
                                            anchors.left: parent.left
                                            anchors.right: parent.right
                                            anchors.top: parent.top
                                            anchors.leftMargin: 22
                                            anchors.rightMargin: 22
                                            anchors.topMargin: 26
                                            columns: rf.side ? 2 : 1
                                            columnSpacing: 20
                                            rowSpacing: 14

                                            Rectangle {
                                                Layout.alignment: Qt.AlignTop
                                                Layout.preferredWidth: rf.side ? Math.min(200, rf.width * 0.36) : -1
                                                Layout.fillWidth: !rf.side
                                                Layout.preferredHeight: rf.side ? Math.max(230, routeText.implicitHeight) : 200
                                                color: "#15100c"
                                                border.width: 2
                                                border.color: root.cPaperInk
                                                GeneralArt {
                                                    anchors.fill: parent
                                                    anchors.margins: 3
                                                    home: root.home
                                                    generalId: card.optGeneral
                                                    preferFull: true
                                                    family: card.optFamily
                                                    variant: card.index
                                                    ink: "#d8c8a6"
                                                    wash: card.famColor
                                                }
                                                SealStamp {
                                                    visible: root.stage === 3
                                                    x: 8
                                                    y: 8
                                                    rotation: -6
                                                    text: qsTranslate("RoguelikeScene", "Boss")
                                                    faceFont: root.displayFont
                                                    pixelSize: 16
                                                    fill: root.cCinnabar
                                                    cut: "#f6e9cc"
                                                }
                                            }
                                            ColumnLayout {
                                                id: routeText
                                                Layout.fillWidth: true
                                                Layout.alignment: Qt.AlignTop
                                                spacing: 8
                                                RowLayout {
                                                    spacing: 10
                                                    Emblem {
                                                        Layout.preferredWidth: 46
                                                        Layout.preferredHeight: 46
                                                        family: card.optFamily
                                                        variant: card.index
                                                        ink: root.cPaperInk
                                                        cut: root.cPaper
                                                        seal: root.cCinnabar
                                                        wash: card.famColor
                                                    }
                                                    Text {
                                                        visible: text.length > 0
                                                        text: card.optFamilyLabel
                                                        color: card.famInk
                                                        font.pixelSize: root.fsBody
                                                        font.bold: true
                                                        font.letterSpacing: 1
                                                        textFormat: Text.PlainText
                                                    }
                                                }
                                                Text {
                                                    Layout.fillWidth: true
                                                    text: card.optTitle
                                                    color: root.cPaperInk
                                                    font.family: root.displayFont
                                                    font.pixelSize: root.compact ? 24 : 28
                                                    wrapMode: Text.Wrap
                                                    textFormat: Text.PlainText
                                                }
                                                Text {
                                                    Layout.fillWidth: true
                                                    visible: text.length > 0
                                                    text: card.optDesc
                                                    color: root.cPaperInkSoft
                                                    font.pixelSize: root.fsBody + 1
                                                    lineHeight: 1.15
                                                    wrapMode: Text.Wrap
                                                    textFormat: Text.PlainText
                                                }
                                                Rectangle {
                                                    visible: card.optDetail.length > 0
                                                    Layout.fillWidth: true
                                                    Layout.preferredHeight: 1
                                                    color: root.cPaperInkSoft
                                                    opacity: 0.35
                                                }
                                                Text {
                                                    Layout.fillWidth: true
                                                    visible: card.optDetail.length > 0
                                                    text: card.optDetail
                                                    color: root.cPaperInkSoft
                                                    font.pixelSize: root.fsSmall + 1
                                                    lineHeight: 1.12
                                                    wrapMode: Text.Wrap
                                                    textFormat: Text.AutoText
                                                }
                                            }
                                        }
                                    }
                                }

                                Loader {
                                    id: face
                                    anchors.fill: parent
                                    sourceComponent: card.kind === "hero" ? heroFace : routeFace
                                }

                                Rectangle {
                                    anchors.fill: parent
                                    anchors.margins: -7
                                    anchors.topMargin: card.kind === "hero" ? -12 : -7
                                    radius: 4
                                    color: "transparent"
                                    border.width: root.highContrast ? 3 : 2
                                    border.color: root.cFocus
                                    visible: card.activeFocus
                                }

                                Emblem {
                                    id: commitSeal
                                    visible: card.committed
                                    kind: "victory"
                                    width: 64
                                    height: 64
                                    x: card.width - width - 14
                                    y: 18
                                    rotation: -8
                                    seal: root.cCinnabar
                                    cut: "#f6e9cc"
                                    scale: visible ? 1 : 1.5
                                    Behavior on scale { NumberAnimation { duration: 180; easing.type: Easing.OutBack } }
                                }

                                MouseArea {
                                    id: hit
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: root.pending ? Qt.ArrowCursor : Qt.PointingHandCursor
                                    onClicked: {
                                        card.forceActiveFocus()
                                        card.activate()
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        visible: root.available && root.choosing && root.options.length === 0
                        Layout.fillWidth: true
                        text: qsTranslate("RoguelikeScene", "No options were provided.")
                        color: root.cIvoryDim
                        font.pixelSize: root.fsBody + 1
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                    }

                    // Commands
                    RowLayout {
                        id: actions
                        Layout.fillWidth: true
                        Layout.topMargin: 6
                        spacing: 18
                        visible: root.showPrimary || root.showAbandon
                        Item { Layout.fillWidth: root.phase === "idle" || root.phase === "battle" || root.finished }
                        InkButton {
                            id: primaryBtn
                            visible: root.showPrimary
                            tone: 0
                            hc: root.highContrast
                            text: root.primaryLabel
                            enabled: !root.pending
                            fontSize: root.compact ? 16 : 18
                            implicitHeight: root.compact ? 46 : 54
                            leftPadding: 34
                            rightPadding: 34
                            onClicked: root.primaryAction()
                            onActiveFocusChanged: if (activeFocus) root.ensureVisible(primaryBtn)
                            KeyNavigation.right: abandonBtn
                        }
                        InkButton {
                            id: abandonBtn
                            visible: root.showAbandon
                            tone: 2
                            hc: root.highContrast
                            text: qsTranslate("RoguelikeScene", "Abandon run")
                            enabled: !root.pending
                            onClicked: confirmLayer.open()
                            onActiveFocusChanged: if (activeFocus) root.ensureVisible(abandonBtn)
                            KeyNavigation.left: primaryBtn
                        }
                        Item { Layout.fillWidth: true }
                    }
                }
            }

            Text {
                visible: root.showSeed
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignRight
                text: qsTranslate("RoguelikeScene", "Seed %1").arg(root.seed)
                color: root.cIvoryDim
                opacity: 0.8
                font.pixelSize: 12
                textFormat: Text.PlainText
            }
        }
    }

    // ------------------------------------------------------------------
    // Abandon confirmation: an edict unrolled over the tent
    // ------------------------------------------------------------------
    Item {
        id: confirmLayer
        anchors.fill: parent
        z: 100
        visible: root.confirmOpen

        function open() {
            if (!root.showAbandon)
                return
            root.confirmOpen = true
            cancelBtn.forceActiveFocus()
        }
        function close() {
            if (!root.confirmOpen)
                return
            root.confirmOpen = false
            Qt.callLater(function() {
                if (!root.visible)
                    return
                if (root.showAbandon && abandonBtn.visible)
                    abandonBtn.forceActiveFocus()
                else
                    root.takeKeyboard()
            })
        }

        Rectangle {
            anchors.fill: parent
            color: Qt.rgba(0.03, 0.02, 0.015, 0.8)
        }
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.AllButtons
            onClicked: confirmLayer.close()
            onWheel: function(wheel) { wheel.accepted = true }
        }

        Item {
            id: edict
            width: Math.min(500, parent.width - 32)
            height: edictCol.implicitHeight + 76
            anchors.centerIn: parent
            Accessible.role: Accessible.Dialog
            Accessible.name: qsTranslate("RoguelikeScene", "Abandon this expedition?")
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
            }
            PaperSheet {
                anchors.fill: parent
                anchors.topMargin: 8
                anchors.bottomMargin: 8
                seed: 77
                hc: root.highContrast
            }
            Repeater {
                model: 2
                delegate: Rectangle {
                    required property int index
                    x: -10
                    y: index === 0 ? 0 : edict.height - height
                    width: edict.width + 20
                    height: 16
                    radius: 8
                    gradient: Gradient {
                        GradientStop { position: 0; color: "#7a5230" }
                        GradientStop { position: 1; color: "#2a1a0e" }
                    }
                    Rectangle { x: -4; y: -2; width: 12; height: 20; radius: 4; color: "#c39a55" }
                    Rectangle { x: parent.width - 8; y: -2; width: 12; height: 20; radius: 4; color: "#c39a55" }
                }
            }
            ColumnLayout {
                id: edictCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 34
                anchors.rightMargin: 34
                anchors.topMargin: 40
                spacing: 14
                Emblem {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: 72
                    Layout.preferredHeight: 72
                    kind: "defeat"
                    ink: root.cPaperInk
                    cut: root.cPaper
                    seal: root.cCinnabar
                }
                Text {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTranslate("RoguelikeScene", "Abandon this expedition?")
                    color: root.cPaperInk
                    font.family: root.displayFont
                    font.pixelSize: root.compact ? 24 : 28
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                }
                Text {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTranslate("RoguelikeScene", "The current run ends and its progress is lost.")
                    color: root.cPaperInkSoft
                    font.pixelSize: root.fsBody + 1
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                }
                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 8
                    spacing: 16
                    InkButton {
                        id: cancelBtn
                        tone: 1
                        hc: root.highContrast
                        text: qsTranslate("RoguelikeScene", "Cancel")
                        onClicked: confirmLayer.close()
                        KeyNavigation.tab: confirmAbandonBtn
                        KeyNavigation.backtab: confirmAbandonBtn
                        KeyNavigation.right: confirmAbandonBtn
                    }
                    InkButton {
                        id: confirmAbandonBtn
                        tone: 0
                        hc: root.highContrast
                        text: qsTranslate("RoguelikeScene", "Abandon run")
                        enabled: !root.pending
                        onClicked: {
                            root.abandonRun()
                            confirmLayer.close()
                        }
                        KeyNavigation.tab: cancelBtn
                        KeyNavigation.backtab: cancelBtn
                        KeyNavigation.left: cancelBtn
                    }
                }
            }
        }
    }
}
