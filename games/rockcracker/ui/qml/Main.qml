// Rockcracker, on gamekit (the Logos game SDK): rockcracker_core is a gk::Host. This view is thin — it draws the
// field the core sends and sends the held keys, once per frame. The rules, the record, the proof of work,
// the check and the claim all live in the core, so a win here is provable by anyone (the WASM verifier
// replays the record).
//
// Keys: ←/→ or A/D rotate · ↑ or W thrust · Space, Z or X fire (held = a stream) · P pause · Esc end.
//
// The input model is LEVELS, not taps: the view sends what is held this frame and the core repeats it
// (rotation turns every tick, fire streams on its cooldown). A tap shorter than a frame is sent as soon
// as the key goes down, so nothing is lost — the next frame carries the release.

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

    // ── core bridge (every call is async; never a blocking call in a view)
    readonly property string coreName: "rockcracker_core"
    function _deliver(cb, raw) { if (cb) { try { cb(raw === undefined || raw === null ? "" : raw) } catch (e) { console.warn("rockcracker view: " + e) } } }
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

    // ── state
    property string screen: "start"      // start | starting | play | checking | won | scored | over
    property string message: ""
    property var info: null               // newGame's reply
    property var fr: null                 // the last frame (the core's picture)
    property int inFlight: 0
    property var claim: ({ state: "", result: null })
    property bool claimable: false
    property bool checkedWin: false      // a finished game whose replay checked out (submit-able)
    property bool endless: false         // no goal, no claim: play until the last ship is gone
    property int claimWaves: 6           // the claim game's goal, read from the core's status
    function waveWord(n) { return n === 1 ? "wave" : "waves" }   // "1 waves" reads like a typo, and it is
    property string boardStatus: ""      // leaderboard()'s status: "error: no leaderboard here" means no node
    // A score can only be posted if (a) the game was seeded from a public beacon, so others can replay it,
    // and (b) this Basecamp has a delivery node for the board. Say which one is missing rather than
    // disabling a button with no reason.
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
    property var scores: ({})
    property string nickname: ""
    property bool nameLoaded: false
    property var posted: ({ state: "", result: null })
    readonly property bool playing: root.screen === "play" || root.screen === "checking"
    readonly property bool activeNow: Qt.application.state === Qt.ApplicationActive && root.visible

    // What the player is holding right now: levels, sent as they are every frame.
    property bool keyL: false
    property bool keyR: false
    property bool keyThrust: false
    property bool keyFire: false
    property bool giveUpHeld: false      // an endless game's give-up is a recorded input: hold it until over

    // A key held when the window loses focus or goes to the background never gets its release event:
    // the release lands elsewhere, and the ship would keep thrusting or firing when the player comes
    // back (the session only pauses ticks). Clear the held levels wherever that can happen.
    function clearKeys() { root.keyL = false; root.keyR = false; root.keyThrust = false; root.keyFire = false }
    onActiveNowChanged: if (!root.activeNow) root.clearKeys()
    onActiveFocusChanged: if (!activeFocus) root.clearKeys()

    function startGame(endless) {
        root.endless = !!endless
        root.forceActiveFocus()
        root.screen = "starting"; root.message = ""; root.fr = null; root.info = null
        root.claim = { state: "", result: null }; root.posted = { state: "", result: null }; root.paused = false; root.confirmQuit = false
        root.checkedWin = false
        root.clearKeys(); root.giveUpHeld = false
        callVia("newGame", [root.endless ? "{\"scored\":true}" : "{}"], function (raw) {
            var r = root.parse(raw)
            if (!r || !r.ok) { root.screen = "start"; root.message = (r && r.error) || "rockcracker_core did not answer."; return }
            root.info = r
            root.endless = !!r.scored   // the core decides which game this is
            root.claimable = !!r.claimable
            root.screen = "play"
            root.forceActiveFocus()
        })
    }

    function endGame() {
        if (!root.info || root.screen !== "play") return
        if (root.endless) {                       // a recorded input: the endless game ends here
            root.giveUpHeld = true                // held every frame until the core says over
            return
        }
        callVia("abandon", [root.info.gameId], null)   // a claim game is abandoned, not given up
        root.screen = "over"; root.message = "You stopped this game."
    }
    function togglePause() {
        if (root.screen !== "play") return
        root.paused = !root.paused
        root.clearKeys()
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
                root.posted = r && r.ok ? { state: "done", result: r } : { state: "failed", result: { error: r && r.error ? r.error : "rockcracker_core did not answer" } }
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

    // The claim game's goal, so the start screen can say what a win takes. The method is
    // "snapshot": it is the host's surface method that carries params(), the rules' defaults
    // with the environment's overrides merged in (ROCKCRACKER_PARAMS and friends), so a tuned
    // or test-run game says the goal it will actually be played at. There is no "status"
    // method on the host; calling one left this at the default and the start screen lied.
    function pollStatus() {
        callVia("snapshot", [], function (raw) {
            const r = root.parse(raw)
            if (r && r.params && r.params.goal) root.claimWaves = r.params.goal
        })
    }

    // ── the frame loop: one call in flight at a time (the core wants an ordered input, not a rate)
    function pump() {
        if (root.inFlight > 0 || !root.info) return
        const act = { rot: root.keyR ? 1 : (root.keyL ? -1 : 0), thrust: root.keyThrust, fire: root.keyFire }
        if (root.giveUpHeld) act.giveUp = true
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
            if (f.over) root.giveUpHeld = false
            if (f.over && root.screen === "play") {
                // A claim game is won by proving the goal; an endless game never "wins" — it ends by
                // the last ship or a give-up, and that run is the score. Check it like a win, or
                // Submit stays disabled forever.
                if (f.won || root.endless) root.screen = "checking"
                else { root.screen = "over"; root.message = f.why === "time" ? "Out of time." : ("The game stopped: " + f.why) }
            }
            if (root.screen === "checking" && f.check && f.check.state === "done") {
                root.checkedWin = !!(f.check.result && f.check.result.ok)
                root.screen = root.checkedWin ? (root.endless ? "scored" : "won") : "over"
                if (!root.checkedWin) root.message = "The check refused the game: " + ((f.check.result && f.check.result.reason) || "no reason given")
            }
        })
    }
    Timer { interval: 25; repeat: true; running: root.playing && root.activeNow && !root.paused; onTriggered: root.pump() }

    Keys.onPressed: function (e) {
        if (e.isAutoRepeat) { e.accepted = true; return }        // the view holds the key; the core repeats it
        if (e.key === Qt.Key_Escape) {
            // Endless: Esc ends the run and its points are the score. A claim game asks first: one stray
            // Esc must not throw a game and its proofs away.
            if (root.screen === "play" && !root.endless && !root.confirmQuit) { if (!root.paused) root.togglePause(); root.confirmQuit = true }
            else { root.confirmQuit = false; root.paused = false; root.endGame() }
            e.accepted = true; return
        }
        if (e.key === Qt.Key_P) { root.confirmQuit = false; root.togglePause(); e.accepted = true; return }
        if ((e.key === Qt.Key_Return || e.key === Qt.Key_Enter) && root.screen !== "play" && root.screen !== "starting"
                && root.screen !== "checking" && !root.claimWaiting) { root.startGame(true); e.accepted = true; return }
        if (root.screen !== "play" || root.paused) return
        if (e.key === Qt.Key_Left || e.key === Qt.Key_A) root.keyL = true
        else if (e.key === Qt.Key_Right || e.key === Qt.Key_D) root.keyR = true
        else if (e.key === Qt.Key_Up || e.key === Qt.Key_W) root.keyThrust = true
        else if (e.key === Qt.Key_Space || e.key === Qt.Key_Z || e.key === Qt.Key_X) root.keyFire = true
        e.accepted = true
    }
    Keys.onReleased: function (e) {
        if (e.isAutoRepeat) return
        if (e.key === Qt.Key_Left || e.key === Qt.Key_A) root.keyL = false
        else if (e.key === Qt.Key_Right || e.key === Qt.Key_D) root.keyR = false
        else if (e.key === Qt.Key_Up || e.key === Qt.Key_W) root.keyThrust = false
        else if (e.key === Qt.Key_Space || e.key === Qt.Key_Z || e.key === Qt.Key_X) root.keyFire = false
    }

    Rectangle { anchors.fill: parent; color: root.cBg }

    // A hold-to-act button: sends its level while the pointer is down, exactly like a held key.
    component HoldButton: Rectangle {
        property string label: ""
        signal pressHeld()
        signal releaseHeld()
        width: label.length > 2 ? 92 : 56
        height: 40
        radius: 8
        color: ma.pressed ? root.cAccent : root.cRaised
        border.color: ma.pressed ? root.cAccent : root.cFaint
        border.width: ma.pressed ? 2 : 1
        Text { anchors.centerIn: parent; text: label; color: ma.pressed ? root.cBg : root.cText
               font.pixelSize: 13; font.bold: true }
        MouseArea { id: ma; anchors.fill: parent; onPressed: pressHeld()
                    onReleased: releaseHeld(); onCanceled: releaseHeld() }
    }

    // ── the field on the left, the side panel on its right. The start, end and pause screens cover
    // the FIELD only, so the panel (board, name, buttons) is never hidden or dimmed.
    readonly property real panelW: Math.min(400, Math.max(300, root.width - 480))
    readonly property real fieldW: root.width - root.panelW - 96
    readonly property real fieldH: Math.min(root.height - 48, root.fieldW * 640 / 960)

    Item {
        id: field
        x: 16
        y: (root.height - root.fieldH) / 2
        width: root.fieldW
        height: root.fieldH

        Canvas {
            id: board
            anchors.fill: parent
            renderStrategy: Canvas.Cooperative
            onPaint: {
                var ctx = getContext("2d")
                ctx.reset()
                ctx.fillStyle = root.cSurface
                ctx.fillRect(0, 0, width, height)
                const f = root.fr
                const W = f ? f.w : 960, H = f ? f.h : 640
                const s = Math.min(width / W, height / H)
                ctx.save()
                ctx.translate((width - W * s) / 2, (height - H * s) / 2)
                ctx.scale(s, s)

                // the stars: a fixed scatter, the same every game (the view's own decoration — the
                // game's determinism is the core's, not this)
                ctx.fillStyle = root.cFaint
                for (var i = 0; i < 110; i++) {
                    const sx = (i * 197 + 31) % W, sy = (i * 331 + 77) % H
                    ctx.globalAlpha = 0.18 + (i % 3) * 0.16
                    ctx.fillRect(sx, sy, i % 7 === 0 ? 2 : 1, i % 7 === 0 ? 2 : 1)
                }
                ctx.globalAlpha = 1
                if (!f) { ctx.restore(); return }

                // everything wraps on the torus, and the picture must wrap with it: an entity near an
                // edge is drawn at every offset that would be on screen
                function wrapped(x, y, rr, fn) {
                    for (var ox = -W; ox <= W; ox += W)
                        for (var oy = -H; oy <= H; oy += H) {
                            const px = x + ox, py = y + oy
                            if (px < -rr || px > W + rr || py < -rr || py > H + rr) continue
                            fn(px, py)
                        }
                }

                // the rocks: the outline the core sends (ten points from its seed), wireframe
                ctx.strokeStyle = root.cSub
                ctx.lineWidth = 2
                ctx.fillStyle = root.cRaised
                const rocks = f.rocks || []
                for (var k = 0; k < rocks.length; k++) {
                    const r = rocks[k]
                    wrapped(r.x, r.y, r.r + 4, function (px, py) {
                        ctx.beginPath()
                        const v = r.v || []
                        for (var j = 0; j < v.length; j++) {
                            if (j === 0) ctx.moveTo(px + v[j][0], py + v[j][1])
                            else ctx.lineTo(px + v[j][0], py + v[j][1])
                        }
                        ctx.closePath()
                        ctx.fill()
                        ctx.stroke()
                    })
                }

                // the shots: a streak along the velocity with a white head. A lone dot was
                // invisible against the stars; the player must see every shot leave the nose.
                const bullets = f.bullets || []
                ctx.strokeStyle = root.cAccent
                ctx.lineWidth = 2
                for (var b = 0; b < bullets.length; b++) {
                    const bu = bullets[b]
                    const bv = bu.v || [0, 0]
                    wrapped(bu.x, bu.y, 26, function (px, py) {
                        ctx.beginPath()
                        ctx.moveTo(px - bv[0] * 0.03, py - bv[1] * 0.03)
                        ctx.lineTo(px, py)
                        ctx.stroke()
                    })
                    wrapped(bu.x, bu.y, 4, function (px, py) {
                        ctx.fillStyle = "#ffffff"
                        ctx.fillRect(px - 1.5, py - 1.5, 3, 3)
                    })
                }

                // the ship: a triangle, nose along its angle (0 = up, clockwise), blinking while
                // the respawn invulnerability is on, with a flame while it thrusts
                const ship = f.ship || {}
                if (ship.alive) {
                    const blink = (ship.invuln > 0) ? (((f.tick % 12) < 6) ? 0.35 : 0.95) : 1
                    wrapped(ship.x, ship.y, 16, function (px, py) {
                        ctx.save()
                        ctx.translate(px, py)
                        ctx.rotate((ship.a || 0) * Math.PI * 2 / 256)
                        ctx.globalAlpha = blink
                        if (root.keyThrust && (f.tick % 4) < 2) {
                            ctx.strokeStyle = root.cAccent
                            ctx.beginPath()
                            ctx.moveTo(-4, 8); ctx.lineTo(0, 17); ctx.lineTo(4, 8)
                            ctx.stroke()
                        }
                        // muzzle flash: the nose blinks on the shot cooldown while FIRE is held,
                        // so a shot leaving is visible even before the core's bullet appears
                        if (root.keyFire && (f.tick % 4) < 2) {
                            ctx.fillStyle = root.cAccent
                            ctx.beginPath()
                            ctx.arc(0, -15, 3.5, 0, 2 * Math.PI)
                            ctx.fill()
                        }
                        ctx.strokeStyle = root.cAccent   // yours: the one coral thing on the field
                        ctx.fillStyle = root.cBg
                        ctx.lineWidth = 2.5
                        ctx.beginPath()
                        ctx.moveTo(0, -12); ctx.lineTo(-8, 9); ctx.lineTo(0, 4.5); ctx.lineTo(8, 9)
                        ctx.closePath()
                        ctx.fill(); ctx.stroke()
                        ctx.restore()
                        ctx.globalAlpha = 1
                        // a fresh ship (start, respawn) wears a ring while it can't be hit: where am I, at a glance
                        if (ship.invuln > 0) {
                            ctx.strokeStyle = root.cAccent
                            ctx.globalAlpha = 0.55
                            ctx.lineWidth = 1.5
                            ctx.beginPath()
                            ctx.arc(px, py, 24 + 4 * Math.sin(f.tick / 4), 0, 2 * Math.PI)
                            ctx.stroke()
                            ctx.globalAlpha = 1
                        }
                    })
                }
                ctx.restore()
            }
            Component.onCompleted: requestPaint()
        }

        // pointer controls for the same held levels the keyboard holds: a player without a
        // keyboard can fly and shoot, and the held look is a visible cue that fire is a stream.
        // After the Canvas on purpose: later siblings paint on top.
        Row {
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottomMargin: 10
            spacing: 8
            visible: root.playing && !root.paused
            HoldButton { label: "◀";  onPressHeld: root.keyL = true;      onReleaseHeld: root.keyL = false }
            HoldButton { label: "▶";  onPressHeld: root.keyR = true;      onReleaseHeld: root.keyR = false }
            HoldButton { label: "THR"; onPressHeld: root.keyThrust = true; onReleaseHeld: root.keyThrust = false }
            HoldButton { label: "FIRE"; onPressHeld: root.keyFire = true;  onReleaseHeld: root.keyFire = false }
        }

        // start / checking / end / pause: over the field only
        Rectangle {
            anchors.fill: parent
            radius: 8
            color: root.screen === "start" || root.screen === "starting" ? Qt.rgba(0.08, 0.08, 0.09, 0.92) : Qt.rgba(0.06, 0.06, 0.07, 0.86)
            visible: root.screen !== "play" || root.paused
            MouseArea { anchors.fill: parent; onClicked: root.forceActiveFocus() }   // clicks stay off the field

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
                          : root.screen === "starting" ? "Starting…" : "Rockcracker"
                }
                Text {
                    width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.WordWrap
                    color: root.cSub; font.pixelSize: 14
                    text: root.paused && root.screen === "play" ? (root.confirmQuit ? "It ends here and can't be claimed. Esc again to give up, P to keep playing." : "P to go on.")
                          : root.screen === "start" || root.screen === "starting"
                            ? "Break the rocks, dodge the rest. Hold the on-screen buttons or the keyboard: arrows / A D turn, up / W thrusts, space / Z / X fires (fire streams while held). ENDLESS goes on until the last ship is gone; the points you score go on the board. A CLAIM GAME is " + root.claimWaves + " " + root.waveWord(root.claimWaves) + ", every two proven with work; win it to claim a membership."
                            : (root.fr ? (root.fr.points + " points · " + root.fr.waves
                                          + (root.endless ? " " + root.waveWord(root.fr.waves)
                                                          : " of " + root.fr.goal + " " + root.waveWord(root.fr.goal))
                                          + " in " + Math.floor(root.fr.seconds / 60) + ":" + ("0" + (Math.floor(root.fr.seconds) % 60)).slice(-2)
                                          + (root.endless ? "" : " · " + root.fr.chunks + " of " + root.fr.chunksNeeded + " proofs")) : "")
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
                              : !(root.fr && root.fr.points > 0) ? "No points to post"
                              : ("Post " + root.fr.points + " points as " + (nameField.text.trim() || "anonymous"))
                        enabled: root.checkedWin && root.postable && !!(root.fr && root.fr.points > 0) && root.posted.state !== "posting" && root.posted.state !== "done"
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
                    LogosButton { width: parent.width; text: "Claim game (" + root.claimWaves + " " + root.waveWord(root.claimWaves) + ")"; onClicked: root.startGame(false) }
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
        x: root.width - root.panelW - 24
        y: field.y
        width: root.panelW
        height: field.height
        contentHeight: panelCol.height
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: panelCol
            width: parent.width
            spacing: 16

            Text { text: "Rockcracker"; color: root.cText; font.pixelSize: 26; font.bold: true }

            Row {
                spacing: 22
                Column { Text { text: "POINTS"; color: root.cFaint; font.pixelSize: 11 }
                         Text { text: root.fr ? ("" + root.fr.points) : "—"; color: root.cText; font.pixelSize: 20; font.bold: true } }
                Column { Text { text: "WAVE"; color: root.cFaint; font.pixelSize: 11 }
                         Text { text: root.fr ? (root.endless ? ("" + root.fr.waves) : (root.fr.waves + " / " + root.fr.goal)) : "—"; color: root.cText; font.pixelSize: 20; font.bold: true } }
                Column { Text { text: "LIVES"; color: root.cFaint; font.pixelSize: 11 }
                         Text { text: root.fr ? ("" + root.fr.lives) : "—"; color: root.cText; font.pixelSize: 20; font.bold: true } }
                Column { Text { text: "TIME"; color: root.cFaint; font.pixelSize: 11 }
                         Text { text: root.fr ? (Math.floor(root.fr.seconds / 60) + ":" + ("0" + (Math.floor(root.fr.seconds) % 60)).slice(-2)) : "—"
                                color: root.cText; font.pixelSize: 20; font.bold: true } }
                Column { Text { text: "MODE"; color: root.cFaint; font.pixelSize: 11 }
                         Text { text: root.info === null ? "—" : (root.endless ? "endless" : "claim")
                                color: root.endless ? root.cAccent : root.cText; font.pixelSize: 20; font.bold: true } }
                Column { Text { text: "SHOTS"; color: root.cFaint; font.pixelSize: 11 }
                         Text { text: root.fr ? ("" + root.fr.shots) : "—"; color: root.cText; font.pixelSize: 20; font.bold: true } }
            }

            // a lamp for the held fire: the core's reply is one round-trip away, and the player
            // should see the instant the key (or the button) is held, not a frame later
            Row {
                spacing: 8
                Rectangle { width: 10; height: 10; radius: 5; anchors.verticalCenter: parent.verticalCenter
                            color: root.keyFire ? root.cAccent : root.cRaised
                            border.color: root.keyFire ? root.cAccent : root.cFaint; border.width: 1 }
                Text { text: root.keyFire ? "FIRE held — shots streaming"
                         : "fire: space / Z / X, or hold FIRE"; color: root.cFaint; font.pixelSize: 11 }
            }

            // The claim budget, while inside the game that has to fit it. The session's frame
            // already carries claimBytes and maxClaimBytes, but the gifter's cap is only
            // checked at the won screen — measured at the default input cadence a win fits
            // with room to spare for roughly ten minutes of play, and a slow win from there
            // overflows. The player should see the budget fill, not discover the cap there.
            // Endless games send no claim, so they do not carry a budget.
            Column {
                spacing: 2
                width: parent.width
                visible: root.fr !== null && !root.endless
                Text { text: "CLAIM BUDGET"; color: root.cFaint; font.pixelSize: 11 }
                Text { text: root.fr ? (root.fr.claimBytes + " / " + root.fr.maxClaimBytes + " B") : "—"
                         color: !root.fr ? root.cText
                                : (root.fr.claimBytes > root.fr.maxClaimBytes ? root.cBad
                                   : (root.fr.claimBytes * 4 > root.fr.maxClaimBytes * 3 ? root.cAccent : root.cText))
                         font.pixelSize: 20; font.bold: true }
                Text { visible: root.fr !== null && root.fr.claimBytes > root.fr.maxClaimBytes
                         text: "over the gifter's cap — a win from here cannot be claimed; stop or let the game end"
                         color: root.cBad; font.pixelSize: 11; wrapMode: Text.WordWrap; width: parent.width }
                Text { visible: root.fr !== null && root.fr.claimBytes <= root.fr.maxClaimBytes
                              && root.fr.claimBytes * 4 > root.fr.maxClaimBytes * 3
                         text: "three quarters of the cap — a slow win from here may not fit"
                         color: root.cAccent; font.pixelSize: 11; wrapMode: Text.WordWrap; width: parent.width }
            }

            // proof of work (claim game) — endless digests too, so a posted score costs work to fake
            Column {
                spacing: 6
                width: parent.width
                visible: root.fr !== null
                Text { text: root.endless ? "PROOF OF WORK (backs your score)" : ("PROOF OF WORK (" + (root.fr ? root.fr.chunksNeeded : 0) + " needed to claim)"); color: root.cFaint; font.pixelSize: 11 }
                Row {
                    spacing: 6
                    visible: !root.endless
                    Repeater {
                        model: root.fr ? root.fr.chunksNeeded : 0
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
                LogosButton { text: root.endless ? "End game" : "Give up"; onClicked: { root.endGame(); root.forceActiveFocus() } }
            }

            Text {
                width: parent.width; wrapMode: Text.WordWrap; color: root.cFaint; font.pixelSize: 12
                text: "←/→ rotate · ↑ thrust · Space fire (hold for a stream) · P pause · Esc end"
            }

            // the board
            Column {
                width: parent.width
                spacing: 4
                Text { text: "HIGH SCORES · endless, most points"; color: root.cFaint; font.pixelSize: 11 }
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
                        Text { text: modelData.score + " pts"; color: modelData.mine ? root.cAccent : root.cSub; font.pixelSize: 13 }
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

    Component.onCompleted: { root.forceActiveFocus(); root.pollStatus() }
}