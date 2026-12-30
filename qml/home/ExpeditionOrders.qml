pragma ComponentBehavior: Bound

// ExpeditionOrders.qml — camp / reward tactic picker (2 or 3 offers).
//
// One folded silk field register on the commander's desk: a printed index of
// tactics on the left leaf (a vermilion bookmark thread hangs to the entry being
// read), the full rules of that entry on the right leaf, and one shared ink
// sketch in the style of a Han garrison map filling the free lower space.
// Narrow widths keep the same sheet, folded horizontally: index above, leaf below.
//
// Browsing (click, Tab, arrows, Space) only moves the LOCAL preview.
// Only the "Adopt this tactic" seal (click / Enter / Space on it) emits picked().

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FocusScope {
    id: root

    // ------------------------------------------------------------ public API
    property var offers: []
    property bool compact: false
    property bool highContrast: false
    property string displayFont: ""
    property bool pending: false

    signal picked(string optionId, int optionIndex)
    signal rerollRequested(string optionId)
    signal requestReveal(Item item)

    readonly property Item firstControl: root._count > 0 && indexRepeater.count > 0 ? indexRepeater.itemAt(0) : null
    readonly property Item lastControl: root._count > 0 ? adoptSeal : null

    function takeKeyboard() {
        if (root._count <= 0)
            return
        var it = indexRepeater.itemAt(Math.max(0, Math.min(root.currentIndex, indexRepeater.count - 1)))
        if (it)
            it.forceActiveFocus(Qt.TabFocusReason)
        else if (adoptSeal.enabled)
            adoptSeal.forceActiveFocus(Qt.TabFocusReason)
    }

    // ------------------------------------------------------------ local state
    property int currentIndex: 0
    property var _previousOfferIds: []
    property bool _sent: false
    property real _leafH: 0
    property real _threadY: 0

    readonly property int _count: (root.offers && typeof root.offers.length === "number") ? root.offers.length : 0
    readonly property var _current: root._offerAt(root.currentIndex)

    onOffersChanged: {
        var hadFocus = root.activeFocus
        root._sent = false
        var ids = []
        var changed = 0
        for (var i = 0; root.offers && i < root.offers.length; ++i) {
            ids.push(root.offers[i].id)
            if (ids[i] !== root._previousOfferIds[i])
                ++changed
        }
        if (ids.length !== root._previousOfferIds.length || changed > 1)
            root.currentIndex = 0
        root._previousOfferIds = ids
        Qt.callLater(root._remeasure)
        Qt.callLater(root._syncThread)
        if (hadFocus)
            Qt.callLater(root.takeKeyboard)
    }
    onCurrentIndexChanged: root._syncThread()
    onPendingChanged: if (!root.pending) root._sent = false

    function _commit() {
        if (root.pending || root._sent || root._count <= 0)
            return
        var i = Math.max(0, Math.min(root.currentIndex, root._count - 1))
        var o = root._offerAt(i)
        root._sent = true
        root.picked(root._str(o.id), i)
        // A throttled click or a synchronous save failure leaves the order available.
        if (!root.pending)
            root._sent = false
    }

    function _focusEntry(i) {
        if (indexRepeater.count <= 0)
            return
        i = Math.max(0, Math.min(i, indexRepeater.count - 1))
        var it = indexRepeater.itemAt(i)
        if (it)
            it.forceActiveFocus(Qt.TabFocusReason)
    }

    // ------------------------------------------------------------ palette
    readonly property color cPaper: highContrast ? "#fffdf7" : "#ece0c3"
    readonly property color cInk: highContrast ? "#000000" : "#231b13"
    readonly property color cInk2: highContrast ? "#141414" : "#4b3f31"
    readonly property color cInk3: highContrast ? "#222222" : "#5a4b3b"
    readonly property color cVermilion: highContrast ? "#7a0000" : "#8e2a1a"
    readonly property color cThread: highContrast ? "#7a0000" : "#a8321f"
    readonly property color cSeal: highContrast ? "#7a0000" : "#9a2e1e"
    readonly property color cSealText: highContrast ? "#ffffff" : "#fbf3e1"
    readonly property string _titleFamily: root.displayFont.length > 0 ? root.displayFont : Application.font.family

    // ------------------------------------------------------------ metrics
    readonly property bool _narrow: root.compact || root.width < 720
    readonly property real _padL: _narrow ? 18 : 30
    readonly property real _padR: _narrow ? 18 : 30
    readonly property real _padT: _narrow ? 18 : 28
    readonly property real _margin: _narrow ? 26 : 32          // index gutter for the thread
    readonly property real _indexW: _narrow ? Math.max(120, root.width - _padL - _padR)
                                            : Math.round(Math.max(240, Math.min(360, root.width * 0.31)))
    readonly property real _spineX: _padL + _indexW + 22
    readonly property real _leafX: _narrow ? _padL : _spineX + 32
    readonly property real _leafW: Math.max(120, root.width - _leafX - _padR)
    readonly property bool _sideNotes: !_narrow && _leafW >= 600 && _hasAnyNotes
    readonly property real _noteW: _sideNotes ? Math.min(250, Math.round(_leafW * 0.32)) : 0
    readonly property real _bodyW: _sideNotes ? Math.min(660, _leafW - _noteW - 34) : Math.min(700, _leafW)
    readonly property real _textRight: _leafX + (_sideNotes ? _bodyW + 34 + _noteW : _bodyW)
    readonly property real _foldY: _padT + indexCol.implicitHeight + 20
    readonly property real _leafTop: _narrow ? _foldY + 22 : _padT
    readonly property real _contentBottom: _narrow ? _leafTop + _leafH
                                                   : _padT + Math.max(indexCol.implicitHeight + _mapReserve, _leafH)
    readonly property real _bandTop: _contentBottom + (_narrow ? 16 : 26)
    readonly property real _mapReserve: (!_narrow && !highContrast) ? 120 : 0
    readonly property real _stackedSealHeight: redrawSeal.visible && adoptSeal._stretch ? redrawSeal.height + 8 : 0
    readonly property real _bandH: (_narrow ? 88 : 116) + _stackedSealHeight

    implicitWidth: 760
    implicitHeight: root._count > 0 ? Math.ceil(root._bandTop + root._bandH) : 0

    // ------------------------------------------------------------ text helpers
    function _str(v) { return (v === undefined || v === null) ? "" : String(v) }

    function _offerAt(i) {
        var o = (root._count > 0 && i >= 0 && i < root._count) ? root.offers[i] : null
        return o ? o : ({})
    }

    function _escape(s) {
        return s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }

    function _plain(s) {
        s = root._str(s)
        s = s.replace(/<(script|style)[^>]*>[\s\S]*?<\/\1\s*>/gi, "")
        s = s.replace(/<\s*br\s*\/?>/gi, "\n").replace(/<\/\s*(p|li)\s*>/gi, "\n")
        s = s.replace(/<[^>]*>/g, "")
        s = s.replace(/&nbsp;/g, " ").replace(/&lt;/g, "<").replace(/&gt;/g, ">")
             .replace(/&quot;/g, "\"").replace(/&#39;/g, "'").replace(/&amp;/g, "&")
        return s.replace(/[ \t]+\n/g, "\n").replace(/\n{3,}/g, "\n\n").trim()
    }

    // Detail may be trusted rules HTML; keep only StyledText-safe structure.
    function _rich(s) {
        s = root._str(s).trim()
        if (!/<[a-zA-Z\/!]/.test(s))
            return root._escape(s).replace(/\r?\n/g, "<br>")
        s = s.replace(/<(script|style)[^>]*>[\s\S]*?<\/\1\s*>/gi, "")
        s = s.replace(/<!--[\s\S]*?-->/g, "")
        var keep = { b: "b", strong: "b", i: "i", em: "i", u: "u", ul: "ul", ol: "ol", li: "li", sup: "sup", sub: "sub" }
        s = s.replace(/<\s*(\/?)\s*([a-zA-Z0-9]+)[^>]*>/g, function (m, close, tag) {
            tag = tag.toLowerCase()
            if (tag === "br")
                return "<br>"
            if (tag === "p" || tag === "div")
                return close ? "<br>" : ""
            if (keep[tag])
                return "<" + close + keep[tag] + ">"
            return ""
        })
        return s.replace(/(<br>\s*){3,}/g, "<br><br>").replace(/^(\s*<br>)+|(<br>\s*)+$/g, "")
    }

    function _bodyOf(o) {
        var d = root._str(o.detail).trim()
        return d.length > 0 ? d : root._str(o.description)
    }

    function _shortOf(o) {
        var s = root._plain(o.description)
        return s.length > 0 ? s : root._plain(o.detail)
    }

    function _familyOf(o) {
        var f = root._str(o.familyLabel).trim()
        return f.length > 0 ? f : root._str(o.family).trim()
    }

    function _dimensionOf(o) {
        return o ? root._str(o.dimensionLabel).trim() : ""
    }

    function _indexLabelOf(o, spoken) {
        var family = root._familyOf(o)
        var dimension = root._dimensionOf(o)
        if (!dimension.length) return family
        if (!family.length) return dimension
        return spoken ? qsTranslate("RoguelikeScene", "%1, %2").arg(family).arg(dimension)
                      : qsTranslate("RoguelikeScene", "%1 · %2").arg(family).arg(dimension)
    }

    function _joinList(v) {
        if (v === undefined || v === null)
            return ""
        if (typeof v === "object" && typeof v.length === "number") {
            var parts = []
            for (var i = 0; i < v.length; ++i) {
                var p = root._plain(v[i])
                if (p.length)
                    parts.push(p)
            }
            return parts.join("\n")
        }
        return root._plain(v)
    }

    function _skillChangeNotes(o) {
        var out = []
        var list = o ? o.skillChanges : undefined
        if (!list || !list.length)
            return out
        for (var i = 0; i < list.length; ++i) {
            var c = list[i]
            var skill = c ? root._str(c.skill).trim() : ""
            var before = c ? root._str(c.before).trim() : ""
            var after = c ? root._str(c.after).trim() : ""
            if (!skill.length || !before.length || !after.length)
                continue
            var lines = [qsTranslate("RoguelikeScene", "Original") + ": " + before,
                         qsTranslate("RoguelikeScene", "Enhanced") + ": " + after]
            out.push({ kind: "change", label: skill, text: lines.join("\n") })
        }
        var kindLabel = root._str(o.kindLabel).trim()
        if (out.length && kindLabel.length)
            out.unshift({ kind: "change", label: qsTranslate("RoguelikeScene", "This expedition"), text: kindLabel })
        return out
    }

    function _notesOf(o) {
        var out = []
        if (!o)
            return out
        var changes = root._skillChangeNotes(o)
        for (var c = 0; c < changes.length; ++c)
            out.push(changes[c])
        var comboNow = root._joinList(o.comboReady)
        if (comboNow.length)
            out.push({ kind: "combo", label: qsTranslate("RoguelikeScene", "Joint stratagem · on adoption"), text: comboNow })
        var comboLater = root._joinList(o.comboPaths)
        if (comboLater.length)
            out.push({ kind: "combo", label: qsTranslate("RoguelikeScene", "Joint stratagem · in reserve"), text: comboLater })
        var ins = root._joinList(o.insight)
        if (ins.length)
            out.push({ kind: "insight", label: "", text: ins })
        var syn = root._joinList(o.synergy)
        if (syn.length)
            out.push({ kind: "synergy", label: qsTranslate("RoguelikeScene", "Synergy"), text: syn })
        var con = root._joinList(o.conditions !== undefined ? o.conditions : o.condition)
        if (con.length)
            out.push({ kind: "conditions", label: qsTranslate("RoguelikeScene", "Conditions"), text: con })
        return out
    }

    readonly property var _readingKinds: ["change", "conditions", "combo", "synergy", "insight"]

    function _readingOf(o) {
        if (!o)
            return ""
        var notes = root._notesOf(o)
        var body = root._plain(root._bodyOf(o))
        var parts = body.length ? [body] : []
        for (var k = 0; k < root._readingKinds.length; ++k) {
            for (var i = 0; i < notes.length; ++i) {
                var n = notes[i]
                if (n.kind !== root._readingKinds[k])
                    continue
                var t = root._plain(n.text)
                var label = n.label || qsTranslate("RoguelikeScene", "Margin note")
                if (t.length)
                    parts.push(label + " · " + t)
            }
        }
        return parts.join("\n")
    }

    readonly property bool _hasAnyNotes: {
        var n = root._count
        for (var i = 0; i < n; ++i)
            if (root._notesOf(root.offers[i]).length > 0)
                return true
        return false
    }

    function _remeasure() {
        var h = 0
        for (var i = 0; i < leafRepeater.count; ++i) {
            var it = leafRepeater.itemAt(i)
            if (it)
                h = Math.max(h, it.implicitHeight)
        }
        if (Math.abs(h - root._leafH) > 0.5)
            root._leafH = h
    }

    function _syncThread() {
        var it = indexRepeater.itemAt(root.currentIndex)
        if (it)
            root._threadY = indexCol.y + it.y + it.topPadding + it.nameCenter
    }

    // ------------------------------------------------------------ painting
    function _rng(seed) {
        var a = seed | 0
        return function () {
            a = (a + 0x6D2B79F5) | 0
            var t = Math.imul(a ^ (a >>> 15), 1 | a)
            t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t
            return ((t ^ (t >>> 14)) >>> 0) / 4294967296
        }
    }

    function _paint(ctx, W, H) {
        ctx.reset()
        if (W < 8 || H < 8)
            return
        var hc = root.highContrast
        var R = root._rng(1931)

        // sheet outline with a slightly frayed edge
        var j = hc ? 0 : 1.3, top = 1, left = 1, right = W - 1, bottom = H - 4
        var pts = [], x, y, i
        for (x = left; x < right; x += 18) pts.push([x, top + R() * j])
        for (y = top; y < bottom; y += 18) pts.push([right - R() * j, y])
        for (x = right; x > left; x -= 18) pts.push([x, bottom - R() * j])
        for (y = bottom; y > top; y -= 18) pts.push([left + R() * j, y])
        function sheet(dx, dy) {
            ctx.beginPath()
            ctx.moveTo(pts[0][0] + dx, pts[0][1] + dy)
            for (var k = 1; k < pts.length; ++k)
                ctx.lineTo(pts[k][0] + dx, pts[k][1] + dy)
            ctx.closePath()
        }

        if (!hc) {
            ctx.fillStyle = "rgba(48,30,12,0.09)"; sheet(0, 3.5); ctx.fill()
            ctx.fillStyle = "rgba(48,30,12,0.13)"; sheet(0, 1.5); ctx.fill()
        }
        var g = ctx.createLinearGradient(0, 0, 0, H)
        g.addColorStop(0, hc ? "#fffdf7" : "#f1e6cb")
        g.addColorStop(1, hc ? "#fffdf7" : "#e9dbbc")
        ctx.fillStyle = g
        sheet(0, 0); ctx.fill()

        ctx.save()
        sheet(0, 0); ctx.clip()

        if (!hc) {
            // worn edges
            var e
            e = ctx.createLinearGradient(0, 0, 44, 0); e.addColorStop(0, "rgba(120,80,30,0.13)"); e.addColorStop(1, "rgba(120,80,30,0)")
            ctx.fillStyle = e; ctx.fillRect(0, 0, 44, H)
            e = ctx.createLinearGradient(W, 0, W - 44, 0); e.addColorStop(0, "rgba(120,80,30,0.13)"); e.addColorStop(1, "rgba(120,80,30,0)")
            ctx.fillStyle = e; ctx.fillRect(W - 44, 0, 44, H)
            e = ctx.createLinearGradient(0, 0, 0, 30); e.addColorStop(0, "rgba(120,80,30,0.10)"); e.addColorStop(1, "rgba(120,80,30,0)")
            ctx.fillStyle = e; ctx.fillRect(0, 0, W, 30)
            e = ctx.createLinearGradient(0, H, 0, H - 36); e.addColorStop(0, "rgba(120,80,30,0.14)"); e.addColorStop(1, "rgba(120,80,30,0)")
            ctx.fillStyle = e; ctx.fillRect(0, H - 36, W, 36)

            // water stains (very faint)
            for (i = 0; i < 5; ++i) {
                var cx = R() * W, cy = R() * H, r = 40 + R() * 120
                var rg = ctx.createRadialGradient(cx, cy, r * 0.15, cx, cy, r)
                rg.addColorStop(0, "rgba(150,100,45,0.045)")
                rg.addColorStop(0.8, "rgba(150,100,45,0.03)")
                rg.addColorStop(1, "rgba(150,100,45,0)")
                ctx.fillStyle = rg
                ctx.fillRect(cx - r, cy - r, r * 2, r * 2)
            }

            // silk slubs, batched by tone
            var n = Math.min(1500, Math.round(W * H / 650))
            var light = [], dark = []
            for (i = 0; i < n; ++i) {
                var fx = R() * W, fy = R() * H, len = 3 + R() * 12, a = (R() - 0.5) * 0.2
                ;(R() < 0.55 ? light : dark).push([fx, fy, fx + Math.cos(a) * len, fy + Math.sin(a) * len])
            }
            ctx.lineWidth = 0.8
            ctx.strokeStyle = "rgba(255,251,240,0.34)"
            ctx.beginPath()
            for (i = 0; i < light.length; ++i) { ctx.moveTo(light[i][0], light[i][1]); ctx.lineTo(light[i][2], light[i][3]) }
            ctx.stroke()
            ctx.strokeStyle = "rgba(105,72,32,0.075)"
            ctx.beginPath()
            for (i = 0; i < dark.length; ++i) { ctx.moveTo(dark[i][0], dark[i][1]); ctx.lineTo(dark[i][2], dark[i][3]) }
            ctx.stroke()

            // foxing
            ctx.fillStyle = "rgba(135,85,35,0.12)"
            for (i = 0; i < 16; ++i) {
                ctx.beginPath()
                ctx.arc(R() * W, R() * H, 0.6 + R() * 1.6, 0, Math.PI * 2)
                ctx.fill()
            }
        }

        // the fold of the sheet
        if (!root._narrow) {
            var sx = Math.round(root._spineX)
            if (!hc) {
                var gl = ctx.createLinearGradient(sx - 28, 0, sx, 0)
                gl.addColorStop(0, "rgba(95,62,25,0)"); gl.addColorStop(1, "rgba(95,62,25,0.11)")
                ctx.fillStyle = gl; ctx.fillRect(sx - 28, 0, 28, H)
                var gr = ctx.createLinearGradient(sx, 0, sx + 18, 0)
                gr.addColorStop(0, "rgba(95,62,25,0.07)"); gr.addColorStop(1, "rgba(95,62,25,0)")
                ctx.fillStyle = gr; ctx.fillRect(sx, 0, 18, H)
            }
            ctx.lineWidth = 1
            ctx.strokeStyle = hc ? "rgba(0,0,0,0.55)" : "rgba(85,55,22,0.34)"
            ctx.beginPath(); ctx.moveTo(sx + 0.5, 0); ctx.lineTo(sx + 0.5, H); ctx.stroke()
            if (!hc) {
                ctx.strokeStyle = "rgba(255,250,236,0.6)"
                ctx.beginPath(); ctx.moveTo(sx + 2, 0); ctx.lineTo(sx + 2, H); ctx.stroke()
            }
        } else {
            var fy0 = Math.round(root._foldY)
            if (!hc) {
                var gt = ctx.createLinearGradient(0, fy0 - 18, 0, fy0)
                gt.addColorStop(0, "rgba(95,62,25,0)"); gt.addColorStop(1, "rgba(95,62,25,0.10)")
                ctx.fillStyle = gt; ctx.fillRect(0, fy0 - 18, W, 18)
                var gb = ctx.createLinearGradient(0, fy0, 0, fy0 + 12)
                gb.addColorStop(0, "rgba(95,62,25,0.06)"); gb.addColorStop(1, "rgba(95,62,25,0)")
                ctx.fillStyle = gb; ctx.fillRect(0, fy0, W, 12)
            }
            ctx.lineWidth = 1
            ctx.strokeStyle = hc ? "rgba(0,0,0,0.55)" : "rgba(85,55,22,0.34)"
            ctx.beginPath(); ctx.moveTo(0, fy0 + 0.5); ctx.lineTo(W, fy0 + 0.5); ctx.stroke()
            if (!hc) {
                ctx.strokeStyle = "rgba(255,250,236,0.6)"
                ctx.beginPath(); ctx.moveTo(0, fy0 + 2); ctx.lineTo(W, fy0 + 2); ctx.stroke()
            }
        }

        if (!hc)
            root._paintMap(ctx, W, H, root._rng(208))

        ctx.restore()
        ctx.lineWidth = 1
        ctx.strokeStyle = hc ? "#000000" : "rgba(100,68,30,0.40)"
        sheet(0, 0); ctx.stroke()
    }

    // Garrison-map sketch: contour hills, a widening river, a vermilion
    // march route that ends at the seal. Drawn only where no text sits.
    function _paintMap(ctx, W, H, R) {
        var narrow = root._narrow
        var bandTop = root._bandTop - 4
        var idxFree = narrow ? bandTop : Math.min(bandTop, root._padT + indexCol.implicitHeight + 26)
        var spine = root._spineX
        function topAt(x) {
            if (narrow) return bandTop
            var a = spine - 50, b = spine - 6
            if (x <= a) return idxFree
            if (x >= b) return bandTop
            var t = (x - a) / (b - a); t = t * t * (3 - 2 * t)
            return idxFree + (bandTop - idxFree) * t
        }
        function alphaAt(x, y) {
            var t = (y - topAt(x)) / 26
            if (t <= 0) return 0
            if (t > 1) t = 1
            var e = Math.min(x / 26, (W - x) / 26, (H - 5 - y) / 8, 1)
            return e <= 0 ? 0 : t * e
        }
        function stroke(p, base, w, rgb, dash) {
            var run = 0
            ctx.lineCap = "butt"
            for (var k = 1; k < p.length; ++k) {
                var dx = p[k][0] - p[k - 1][0], dy = p[k][1] - p[k - 1][1]
                var d = Math.sqrt(dx * dx + dy * dy)
                run += d
                if (dash && Math.floor(run / dash) % 2 === 1) continue
                var a = base * alphaAt((p[k][0] + p[k - 1][0]) / 2, (p[k][1] + p[k - 1][1]) / 2)
                if (a < 0.01) continue
                ctx.strokeStyle = "rgba(" + rgb + "," + a.toFixed(3) + ")"
                ctx.lineWidth = (typeof w === "function") ? w(k / p.length) : w
                ctx.beginPath(); ctx.moveTo(p[k - 1][0], p[k - 1][1]); ctx.lineTo(p[k][0], p[k][1]); ctx.stroke()
            }
        }
        var INK = "36,27,18", RED = "150,44,26"

        // river along the lower edge, widening downstream
        var riverBase = H - (narrow ? 26 : 34)
        function riverY(x) { return riverBase + Math.sin(x / 115 + 0.7) * 8 + Math.sin(x / 41) * 2.2 }
        var r1 = [], r2 = []
        for (var x = -6; x <= W + 6; x += 6) {
            var yy = riverY(x)
            r1.push([x, yy])
            r2.push([x, yy + 3 + 4 * Math.max(0, x / W)])
        }
        stroke(r1, 0.38, 1.6, INK)
        stroke(r2, 0.28, function (t) { return 0.9 + t * 1.0 }, INK)

        // tributary down the free space under the index (wide layout only)
        if (!narrow && riverBase - idxFree > 70) {
            var tx0 = root._padL + root._indexW * 0.22, ty0 = idxFree + 10
            var tx1 = root._padL + root._indexW * 0.58
            var trib = []
            for (var s = 0; s <= 1.0001; s += 0.025) {
                var tx = tx0 + (tx1 - tx0) * s + Math.sin(s * 7.5) * 14 * (1 - s)
                trib.push([tx, ty0 + (riverY(tx1) - ty0) * s])
            }
            stroke(trib, 0.32, function (t) { return 0.8 + t * 0.8 }, INK)
        }

        // contour hills
        function hill(cx, cy, r, rings) {
            for (var k = 0; k < rings; ++k) {
                var rr = r * (1 - k * 0.3), loop = [], n = 22, ph = R() * 6.28
                for (var q = 0; q <= n; ++q) {
                    var ang = (q % n) / n * Math.PI * 2
                    var rad = rr * (1 + 0.13 * Math.sin(ang * 3 + ph) + 0.06 * Math.sin(ang * 5 + ph * 2))
                    loop.push([cx + Math.cos(ang) * rad * 1.4, cy + Math.sin(ang) * rad * 0.6])
                }
                stroke(loop, 0.20 + k * 0.08, 1.0 + k * 0.3, INK)
            }
        }
        var hillA = null
        if (!narrow) {
            var freeH = riverBase - 12 - idxFree
            if (freeH > 64) {
                var ra = Math.max(18, Math.min(freeH * 0.36, root._indexW * 0.25, 72))
                hillA = [root._padL + root._indexW * 0.68, idxFree + 20 + (freeH - 20) * 0.44, ra]
                hill(hillA[0], hillA[1], hillA[2], 4)
                if (freeH > 100)
                    hill(root._padL + root._indexW * 0.30, idxFree + 26 + ra * 0.35, ra * 0.5, 2)
            }
        }
        var sealCY = adoptSeal.y + adoptSeal.height / 2
        var rb = Math.min((riverBase - bandTop) * 0.36, 40)
        var bx = narrow ? W * 0.26 : root._leafX + Math.min(root._leafW * 0.26, 220)
        bx = Math.min(bx, adoptSeal.x - rb * 1.6 - 50)
        var hillB = null
        if (rb > 14 && bx > rb * 1.5 + 8) {
            hillB = [bx, bandTop + 22 + rb * 0.4, rb]
            hill(hillB[0], hillB[1], hillB[2], 2)
        }

        // garrisons (vermilion pennants) and the route to the seal
        function pennant(px, py) {
            var tri = [[px, py + 7], [px, py - 7], [px + 9, py - 3], [px, py + 0.5]]
            stroke(tri, 0.62, 1.4, RED)
        }
        var gx, gy
        if (hillA) { gx = hillA[0] - hillA[2] * 1.05; gy = hillA[1] + hillA[2] * 0.75 }
        else { gx = narrow ? root._padL + 34 : root._padL + 40; gy = bandTop + 34 }
        pennant(gx, gy)
        var ex = (redrawSeal.visible && !adoptSeal._stretch ? redrawSeal.x : adoptSeal.x) - 16
        var ey = sealCY
        if (ex - gx > 80) {
            var c1x = gx + (ex - gx) * 0.35, c1y = Math.max(gy, riverBase - 14)
            var c2x = gx + (ex - gx) * 0.72, c2y = hillB ? hillB[1] + hillB[2] * 0.95 : ey + 22
            var route = []
            for (var u = 0; u <= 1.0001; u += 0.008) {
                var v = 1 - u
                route.push([v * v * v * gx + 3 * v * v * u * c1x + 3 * v * u * u * c2x + u * u * u * ex,
                            v * v * v * gy + 3 * v * v * u * c1y + 3 * v * u * u * c2y + u * u * u * ey])
            }
            stroke(route, 0.55, 1.6, RED, 7)
            stroke([[ex - 8, ey - 5], [ex, ey], [ex - 8, ey + 5]], 0.6, 1.6, RED)
        }
        if (hillB)
            pennant(hillB[0] + hillB[2] * 1.15, hillB[1] - hillB[2] * 0.35)
    }

    // ------------------------------------------------------------ pieces
    component Brackets: Item {
        id: br
        property color ink: "black"
        property real arm: 10
        property real stroke: 2
        Rectangle { x: 0; y: 0; width: br.arm; height: br.stroke; color: br.ink }
        Rectangle { x: 0; y: 0; width: br.stroke; height: br.arm; color: br.ink }
        Rectangle { x: br.width - br.arm; y: 0; width: br.arm; height: br.stroke; color: br.ink }
        Rectangle { x: br.width - br.stroke; y: 0; width: br.stroke; height: br.arm; color: br.ink }
        Rectangle { x: 0; y: br.height - br.stroke; width: br.arm; height: br.stroke; color: br.ink }
        Rectangle { x: 0; y: br.height - br.arm; width: br.stroke; height: br.arm; color: br.ink }
        Rectangle { x: br.width - br.arm; y: br.height - br.stroke; width: br.arm; height: br.stroke; color: br.ink }
        Rectangle { x: br.width - br.stroke; y: br.height - br.arm; width: br.stroke; height: br.arm; color: br.ink }
    }

    // ------------------------------------------------------------ the sheet
    Canvas {
        id: sheetCanvas
        anchors.fill: parent
        visible: root._count > 0
        onPaint: root._paint(getContext("2d"), width, height)
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
    }
    readonly property string _paintKey: [root.highContrast, root._narrow, Math.round(root._bandTop),
        Math.round(indexCol.implicitHeight), Math.round(root._spineX), Math.round(adoptSeal.x),
        Math.round(adoptSeal.y), Math.round(adoptSeal.width), redrawSeal.visible, Math.round(redrawSeal.x)].join("|")
    on_PaintKeyChanged: sheetCanvas.requestPaint()

    // ------------------------------------------------------------ index leaf
    Column {
        id: indexCol
        x: root._padL
        y: root._padT
        width: root._indexW
        spacing: root._narrow ? 10 : 16
        visible: root._count > 0

        Repeater {
            id: indexRepeater
            model: root._count
            onItemAdded: Qt.callLater(root._syncThread)

            delegate: AbstractButton {
                id: entry
                required property int index
                readonly property var o: root._offerAt(index)
                readonly property bool isCurrent: index === root.currentIndex
                readonly property string dimension: root._dimensionOf(o)
                readonly property string indexText: root._indexLabelOf(o, false)
                readonly property string shortText: root._shortOf(o)
                readonly property real nameCenter: nameText.baselineOffset - nameText.font.pixelSize * 0.33

                width: indexCol.width
                topPadding: 4
                bottomPadding: 4
                leftPadding: root._margin
                rightPadding: 2
                focusPolicy: Qt.StrongFocus
                hoverEnabled: true
                checkable: false
                checked: isCurrent

                Accessible.role: Accessible.RadioButton
                Accessible.name: root._str(o.title)
                Accessible.description: (indexText.length ? root._indexLabelOf(o, true) + ". " : "") + root._readingOf(o)
                Accessible.checkable: true
                Accessible.checked: isCurrent

                onClicked: root.currentIndex = index
                onActiveFocusChanged: {
                    if (activeFocus) {
                        root.currentIndex = index
                        root.requestReveal(entry)
                    }
                }
                onYChanged: root._syncThread()
                onHeightChanged: root._syncThread()

                Keys.onPressed: (event) => {
                    var k = event.key
                    if (k === Qt.Key_Down || k === Qt.Key_Right) {
                        root._focusEntry(entry.index + 1); event.accepted = true
                    } else if (k === Qt.Key_Up || k === Qt.Key_Left) {
                        root._focusEntry(entry.index - 1); event.accepted = true
                    } else if (k === Qt.Key_Home) {
                        root._focusEntry(0); event.accepted = true
                    } else if (k === Qt.Key_End) {
                        root._focusEntry(root._count - 1); event.accepted = true
                    } else if (k === Qt.Key_Return || k === Qt.Key_Enter) {
                        // Enter on an entry only moves to the seal; it never adopts.
                        root.currentIndex = entry.index
                        if (adoptSeal.enabled)
                            adoptSeal.forceActiveFocus(Qt.TabFocusReason)
                        event.accepted = true
                    }
                }

                background: Item {
                    Brackets {
                        visible: entry.visualFocus
                        ink: root.cInk
                        x: root._margin - 10
                        y: -5
                        width: entry.width - x + 4
                        height: entry.height + 10
                    }
                }

                contentItem: Item {
                    id: row
                    readonly property bool famShown: entry.indexText.length > 0 && (!root._narrow || entry.dimension.length > 0)
                    readonly property bool famInline: famShown && nameText.implicitWidth + famIdx.implicitWidth + 30 <= width
                    readonly property real afterHead: (famShown && !famInline) ? famIdx.y + famIdx.height : nameText.height
                    implicitHeight: shortLine.visible ? shortLine.y + shortLine.implicitHeight : afterHead

                    Text {
                        id: nameText
                        width: row.famInline ? implicitWidth : parent.width
                        text: root._str(entry.o.title)
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: entry.isCurrent ? root.cInk : root.cInk2
                        font.family: root._titleFamily
                        font.pixelSize: root._narrow ? 17 : 18
                        font.weight: entry.isCurrent ? Font.DemiBold : Font.Normal
                        font.underline: entry.hovered && !entry.isCurrent
                        Accessible.ignored: true
                    }
                    Text {
                        id: leader
                        visible: row.famInline && width > 12
                        x: nameText.implicitWidth + 8
                        width: famIdx.x - x - 8
                        y: nameText.baselineOffset - baselineOffset
                        clip: true
                        text: "·".repeat(90)
                        color: root.cInk3
                        opacity: 0.55
                        font.pixelSize: 13
                        font.letterSpacing: 3
                        Accessible.ignored: true
                    }
                    Text {
                        id: famIdx
                        visible: row.famShown
                        x: row.famInline ? parent.width - implicitWidth : 0
                        y: row.famInline ? nameText.baselineOffset - baselineOffset : nameText.height + 1
                        width: row.famInline ? implicitWidth : parent.width
                        text: entry.indexText
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        color: root.cInk2
                        font.pixelSize: 13
                        font.letterSpacing: 1
                        font.capitalization: Font.AllUppercase
                        Accessible.ignored: true
                    }
                    Text {
                        id: shortLine
                        visible: text.length > 0
                        y: row.afterHead + 3
                        width: parent.width
                        text: entry.shortText
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        color: entry.isCurrent ? root.cInk2 : root.cInk3
                        font.pixelSize: 14
                        lineHeight: 1.22
                        Accessible.ignored: true
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------ bookmark thread
    Item {
        id: thread
        visible: root._count > 0
        x: root._padL + (root._narrow ? 7 : 9)
        y: 0
        width: 1
        property real len: Math.max(0, root._threadY - 2)
        Behavior on len { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }

        Rectangle { x: -1.5; y: 0; width: 3; height: thread.len; color: root.cThread }
        Rectangle { x: 0.5; y: 0; width: 1; height: thread.len; color: Qt.lighter(root.cThread, 1.35); opacity: root.highContrast ? 0 : 0.6 }
        Item {
            y: thread.len - 3
            Rectangle {
                x: -4; y: -1; width: 8; height: 8; radius: 1.5; rotation: 45
                color: Qt.darker(root.cThread, 1.15)
            }
            Repeater {
                model: [[-4, 13, 9], [-2, 16, 4], [0, 17, 0], [2, 15, -4], [4, 12, -9]]
                delegate: Rectangle {
                    required property var modelData
                    x: modelData[0]; y: 6; width: 1.2; height: modelData[1]
                    rotation: modelData[2]; transformOrigin: Item.Top
                    color: root.cThread; antialiasing: true
                }
            }
        }
    }

    // ------------------------------------------------------------ open leaf
    Item {
        id: leafHost
        visible: root._count > 0
        x: root._leafX
        y: root._leafTop
        width: root._leafW
        height: root._leafH

        Repeater {
            id: leafRepeater
            model: root._count
            onItemAdded: Qt.callLater(root._remeasure)
            onItemRemoved: Qt.callLater(root._remeasure)

            delegate: Item {
                id: leaf
                required property int index
                readonly property var o: root._offerAt(index)
                readonly property bool isCurrent: index === root.currentIndex
                readonly property var notes: root._notesOf(o).filter(function(n) { return n.kind !== "change" })
                readonly property var changes: root._skillChangeNotes(o)

                width: leafHost.width
                implicitHeight: Math.max(changesCol.visible ? changesCol.y + changesCol.implicitHeight : bodyText.y + bodyText.implicitHeight,
                                         notesCol.visible ? notesCol.y + notesCol.implicitHeight : 0)
                onImplicitHeightChanged: root._remeasure()
                opacity: isCurrent ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: 150 } }

                Text {
                    id: famText
                    visible: text.length > 0
                    width: parent.width
                    text: root._indexLabelOf(leaf.o, false)
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: root.cInk2
                    font.pixelSize: 13
                    font.letterSpacing: 1.5
                    font.capitalization: Font.AllUppercase
                    Accessible.ignored: !leaf.isCurrent
                }
                Text {
                    id: titleText
                    y: famText.visible ? famText.height + 3 : 0
                    width: Math.min(root._leafW, root._textRight - root._leafX)
                    text: root._str(leaf.o.title)
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: root.cInk
                    font.family: root._titleFamily
                    font.pixelSize: root._narrow ? 23 : 28
                    font.weight: Font.DemiBold
                    Accessible.role: Accessible.Heading
                    Accessible.ignored: !leaf.isCurrent
                }
                Text {
                    id: bodyText
                    y: titleText.y + titleText.height + (root._narrow ? 10 : 14)
                    width: root._narrow ? root._leafW : root._bodyW
                    text: root._rich(root._bodyOf(leaf.o))
                    textFormat: Text.StyledText
                    wrapMode: Text.Wrap
                    color: root.cInk
                    linkColor: root.cVermilion
                    font.pixelSize: root._narrow ? 15 : 16
                    lineHeight: 1.4
                    Accessible.ignored: !leaf.isCurrent
                }
                Column {
                    id: changesCol
                    visible: leaf.changes.length > 0
                    y: bodyText.y + bodyText.implicitHeight + 14
                    width: bodyText.width
                    spacing: 6
                    Repeater {
                        model: leaf.changes
                        delegate: Text {
                            required property var modelData
                            width: changesCol.width
                            text: modelData.label + " · " + modelData.text
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            color: root.cInk
                            font.pixelSize: root._narrow ? 15 : 16
                            lineHeight: 1.32
                            Accessible.ignored: true
                        }
                    }
                }
                Column {
                    id: notesCol
                    visible: leaf.notes.length > 0
                    x: root._sideNotes ? root._bodyW + 34 : 0
                    y: root._sideNotes ? bodyText.y + 2 : (changesCol.visible ? changesCol.y + changesCol.implicitHeight : bodyText.y + bodyText.implicitHeight) + 16
                    width: root._sideNotes ? root._noteW : Math.min(root._leafW, 620)
                    spacing: 14

                    Repeater {
                        model: leaf.notes
                        delegate: Item {
                            id: note
                            required property var modelData
                            readonly property bool marginal: modelData.kind === "insight" || modelData.kind === "combo"
                            width: notesCol.width
                            implicitHeight: noteCol.implicitHeight

                            Rectangle {
                                visible: note.marginal
                                width: 2
                                height: parent.height
                                color: root.cVermilion
                                opacity: 0.8
                            }
                            Column {
                                id: noteCol
                                x: note.marginal ? 12 : 0
                                width: parent.width - x
                                spacing: 2
                                Text {
                                    visible: text.length > 0
                                    width: parent.width
                                    text: note.modelData.label
                                    wrapMode: Text.Wrap
                                    color: root.cInk2
                                    font.pixelSize: 13
                                    font.weight: Font.DemiBold
                                    font.letterSpacing: 1.2
                                    font.capitalization: Font.AllUppercase
                                    Accessible.ignored: !leaf.isCurrent
                                }
                                Text {
                                    width: parent.width
                                    text: note.modelData.text
                                    textFormat: Text.PlainText
                                    wrapMode: Text.Wrap
                                    color: note.marginal ? root.cVermilion : root.cInk2
                                    font.pixelSize: 14
                                    lineHeight: 1.32
                                    Accessible.ignored: !leaf.isCurrent
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    AbstractButton {
        id: redrawSeal
        readonly property bool available: root._current.canReroll === true
        visible: root._count > 0 && typeof root._current.canReroll === "boolean"
        enabled: visible && available && !root.pending && !root._sent
        focusPolicy: Qt.StrongFocus
        hoverEnabled: true
        padding: 0
        implicitWidth: Math.max(44, Math.ceil(redrawText.implicitWidth) + 16)
        implicitHeight: Math.max(44, Math.ceil(redrawText.implicitHeight) + 10)
        x: adoptSeal._stretch ? root._padL : adoptSeal.x - width - 12
        y: adoptSeal._stretch ? Math.round(root._bandTop + 10)
                             : Math.round(adoptSeal.y + (adoptSeal.height - height) / 2)
        text: available ? qsTranslate("RoguelikeScene", "Redraw") : qsTranslate("RoguelikeScene", "Redrawn")
        opacity: available ? 1 : (root.highContrast ? 0.85 : 0.62)
        Accessible.role: Accessible.Button
        Accessible.name: (available ? qsTranslate("RoguelikeScene", "Redraw this order")
                                    : qsTranslate("RoguelikeScene", "Order already redrawn")) + " · " + root._str(root._current.title)
        Accessible.description: available ? qsTranslate("RoguelikeScene", "Replace this order with a new one. Once per slot.")
                                          : qsTranslate("RoguelikeScene", "This slot has used its redraw.")
        onClicked: if (enabled) root.rerollRequested(root._str(root._current.id))
        Keys.onReturnPressed: (event) => { if (enabled) clicked(); event.accepted = true }
        Keys.onEnterPressed: (event) => { if (enabled) clicked(); event.accepted = true }
        Keys.onRightPressed: (event) => { adoptSeal.forceActiveFocus(Qt.TabFocusReason); event.accepted = true }
        onActiveFocusChanged: if (activeFocus) root.requestReveal(redrawSeal)
        background: Rectangle {
            radius: 2
            color: "transparent"
            border.width: redrawSeal.visualFocus || redrawSeal.down ? 2 : 1
            border.color: redrawSeal.available ? root.cVermilion : root.cInk3
        }
        contentItem: Text {
            id: redrawText
            text: redrawSeal.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.family: root._titleFamily
            font.pixelSize: 15
            color: redrawSeal.available ? root.cVermilion : root.cInk3
            Accessible.ignored: true
        }
    }

    // ------------------------------------------------------------ the seal (commit)
    AbstractButton {
        id: adoptSeal
        visible: root._count > 0
        readonly property bool _stretch: root._narrow && root.width < 440
        readonly property string _title: root._str(root._current.title)

        width: _stretch ? root.width - root._padL - root._padR : implicitWidth
        height: implicitHeight
        x: Math.round(_stretch ? root._padL : (root._narrow ? root.width - root._padR : root._textRight) - width)
        y: Math.round(root._bandTop + (root._narrow ? 10 : 14) + root._stackedSealHeight)

        text: qsTranslate("RoguelikeScene", "Adopt this tactic")
        enabled: root._count > 0 && !root.pending && !root._sent
        focusPolicy: Qt.StrongFocus
        hoverEnabled: true
        padding: 0
        implicitWidth: Math.ceil(sealLabel.implicitWidth) + 52
        implicitHeight: Math.max(46, Math.ceil(sealLabel.implicitHeight) + 22)
        opacity: enabled ? 1 : 0.55

        Accessible.role: Accessible.Button
        Accessible.name: text + (_title.length ? ": " + _title : "")
        Accessible.description: (root._dimensionOf(root._current).length
                                 ? root._indexLabelOf(root._current, true) + ". " : "") + root._readingOf(root._current)

        onClicked: root._commit()
        Keys.onReturnPressed: (event) => { root._commit(); event.accepted = true }
        Keys.onEnterPressed: (event) => { root._commit(); event.accepted = true }
        Keys.onUpPressed: (event) => { root._focusEntry(root.currentIndex); event.accepted = true }
        Keys.onLeftPressed: (event) => {
            if (redrawSeal.enabled)
                redrawSeal.forceActiveFocus(Qt.TabFocusReason)
            else
                root._focusEntry(root.currentIndex)
            event.accepted = true
        }
        onActiveFocusChanged: if (activeFocus) root.requestReveal(adoptSeal)

        background: Item {
            scale: adoptSeal.down ? 0.98 : 1
            Rectangle {
                anchors.fill: parent
                radius: 2
                color: adoptSeal.down ? Qt.darker(root.cSeal, 1.16)
                     : adoptSeal.hovered ? Qt.darker(root.cSeal, 1.08) : root.cSeal
            }
            Rectangle {
                anchors.fill: parent
                anchors.margins: 4
                radius: 1
                color: "transparent"
                border.width: 1
                border.color: root.highContrast ? "#ffffff" : Qt.rgba(0.98, 0.95, 0.88, 0.55)
            }
        }
        contentItem: Text {
            id: sealLabel
            text: adoptSeal.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: root.cSealText
            font.family: root._titleFamily
            font.pixelSize: root._narrow ? 16 : 17
            font.weight: Font.DemiBold
            font.letterSpacing: 0.5
            Accessible.ignored: true
        }
    }

    Brackets {
        visible: adoptSeal.visible && adoptSeal.visualFocus
        ink: root.cInk
        arm: 12
        x: adoptSeal.x - 7
        y: adoptSeal.y - 7
        width: adoptSeal.width + 14
        height: adoptSeal.height + 14
    }

    Component.onCompleted: {
        Qt.callLater(root._remeasure)
        Qt.callLater(root._syncThread)
    }
}
