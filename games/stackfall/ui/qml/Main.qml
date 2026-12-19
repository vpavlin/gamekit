// Stackfall, on gamekit (the Logos game SDK): stackfall_core is a gk::Host. This view is thin — it draws the
// well the core sends and sends one action per frame. The rules, the record, the proof of work, the
// check and the claim all live in the core, so a win here is provable by anyone (the gifter's WASM
// verifier replays the record).
//
// Keys: ←/→ move · ↑ or Space rotate · Z rotate back · ↓ soft drop · X hard drop · C hold ·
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
        : (root.boardStatus === "error: no leaderboard here"
           ? "Not posted: this Basecamp has no Logos Delivery module to carry scores."
           : (root.boardStatus.indexOf("error") === 0 ? ("Not posted yet: the board isn't connected (" + root.boardStatus.substring(7) + ")") : ""))
    property bool paused: false
    property bool confirmQuit: false   // Esc once in a claim game: paused, asking whether to give up
    // A won claim game whose membership isn't claimed yet: Enter must not start a new game over it.
    readonly property bool claimWaiting: root.screen === "won" && !root.endless && root.claimable && root.claim.state !== "active"
    // The claim game's goal, from the core's params (its defaults with the environment's overrides), so
    // the screens say what this core will actually ask for.
    property int claimGoal: 30
    property int claimChunk: 5
    function pollParams() {
        callVia("snapshot", [], function (raw) {
            const r = root.parse(raw)
            if (r && r.params) {
                if (r.params.goal > 0) root.claimGoal = r.params.goal
                if (r.params.chunk > 0) root.claimChunk = r.params.chunk
            }
        })
    }
    readonly property int proofsNeeded: root.fr && root.fr.goal > 0
        ? Math.ceil(root.fr.goal / Math.max(1, root.fr.chunk)) : Math.ceil(root.claimGoal / Math.max(1, root.claimChunk))
    function linesWord(n) { return n + (n === 1 ? " line" : " lines") }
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
    // A tap of ←/→/↓ shorter than a frame's round trip used to be lost: the key was down and up again
    // before any frame read `held`. The tap is latched and sent once if the key is already up.
    property string tapped: ""
    function currentAction() {
        if (root.onceQueue.length > 0) { var a = root.onceQueue[0]; root.onceQueue = root.onceQueue.slice(1); return a }
        if (root.held !== "none") { root.tapped = ""; return { act: root.held } }
        if (root.tapped !== "") { var t = root.tapped; root.tapped = ""; return { act: t } }
        return { act: "none" }
    }

    function startGame(endless) {
        root.endless = !!endless
        root.forceActiveFocus()
        root.screen = "starting"; root.message = ""; root.fr = null; root.info = null
        root.claim = { state: "", result: null }; root.posted = { state: "", result: null }; root.paused = false; root.confirmQuit = false
        root.checkedWin = false
        root.onceQueue = []; root.held = "none"; root.tapped = ""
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
    Timer { interval: root.screen === "play" ? 15000 : 5000; repeat: true; triggeredOnStart: true; running: root.activeNow; onTriggered: { root.pollBoard(); if (root.screen === "start") root.pollParams() } }

    // ── the frame loop: one call in flight at a time (Stackfall needs an ordered input, not a rate)
    function pump() {
        if (root.inFlight > 0 || !root.info) return
        const act = root.currentAction()
        root.inFlight++
        const gid = root.info.gameId
        act.g = gid
        callVia("frame", [gid, JSON.stringify(act)], function (raw) {
            root.inFlight = Math.max(0, root.inFlight - 1)
            const f = root.parse(raw)
            if (!f || !f.ok) return
            if (!root.info || root.info.gameId !== gid) return    // a reply for a game that is gone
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
        if (e.key === Qt.Key_Escape) {
            // Endless: Esc ends the run and its lines are the score. A claim game asks first: one stray
            // Esc must not throw a game and its proofs away.
            if (root.screen === "play" && !root.endless && !root.confirmQuit) { if (!root.paused) root.togglePause(); root.confirmQuit = true }
            else { root.confirmQuit = false; root.paused = false; root.giveUp() }
            e.accepted = true; return
        }
        if (e.key === Qt.Key_P) { root.confirmQuit = false; root.togglePause(); e.accepted = true; return }
        if ((e.key === Qt.Key_Return || e.key === Qt.Key_Enter) && root.screen !== "play" && root.screen !== "starting"
                && root.screen !== "checking" && !root.claimWaiting) { root.startGame(true); e.accepted = true; return }
        if (root.screen !== "play" || root.paused) return
        if (e.key === Qt.Key_Left || e.key === Qt.Key_A) { root.held = "left"; root.tapped = "left" }
        else if (e.key === Qt.Key_Right || e.key === Qt.Key_D) { root.held = "right"; root.tapped = "right" }
        else if (e.key === Qt.Key_Down || e.key === Qt.Key_S) { root.held = "soft"; root.tapped = "soft" }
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

    // ── the playfield: the well on the left, the side panel on its right, the pair centred. The start, end
    // and pause screens cover the WELL only, so the panel (board, name, buttons) is never hidden or dimmed.
    readonly property real wellH: Math.max(300, root.height - 48)
    readonly property real wellW: Math.min(wellH / 2, root.width * 0.45)
    readonly property real panelW: Math.min(400, Math.max(300, root.width - wellW - 96))

    Item {
        id: well
        x: Math.max(16, (root.width - root.wellW - 32 - root.panelW) / 2)
        y: (root.height - root.wellH) / 2
        width: root.wellW
        height: root.wellH

        Canvas {
            id: board
            anchors.fill: parent
            renderStrategy: Canvas.Cooperative
            onPaint: {
                var ctx = getContext("2d")
                ctx.reset()
                const f = root.fr
                const cols = f ? f.cols : 10, rows = f ? f.rows : 20
                const cell = Math.min(width / cols, height / rows)
                const ox = (width - cell * cols) / 2, oy = (height - cell * rows) / 2
                ctx.fillStyle = root.cSurface
                ctx.fillRect(ox, oy, cell * cols, cell * rows)
                ctx.strokeStyle = root.cLine
                ctx.lineWidth = 1
                for (var c = 1; c < cols; c++) { ctx.beginPath(); ctx.moveTo(ox + c * cell, oy); ctx.lineTo(ox + c * cell, oy + rows * cell); ctx.stroke() }
                for (var r = 1; r < rows; r++) { ctx.beginPath(); ctx.moveTo(ox, oy + r * cell); ctx.lineTo(ox + cols * cell, oy + r * cell); ctx.stroke() }
                if (!f) return
                const wellCells = f.well || ""
                for (var i = 0; i < wellCells.length; i++) {
                    const v = wellCells.charCodeAt(i) - 48
                    if (v <= 0) continue
                    ctx.fillStyle = root.pieceColours[(v - 1) % 7]
                    ctx.fillRect(ox + (i % cols) * cell + 1, oy + Math.floor(i / cols) * cell + 1, cell - 2, cell - 2)
                }
                const piece = (f.piece && f.piece.cells) ? f.piece.cells : []
                ctx.fillStyle = root.pieceColours[(f.piece ? f.piece.type : 0) % 7]
                for (var k = 0; k < piece.length; k++)
                    ctx.fillRect(ox + piece[k][0] * cell + 1, oy + piece[k][1] * cell + 1, cell - 2, cell - 2)
            }
            Component.onCompleted: requestPaint()
        }

        // start / checking / end / pause: over the well only
        Rectangle {
            anchors.fill: parent
            radius: 8
            color: root.screen === "start" || root.screen === "starting" ? Qt.rgba(0.08, 0.08, 0.09, 0.92) : Qt.rgba(0.06, 0.06, 0.07, 0.86)
            visible: root.screen !== "play" || root.paused
            MouseArea { anchors.fill: parent; onClicked: root.forceActiveFocus() }   // clicks stay off the well

            Column {
                anchors.centerIn: parent
                width: parent.width - 40
                spacing: 14

                Text {
                    width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                    color: root.cText; font.pixelSize: 26; font.bold: true
                    text: root.paused && root.screen === "play" ? (root.confirmQuit ? "Give up this game?" : "Paused")
                          : root.screen === "won" ? "You made it!"
                          : root.screen === "scored" ? "Game over"
                          : root.screen === "over" ? "Game over"
                          : root.screen === "checking" ? "Checking the game…"
                          : root.screen === "starting" ? "Starting…" : "Stackfall"
                }
                Text {
                    width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                    color: root.cSub; font.pixelSize: 14
                    text: root.paused && root.screen === "play" ? (root.confirmQuit ? "It ends here and can't be claimed. Esc again to give up, P to keep playing." : "P to go on.")
                          : root.screen === "start" || root.screen === "starting"
                            ? "Clear lines as the pieces fall. ENDLESS goes on until the well fills; the lines you clear go on the board. A CLAIM GAME is " + root.linesWord(root.claimGoal) + ", every " + (root.claimChunk === 1 ? "line" : root.claimChunk + " lines") + " proven with work; win it to claim a membership."
                            : (root.fr ? (root.fr.lines + (root.fr.lines === 1 ? " line" : " lines") + " in "
                                          + Math.floor(root.fr.seconds / 60) + ":" + ("0" + (Math.floor(root.fr.seconds) % 60)).slice(-2)
                                          + (root.endless ? "" : " · " + root.fr.chunks + " of " + Math.ceil(root.fr.goal / Math.max(1, root.fr.chunk)) + " proofs")) : "")
                }
                Text {
                    width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                    // on the start screen a message is an error; after a game it says how it ended (not an error)
                    color: root.screen === "start" ? root.cBad : root.cSub; font.pixelSize: 13
                    text: root.message; visible: root.message !== "" && root.screen !== "play"
                }

                // an endless game's score
                Column {
                    width: parent.width
                    spacing: 8
                    visible: root.screen === "scored"
                    TextField {
                        id: nameField
                        width: parent.width
                        maximumLength: 24
                        placeholderText: "Your name (empty = anonymous)"
                        color: root.cText; font.pixelSize: 13
                        background: Rectangle { color: root.cSurface; border.color: nameField.activeFocus ? root.cAccent : root.cLine; radius: 6 }
                        Keys.onReturnPressed: function (e) { e.accepted = true; if (submitButton.enabled) root.publishScore(); root.forceActiveFocus() }
                        Keys.onEnterPressed: function (e) { e.accepted = true; if (submitButton.enabled) root.publishScore(); root.forceActiveFocus() }
                        Keys.onEscapePressed: function (e) { e.accepted = true; root.forceActiveFocus() }
                    }
                    LogosButton {
                        id: submitButton
                        width: parent.width
                        text: root.posted.state === "posting" ? "Posting…"
                              : root.posted.state === "done" ? "Posted to the board"
                              : !(root.fr && root.fr.lines > 0) ? "No lines to post"
                              : ("Post " + root.fr.lines + (root.fr.lines === 1 ? " line" : " lines") + " as " + (nameField.text.trim() || "anonymous"))
                        enabled: root.checkedWin && root.postable && !!(root.fr && root.fr.lines > 0) && root.posted.state !== "posting" && root.posted.state !== "done"
                        variant: enabled ? LogosButton.Variant.Primary : LogosButton.Variant.Secondary
                        onClicked: { root.publishScore(); root.forceActiveFocus() }
                    }
                    Text {
                        width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                        color: root.posted.state === "failed" ? root.cBad : root.cFaint; font.pixelSize: 12
                        visible: text !== ""
                        text: root.posted.state === "failed"
                              ? "Not posted: " + ((root.posted.result && root.posted.result.error) || "the core refused it")
                              : (root.checkedWin && root.posted.state === "" && !root.postable ? root.postableWhy : "")
                    }
                }

                // a claim game's win
                Text {
                    width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                    color: root.cSub; font.pixelSize: 13
                    visible: root.screen === "won" && root.claim.state !== ""
                    text: ({ asking: "Asking the gifter: it replays your game and checks its proofs, then registers a membership. This takes a minute or two.",
                             pending: "Requested: waiting for the membership to go active. This can take several minutes.",
                             active: "Your membership is active. Restart Basecamp to start using it.",
                             failed: "The claim didn't go through: " + ((root.claim.result && (root.claim.result.message || root.claim.result.error)) || "unknown error") })[root.claim.state] || ""
                }
                LogosButton {
                    width: parent.width
                    text: root.claim.state === "asking" || root.claim.state === "pending" ? "Claiming…" : "Claim RLN membership"
                    visible: root.screen === "won" && !root.endless && root.claimable && root.claim.state !== "active"
                    enabled: !(root.claim.state === "asking" || root.claim.state === "pending")
                    variant: enabled ? LogosButton.Variant.Primary : LogosButton.Variant.Secondary
                    onClicked: root.claimMembership()
                }

                Column {
                    width: parent.width
                    spacing: 8
                    visible: !root.paused && (root.screen === "start" || root.screen === "scored" || root.screen === "over" || root.screen === "won")
                    LogosButton {
                        width: parent.width; text: root.screen === "start" ? "Play endless" : "Play endless again"
                        // What Enter does: the main action, unless a claim or a score to post is waiting.
                        variant: !root.claimWaiting && !(submitButton.visible && submitButton.enabled) ? LogosButton.Variant.Primary : LogosButton.Variant.Secondary
                        onClicked: root.startGame(true)
                    }
                    LogosButton { width: parent.width; text: "Claim game (" + root.linesWord(root.claimGoal) + ")"; onClicked: root.startGame(false) }
                    Text {
                        width: parent.width; horizontalAlignment: Text.AlignHCenter; color: root.cFaint; font.pixelSize: 11
                        text: root.claimWaiting ? "Enter plays endless once you've claimed" : "Enter plays endless"
                    }
                }
            }
        }
    }

    // ── the side panel
    Flickable {
        id: side
        x: well.x + well.width + 32
        y: well.y
        width: root.panelW
        height: well.height
        contentHeight: panelCol.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: panelCol
            width: parent.width
            spacing: 16

            Text { text: "Stackfall"; color: root.cText; font.pixelSize: 26; font.bold: true }

            Row {
                spacing: 22
                Column { Text { text: "LINES"; color: root.cFaint; font.pixelSize: 11 }
                         Text { text: root.fr ? (root.endless ? ("" + root.fr.lines) : (root.fr.lines + " / " + root.fr.goal)) : "—"; color: root.cText; font.pixelSize: 20; font.bold: true } }
                Column { Text { text: "LEVEL"; color: root.cFaint; font.pixelSize: 11 }
                         Text { text: root.fr ? ("" + root.fr.level) : "—"; color: root.cText; font.pixelSize: 20; font.bold: true } }
                Column { Text { text: "TIME"; color: root.cFaint; font.pixelSize: 11 }
                         Text { text: root.fr ? (Math.floor(root.fr.seconds / 60) + ":" + ("0" + (Math.floor(root.fr.seconds) % 60)).slice(-2)) : "—"
                                color: root.cText; font.pixelSize: 20; font.bold: true } }
                Column { Text { text: "MODE"; color: root.cFaint; font.pixelSize: 11 }
                         Text { text: root.info === null ? "—" : (root.endless ? "endless" : "claim")
                                color: root.endless ? root.cAccent : root.cText; font.pixelSize: 20; font.bold: true } }
            }

            Row {
                spacing: 22
                Column {
                    spacing: 4
                    Text { text: "HOLD" + (root.fr && !root.fr.canHold ? " (used)" : ""); color: root.cFaint; font.pixelSize: 11 }
                    Rectangle {
                        width: 64; height: 64; color: root.cSurface; radius: 6; border.color: root.cLine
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
                                width: 52; height: 52; color: root.cSurface; radius: 6; border.color: root.cLine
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

            // proof of work (claim game) — endless digests too, so a posted score costs work to fake
            Column {
                spacing: 6
                width: parent.width
                visible: root.fr !== null
                Text { text: root.endless ? "PROOF OF WORK (backs your score)" : "PROOF OF WORK (" + root.proofsNeeded + " needed to claim)"; color: root.cFaint; font.pixelSize: 11 }
                Row {
                    spacing: 6
                    visible: !root.endless
                    Repeater {
                        model: Math.min(root.proofsNeeded, 16)   // a box per proof (a very long claim shows the first 16)
                        Rectangle {
                            width: 20; height: 20; radius: 4
                            color: root.fr && index < root.fr.chunks ? root.cOk
                                 : (root.fr && index < root.fr.chunks + root.fr.pending ? root.cRaised : "transparent")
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
                        return (pr.found !== undefined ? (pr.found + " found") : "") + (pr.digesting ? " · working" : "") + rate
                    }
                }
            }

            Row {
                spacing: 8
                visible: root.screen === "play"
                LogosButton { text: root.paused ? "Resume" : "Pause"; onClicked: { root.togglePause(); root.forceActiveFocus() } }
                LogosButton { text: root.endless ? "End game" : "Give up"; onClicked: { root.giveUp(); root.forceActiveFocus() } }
            }

            Text {
                width: parent.width; wrapMode: Text.WordWrap; color: root.cFaint; font.pixelSize: 12
                text: "←/→ move · ↑ or Space rotate · Z rotate back · ↓ soft drop · X hard drop · C hold · P pause · Esc end"
            }

            // the board
            Column {
                width: parent.width
                spacing: 4
                Text { text: "HIGH SCORES · endless, most lines"; color: root.cFaint; font.pixelSize: 11 }
                Text {
                    width: parent.width; wrapMode: Text.WordWrap; font.pixelSize: 11
                    color: root.boardStatus.indexOf("error") === 0 ? root.cBad : root.cFaint
                    text: root.boardStatus === "" ? "connecting to the board…"
                          : root.boardStatus === "online" ? "online"
                          : root.boardStatus === "error: no leaderboard here" ? "No board: this Basecamp has no Logos Delivery module."
                          : root.boardStatus.indexOf("error: ") === 0 ? ("Board: " + root.boardStatus.substring(7) + " (retrying)")
                          : root.boardStatus
                }
                Text {
                    visible: !(root.scores && root.scores.entries && root.scores.entries.length > 0)
                    color: root.cSub; font.pixelSize: 12
                    text: "No scores yet."
                }
                Repeater {
                    model: (root.scores && root.scores.entries) ? root.scores.entries.slice(0, 10) : 0
                    Row {
                        spacing: 8
                        Text { width: 24; text: modelData.rank + "."; color: root.cFaint; font.pixelSize: 13 }
                        Text { width: 170; elide: Text.ElideRight; text: modelData.name; color: modelData.mine ? root.cAccent : root.cText; font.pixelSize: 13 }
                        Text { text: modelData.score + " lines"; color: modelData.mine ? root.cAccent : root.cSub; font.pixelSize: 13 }
                    }
                }
            }

            // where the seed came from
            Text {
                width: parent.width; wrapMode: Text.WordWrap; color: root.claimable ? root.cFaint : root.cBad
                font.pixelSize: 11
                visible: root.info !== null
                text: root.info === null ? ""
                      : (root.claimable
                         ? ("Seeded from public randomness" + (root.info.beacon && root.info.beacon.id
                            ? " (round " + root.info.beacon.id + ")" : "") + ": anyone can replay this game.")
                         : ("Practice game: not claimable and not postable. " + (root.info.practice || "")))
            }
        }
    }

    onFrChanged: board.requestPaint()
    Component.onCompleted: root.forceActiveFocus()
}
