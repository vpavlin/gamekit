// The view around a real-time match, for any gk::rt game: the menu with open matches, codes and the relay
// switch, the way in and out, standings, chat, the Esc menu, holding the mouse, the frame loop and a picture
// that stays quick on a slow machine. A game's Main.qml is an RtShell with its own drawing inside, and says
// what the hands do. sdk/vendor.sh copies this; games/ohmageddon/ui/qml/Main.qml is an example, docs/realtime.md
// has the list. The core is gk::rt::Room behind lobby(), command() and frame().
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Logos.Theme
import Logos.Controls

Item {
    id: root
    width: 1120; height: 760
    focus: true
    clip: true

    // ---- what a game says about itself
    property string core: ""                  // the core module's name
    property string title: ""; property string tagline: ""; property url icon: "icon.png"
    property var keys: []                     // [["W A S D", "move"], …]: shown for the first seconds
    property string help: ""                  // the same in the Esc menu, in a line or two
    property string word: "match"; property string words: word + "es"      // what one is called: "race", "races"
    property string next: "Next round"
    property string entering: "Starting…"
    property string practice: "Practise alone"; property string meanwhile: "you can practise"
    property var hostWith: ({}); property var practiceWith: ({})      // extra keys for "host" and "practice"
    property Component options: null          // more choices under "Start a match"
    property Component settings: null         // the game's part of the Esc menu
    property var columns: ["Points", "Lost"]  // what "score" and "deaths" are called in the standings
    property string youWin: "You win the round"; property string wins: "wins the round"
    property var verb: function (m) { return "" }       // feed lines with "by" and "who": what they did
    property string alone: "is out"           // … and when nobody did it
    property bool byKeys: false               // the player looks around with keys now: a pointer resting near the edge means nothing
    property bool hidePointer: false          // a game without the mouse: no pointer over the picture
    property bool mouseLook: false            // hold the mouse and report how it moved: turned()
    property bool pictureChoice: false        // the game draws at `sharp` of full size: offer Auto, Fast, Sharp
    property bool dressesUp: false            // the game has a Christmas look: offer to switch it off (see `festive`)
    default property alias scene: sceneBox.data          // drawn behind everything here

    // ---- what it hears and answers
    property var hands: function (on) { return {} }      // each frame: what to send the core. on: the player's hands are on the game
    signal took(var f, var before)            // a frame came (before: the last one, null at the start)
    signal entered(); signal released()       // a match starts; hands off the keys
    signal restored(var v)                    // the settings kept with keep()
    signal turned(real dx, real dy)           // the mouse, in pixels
    signal pressed(int button); signal lifted(int button); signal wheeled(int way)
    signal keyDown(var e); signal keyUp(var e)          // keys the shell doesn't use itself (Esc, Tab, X, T, C, J)
    property var kept: ({})                   // the game's own settings: keep({…}) stores them

    // ---- what it can use
    // From 1 December to 6 January, unless the player would rather not.
    readonly property bool season: { const d = new Date(); return d.getMonth() === 11 || (d.getMonth() === 0 && d.getDate() <= 6) }
    readonly property bool festive: root.dressesUp && root.season && root.kept.festive !== false
    function tok(v, fb) { return (v === undefined || v === null) ? fb : v }
    readonly property var pal: (typeof Theme !== "undefined" && Theme.palette) ? Theme.palette : ({})
    readonly property color cBg: tok(pal.background, "#141416")
    readonly property color cSurface: tok(pal.surface, "#1c1c20")
    readonly property color cRaised: tok(pal.surfaceRaised, "#26262c")
    readonly property color cText: tok(pal.text, "#ececf1")
    readonly property color cSub: tok(pal.textSecondary, "#a8a8b3")
    readonly property color cFaint: tok(pal.textTertiary, "#8a8a95")
    readonly property color cLine: tok(pal.borderHairline, "#2e2e36")
    readonly property color cAccent: tok(pal.primary, "#ff7a3d")
    readonly property color cOk: tok(pal.success, "#5fbf7f")
    readonly property color cWarn: tok(pal.warning, "#e8b04a")
    readonly property color cBad: tok(pal.error, "#ef6f6c")
    readonly property var players8: ["#ff6b4d", "#40b8ff", "#73f266", "#ffd140", "#d173ff", "#40f2d9", "#ff8ccc", "#ebebf2"]
    readonly property bool narrow: width < 820
    readonly property bool tight: width < 560
    readonly property int humans: { let n = 0; for (const p of root.roster) if (!p.me && !p.bot) n++; return n }
    readonly property var rival: { for (const p of root.roster) if (!p.me) return p; return null }
    // nobody to play with after two minutes: say so (root.lobby makes it look again)
    readonly property bool found: root.lobby.relaysUp > 0
    readonly property bool longWait: { const l = root.lobby; return !(l.relaysUp > 0) && Date.now() - root.since > 120000 }
    property bool keysShown: false; property bool closing: false


    // ---- the core
    function call(method, args, cb) {
        if (typeof logos === "undefined" || logos === null || typeof logos.callModuleAsync !== "function") return false
        try { logos.callModuleAsync(root.core, method, args, function (r) { if (cb) cb(root.parse(r)) }, 20000); return true } catch (e) { return false }
    }
    function parse(raw) {
        let v = raw
        for (let i = 0; i < 3 && typeof v === "string"; i++) { if (v === "") return null; try { v = JSON.parse(v) } catch (e) { return null } }
        return (v && typeof v === "object") ? v : null
    }
    function command(c, cb) { call("command", [JSON.stringify(c)], function (r) { if (cb) cb(r); root.poll() }) }

    property var lobby: ({ rooms: [], relays: [], relay: {}, discovery: {} })
    property bool lobbyIn: false
    // Joinable first, then the most players, then the quickest line.
    readonly property var sorted: root.lobby.rooms.slice().sort(function (a, b) { const fa = a.players >= a.max, fb = b.players >= b.max; return fa !== fb ? (fa ? 1 : -1) : b.players !== a.players ? b.players - a.players : (a.ping < 0 ? 9999 : a.ping) - (b.ping < 0 ? 9999 : b.ping) })
    readonly property string best: root.sorted.length && root.sorted[0].players < root.sorted[0].max ? root.sorted[0].id : ""
    property string note: ""; onNoteChanged: if (root.note !== "") menu.contentY = 0                  // what went wrong, in words
    readonly property string homeOnly: "For now this code only works on your home network. It changes once a relay outside is found."
    property string mode: "menu"              // menu, joining, playing: the core's word
    property double since: Date.now()
    function poll() {
        call("lobby", [], function (r) {
            if (!r || !r.rooms) return
            root.lobby = r; if (r.error) root.note = r.error
            if (!root.lobbyIn) { root.lobbyIn = true; if (r.name) nameField.text = r.name; if (r.relay) { portField.text = String(r.relay.port || 47700); titleField.text = r.relay.title || ""; pubField.text = r.relay["public"] || "" } const v = r.view || {}; root.kept = v; if (v.quality !== undefined) root.quality = v.quality; if (v.scale > 0.2 && v.scale <= 1) root.sharp = v.scale; root.restored(v) }
            root.enter(r.state)
        })
    }
    function enter(s) {
        if (!s || s === root.mode) return
        const was = root.mode; root.mode = s
        if (s === "playing") { root.note = ""; root.menuOpen = false; root.f = null; root.rv = -1; root.roster = []; root.letGo(); root.keysShown = true; keysTimer.restart(); mouse.quiet = Date.now() + 700; mouse.wentAt = 0; root.forceActiveFocus(); root.entered() }
        if (was === "playing") { root.board = false; root.keep({}); root.f = null; root.menuOpen = false; root.chatting = false }
    }
    function keep(v) { root.kept = Object.assign({}, root.kept, v, { quality: root.quality, scale: Math.round(root.sharp * 100) / 100 }); root.command({ do: "view", v: root.kept }) }
    Timer { interval: root.mode === "playing" ? 2000 : 700; repeat: true; running: true; triggeredOnStart: true; onTriggered: root.poll() }

    // ---- the player's hands
    property bool menuOpen: false; onMenuOpenChanged: root.closing = false; property bool chatting: false; property bool board: false
    readonly property bool handsOn: root.film || root.mode === "playing" && !root.menuOpen && !root.chatting && root.activeFocus && Qt.application.state === Qt.ApplicationActive
    property bool holds: false                // the core holds the pointer for us
    // The core holds it through X11. Directly on Wayland, X11 still answers but never sees the mouse move: don't ask it.
    readonly property bool canHold: Qt.platform.pluginName === "xcb"
    readonly property bool onWayland: String(Qt.platform.pluginName).indexOf("wayland") === 0
    readonly property string freeMouse: "Wayland doesn't let this game hold the mouse, so the view keeps turning while the pointer is near the edge. For full mouse control, start Basecamp with QT_QPA_PLATFORM=xcb."
    property string tapeLine: ""; property bool film: false      // drawn from a tape (games/ohmageddon/map/film.sh)
    function letGo() { root.board = false; root.released() }
    onHandsOnChanged: { mouse.wentAt = 0; if (!handsOn) letGo() }
    onActiveFocusChanged: if (!activeFocus) letGo()
    Keys.onPressed: function (e) {
        if (root.mode !== "playing") return
        if (e.key === Qt.Key_Escape) { e.accepted = true; root.menuOpen = !root.menuOpen; if (!root.menuOpen) root.forceActiveFocus(); return }
        if (root.menuOpen) { e.accepted = false; return }
        e.accepted = true
        if (e.key === Qt.Key_X) root.board = true
        else if (e.key === Qt.Key_J && root.f && root.f.net && root.f.net.path === "practice" && root.best !== "") root.act({ do: "join", id: root.best })
        else if (e.key === Qt.Key_C && root.lobby.match && root.lobby.match.code) { clip.text = root.lobby.match.code; clip.selectAll(); clip.copy(); clipDone.restart() }
        else if (e.key === Qt.Key_T || e.key === Qt.Key_Return || e.key === Qt.Key_Enter) { root.chatting = true; chatField.text = ""; chatField.forceActiveFocus() }
        else root.keyDown(e)
    }
    Keys.onReleased: function (e) {
        if (root.mode !== "playing" || e.isAutoRepeat) return
        e.accepted = true; if (e.key === Qt.Key_X) root.board = false; else root.keyUp(e)
    }
    // Basecamp takes Tab to move the focus before a view sees the key, but hands it over to a Shortcut. It
    // keeps the release to itself, so Tab opens and closes the standings; X shows them while it's down.
    Shortcut { sequence: "Tab"; enabled: root.mode === "playing" && !root.menuOpen && !root.chatting && root.activeFocus; autoRepeat: false; onActivated: root.board = !root.board }

    // ---- the frame loop: the picture as soon as it's back
    property var f: null
    property int rv: -1; property var roster: []
    property int asked: 0; property int got: 0; property var flying: []
    property int fps: 0; property int drawn: 0; property double fpsAt: 0; property int good: 0
    property real time: 0                     // seconds, for moving things in the picture
    FrameAnimation {
        running: root.mode === "playing" && root.visible && !root.film
        onTriggered: {
            const now = Date.now(); root.time += Math.min(0.1, frameTime); root.drawn++
            if (now - root.fpsAt >= 1000) { root.fps = Math.round(root.drawn * 1000 / (now - root.fpsAt)); root.drawn = 0; root.fpsAt = now; root.pace() }
            if (root.mouseLook && !root.holds && root.handsOn && !root.byKeys && now > mouse.quiet && (mouse.containsMouse || now - mouse.wentAt < 4000)) {        // no way to hold the pointer: near the edge and just past it, keep turning
                const ex = mouse.containsMouse ? mouse.mouseX / mouse.width * 2 - 1 : mouse.ox, ey = mouse.containsMouse ? mouse.mouseY / mouse.height * 2 - 1 : mouse.oy, e = 0.72
                const tx = Math.abs(ex) > e ? (ex - Math.sign(ex) * e) / (1 - e) : 0, ty = Math.abs(ey) > e ? (ey - Math.sign(ey) * e) / (1 - e) : 0
                if (tx || ty) root.turned(tx * frameTime * 1500, ty * frameTime * 700)
            }
            // On a slow machine an answer takes a few frames to get here: keep a few on their way.
            root.flying = root.flying.filter(function (t) { return now - t < 1000 }); if (root.flying.length >= 4) return
            root.flying.push(now); const n = ++root.asked, on = root.handsOn
            root.call("frame", [JSON.stringify(Object.assign({ rv: root.rv, grab: on && root.mouseLook && root.canHold, fps: root.fps, scale: Math.round(root.sharp * 100) }, root.hands(on)))], function (r) { root.flying.shift(); if (n < root.got) return; root.got = n; root.take(r) })
        }
    }
    function take(r) {
        if (!r) return
        if (r.state !== "playing") { if (r.error) root.note = r.error; root.enter(r.state); return }
        if (r.rv === undefined) return        // the host hasn't let us in yet
        root.holds = root.canHold && r.mouse !== null && r.mouse !== undefined
        if (root.holds && root.handsOn && (r.mouse[0] || r.mouse[1])) root.turned(r.mouse[0], r.mouse[1])
        if (r.roster) { root.roster = r.roster; root.rv = r.rv }
        const before = root.f; root.f = r; root.took(r, before)
    }
    property real sharp: 0.7; property int detail: 1; property int quality: 0      // sharp: draw at this part of full size; detail 0-2; quality: 0 auto, 1 fast, 2 sharp
    // Sharpness follows what this machine can do. A smaller picture that isn't faster was for nothing (something
    // else is slow), so then it goes back and stays.
    property real tried: 0; property int before: 0; property int settled: 0; property bool climbing: true
    function pace() {
        if (root.quality === 2) { root.sharp = 1; root.detail = 1; return }
        const top = root.quality === 1 ? 0.5 : 1
        if (root.settled > 0) root.settled--
        else if (root.tried > 0) {
            if (root.fps < root.before * 1.12) { root.sharp = root.tried; root.settled = 20 }
            root.tried = 0
        } else if (root.fps < 48) { root.good = 0; root.climbing = false; if (root.sharp > 0.3) { root.tried = root.sharp; root.before = root.fps; root.sharp = Math.max(0.3, root.sharp * (root.fps < 30 ? 0.7 : 0.85)) } }
        else if (root.fps >= 57 && ++root.good > (root.climbing ? 0 : 3)) { root.good = 0; root.sharp = Math.min(top, root.sharp * (root.climbing ? 1.25 : 1.1)) }
        if (root.sharp > top) root.sharp = top
        root.detail = root.sharp < 0.32 ? 0 : root.fps >= 57 && root.sharp > 0.95 ? 2 : root.detail === 2 && root.fps >= 50 && root.sharp > 0.9 ? 2 : 1
    }

    Rectangle { anchors.fill: parent; color: root.cBg }

    // ==== the match
    Item {
        id: game
        anchors.fill: parent
        visible: root.mode === "playing"
        readonly property var f: root.f
        Item { id: sceneBox; anchors.fill: parent; visible: game.f !== null }
        Text { anchors.centerIn: parent; visible: game.f === null; text: root.entering; color: root.cSub; font.pixelSize: 16 }
        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: root.mouseLook || root.hidePointer
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            cursorShape: (root.mouseLook || root.hidePointer) && root.handsOn && !away ? Qt.BlankCursor : Qt.ArrowCursor
            property real lx: -1; property real ly: -1
            property bool away: false              // also makes the cursor go blank again when it comes back: on Wayland it forgets
            property real ox: 0; property real oy: 0; property double wentAt: 0      // past the edge: which way, since when
            property double quiet: 0               // moving from the menu's button into the picture isn't aiming
            onEntered: { lx = -1; if (away) again.restart() }
            Timer { id: again; interval: 120; onTriggered: mouse.away = false }
            onPressed: function (e) { if (root.menuOpen) return; if (!root.activeFocus) { root.forceActiveFocus(); return } root.pressed(e.button) }
            onReleased: function (e) { root.lifted(e.button) }
            onPositionChanged: function (e) { if (root.mouseLook && !root.holds && root.handsOn && lx >= 0 && Date.now() > quiet) root.turned(e.x - lx, e.y - ly); lx = e.x; ly = e.y }
            onExited: {
                const x = lx / width * 2 - 1, y = ly / height * 2 - 1; away = true; wentAt = Date.now()
                ox = Math.abs(x) >= Math.abs(y) ? Math.sign(x) : Math.abs(x) > 0.72 ? x : 0; oy = Math.abs(y) > Math.abs(x) ? Math.sign(y) : Math.abs(y) > 0.72 ? y : 0; lx = -1
            }
            onWheel: function (w) { if (root.handsOn) root.wheeled(w.angleDelta.y < 0 ? 1 : -1) }
        }
        // top right: what happened
        Column {
            anchors.right: parent.right; anchors.rightMargin: 16; y: root.tight ? 90 : 14; spacing: 4
            Repeater {
                model: game.f ? game.f.feed : []
                Rectangle {
                    required property var modelData
                    anchors.right: parent.right; width: line.width + 18; height: 24; radius: 5; color: modelData.mine || modelData.me ? "#c0302018" : "#a0101014"
                    Row {
                        id: line; anchors.centerIn: parent; spacing: 6
                        Text { visible: text !== ""; text: (modelData.by || "") + (modelData.chat !== undefined ? ":" : ""); textFormat: Text.PlainText; color: root.players8[modelData.byC] || "white"; font.pixelSize: 13; font.bold: true }
                        Text { text: modelData.chat !== undefined ? modelData.chat : modelData.join !== undefined ? modelData.join + " joined" : modelData.left !== undefined ? modelData.left + " left" : modelData.by === "" ? "" : root.verb(modelData); color: "#d8d8e0"; font.pixelSize: 13; textFormat: Text.PlainText; elide: Text.ElideRight; width: Math.min(implicitWidth, root.width * 0.4) }
                        Text { visible: text !== ""; text: modelData.who || ""; textFormat: Text.PlainText; color: root.players8[modelData.whoC] || "white"; font.pixelSize: 13; font.bold: true }
                        Text { visible: modelData.by === "" && modelData.who !== undefined; text: root.alone; color: "#d8d8e0"; font.pixelSize: 13 }
                    }
                }
            }
        }
        // top left: the connection, in words
        Rectangle {
            x: 16; y: root.tight ? 60 : 14; height: 24; width: netText.width + 30; radius: 5; color: "#a0101014"
            visible: game.f !== null && game.f.net !== undefined
            readonly property bool bad: game.f !== null && game.f.late > 700
            Rectangle { x: 9; width: 8; height: 8; radius: 4; anchors.verticalCenter: parent.verticalCenter; color: parent.bad ? root.cBad : !game.f || !game.f.net ? "white" : game.f.net.rtt > 120 || game.f.net.loss > 5 ? root.cWarn : root.cOk }
            Text { id: netText; x: 22; anchors.verticalCenter: parent.verticalCenter; color: "#d8d8e0"; font.pixelSize: 12; text: !game.f || !game.f.net ? "" : parent.bad ? "reconnecting…" : game.f.net.path === "practice" ? "practice" : game.f.net.path === "host" ? "you're hosting" : (game.f.net.path === "direct" ? "direct" : "via relay") + " · " + Math.max(0, game.f.net.rtt) + " ms" + (game.f.net.loss > 1 ? " · " + game.f.net.loss + "% lost" : "") }
        }
        Text { x: 18; y: 44; visible: root.showFps; text: root.fps + " fps · " + Math.round(root.sharp * 100) + "%" + (game.f && game.f.interp ? " · " + game.f.interp + " ms" : ""); color: "#b0b0ba"; font.pixelSize: 11 }
        // practising while somebody waits for company: say so
        Rectangle {
            readonly property var open: { for (const r of root.sorted) if (r.players < r.max) return r; return null }
            anchors.horizontalCenter: parent.horizontalCenter; y: 66; height: 28; width: Math.min(parent.width - 32, openText.implicitWidth + 28); radius: 6; color: "#d0141418"; border.color: root.cAccent
            visible: game.f !== null && game.f.net && game.f.net.path === "practice" && open !== null && !root.menuOpen
            Text { id: openText; anchors.centerIn: parent; textFormat: Text.PlainText; elide: Text.ElideRight; width: Math.min(implicitWidth, root.width - 60); text: parent.open ? parent.open.name + " is open (" + parent.open.players + "/" + parent.open.max + "). Press J to join it." : ""; color: "white"; font.pixelSize: 13 }
        }
        // the first seconds: the keys
        Row {
            anchors.horizontalCenter: parent.horizontalCenter; y: parent.height * 0.76; spacing: 14; visible: root.keysShown && root.handsOn && !root.tight
            Repeater {
                model: root.keys
                Row {
                    required property var modelData; spacing: 6
                    Rectangle { width: cap.implicitWidth + 14; height: 26; radius: 5; color: "#d0202028"; border.color: "#60ffffff"; Text { id: cap; anchors.centerIn: parent; text: modelData[0]; color: "white"; font.pixelSize: 13; font.bold: true } }
                    Text { anchors.verticalCenter: parent.verticalCenter; text: modelData[1]; color: "white"; font.pixelSize: 13; style: Text.Outline; styleColor: "#90000000" }
                }
            }
        }
        Text { anchors.horizontalCenter: parent.horizontalCenter; y: parent.height * 0.76 + 38; visible: root.keysShown && root.handsOn && !root.tight && root.mouseLook && root.onWayland; width: Math.min(620, parent.width - 40); horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap; text: root.freeMouse; color: "white"; font.pixelSize: 13; style: Text.Outline; styleColor: "#90000000" }
        Timer { id: keysTimer; interval: 8000; onTriggered: root.keysShown = false }
        // hosting for friends: the code, until somebody comes
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter; y: root.tight ? 180 : 66; width: Math.min(420, parent.width - 32); height: inv.implicitHeight + 24; radius: 8; color: "#e0141418"; border.color: root.cAccent
            visible: game.f !== null && !!root.lobby.match && root.lobby.match["private"] && root.humans === 0 && !root.menuOpen
            Column {
                id: inv; x: 14; y: 12; width: parent.width - 28; spacing: 4
                Text { text: "Send this code to your friends"; color: "white"; font.pixelSize: 14; font.bold: true }
                Text { width: parent.width; elide: Text.ElideRight; textFormat: Text.PlainText; text: root.lobby.match && root.lobby.match.code ? root.lobby.match.code : "Getting a code…"; color: "white"; font.pixelSize: 17; font.family: "monospace" }
                Text { text: clipDone.running ? "Copied" : "Press C to copy it"; color: "#d0d0d8"; font.pixelSize: 12 }
                Text { visible: !!root.lobby.match && root.lobby.match.homeCode === true; width: parent.width; wrapMode: Text.WordWrap; text: root.homeOnly; color: "white"; font.pixelSize: 12 }
            }
        }
        TextEdit { id: clip; visible: false }
        Timer { id: clipDone; interval: 1500 }
        // no hands on the game: say how to get them back
        Rectangle { anchors.centerIn: parent; width: back.implicitWidth + 40; height: 52; radius: 8; color: "#e0141418"; visible: game.f !== null && !root.handsOn && !root.menuOpen && !root.chatting && !game.f.pause
            Text { id: back; anchors.centerIn: parent; text: "Click to play"; color: "white"; font.pixelSize: 18; font.bold: true } }
        // the line dropped
        Rectangle { anchors.horizontalCenter: parent.horizontalCenter; y: parent.height * 0.24; width: lost.implicitWidth + 40; height: 44; radius: 8; color: "#e0141418"; border.color: root.cBad; visible: game.f !== null && game.f.late > 700
            Text { id: lost; anchors.centerIn: parent; text: "Connection lost. Reconnecting…"; color: "white"; font.pixelSize: 16; font.bold: true } }

        // the standings: while Tab is down, and between rounds
        Rectangle {
            anchors.centerIn: parent; width: Math.min(560, parent.width - 24); height: standings.height + 40; radius: 12; color: "#ec141418"; border.color: root.cLine
            visible: game.f !== null && !root.menuOpen && (root.board || game.f.pause)
            Column {
                id: standings; x: 20; y: 20; width: parent.width - 40; spacing: 4
                Text { textFormat: Text.PlainText; width: parent.width; elide: Text.ElideRight; text: game.f && game.f.pause && root.roster.length ? (root.roster[0].me ? root.youWin : root.roster[0].name + " " + root.wins) : "Standings"; color: root.cText; font.pixelSize: 20; font.bold: true }
                Text { visible: game.f !== null && game.f.pause; text: game.f && game.f.pause ? root.next + " in " + Math.ceil(game.f.left / 1000) : ""; color: root.cSub; font.pixelSize: 13 }
                Item { width: 1; height: 6 }
                Row { width: parent.width; Repeater { model: ["Player", root.columns[0], root.columns[1], "Ping"]; Text { required property string modelData; required property int index; width: index === 0 ? parent.width - 210 : index === 3 ? 64 : 70; horizontalAlignment: index === 0 ? Text.AlignLeft : Text.AlignRight; text: modelData; color: root.cFaint; font.pixelSize: 12 } } }
                Repeater {
                    model: root.roster
                    Rectangle {
                        required property var modelData
                        width: standings.width; height: 30; radius: 5; color: modelData.me ? root.cRaised : "transparent"
                        Row {
                            anchors.verticalCenter: parent.verticalCenter; width: parent.width
                            Row { width: parent.width - 210; spacing: 8; leftPadding: 6; Rectangle { width: 12; height: 12; radius: 3; color: root.players8[modelData.color]; anchors.verticalCenter: parent.verticalCenter } Text { text: modelData.name + (modelData.me ? " (you)" : ""); color: root.cText; font.pixelSize: 14; elide: Text.ElideRight; width: parent.width - 26; textFormat: Text.PlainText } }
                            Text { width: 70; horizontalAlignment: Text.AlignRight; text: modelData.score; color: root.cText; font.pixelSize: 14; font.bold: true }
                            Text { width: 70; horizontalAlignment: Text.AlignRight; text: modelData.deaths; color: root.cSub; font.pixelSize: 14 }
                            Text { width: 64; horizontalAlignment: Text.AlignRight; text: modelData.bot ? "bot" : modelData.ping > 0 ? modelData.ping : "–"; color: root.cFaint; font.pixelSize: 13 }
                        }
                    }
                }
            }
        }

        LogosTextField {
            id: chatField
            visible: root.chatting
            x: 20; width: Math.min(420, parent.width - 40); anchors.bottom: parent.bottom; anchors.bottomMargin: 110
            placeholderText: "Say something, Enter to send"
            Keys.onReturnPressed: chatField.done(true)
            Keys.onEnterPressed: chatField.done(true)
            Keys.onEscapePressed: chatField.done(false)
            function done(say) { if (say && chatField.text.trim() !== "") root.call("command", [JSON.stringify({ do: "chat", text: chatField.text })], null); root.chatting = false; root.forceActiveFocus() }
        }

        // Esc: the game goes on around you
        Rectangle { anchors.fill: parent; visible: root.menuOpen; color: "#a008080c"; MouseArea { anchors.fill: parent; onClicked: { root.menuOpen = false; root.forceActiveFocus() } } }
        Rectangle {
            anchors.centerIn: parent; visible: root.menuOpen; width: Math.min(440, parent.width - 24); height: Math.min(parent.height - 24, esc.implicitHeight + 40); radius: 12; color: root.cSurface; border.color: root.cLine; clip: true
            MouseArea { anchors.fill: parent }
            Flickable {
                anchors.fill: parent; anchors.margins: 20; contentHeight: esc.implicitHeight; boundsBehavior: Flickable.StopAtBounds
                ColumnLayout {
                    id: esc; width: parent.width; spacing: 12
                    Text { text: root.lobby.match ? root.lobby.match.title : root.title; color: root.cText; font.pixelSize: 20; font.bold: true; Layout.fillWidth: true; elide: Text.ElideRight; textFormat: Text.PlainText }
                    Text { text: "The " + root.word + " goes on while this is open."; color: root.cSub; font.pixelSize: 13 }
                    CodeRow { visible: !!root.lobby.match; Layout.fillWidth: true }
                    Text { text: root.help + "\nTab or X standings · T chat"; color: root.cSub; font.pixelSize: 13; lineHeight: 1.25; Layout.fillWidth: true; wrapMode: Text.Wrap }
                    Text { visible: root.mouseLook && root.onWayland; text: root.freeMouse; color: root.cSub; font.pixelSize: 13; Layout.fillWidth: true; wrapMode: Text.Wrap }
                    Loader { Layout.fillWidth: true; sourceComponent: root.settings; visible: root.settings !== null }
                    RtToggle { visible: root.dressesUp && root.season; name: "Christmas"; on: root.festive; onFlipped: root.keep({ festive: !root.festive }) }
                    RowLayout { visible: root.pictureChoice; spacing: 6; Text { text: "Picture"; color: root.cText; font.pixelSize: 14; Layout.preferredWidth: 110 } Repeater { model: ["Auto", "Fast", "Sharp"]; RtChip { required property string modelData; required property int index; text: modelData; on: root.quality === index; onClicked: { root.quality = index; root.pace(); root.keep({}) } } } }
                    Text { visible: root.closing; Layout.fillWidth: true; wrapMode: Text.Wrap; color: root.cText; font.pixelSize: 14; text: "Close the " + root.word + " for everyone? " + (root.humans === 1 ? "1 other player is in it." : root.humans + " other players are in it.") }
                    RowLayout {
                        Layout.topMargin: 6; spacing: 10
                        LogosButton {
                            text: root.closing ? "Close for everyone" : (root.lobby.match ? "Close " : "Leave ") + root.word
                            onClicked: { if (root.lobby.match && root.humans > 0 && !root.closing) { root.closing = true; return } root.menuOpen = false; root.command({ do: "leave" }) }
                        }
                        LogosButton { text: "Keep playing"; variant: LogosButton.Variant.Primary; onClicked: { root.menuOpen = false; root.forceActiveFocus() } }
                    }
                }
            }
        }
    }
    property bool showFps: false
    function mine() { for (const p of root.roster) if (p.me) return p; return { color: 7 } }
    function clock(ms) { const s = Math.ceil(ms / 1000); return Math.floor(s / 60) + ":" + ("0" + s % 60).slice(-2) }

    component CodeRow: ColumnLayout {
        spacing: 4
        readonly property string code: root.lobby.match ? root.lobby.match.code : ""
        Text { text: root.word.charAt(0).toUpperCase() + root.word.slice(1) + " code"; color: root.cSub; font.pixelSize: 12 }
        RowLayout {
            spacing: 8; Layout.fillWidth: true
            TextInput { id: codeText; text: code || "waiting for a relay…"; readOnly: true; selectByMouse: true; color: code ? root.cText : root.cFaint; font.pixelSize: 15; font.family: "monospace"; Layout.fillWidth: true; clip: true }
            LogosButton { text: copied.running ? "Copied" : "Copy"; enabled: code !== ""; onClicked: { codeText.selectAll(); codeText.copy(); codeText.deselect(); copied.restart() } Timer { id: copied; interval: 1500 } }
        }
        Text { visible: !!root.lobby.match && root.lobby.match.homeCode === true; Layout.fillWidth: true; wrapMode: Text.WordWrap; text: root.homeOnly; color: root.cSub; font.pixelSize: 12 }
    }

    // ==== the menu
    Flickable {
        id: menu
        anchors.fill: parent
        visible: root.mode !== "playing"
        contentWidth: width; contentHeight: page.implicitHeight + 48; boundsBehavior: Flickable.StopAtBounds
        ColumnLayout {
            id: page
            x: Math.max(16, (menu.width - width) / 2); y: 24; width: Math.min(980, menu.width - 32); spacing: 18
            RowLayout {
                Layout.fillWidth: true; spacing: 14
                Image { source: root.icon; sourceSize.width: 112; sourceSize.height: 112; Layout.preferredWidth: 56; Layout.preferredHeight: 56 }
                ColumnLayout {
                    spacing: 2; Layout.fillWidth: true
                    Text { text: root.title; color: root.cText; font.pixelSize: 30; font.bold: true }
                    Text { text: root.tagline; color: root.cSub; font.pixelSize: 14; Layout.fillWidth: true; wrapMode: Text.Wrap }
                }
            }
            Rectangle {      // what went wrong, if anything
                Layout.fillWidth: true; visible: root.note !== ""; implicitHeight: noteText.implicitHeight + 22; radius: 8; color: "#22ef6f6c"; border.color: root.cBad
                Text { id: noteText; x: 14; y: 11; width: parent.width - 60; text: root.sentence(root.note); color: root.cText; font.pixelSize: 14; wrapMode: Text.Wrap; textFormat: Text.PlainText }
                Text { anchors.right: parent.right; anchors.rightMargin: 14; anchors.verticalCenter: parent.verticalCenter; text: "✕"; color: root.cSub; font.pixelSize: 15; Accessible.name: "Dismiss"; MouseArea { anchors.fill: parent; anchors.margins: -12; cursorShape: Qt.PointingHandCursor; onClicked: root.note = "" } }
            }
            GridLayout {
                Layout.fillWidth: true; columns: root.narrow ? 1 : 2; columnSpacing: 18; rowSpacing: 18
                // -- who's playing
                Rectangle {
                    Layout.fillWidth: true; Layout.alignment: Qt.AlignTop; Layout.preferredWidth: 580; implicitHeight: list.implicitHeight + 36; radius: 12; color: root.cSurface; border.color: root.cLine
                    ColumnLayout {
                        id: list; x: 18; y: 18; width: parent.width - 36; spacing: 10
                        RowLayout { Layout.fillWidth: true; Text { text: "Open " + root.words; color: root.cText; font.pixelSize: 18; font.bold: true; Layout.fillWidth: true } Rectangle { visible: root.found; width: 8; height: 8; radius: 4; color: root.cOk } BusyIndicator { visible: !root.found; running: visible && root.mode === "menu"; Layout.preferredWidth: 22; Layout.preferredHeight: 22 } Text { text: root.lobby.relaysUp > 0 ? root.lobby.relaysUp + (root.lobby.relaysUp === 1 ? " relay" : " relays") : ""; color: root.cSub; font.pixelSize: 12 } }
                        Repeater {
                            model: root.sorted
                            Rectangle {
                                id: row; required property var modelData; readonly property bool full: modelData.players >= modelData.max
                                Layout.fillWidth: true; implicitHeight: 62; radius: 8; color: hov.hovered ? root.cRaised : root.cBg; border.color: root.cLine
                                HoverHandler { id: hov }
                                RowLayout {
                                    anchors.fill: parent; anchors.margins: 12; spacing: 12
                                    ColumnLayout { spacing: 2; Layout.fillWidth: true; Text { text: row.modelData.name; color: root.cText; font.pixelSize: 15; font.bold: true; elide: Text.ElideRight; Layout.fillWidth: true; textFormat: Text.PlainText } Text { text: (root.tight && row.modelData.ping >= 0 ? row.modelData.ping + " ms · " : "") + row.modelData.info; color: root.cSub; font.pixelSize: 12; elide: Text.ElideRight; Layout.fillWidth: true; textFormat: Text.PlainText } }
                                    Text { text: row.modelData.players + "/" + row.modelData.max; color: row.full ? root.cFaint : root.cText; font.pixelSize: 15; Accessible.name: row.modelData.players + " of " + row.modelData.max + " players" }
                                    Text { visible: !root.tight; text: row.modelData.ping >= 0 ? row.modelData.ping + " ms" : ""; color: row.modelData.ping <= 120 ? root.cOk : row.modelData.ping < 200 ? root.cWarn : root.cBad; font.pixelSize: 13; Layout.preferredWidth: 52; horizontalAlignment: Text.AlignRight }
                                    LogosButton { text: row.full ? "Full" : "Join"; enabled: !row.full && root.mode === "menu"; variant: enabled && row.modelData.id === root.best ? LogosButton.Variant.Primary : LogosButton.Variant.Secondary; onClicked: root.act({ do: "join", id: row.modelData.id }) }
                                }
                            }
                        }
                        ColumnLayout {      // nobody yet
                            visible: root.lobby.rooms.length === 0; Layout.fillWidth: true; Layout.topMargin: 14; Layout.bottomMargin: 14; spacing: 6
                            Text { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; text: root.found ? "Nobody is playing right now." : root.longWait ? "Still no connection to other players" : "Finding other players…"; color: root.cText; font.pixelSize: 15 }
                            Text { Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap; color: root.cSub; font.pixelSize: 13; text: root.lobby.relaysUp > 0 ? "Start one: it shows up here for everyone, and " + root.meanwhile + " until somebody joins." : root.longWait ? "Check that you're online. It keeps trying." : "The first time this takes a minute or two. Practise meanwhile: we'll tell you when a " + root.word + " is open." }
                        }
                    }
                }
                // -- play
                ColumnLayout {
                    Layout.fillWidth: true; Layout.alignment: Qt.AlignTop; Layout.preferredWidth: 360; spacing: 18
                    Rectangle {
                        Layout.fillWidth: true; implicitHeight: play.implicitHeight + 36; radius: 12; color: root.cSurface; border.color: root.cLine
                        ColumnLayout {
                            id: play; x: 18; y: 18; width: parent.width - 36; spacing: 12
                            Text { text: "Your name"; color: root.cSub; font.pixelSize: 12 }
                            LogosTextField { id: nameField; Layout.fillWidth: true; placeholderText: "Player"; onTextChanged: if (root.lobbyIn) nameWait.restart() }
                            Timer { id: nameWait; interval: 500; onTriggered: root.saveName() }
                            LogosButton { Layout.fillWidth: true; text: "Start a " + root.word; enabled: root.mode === "menu"; variant: root.found && root.best === "" ? LogosButton.Variant.Primary : LogosButton.Variant.Secondary; onClicked: root.act(Object.assign({ do: "host", "private": root.priv }, root.hostWith)) }
                            Text { visible: !root.found; Layout.fillWidth: true; wrapMode: Text.Wrap; text: "Others will see it once a connection is found."; color: root.cSub; font.pixelSize: 12 }
                            RowLayout { spacing: 6; RtChip { text: "Open to all"; on: !root.priv; onClicked: root.priv = false } RtChip { text: "Friends only"; on: root.priv; onClicked: root.priv = true } }
                            Text { Layout.fillWidth: true; wrapMode: Text.Wrap; text: root.priv ? "Not in the list. Only people with your code can join." : "In the list for everyone."; color: root.cSub; font.pixelSize: 12 }
                            Loader { Layout.fillWidth: true; sourceComponent: root.options; visible: root.options !== null }
                            LogosButton { Layout.fillWidth: true; text: root.practice; enabled: root.mode === "menu"; variant: root.found ? LogosButton.Variant.Secondary : LogosButton.Variant.Primary; onClicked: root.act(Object.assign({ do: "practice" }, root.practiceWith)) }
                            Rectangle { Layout.fillWidth: true; height: 1; color: root.cLine }
                            Text { text: "Got a code from a friend?"; color: root.cSub; font.pixelSize: 12 }
                            RowLayout { Layout.fillWidth: true; spacing: 8; LogosTextField { id: codeField; Layout.fillWidth: true; placeholderText: "Paste it here"; textInput.onAccepted: if (codeField.text.trim() !== "" && root.mode === "menu") root.act({ do: "code", code: codeField.text }) } LogosButton { text: "Join"; enabled: codeField.text.trim() !== "" && root.mode === "menu"; onClicked: root.act({ do: "code", code: codeField.text }) } }
                        }
                    }
                }
                // -- the relay
                Rectangle {
                    Layout.fillWidth: true; Layout.columnSpan: root.narrow ? 1 : 2; implicitHeight: rel.implicitHeight + 36; radius: 12; color: root.cSurface; border.color: root.cLine
                    readonly property var r: root.lobby.relay || ({})
                    id: relCard
                    ColumnLayout {
                        id: rel; x: 18; y: 18; width: parent.width - 36; spacing: 10
                        RowLayout {
                            Layout.fillWidth: true
                            Text { text: "Help others connect"; color: root.cText; font.pixelSize: 16; font.bold: true }
                            Text { Layout.fillWidth: true; Layout.leftMargin: 10; elide: Text.ElideRight; text: !relCard.r.on ? "Off" : relCard.r.reach === "public" ? "On · " + relCard.r.links + " through you" : relCard.r.reach === "error" ? "Not running" : "On"; color: relCard.r.reach === "error" ? root.cBad : relCard.r.reach === "public" ? root.cOk : root.cSub; font.pixelSize: 13 }
                            LogosButton { text: root.relayMore ? "Less" : "More"; onClicked: root.relayMore = !root.relayMore }
                            Rectangle {
                                id: sw; width: 46; height: 26; radius: 13; color: relCard.r.on ? root.cAccent : root.cRaised; border.color: activeFocus ? root.cText : root.cLine; border.width: activeFocus ? 2 : 1; activeFocusOnTab: true; Accessible.role: Accessible.CheckBox; Accessible.name: "Help others connect: run a relay"; Accessible.checked: !!relCard.r.on
                                function flip() { root.command({ do: "relay", on: !relCard.r.on, port: parseInt(portField.text) || 47700 }, function (x) { root.relayNote = x && !x.ok ? root.sentence(x.error) : "" }) }
                                Keys.onSpacePressed: flip()
                                Rectangle { width: 20; height: 20; radius: 10; y: 3; x: relCard.r.on ? 23 : 3; color: "white"; Behavior on x { NumberAnimation { duration: 120 } } }
                                MouseArea { anchors.fill: parent; anchors.margins: -8; cursorShape: Qt.PointingHandCursor; onClicked: sw.flip() }
                            }
                        }
                        Text { visible: root.relayMore || !relCard.r.on; Layout.fillWidth: true; wrapMode: Text.Wrap; color: root.cSub; font.pixelSize: 13; text: "Pass on the games of players who can't reach each other. This announces your internet address publicly, so they can find you." }
                        Text { visible: root.relayMore; Layout.fillWidth: true; wrapMode: Text.Wrap; color: root.cSub; font.pixelSize: 13; text: "It uses up to " + (relCard.r.mbit || 20) + " Mbit/s of your connection, and can't read the games. It runs until you switch it off or close Basecamp, and starts again the next time you open " + root.title + ". After you switch it off, players' computers may remember the address for up to three days. You don't need it to play." }
                        Text { Layout.fillWidth: true; visible: text !== ""; wrapMode: Text.Wrap; font.pixelSize: 13; color: root.relayNote !== "" || relCard.r.reach === "error" ? root.cBad : relCard.r.reach === "public" ? root.cOk : root.cSub
                            text: root.relayNote !== "" ? root.relayNote : relCard.r.reach === "error" ? root.sentence(relCard.r.error) : !root.relayMore ? "" : relCard.r.reach === "public" ? "On. " + relCard.r.links + (relCard.r.links === 1 ? " player" : " players") + " in " + relCard.r.rooms + (relCard.r.rooms === 1 ? " " + root.word : " " + root.words) + " connected through you, at " + relCard.r.address + "." : relCard.r.reach === "closed" ? "On, but only for your home network. To help players elsewhere, your router must let UDP port " + relCard.r.port + " through to this computer." : relCard.r.reach === "unknown" ? "On for your home network. We can't tell yet whether players elsewhere can use it." : relCard.r.reach === "checking" ? "Checking whether players elsewhere can use it…" : "" }
                        GridLayout {
                            visible: root.relayMore; Layout.fillWidth: true; columns: 2; columnSpacing: 10; rowSpacing: 8
                            Text { text: "UDP port"; color: root.cText; font.pixelSize: 13 } LogosTextField { id: portField; Layout.fillWidth: true; text: "47700" }
                            Text { text: "Name"; color: root.cText; font.pixelSize: 13 } LogosTextField { id: titleField; Layout.fillWidth: true; placeholderText: "what players see" }
                            Text { text: "Public address"; color: root.cText; font.pixelSize: 13 } LogosTextField { id: pubField; Layout.fillWidth: true; placeholderText: "found by itself" }
                            Item { width: 1; height: 1 } LogosButton { text: "Save"; onClicked: root.command({ do: "relay", port: parseInt(portField.text) || 47700, title: titleField.text, "public": pubField.text.trim() }, function (x) { root.relayNote = x && !x.ok ? root.sentence(x.error) : "" }) }
                            Text { text: "Add a relay"; color: root.cText; font.pixelSize: 13 } RowLayout { Layout.fillWidth: true; LogosTextField { id: addField; Layout.fillWidth: true; placeholderText: "host:port" } LogosButton { text: "Add"; enabled: addField.text.trim() !== ""; onClicked: root.command({ do: "addRelay", at: addField.text.trim() }, function (x) { root.relayNote = x && !x.ok ? root.sentence(x.error) : ""; if (x && x.ok) addField.text = "" }) } }
                        }
                        Repeater { model: root.relayMore ? root.lobby.relays : []; RowLayout { required property var modelData; Layout.fillWidth: true; Rectangle { width: 7; height: 7; radius: 4; color: modelData.up ? root.cOk : root.cFaint } Text { text: modelData.name || modelData.at; color: root.cText; font.pixelSize: 12; Layout.fillWidth: true; elide: Text.ElideRight; textFormat: Text.PlainText } Text { text: modelData.mine ? "yours" : modelData.up ? modelData.rtt + " ms" : "no answer"; color: root.cSub; font.pixelSize: 12 } } }
                    }
                }
            }
        }
    }
    Rectangle {      // on the way in
        anchors.fill: parent; visible: root.mode === "joining"; color: "#c0101014"
        MouseArea { anchors.fill: parent }
        ColumnLayout { anchors.centerIn: parent; spacing: 14; Text { Layout.alignment: Qt.AlignHCenter; text: "Connecting…"; color: root.cText; font.pixelSize: 20; font.bold: true } Text { Layout.alignment: Qt.AlignHCenter; text: "Straight to the host if your networks allow it, through a relay if not."; color: root.cSub; font.pixelSize: 13 } LogosButton { Layout.alignment: Qt.AlignHCenter; text: "Cancel"; onClicked: root.command({ do: "leave" }) } }
    }
    property bool priv: false; property bool relayMore: false; property string relayNote: ""
    function sentence(s) { s = String(s || ""); return s === "" ? "" : s.charAt(0).toUpperCase() + s.slice(1) + (/[.!?]$/.test(s) ? "" : ".") }
    function saveName() { if (nameField.text !== root.lobby.name) root.call("command", [JSON.stringify({ do: "name", name: nameField.text })], null) }
    function act(c) { root.note = ""; nameWait.stop(); const go = function () { root.command(c, function (r) { if (r && !r.ok) root.note = r.error; root.forceActiveFocus() }) }; if (nameField.text !== root.lobby.name) root.call("command", [JSON.stringify({ do: "name", name: nameField.text })], go); else go() }
}
