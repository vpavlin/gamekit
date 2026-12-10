// Stackfall, on gamekit (the Logos game SDK): stackfall_core is a gk::Host. This view is thin — it draws the
// well the core sends and sends one action per frame. The rules, the record, the proof of work, the
// check and the claim all live in the core, so a win here is provable by anyone (the gifter's WASM
// verifier replays the record).
//
// Keys: ←/→ move · ↑ or X rotate · Z rotate back · ↓ soft drop · Space hard drop · C hold ·
//       P pause · Esc give up.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Logos.Theme
import Logos.Controls

Item {
    id: root
    width: 1120
    height: 760
    focus: true

    // ── colours: design-system tokens with fallbacks
    function tok(v, fb) { return (v === undefined || v === null) ? fb : v }
    readonly property var pal: (typeof Theme !== "undefined" && Theme.palette) ? Theme.palette : ({})
    readonly property color cBg: tok(pal.background, "#141416")
    readonly property color cSurface: tok(pal.surface, "#1c1c20")
    readonly property color cRaised: tok(pal.surfaceRaised, "#26262c")
    readonly property color cText: tok(pal.text, "#ececf1")
    readonly property color cSub: tok(pal.textSecondary, "#a8a8b3")
    readonly property color cFaint: tok(pal.textTertiary, "#74747f")
    readonly property color cLine: tok(pal.borderHairline, "#2e2e36")
    readonly property color cAccent: tok(pal.primary, "#ff7a3d")
    readonly property color cOk: tok(pal.success, "#5fbf7f")
    readonly property color cBad: tok(pal.error, "#ef6f6c")
    // The seven pieces, in this order the rules' type 0..6 (I, J, L, O, S, T, Z).
    readonly property var pieceColours: ["#b084d6", "#6a8cd6", "#de7c5a", "#ecc478", "#5ea870", "#d66a8c", "#8fb8c8"]

    // ── core bridge (every call is async; never a blocking call in a view)
    readonly property string coreName: "stackfall_core"
    readonly property real kTickHz: 30      // the rules' tick rate, for showing a time
    function _deliver(cb, raw) { if (cb) { try { cb(raw === undefined || raw === null ? "" : raw) } catch (e) { console.warn("stackfall view: " + e) } } }
    function callVia(method, args, cb) {
        if (typeof logos === "undefined" || logos === null || typeof logos.callModuleAsync !== "function") { Qt.callLater(function () { root._deliver(cb, "") }); return }
        try { logos.callModuleAsync(root.coreName, method, args || [], function (res) { root._deliver(cb, res) }, 30000) }
        catch (e) { Qt.callLater(function () { root._deliver(cb, "") }) }
    }
    function parse(raw) {
        var v = raw
        for (var i = 0; i < 3 && typeof v === "string"; i++) {
            var s = v.trim(); if (s === "") return null
            try { v = JSON.parse(s) } catch (e) { return null }
        }
        return (v && typeof v === "object") ? v : null
    }

    // Draw one piece into a box: cells are {{x,y},...} in the piece's own smallest box, so the view needs
    // no shape knowledge. Nothing is drawn for an empty slot.
    function drawShape(ctx, cells, type, w, h) {
        if (!cells || cells.length === 0 || type < 0) return
        var minX = 9, minY = 9, maxX = -1, maxY = -1
        for (var i = 0; i < cells.length; i++) {
            if (cells[i][0] < minX) minX = cells[i][0]
            if (cells[i][1] < minY) minY = cells[i][1]
            if (cells[i][0] > maxX) maxX = cells[i][0]
            if (cells[i][1] > maxY) maxY = cells[i][1]
        }
        var cols = maxX - minX + 1, rows = maxY - minY + 1
        var u = Math.min((w - 12) / cols, (h - 12) / rows)
        var ox = (w - u * cols) / 2, oy = (h - u * rows) / 2
        ctx.fillStyle = root.pieceColours[type % 7]
        for (var j = 0; j < cells.length; j++) {
            var x = ox + (cells[j][0] - minX) * u, y = oy + (cells[j][1] - minY) * u
            ctx.fillRect(x + 1, y + 1, u - 2, u - 2)
        }
    }

    // The small boxes painted once, at creation, and never again — one of the reasons they were empty.
    // Repeater children are reached through nextRow, so the canvas inside each slot is repainted too.
    function repaintSmall() {
        holdCanvas.requestPaint()
        for (var i = 0; i < nextRow.children.length; i++) {
            var slot = nextRow.children[i]
            if (slot && slot.children && slot.children.length > 0 && slot.children[0].requestPaint)
                slot.children[0].requestPaint()
        }
    }

    // ── state
    property string screen: "start"      // start | starting | play | checking | won | over
    property string message: ""
    property var info: null               // newGame's reply
    property var fr: null                 // the last frame (the core's picture)
    property int inFlight: 0
    property var claim: ({ state: "", result: null })
    property bool claimable: false
    property bool checkedWin: false      // a finished game whose replay checked out (submit-able)
    property bool endless: false         // no goal, no claim: play until the well fills
    property string boardStatus: ""      // leaderboard()'s status: "error: no leaderboard here" means no node
    // A score can only be posted if (a) the game was seeded from a public beacon, so others can replay it,
    // and (b) this Basecamp has a delivery node for the board. Say which one is missing rather than
    // disabling a button with no reason — that is what happened to Václav.
    readonly property bool postable: root.claimable && root.boardStatus.indexOf("error") !== 0
    readonly property string postableWhy: !root.claimable
        ? "Not posted: this game was not seeded from a public beacon (practice), so nobody else can replay it."
        : (root.boardStatus.indexOf("error") === 0
           ? "Not posted: no leaderboard here — this Basecamp has no delivery node to carry scores."
           : "")
    property bool paused: false
    property var scores: ({})
    property string nickname: ""
    property bool nameLoaded: false
    property var posted: ({ state: "", result: null })
    readonly property bool playing: root.screen === "play" || root.screen === "checking"
    readonly property bool activeNow: Qt.application.state === Qt.ApplicationActive && root.visible

    // What the player is asking for right now: a held direction, and one-shot actions taken once.
    property string held: "none"          // none | left | right | soft
    property var onceQueue: []            // rotcw | rotccw | hard | hold, one per frame, in order
    property int pressSeq: 0          // every one-shot press gets its own number: two quick taps are two
    function pushOnce(a) { if (root.onceQueue.length < 24) root.onceQueue = root.onceQueue.concat([{ act: a, n: ++root.pressSeq }]) }
    function currentAction() {
        if (root.onceQueue.length > 0) { var a = root.onceQueue[0]; root.onceQueue = root.onceQueue.slice(1); return a }
        return { act: root.held }
    }

    function startGame(endless) {
        root.endless = !!endless
        root.forceActiveFocus()
        root.screen = "starting"; root.message = ""; root.fr = null
        root.claim = { state: "", result: null }; root.posted = { state: "", result: null }; root.paused = false
        root.checkedWin = false
        root.onceQueue = []; root.held = "none"
        callVia("newGame", [root.endless ? "{\"scored\":true}" : "{}"], function (raw) {
            var r = root.parse(raw)
            if (!r || !r.ok) { root.screen = "start"; root.message = (r && r.error) || "stackfall_core did not answer."; return }
            root.info = r
            root.endless = !!r.scored   // the core decides which game this is, as Bubble does
            root.claimable = !!r.claimable
            root.screen = "play"
            root.forceActiveFocus()
        })
    }

    function giveUp() {
        if (!root.info || root.screen !== "play") return
        if (root.endless) {                       // a recorded input: the endless game ends here
            root.pushOnce("giveup")
            return
        }
        callVia("abandon", [root.info.gameId], null)   // a claim game is abandoned, not given up
        root.screen = "over"; root.message = "You stopped this game."
    }
    function togglePause() {
        if (root.screen !== "play") return
        root.paused = !root.paused
        root.held = "none"; root.onceQueue = []
    }

    function claimMembership() {
        if (!root.info) return
        root.claim = { state: "asking", result: null }
        callVia("claim", [root.info.gameId], function (raw) {
            const r = root.parse(raw)
            root.claim = r && r.ok ? { state: r.state || "asking", result: r } : { state: "failed", result: { error: r && r.error ? r.error : "the claim could not start" } }
        })
    }
    function pollClaim() {
        if (!root.info) return
        callVia("claimStatus", [root.info.gameId], function (raw) {
            const r = root.parse(raw)
            if (r && r.ok && r.state) root.claim = { state: r.state, result: r }
        })
    }
    Timer { interval: 2000; repeat: true; running: root.screen === "won" && (root.claim.state === "asking" || root.claim.state === "pending") && root.activeNow; onTriggered: root.pollClaim() }

    function publishScore() {
        if (!root.info) return
        root.posted = { state: "posting", result: null }
        const gameId = root.info.gameId
        callVia("setNickname", [nameField.text], function (rawName) {
            const n = root.parse(rawName)
            if (n && n.ok) { root.nickname = n.name; nameField.text = n.name }
            callVia("postScore", [gameId], function (raw) {
                const r = root.parse(raw)
                root.posted = r && r.ok ? { state: "done", result: r } : { state: "failed", result: { error: r && r.error ? r.error : "stackfall_core did not answer" } }
                root.pollBoard()
            })
        })
    }
    function pollBoard() {
        callVia("leaderboard", [], function (raw) {
            const r = root.parse(raw)
            if (r && r.ok) {
                root.scores = r
                if (r.nickname !== undefined && !root.nameLoaded) { root.nickname = r.nickname; nameField.text = r.nickname; root.nameLoaded = true }
                if (r.status !== undefined) root.boardStatus = r.status
            }
        })
    }
    Timer { interval: root.screen === "play" ? 15000 : 5000; repeat: true; triggeredOnStart: true; running: root.activeNow; onTriggered: root.pollBoard() }

    // ── the frame loop: one call in flight at a time (Stackfall needs an ordered input, not a rate)
    function pump() {
        if (root.inFlight > 0 || !root.info) return
        const act = root.currentAction()
        root.inFlight++
        callVia("frame", [root.info.gameId, JSON.stringify(act)], function (raw) {
            root.inFlight = Math.max(0, root.inFlight - 1)
            const f = root.parse(raw)
            if (!f || !f.ok) return
            if (root.fr && f.tick < root.fr.tick) return          // an overtaken reply
            root.fr = f
            board.requestPaint()
            root.repaintSmall()
            if (f.over && root.screen === "play") {
                // An endless game never "wins": it ends by topping out or a give-up, and that run is the
                // score. Check it like a win, or Submit stays disabled forever.
                if (f.won || root.endless) root.screen = "checking"
                else { root.screen = "over"; root.message = f.why === "time" ? "Out of time." : ("The game stopped: " + f.why) }
            }
            if (root.screen === "checking" && f.check && f.check.state === "done") {
                root.checkedWin = !!(f.check.result && f.check.result.ok)
                root.screen = root.endless ? (root.checkedWin ? "scored" : "over")
                                           : (root.checkedWin ? "won" : "over")
                if (!(f.check.result && f.check.result.ok)) root.message = "The check refused the game: " + ((f.check.result && f.check.result.reason) || "no reason given")
                else if (root.endless) root.message = ""
            }
        })
    }
    Timer { interval: 25; repeat: true; running: root.playing && root.activeNow && !root.paused; onTriggered: root.pump() }

    Keys.onPressed: function (e) {
        if (e.isAutoRepeat) { e.accepted = true; return }        // the core repeats a held key itself
        if (e.key === Qt.Key_Escape) { root.giveUp(); e.accepted = true; return }
        if (e.key === Qt.Key_P) { root.togglePause(); e.accepted = true; return }
        if (root.screen !== "play" || root.paused) return
        if (e.key === Qt.Key_Left || e.key === Qt.Key_A) root.held = "left"
        else if (e.key === Qt.Key_Right || e.key === Qt.Key_D) root.held = "right"
        else if (e.key === Qt.Key_Down || e.key === Qt.Key_S) root.held = "soft"
        else if (e.key === Qt.Key_Space || e.key === Qt.Key_Up) root.pushOnce("rotcw")
        else if (e.key === Qt.Key_X) root.pushOnce("hard")
        else if (e.key === Qt.Key_Z) root.pushOnce("rotccw")
        else if (e.key === Qt.Key_C || e.key === Qt.Key_Shift) root.pushOnce("hold")
        e.accepted = true
    }
    Keys.onReleased: function (e) {
        if (e.isAutoRepeat) return
        if (e.key === Qt.Key_Left || e.key === Qt.Key_A || e.key === Qt.Key_Right || e.key === Qt.Key_D
                || e.key === Qt.Key_Down || e.key === Qt.Key_S) root.held = "none"
    }

    Rectangle { anchors.fill: parent; color: root.cBg }

    // ── the well
    Canvas {
        id: board
        anchors.horizontalCenter: root.horizontalCenter
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.margins: 20
        width: Math.min((height - 40) * 10 / 20, root.width * 0.5)
        visible: root.fr !== null
        renderStrategy: Canvas.Cooperative
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            const f = root.fr
            if (!f) return
            const cols = f.cols, rows = f.rows
            const cell = Math.min(width / cols, height / rows)
            const ox = (width - cell * cols) / 2, oy = (height - cell * rows) / 2
            // the frame
            ctx.fillStyle = root.cSurface
            ctx.fillRect(ox - 6, oy - 6, cell * cols + 12, cell * rows + 12)
            // grid
            ctx.strokeStyle = root.cLine
            ctx.lineWidth = 1
            for (var c = 1; c < cols; c++) { ctx.beginPath(); ctx.moveTo(ox + c * cell, oy); ctx.lineTo(ox + c * cell, oy + rows * cell); ctx.stroke() }
            for (var r = 1; r < rows; r++) { ctx.beginPath(); ctx.moveTo(ox, oy + r * cell); ctx.lineTo(ox + cols * cell, oy + r * cell); ctx.stroke() }
            // settled cells: the well is a string of digits, one per cell
            const well = f.well || ""
            for (var i = 0; i < well.length; i++) {
                const v = well.charCodeAt(i) - 48
                if (v <= 0) continue
                const cx = i % cols, cy = Math.floor(i / cols)
                ctx.fillStyle = root.pieceColours[(v - 1) % 7]
                ctx.fillRect(ox + cx * cell + 1, oy + cy * cell + 1, cell - 2, cell - 2)
            }
            // the falling piece
            const piece = (f.piece && f.piece.cells) ? f.piece.cells : []
            ctx.fillStyle = root.pieceColours[(f.piece ? f.piece.type : 0) % 7]
            for (var k = 0; k < piece.length; k++)
                ctx.fillRect(ox + piece[k][0] * cell + 1, oy + piece[k][1] * cell + 1, cell - 2, cell - 2)
        }
    }

    // ── the side panel
    Column {
        anchors.left: board.right
        anchors.leftMargin: 28
        anchors.top: parent.top
        anchors.topMargin: 28
        width: root.width - board.width - 80
        spacing: 14

        Text { text: "Stackfall"; color: root.cText; font.pixelSize: 26; font.bold: true }
        Text {
            width: parent.width; wrapMode: Text.WordWrap; color: root.cSub; font.pixelSize: 13
            text: "Every five lines is a chunk of work; a chunk counts once your machine has found its proof of work. Thirty lines wins, and the win is claimable because anyone can replay it."
        }

        Row {
            spacing: 24
            Column { Text { text: "LINES"; color: root.cFaint; font.pixelSize: 11 }
                     Text { text: root.fr ? (root.endless ? ("" + root.fr.lines) : (root.fr.lines + " / " + root.fr.goal)) : "—"; color: root.cText; font.pixelSize: 20; font.bold: true } }
            Column { Text { text: "LEVEL"; color: root.cFaint; font.pixelSize: 11 }
                     Text { text: root.fr ? ("" + root.fr.level) : "—"; color: root.cText; font.pixelSize: 20; font.bold: true } }
            Column { Text { text: "SCORE"; color: root.cFaint; font.pixelSize: 11 }
                     Text { text: root.fr ? ("" + root.fr.score) : "—"; color: root.cText; font.pixelSize: 20; font.bold: true } }
            Column { Text { text: "TIME"; color: root.cFaint; font.pixelSize: 11 }
                     Text { text: root.fr ? (Math.floor(root.fr.seconds / 60) + ":" + ("0" + (Math.floor(root.fr.seconds) % 60)).slice(-2)) : "—"
                            color: root.cText; font.pixelSize: 20; font.bold: true } }
            Column { Text { text: "GOAL"; color: root.cFaint; font.pixelSize: 11 }
                     Text { text: root.endless ? "endless" : (root.fr ? ("" + root.fr.goal + " lines") : "—")
                            color: root.endless ? root.cAccent : root.cText; font.pixelSize: 20; font.bold: root.endless ? false : true } }
        }

        // proofs: digested chunks of the goal, and the ones still being searched for
        Column {
            spacing: 4
            Text { text: root.endless ? "NO CLAIM IN ENDLESS — play as long as you like" : "PROOF OF WORK"; color: root.cFaint; font.pixelSize: 11 }
            visible: true
            Row {
                spacing: 6
                Repeater {
                    model: root.fr && !root.endless ? root.fr.chunks + root.fr.pending : 0
                    Rectangle {
                        width: 22; height: 22; radius: 4
                        color: index < (root.fr ? root.fr.chunks : 0) ? root.cOk : root.cRaised
                        border.color: root.cLine
                    }
                }
            }
            Text {
                color: root.cSub; font.pixelSize: 12
                text: {
                    if (!root.fr) return ""
                    var pr = root.fr.proofs || {}
                    var rate = pr.hashRate ? (" · " + (pr.hashRate >= 1000 ? Math.round(pr.hashRate / 1000) + "k" : Math.round(pr.hashRate)) + " tries/s") : ""
                    return (pr.found !== undefined ? (pr.found + (root.endless ? "" : " / " + pr.need) + " proofs") : "")
                           + (pr.digesting ? " · digesting" : "") + rate
                           + (root.endless ? " · no claim" : "")
                }
            }
        }

        // HOLD and NEXT. Two defects were here and Václav saw both: the boxes drew a fixed 2x2
        // placeholder instead of the piece, and their Canvas painted once — at creation, before any frame
        // existed — so they stayed empty grey squares for the whole game. The shapes now come from the
        // rules (holdCells / nextCells) and every canvas is repainted when a frame arrives.
        Row {
            spacing: 22
            Column {
                spacing: 4
                Text { text: "HOLD" + (root.fr && !root.fr.canHold ? " (used)" : ""); color: root.cFaint; font.pixelSize: 11 }
                Rectangle {
                    width: 68; height: 68; color: root.cSurface; radius: 6; border.color: root.cLine
                    Canvas {
                        id: holdCanvas
                        anchors.fill: parent
                        onPaint: {
                            var ctx = getContext("2d"); ctx.reset()
                            root.drawShape(ctx, root.fr ? root.fr.holdCells : null,
                                           root.fr && root.fr.hold >= 0 ? root.fr.hold : -1, width, height)
                        }
                    }
                }
            }
            Column {
                spacing: 4
                Text { text: "NEXT"; color: root.cFaint; font.pixelSize: 11 }
                Row {
                    id: nextRow
                    spacing: 8
                    Repeater {
                        model: 3
                        Rectangle {
                            width: 56; height: 56; color: root.cSurface; radius: 6; border.color: root.cLine
                            Canvas {
                                anchors.fill: parent
                                onPaint: {
                                    var ctx = getContext("2d"); ctx.reset()
                                    var cells = (root.fr && root.fr.nextCells && index < root.fr.nextCells.length)
                                                ? root.fr.nextCells[index] : null
                                    var type = (root.fr && root.fr.next && index < root.fr.next.length) ? root.fr.next[index] : -1
                                    root.drawShape(ctx, cells, type, width, height)
                                }
                            }
                        }
                    }
                }
            }
        }

        // Where the seed came from: a round anyone can look up, or a practice game nobody can check.
        Text {
            width: parent.width; wrapMode: Text.WordWrap; color: root.claimable ? root.cFaint : root.cBad
            font.pixelSize: 11
            text: root.info === null ? ""
                  : (root.claimable
                     ? ("Seeded from public randomness" + (root.info.beacon && root.info.beacon.id
                        ? " (round " + root.info.beacon.id + ")" : "") + " — anyone can replay this game.")
                     : ("Practice game: not claimable and not postable. " + (root.info.practice || "")))
        }

        Text {
            width: parent.width; wrapMode: Text.WordWrap; color: root.cFaint; font.pixelSize: 12
            text: "←/→ move · SPACE or ↑ rotate · Z rotate back · X hard drop · ↓ soft · C hold · P pause · Esc stop"
        }

        // Pause and Stop, visible: the keys existed and nothing said so.
        Row {
            spacing: 8
            Button {
                text: root.paused ? "Resume" : "Pause"
                enabled: root.screen === "play"
                onClicked: root.togglePause()
            }
            Button {
                text: "Stop"
                enabled: root.screen === "play"
                onClicked: root.giveUp()
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                color: root.cFaint; font.pixelSize: 12
                text: root.screen === "play" ? (root.paused ? "paused" : "running") : "not running"
            }
        }

        Text {
            width: parent.width; wrapMode: Text.WordWrap; color: root.cBad; font.pixelSize: 13
            text: root.message; visible: root.message !== ""
        }

        // The leaderboard: always on screen, empty state included — Václav played a whole game and saw no
        // board and no way to submit, because both were hidden behind a reply that had not arrived.
        Column {
            spacing: 3
            Text {
                text: "HIGH SCORES — endless lines (ties to the faster game)"
                color: root.cFaint; font.pixelSize: 11
            }
            Text {
                visible: root.boardStatus.indexOf("error") === 0
                color: root.cBad; font.pixelSize: 11; wrapMode: Text.WordWrap; width: parent.width
                text: "No board here: this Basecamp has no delivery node, so scores cannot travel. Enable Logos Delivery and reopen the view."
            }
            Text {
                visible: !(root.scores && root.scores.entries && root.scores.entries.length > 0)
                color: root.cSub; font.pixelSize: 12
                text: root.checkedWin ? "No score posted yet." : "No scores yet — a finished, checked game can be posted."
            }
            Repeater {
                model: (root.scores && root.scores.entries) ? root.scores.entries.slice(0, 5) : 0
                Text {
                    color: modelData.mine ? root.cAccent : root.cSub; font.pixelSize: 12
                    text: modelData.rank + ". " + modelData.name + "  "
                          + (modelData.unit === "ticks" ? (Math.round(modelData.score / kTickHz) + " s") : modelData.score)
                }
            }
            // The name a posted score carries. publishScore() reads it; without this field Submit threw a
            // ReferenceError and stayed on "Posting…" (0.1.0).
            TextField {
                id: nameField
                width: 220
                maximumLength: 24
                placeholderText: "your name (anonymous if empty)"
                color: root.cText; font.pixelSize: 12
                background: Rectangle { color: root.cSurface; border.color: nameField.activeFocus ? root.cSub : root.cLine; radius: 4 }
                Keys.onReturnPressed: function (e) { e.accepted = true; root.forceActiveFocus() }
                Keys.onEnterPressed: function (e) { e.accepted = true; root.forceActiveFocus() }
                Keys.onEscapePressed: function (e) { e.accepted = true; root.forceActiveFocus() }
            }
            Text {
                color: root.cFaint; font.pixelSize: 11; wrapMode: Text.WordWrap; width: parent.width
                visible: !root.endless && (root.screen === "won" || root.screen === "over")
                text: "Only endless games go on the board: a claim game is for the membership. Press Endless to play for a score."
            }
            Button {
                text: root.posted.state === "posting" ? "Posting…"
                      : root.posted.state === "done" ? "Posted" : "Submit score"
                enabled: root.endless && root.checkedWin && root.posted.state !== "posting" && root.posted.state !== "done"
                onClicked: { root.publishScore(); root.forceActiveFocus() }
            }
            Text {
                color: root.cBad; font.pixelSize: 11; wrapMode: Text.WordWrap; width: parent.width
                visible: root.posted.state === "failed"
                text: "Not posted: " + ((root.posted.result && root.posted.result.error) || "the core refused it")
            }
            Text {
                color: root.cFaint; font.pixelSize: 11; wrapMode: Text.WordWrap; width: parent.width
                visible: root.checkedWin && root.posted.state === "" && !root.postable
                text: root.postableWhy
            }
        }

        Row {
            spacing: 8
            Button {
                text: root.screen === "play" ? "Restart" : "Claim game"
                onClicked: root.startGame(false)
                visible: root.screen !== "starting"
            }
            Button {
                text: "Endless"
                onClicked: root.startGame(true)
                visible: root.screen !== "starting"
            }
        }
    }

    // ── the start / end screens
    Rectangle {
        anchors.fill: parent
        color: root.screen === "start" || root.screen === "starting" ? root.cBg : "#a0101014"
        visible: root.screen !== "play"
        Column {
            anchors.centerIn: parent
            spacing: 14
            width: Math.min(parent.width - 80, 520)
            Text {
                width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                color: root.cText; font.pixelSize: 30; font.bold: true
                text: root.screen === "won" ? "You made it!"
                      : root.screen === "scored" ? "That was a good run"
                      : root.screen === "over" ? "Game over"
                      : root.screen === "checking" ? "Checking the game…" : "Stackfall"
            }
            Text {
                width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                color: root.cSub; font.pixelSize: 14
                text: root.screen === "start" || root.screen === "starting"
                      ? "Two ways to play. A CLAIM GAME is thirty lines, five to a chunk, every chunk proven — win it and you can claim a membership. ENDLESS has no goal and needs no membership: play until the well fills, and the lines you cleared go on the board (the faster game wins a tie)."
                      : (root.fr ? (root.fr.lines + " lines in " + Math.round(root.fr.seconds) + " s"
                                    + (root.endless ? " (endless)" : " · " + root.fr.chunks + " chunks digested")) : "")
            }
            Text {
                width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                color: root.cOk; font.pixelSize: 13
                visible: root.screen === "won" && !root.endless && root.claimable && root.claim.state === ""
                text: "This win is claimable: the claim is signed for the allocator and checked against the record."
            }
            Text {
                width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                color: root.cSub; font.pixelSize: 13
                visible: root.screen === "won" && root.claim.state !== ""
                text: "Claim: " + root.claim.state
            }
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                text: root.claim.state === "asking" || root.claim.state === "pending" ? "Claiming…" : "Claim membership"
                visible: root.screen === "won" && !root.endless && root.claimable && root.claim.state !== "active"
                enabled: !(root.claim.state === "asking" || root.claim.state === "pending")
                onClicked: root.claimMembership()
            }
            // An endless score is posted from here too, under the name in the side panel's field.
            Button {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: root.screen === "scored"
                text: root.posted.state === "posting" ? "Posting…"
                      : root.posted.state === "done" ? "Posted" : ("Submit score as " + (nameField.text.trim() || "anonymous"))
                enabled: root.checkedWin && root.posted.state !== "posting" && root.posted.state !== "done"
                onClicked: { root.publishScore(); root.forceActiveFocus() }
            }
            Text {
                width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                color: root.cBad; font.pixelSize: 13
                visible: root.screen === "scored" && root.posted.state === "failed"
                text: "Not posted: " + ((root.posted.result && root.posted.result.error) || "the core refused it")
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 8
                Button { text: "Claim game"; visible: root.screen !== "starting"; onClicked: root.startGame(false) }
                Button { text: "Endless"; visible: root.screen !== "starting"; onClicked: root.startGame(true) }
            }
        }
    }

    Rectangle {
        anchors.centerIn: parent
        width: 260; height: 90; radius: 10
        color: root.cRaised; border.color: root.cLine
        visible: root.paused && root.screen === "play"
        Text { anchors.centerIn: parent; text: "Paused — P to go on"; color: root.cText; font.pixelSize: 15 }
    }

    Component.onCompleted: root.forceActiveFocus()
}
