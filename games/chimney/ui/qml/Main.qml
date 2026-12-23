// Proof of Present: fly the sleigh over the town, drop presents down the chimneys, faster and faster.
// On gamekit (the Logos game SDK): chimney_core is a gk::Host.
//
// A thin view. chimney_core runs the game (rules, loop, record, proof of work, check); this view says
// which way to steer and how often Space went down, about 30 times a second, and draws what comes back.
// Between two replies everything is moved on by its own speed, so the picture shows the game as it is
// now, not as it was a round trip ago: that matters when a drop is a matter of a tenth of a second.
// Every core call goes through callVia (logos.callModuleAsync; never a blocking call in a view).

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Logos.Theme
import Logos.Controls

Item {
    id: root
    width: 1200
    height: 760
    focus: true
    clip: true

    function tok(v, fb) { return (v === undefined || v === null) ? fb : v }
    readonly property var pal: (typeof Theme !== "undefined" && Theme.palette) ? Theme.palette : ({})
    readonly property color cSurface: tok(pal.surface, "#1c1c20")
    readonly property color cText: tok(pal.text, "#ececf1")
    readonly property color cSub: tok(pal.textSecondary, "#a8a8b3")
    readonly property color cFaint: tok(pal.textTertiary, "#74747f")
    readonly property color cLine: tok(pal.borderHairline, "#2e2e36")
    readonly property color cOk: tok(pal.success, "#5fbf7f")
    readonly property color cBad: tok(pal.error, "#ef6f6c")
    readonly property color gold: "#ffd76a"
    readonly property color ink: "#d9101637"      // panels over the night, whatever the theme

    // ── core bridge
    readonly property string coreName: "chimney_core"
    function _deliver(cb, raw) { if (cb) { try { cb(raw === undefined || raw === null ? "" : raw) } catch (e) { console.warn("chimney view: " + e) } } }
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
    property var info: null
    property var fr: null
    property bool endless: false
    property bool claimable: false
    property bool paused: false
    property bool quitting: false        // endless: the end was asked for (sent with every frame until it ends)
    property bool aimLine: true
    property var claim: ({ state: "", result: null })
    property var scores: ({})
    property string nickname: ""
    property bool nameLoaded: false
    property var posted: ({ state: "", result: null })
    readonly property bool playing: root.screen === "play" || root.screen === "checking"
    readonly property bool activeNow: Qt.application.state === Qt.ApplicationActive && root.visible
    readonly property var st: root.fr ? root.fr.stats : null
    readonly property bool allDown: !!st && !st.endless && st.delivered >= st.goal    // only proofs are missing
    readonly property bool claimBusy: root.claim.state === "asking" || root.claim.state === "pending"
    readonly property bool claimWaiting: root.screen === "won" && root.claimable && (root.claim.state === "" || root.claim.state === "failed")

    // ── keys: the direction held, and how often Space went down (the core turns each into one present)
    property bool kUp: false
    property bool kDown: false
    property int tapDir: 0               // a tap shorter than a round trip still counts once
    property int drops: 0
    property int inFlight: 0

    function startGame(endless) {
        root.forceActiveFocus()
        root.screen = "starting"; root.message = ""; root.claim = { state: "", result: null }; root.posted = { state: "", result: null }
        root.endless = !!endless; root.paused = false; root.quitting = false
        root.kUp = false; root.kDown = false; root.tapDir = 0; root.drops = 0
        callVia("newGame", [root.endless ? "{\"scored\":true}" : "{}"], function (raw) {
            var r = root.parse(raw)
            if (!r || !r.ok) { root.screen = "start"; root.message = (r && r.error) || "chimney_core did not answer."; return }
            root.fr = null; root._clock = 0; root._lastEvent = -1; pops.clear(); town.forget()
            root.info = r; root.endless = !!r.scored; root.claimable = !!r.claimable
            root.screen = "play"
            root.forceActiveFocus()
        })
    }
    function giveUp() {
        if (!root.info || root.screen !== "play") return
        if (root.endless) { root.paused = false; root.quitting = true; return }     // a recorded input: the points count
        callVia("abandon", [root.info.gameId], null)
        root.screen = "over"; root.message = "You flew home early."
    }
    function togglePause() {
        if (root.screen !== "play") return
        root.paused = !root.paused; root.kUp = false; root.kDown = false; root._clock = 0
    }
    function claimMembership() {
        if (!root.info) return
        root.claim = { state: "asking", result: null }
        callVia("claim", [root.info.gameId], function (raw) {
            const r = root.parse(raw)
            root.claim = r && r.ok ? { state: r.state || "asking", result: r } : { state: "failed", result: { error: r && r.error ? r.error : "the claim could not start" } }
        })
    }
    Timer { interval: 2000; repeat: true; running: root.screen === "won" && root.claimBusy && root.activeNow
        onTriggered: root.callVia("claimStatus", [root.info.gameId], function (raw) { const r = root.parse(raw); if (r && r.ok && r.state) root.claim = { state: r.state, result: r } }) }
    function publishScore() {
        if (!root.info || root.posted.state === "posting") return
        root.posted = { state: "posting", result: null }
        root.forceActiveFocus()
        const gameId = root.info.gameId
        callVia("setNickname", [nameField.text], function (rawName) {
            const n = root.parse(rawName)
            if (n && n.ok) { root.nickname = n.name; nameField.text = n.name }
            root.callVia("postScore", [gameId], function (raw) {
                const r = root.parse(raw)
                root.posted = r && r.ok ? { state: "done", result: r } : { state: "failed", result: { error: r && r.error ? r.error : "chimney_core did not answer" } }
                root.pollBoard()
            })
        })
    }
    function pollBoard() {
        callVia("leaderboard", [], function (raw) {
            const r = root.parse(raw)
            if (!r || !r.ok) return
            root.scores = r
            if (r.nickname !== undefined && !root.nameLoaded) { root.nickname = r.nickname; nameField.text = r.nickname; root.nameLoaded = true }
        })
    }
    Timer { interval: root.screen === "play" ? 15000 : 5000; repeat: true; triggeredOnStart: true; running: root.activeNow; onTriggered: root.pollBoard() }
    function rankFor(score) { var e = root.scores.entries || [], n = 1; for (var i = 0; i < e.length; i++) if (e[i].score >= score && !e[i].mine) n++; return n }

    // ── frames
    readonly property real tickMs: 1000 / 30
    property real _clock: 0              // local time of tick 0 (from the quickest replies)
    property int _lastEvent: -1
    property real tNow: 0                // seconds, for everything that only decorates
    property real dt: 0                  // ticks since the last reply
    property real shake: 0
    function pump() {
        if (root.inFlight >= 3 || !root.info) return
        const dir = root.kUp === root.kDown ? (root.kUp ? 0 : root.tapDir) : (root.kUp ? 1 : -1)
        root.tapDir = 0
        const msg = root.quitting ? { giveUp: true } : { dir: dir, drops: root.drops }, gid = root.info.gameId
        root.inFlight++
        callVia("frame", [gid, JSON.stringify(msg)], function (raw) {
            root.inFlight = Math.max(0, root.inFlight - 1)
            const f = root.parse(raw)
            if (!f || !f.ok || !root.info || root.info.gameId !== gid) return
            if (root.fr && (f.tick < root.fr.tick || (f.tick === root.fr.tick && !f.over))) return      // overtaken, or nothing new
            const at = Date.now() - f.tick * root.tickMs
            root._clock = root._clock === 0 || at < root._clock ? at : root._clock + 0.03 * (at - root._clock)
            const first = root.fr === null
            root.fr = f
            town.take(f)
            for (var i = 0; i < f.events.length; i++) if (f.events[i][0] > root._lastEvent) { root._lastEvent = f.events[i][0]; if (!first) root.happened(f.events[i]) }
            root.advance()
            if (f.over && root.screen === "play") {
                if (f.won || root.endless) root.screen = "checking"
                else { root.screen = "over"; root.message = root.whyText(f.why) }
            }
            if (root.screen === "checking" && f.check && f.check.state === "done") {
                const good = !!(f.check.result && f.check.result.ok)
                root.screen = good ? (root.endless ? "scored" : "won") : "over"
                if (!good) root.message = "The check refused the game: " + ((f.check.result && f.check.result.reason) || "no reason given")
            }
        })
    }
    function whyText(w) {
        return w === "crashed" ? "Three crashes: the sleigh needs the elves' workshop." : w === "the sack is empty" ? "The sack is empty: every present that misses is gone."
             : w === "gave up" ? "You flew home." : w === "time is up" ? "The night is over." : "The game stopped: " + w
    }
    Timer { interval: 33; repeat: true; running: root.playing && root.activeNow && !root.paused; onTriggered: root.pump() }
    FrameAnimation { running: root.activeNow; onTriggered: { root.tNow += Math.min(0.1, frameTime); root.advance() } }
    function advance() {
        const on = root.fr && root.screen === "play" && !root.paused
        root.dt = on ? Math.max(0, Math.min(5, (Date.now() - root._clock) / root.tickMs - root.fr.tick)) : (root.fr ? root.dt : 0)
        if (root.shake > 0) root.shake = Math.max(0, root.shake - 0.04)
        if (!root.fr) root.idleX += 1.1                    // the start screen: the town drifts by
    }
    property real idleX: 0

    function happened(e) {      // [id, what, x, y, points, bullseye]
        const w = e[1]
        if (w === 4) root.shake = 1
        const text = w === 0 ? (e[4] > 0 ? "+" + e[4] : "proofs first…") + (e[5] ? " ✦" : "") : w === 1 ? "missed" : w === 2 ? "burnt!" : w === 3 ? "already served" : w === 4 ? "crash!" : "+1 present"
        pops.append({ px: e[2], py: e[3], what: w, label: text, born: root.tNow })
        while (pops.count > 10) pops.remove(0)
    }
    ListModel { id: pops }

    Keys.onPressed: function (e) {
        e.accepted = true
        if (e.isAutoRepeat) return
        if (e.key === Qt.Key_Escape) root.giveUp()
        else if (e.key === Qt.Key_P) root.togglePause()
        else if (e.key === Qt.Key_L) root.aimLine = !root.aimLine
        else if (e.key === Qt.Key_Return || e.key === Qt.Key_Enter) {
            if (!root.playing && root.screen !== "starting" && !root.claimWaiting && !root.claimBusy) root.startGame(root.endless)
        }
        else if (root.screen !== "play") e.accepted = false
        else if (e.key === Qt.Key_Up || e.key === Qt.Key_W) { root.kUp = true; root.tapDir = 1 }
        else if (e.key === Qt.Key_Down || e.key === Qt.Key_S) { root.kDown = true; root.tapDir = -1 }
        else if (e.key === Qt.Key_Space) { if (!root.paused) root.drops++ }
        else e.accepted = false
    }
    Keys.onReleased: function (e) {
        if (e.isAutoRepeat) return
        if (e.key === Qt.Key_Up || e.key === Qt.Key_W) root.kUp = false
        else if (e.key === Qt.Key_Down || e.key === Qt.Key_S) root.kDown = false
    }
    onActiveFocusChanged: if (!activeFocus) { root.kUp = false; root.kDown = false }

    // ── the night. World px: 26 of ground, 252 to the ceiling, and the bar on top; s = screen px per world px.
    readonly property real s: Math.max(0.6, Math.min((height - 48) / 299, width / 430))
    readonly property real groundY: height - 26 * s
    readonly property real sleighX: Math.max(120 * s, width - 455 * s)       // the town is known 460 px ahead
    readonly property real v: fr ? fr.sleigh.v : 0
    readonly property real camX: fr ? (fr.sleigh.x + v * dt) / 16 : idleX    // the sleigh, world px
    readonly property real flyY: fr ? Math.max(14, (fr.sleigh.y + fr.sleigh.vy * dt) / 16) : 246 + 5 * Math.sin(tNow * 1.3)
    function sx(units) { return root.sleighX + (units / 16 - root.camX) * root.s }
    function sy(units) { return root.groundY - units / 16 * root.s }

    component Strip: Item {      // a picture 960 world px wide, repeated, moving slower the further away it is
        id: strip
        property url source
        property real depth: 1
        property real tall: 130
        readonly property real w: 960 * root.s
        width: root.width; height: tall * root.s
        Repeater {
            model: Math.ceil(root.width / strip.w) + 1
            Image { required property int index; source: strip.source; width: Math.ceil(strip.w) + 1; height: strip.height
                x: index * strip.w - ((root.camX * strip.depth) % 960) * root.s }
        }
    }

    Item {
        id: scene
        anchors.fill: parent
        transform: Translate { x: Math.sin(root.tNow * 70) * 7 * root.shake; y: Math.cos(root.tNow * 58) * 5 * root.shake }
        Rectangle { anchors.fill: parent; anchors.margins: -12
            gradient: Gradient { GradientStop { position: 0; color: "#0c1238" } GradientStop { position: 0.55; color: "#2a3576" } GradientStop { position: 1; color: "#6d6bb0" } } }
        Image { source: "img/stars.png"; width: Math.max(root.width, 640 * root.s); height: width * 300 / 640 }
        // the longer the night, the brighter the lights in the sky
        Image { source: "img/aurora.png"; width: root.width; height: root.height * 0.5; y: root.height * 0.04; opacity: root.fr ? Math.min(0.9, Math.max(0, (root.v - 60) / 70)) : 0.35; visible: opacity > 0 }
        Image { source: "img/moon.png"; width: 120 * root.s; height: width; x: root.width * 0.7 - width / 2; y: 6 * root.s; mipmap: true }
        Strip { source: "img/hills.png"; depth: 0.12; y: root.groundY - 122 * root.s }
        Strip { source: "img/town.png"; depth: 0.35; y: root.groundY - 118 * root.s }

        // the town
        Item {
            id: town
            function forget() { for (var i = 0; i < houses.count; i++) { houses.itemAt(i).h = null; houses.itemAt(i).served = false } }
            function take(f) {
                var seen = {}
                for (var i = 0; i < f.houses.length; i++) {
                    const h = f.houses[i], it = houses.itemAt(h[0] % houses.count); seen[h[0] % houses.count] = true
                    if (!it.h || it.h[0] !== h[0]) it.h = h
                    it.served = h[10] === 1
                }
                for (i = 0; i < houses.count; i++) if (!seen[i]) houses.itemAt(i).h = null
            }
            Repeater {
                id: houses
                model: 14
                House { s: root.s; t: root.tNow; x: h ? root.sx(h[1]) : 0; y: root.groundY }
            }
        }
        Strip { source: "img/ground.png"; depth: 1; tall: 40; y: root.groundY - 5 * root.s }

        // the aim line: the way a present let go now would fall, through the town
        Repeater {
            model: 17
            Rectangle {
                required property int index
                readonly property real k: 2 + index * 2.3
                readonly property real fall: k < 17.6 ? 2.5 * k * k : 774 + 88 * (k - 17.6)
                readonly property real wy: root.flyY - 8 - fall / 16
                visible: root.aimLine && root.screen === "play" && !!root.fr && !root.allDown && wy > 0
                width: (3.4 - index * 0.06) * root.s; height: width; radius: width / 2; color: root.gold; border.color: "#80402a00"; border.width: 1; opacity: 0.95 - index * 0.03
                x: root.sleighX + (root.v * (k + 1.5) - root.v * k * k / 256) / 16 * root.s - width / 2
                y: root.groundY - wy * root.s - height / 2
            }
        }

        // presents on their way (a parachute opens on a long fall)
        Repeater {
            model: root.fr ? root.fr.gifts.length : 0
            Item {
                required property int index
                readonly property var g: root.fr && index < root.fr.gifts.length ? root.fr.gifts[index] : null
                visible: g !== null
                x: g ? root.sleighX + (g[1] + (g[3] - root.v) * root.dt) / 16 * root.s : 0
                y: g ? root.sy(g[2] + g[4] * root.dt - 2.5 * root.dt * root.dt) : 0
                Image { visible: !!parent.g && parent.g[4] <= -70; source: "img/chute.png"; width: 24 * root.s; height: 18 * root.s; x: -width / 2; y: -24 * root.s; mipmap: true }
                Image { source: parent.g ? "img/gift" + parent.g[0] % 4 + ".png" : ""; width: 13 * root.s; height: width; x: -width / 2; y: -width / 2; mipmap: true
                    rotation: parent.g && parent.g[4] > -70 ? parent.g[4] * 1.4 + 20 * Math.sin(parent.g[0]) : 6 * Math.sin(root.tNow * 6) }
            }
        }
        Repeater {
            model: root.fr ? root.fr.birds.length : 0
            Image {
                required property int index
                readonly property var b: root.fr && index < root.fr.birds.length ? root.fr.birds[index] : null
                visible: b !== null
                source: "img/goose" + [0, 1, 2, 1][Math.floor(root.tNow * 9 + index) % 4] + ".png"; mipmap: true
                width: 27 * root.s; height: 21 * root.s
                x: b ? root.sleighX + (b[1] - (b[3] + root.v) * root.dt) / 16 * root.s - width / 2 : 0
                y: b ? root.sy(b[2]) - height * 0.6 : 0
            }
        }

        // the sleigh: two reindeer, the first with the nose
        Item {
            id: sleigh
            readonly property bool hurt: !!root.fr && root.fr.sleigh.shield > 1 && !root.allDown
            x: root.sleighX; y: root.groundY - root.flyY * root.s
            rotation: root.fr ? -Math.atan2(root.fr.sleigh.vy, root.v * 2.2 + 40) * 57.3 * 0.8 : -3 * Math.cos(root.tNow * 1.3)
            opacity: hurt && Math.floor(root.tNow * 9) % 2 ? 0.35 : 1
            visible: root.screen !== "over"
            Rectangle { visible: root.allDown; anchors.centerIn: parent; width: 110 * root.s; height: 46 * root.s; radius: height / 2; color: root.gold; opacity: 0.18 + 0.08 * Math.sin(root.tNow * 5) }
            Rectangle { x: -4 * root.s; y: 1.6 * root.s; width: 34 * root.s; height: Math.max(1, 0.8 * root.s); color: "#c9912b" }
            Image { source: "img/deer" + Math.floor(root.tNow * 7) % 2 + ".png"; width: 21 * root.s; height: 19.6 * root.s; x: 3 * root.s; y: -8.5 * root.s; mipmap: true }
            Image { source: "img/deer" + Math.floor(root.tNow * 7 + 1) % 2 + ".png"; width: 21 * root.s; height: 19.6 * root.s; x: 20 * root.s; y: -9.5 * root.s; mipmap: true }
            Rectangle { width: 9 * root.s; height: width; radius: width / 2; x: 35.6 * root.s; y: -7.7 * root.s; color: "#ff3b3b"; opacity: 0.3 + 0.12 * Math.sin(root.tNow * 8) }
            Rectangle { width: 3 * root.s; height: width; radius: width / 2; x: 38.6 * root.s; y: -4.7 * root.s; color: "#ff4a4a" }
            Image { source: "img/sleigh.png"; width: 34 * root.s; height: 28.3 * root.s; x: -34 * root.s; y: -19 * root.s; mipmap: true }
        }

        // snow, two layers
        Repeater {
            model: 2
            Item {
                id: layer
                required property int index
                readonly property real cell: 256 * root.s * (index ? 1.5 : 0.9)
                readonly property real far: index ? 1.15 : 0.6
                anchors.fill: parent
                opacity: index ? 0.7 : 0.5
                Image { source: "img/snow.png"; fillMode: Image.Tile; sourceSize.width: layer.cell; sourceSize.height: layer.cell
                    width: root.width + 2 * layer.cell; height: root.height + 2 * layer.cell
                    x: -(((root.camX * layer.far + root.tNow * 14) * root.s) % layer.cell); y: -layer.cell + ((root.tNow * (layer.index ? 46 : 28) * root.s) % layer.cell) }
            }
        }

        // what just happened, where it happened
        Repeater {
            model: pops
            Item {
                id: pop
                required property real px
                required property real py
                required property int what
                required property string label
                required property real born
                readonly property real age: Math.min(1, (root.tNow - born) / 1.3)
                readonly property bool good: what === 0 || what === 5
                visible: age < 1 && root.fr !== null
                x: Math.max(70 * root.s, root.sx(px)); y: root.sy(py)      // not over the edge: it is read after the chimney has passed
                Text { anchors.horizontalCenter: parent.horizontalCenter; y: (what === 5 ? -52 : -34) * root.s - 22 * root.s * pop.age
                    text: pop.label; color: pop.good ? root.gold : "#ff9a92"; style: Text.Outline; styleColor: "#1a1433"; font.bold: true; font.pixelSize: (what === 0 ? 11 : 9) * root.s; opacity: 1 - pop.age * pop.age }
                Repeater { model: pop.good && pop.what === 0 ? 8 : 0
                    Text { required property int index; text: "✦"; color: index % 2 ? "#fff3c4" : root.gold; font.pixelSize: 9 * root.s * (1 - pop.age * 0.6); opacity: 1 - pop.age
                        x: Math.cos(index * 0.785 + 0.3) * 34 * root.s * Math.sqrt(pop.age) - width / 2; y: Math.sin(index * 0.785 + 0.3) * 24 * root.s * Math.sqrt(pop.age) - 6 * root.s - height / 2 + 20 * root.s * pop.age * pop.age } }
            }
        }
    }

    // ── while flying: a bar along the top (the sleigh never flies as high as this)
    Rectangle {
        id: hud
        visible: root.playing && root.st !== null
        readonly property bool roomy: width >= 940
        x: 10; y: 6; width: root.width - 20; height: 40; radius: 12; color: root.ink; border.color: "#33ffffff"
        RowLayout {
            anchors { fill: parent; leftMargin: 14; rightMargin: 14 }
            spacing: 14
            Text { text: root.st ? root.st.points : 0; color: "white"; font.pixelSize: 24; font.bold: true }
            Rectangle { visible: !!root.st && root.st.mult > 1; radius: 8; color: root.gold; implicitWidth: multText.implicitWidth + 14; implicitHeight: 24
                Text { id: multText; anchors.centerIn: parent; text: "×" + (root.st ? root.st.mult : 1); color: "#3a2500"; font.pixelSize: 15; font.bold: true } }
            Row { spacing: 3; Repeater { model: root.st ? root.st.livesMax : 0
                Text { required property int index; text: "♥"; font.pixelSize: 19; color: root.st && index < root.st.lives ? "#ff5d6c" : "#40ffffff" } } }
            Row { spacing: 6
                Image { source: "img/gift0.png"; width: 18; height: 18; mipmap: true; anchors.verticalCenter: parent.verticalCenter }
                Text { text: root.st ? root.st.sack : ""; color: root.st && root.st.sack <= 3 ? "#ff9a92" : "#dfe5ff"; font.pixelSize: 16; font.bold: true } }
            // delivered (pale) and proven (full)
            Text { color: "#dfe5ff"; font.pixelSize: 13; text: !root.st ? "" : root.st.endless ? root.st.delivered + " delivered" : Math.min(root.st.delivered, root.st.goal) + " of " + root.st.goal + (hud.roomy ? " delivered" : "") }
            Rectangle { visible: !!root.st && !root.st.endless; Layout.fillWidth: true; Layout.maximumWidth: 260; implicitHeight: 8; radius: 4; color: "#33ffffff"
                Rectangle { height: parent.height; radius: 4; color: root.gold; opacity: 0.45; width: root.st && root.st.goal ? parent.width * Math.min(1, root.st.delivered / root.st.goal) : 0 }
                Rectangle { height: parent.height; radius: 4; color: root.gold; width: root.fr && root.fr.proofs.need ? parent.width * Math.min(1, root.fr.proofs.found / root.fr.proofs.need) : 0 } }
            Item { Layout.fillWidth: true; implicitHeight: 1 }
            Text { visible: hud.roomy; color: "#b9c4ee"; font.pixelSize: 12
                text: !root.fr ? "" : (root.st.streak > 1 ? root.st.streak + " in a row  ·  " : "") + "speed ×" + (root.v / 44).toFixed(1) + "  ·  " + root.fr.proofs.found + (root.st.endless ? "" : " of " + root.fr.proofs.need) + " proofs" }
        }
    }
    // what the bar has no room for, when there is something to say
    Text {
        readonly property real used: root.fr && root.fr.maxClaimBytes ? root.fr.claimBytes / root.fr.maxClaimBytes : 0
        visible: root.playing && text !== ""
        anchors { horizontalCenter: parent.horizontalCenter; top: hud.bottom; topMargin: 10 }
        width: Math.min(root.width - 40, 620); horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
        color: "white"; style: Text.Outline; styleColor: "#1a1433"; font.pixelSize: 15; font.bold: true
        text: !root.fr ? "" : root.allDown ? "All delivered! Your computer is finishing the proofs…"
            : root.st.waiting ? "Your computer is behind with the proofs: presents score again once it catches up."
            : !root.endless && root.claimable && used >= 1 ? "This game is now too long to claim a membership with."
            : !root.endless && root.claimable && used >= 0.7 ? "This game is getting long: " + Math.round(used * 100) + " % of what a claim can carry." : ""
    }
    Text {
        visible: root.screen === "play"
        anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter; bottomMargin: 6 }
        color: "#2b3568"; font.pixelSize: 12; font.bold: true
        text: "↑ ↓ height  ·  Space drops a present  ·  L aim line " + (root.aimLine ? "off" : "on") + "  ·  P pause  ·  Esc " + (root.endless ? "ends the game (your points count)" : "gives up")
    }

    Rectangle {
        visible: root.paused && root.screen === "play"
        anchors.fill: parent; color: "#90080c24"
        Column { anchors.centerIn: parent; spacing: 8
            Text { anchors.horizontalCenter: parent.horizontalCenter; color: "white"; font.pixelSize: 30; font.bold: true; text: "Paused" }
            Text { anchors.horizontalCenter: parent.horizontalCenter; color: "#dfe5ff"; font.pixelSize: 14; text: "The reindeer are resting. Press P to go on." } }
        MouseArea { anchors.fill: parent; onClicked: { root.forceActiveFocus(); root.togglePause() } }
    }

    // ── cards: start, checking, won, scored, over
    readonly property bool boardBeside: root.width >= 800
    Rectangle { anchors.fill: parent; visible: !root.playing || root.screen === "checking"; color: "#50080c24"; MouseArea { anchors.fill: parent; onClicked: root.forceActiveFocus() } }
    Rectangle {
        id: cardBox
        visible: root.screen !== "play"
        anchors.centerIn: parent
        anchors.horizontalCenterOffset: root.boardBeside ? -143 : 0
        width: Math.min(560, parent.width - 32 - (root.boardBeside ? 286 : 0)); height: Math.min(card.implicitHeight + 44, root.height - 24); radius: 14
        color: root.cSurface; border.color: root.cLine
        Flickable {
            anchors { fill: parent; margins: 22 }
            contentHeight: card.implicitHeight; clip: true; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar { policy: parent.contentHeight > parent.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
            ColumnLayout {
                id: card
                width: parent.width
                spacing: 12
                readonly property var res: root.fr && root.fr.check ? root.fr.check.result : null
                readonly property var sum: res && res.summary ? res.summary : null
                Text { Layout.fillWidth: true; color: root.cText; font.pixelSize: 26; font.bold: true; wrapMode: Text.Wrap
                    text: root.screen === "scored" ? (card.sum ? card.sum.score + " points" : "") : root.screen === "won" ? "Every present delivered!" : root.screen === "over" ? "Game over" : root.screen === "checking" ? "Checking your night…" : "Proof of Present" }
                Text { Layout.fillWidth: true; color: root.cSub; font.pixelSize: 14; wrapMode: Text.Wrap; textFormat: Text.StyledText; lineHeight: 1.1
                    visible: root.screen === "start" || root.screen === "starting"
                    text: "Fly the sleigh over the town and drop presents down the chimneys. The night keeps getting <b>faster</b>.<br><br>"
                        + "<b>↑ ↓</b> change your height, <b>Space</b> drops a present. It keeps your speed as it falls, so let go early: the dotted line shows where it would go.<br><br>"
                        + "The further it falls the more it is worth, and hits in a row multiply it, up to ×5. A miss breaks the row and costs the present; every fifth hit in a row finds a new one. "
                        + "<font color='" + root.cBad + "'>Smoking chimneys</font> burn presents. Three crashes with roofs, towers or geese end the night." }
                Text { Layout.fillWidth: true; color: root.cSub; font.pixelSize: 13; wrapMode: Text.Wrap; textFormat: Text.StyledText
                    visible: root.screen === "start"
                    text: "<b>For a membership</b>: deliver 60 presents. Your computer proves them with proof of work while you fly, and the finished game is your ticket for an RLN membership, the right to send on Logos Messaging.<br><b>Endless</b>: fly as long as you can; your points go on the leaderboard." }
                Text { Layout.fillWidth: true; color: root.cSub; font.pixelSize: 14; wrapMode: Text.Wrap; visible: root.screen === "checking"
                    text: "Flying your " + (root.fr ? Math.round(root.fr.seconds) : 0) + " s again from the recorded keys and checking every proof of work, the way everyone else will." }
                Text { Layout.fillWidth: true; color: root.cSub; font.pixelSize: 14; wrapMode: Text.Wrap; visible: (root.screen === "won" || root.screen === "scored") && card.sum !== null
                    text: card.sum ? (root.screen === "scored" ? root.whyText(card.res.why) + " " : "") + card.sum.delivered + " presents delivered in " + Math.round(card.res.ticks / 30) + " s"
                        + (root.screen === "won" ? ", " + card.sum.score + " points" : "") + ", " + card.sum.missed + " missed, best row " + card.sum.bestStreak + ". " + card.sum.chunks + " proofs of present, all checked." : "" }
                Text { Layout.fillWidth: true; font.pixelSize: 14; wrapMode: Text.Wrap; textFormat: Text.StyledText; visible: root.screen === "scored"
                    readonly property var p: root.posted
                    color: p.state === "done" ? root.cOk : p.state === "failed" ? root.cBad : root.cSub
                    text: !root.claimable ? "This was a practice game (no public randomness could be fetched), so it can't be posted."
                        : p.state === "" ? "Post it to the <b>leaderboard</b>: your score travels on Logos Messaging with the whole game, signed, and everyone who gets it replays the game before listing it."
                        : p.state === "posting" ? "Posting…" : p.state === "done" ? "Posted. It reaches the other boards in a moment." : "Not posted: " + ((p.result && p.result.error) || "unknown error") }
                Text { Layout.fillWidth: true; font.pixelSize: 14; wrapMode: Text.Wrap; textFormat: Text.StyledText; visible: root.screen === "won"
                    readonly property var c: root.claim
                    readonly property var res: c.result || ({})
                    color: c.state === "active" ? root.cOk : c.state === "failed" ? root.cBad : root.cSub
                    text: !root.claimable ? "This was a practice game (no public randomness could be fetched), so it can't be claimed."
                        : c.state === "" ? "Claim your <b>RLN membership</b>: the gifter replays your game, checks every proof of work and registers your node, free."
                        : c.state === "asking" ? "Asking the gifter… it replays your game and checks your proofs, then registers your node's RLN identity. Keep this screen open: a new game stops the claim."
                        : c.state === "pending" ? "Requested. Waiting for the membership to go active: this can take several minutes."
                        : c.state === "active" ? "Your <b>RLN membership</b> is active. Restart Basecamp to start using it: a running Logos Delivery node can't switch it on."
                        : (res.message || res.error || "The claim failed.") }
                RowLayout {
                    Layout.fillWidth: true; spacing: 10
                    visible: root.screen === "scored" && root.claimable && (root.posted.state === "" || root.posted.state === "failed")
                    Text { color: root.cSub; font.pixelSize: 14; text: "Your name" }
                    LogosTextField { id: nameField; Layout.fillWidth: true; placeholderText: "anything you like, up to 24 characters"; textInput.maximumLength: 24; textInput.onAccepted: root.publishScore() }
                }
                Text { Layout.fillWidth: true; color: root.screen === "over" ? root.cSub : root.cBad; font.pixelSize: 14; wrapMode: Text.Wrap; visible: root.message !== ""; text: root.message }
                Text { Layout.fillWidth: true; color: root.cSub; font.pixelSize: 14; wrapMode: Text.Wrap; visible: root.screen === "over" && root.st !== null
                    text: root.st ? root.st.delivered + " of " + root.st.goal + " presents delivered, " + root.st.points + " points, best row " + root.st.bestStreak + "." : "" }
                Flow {
                    Layout.fillWidth: true; spacing: 10
                    LogosButton { visible: root.screen === "won" && root.claimable && root.claim.state !== "active"
                        text: root.claimBusy ? "Claiming…" : root.claim.state === "" ? "Claim membership" : "Try again"; enabled: !root.claimBusy; onClicked: root.claimMembership() }
                    LogosButton { visible: root.screen === "scored" && root.claimable && (root.posted.state === "" || root.posted.state === "failed"); text: "Post score"; onClicked: root.publishScore() }
                    LogosButton { visible: root.screen !== "checking"; enabled: root.screen !== "starting"
                        text: root.screen === "starting" && !root.endless ? "Starting…" : root.screen === "over" || root.screen === "won" ? "Fly again for a membership" : "Fly for a membership"; onClicked: root.startGame(false) }
                    LogosButton { visible: root.screen !== "checking"; enabled: root.screen !== "starting"
                        text: root.screen === "starting" && root.endless ? "Starting…" : root.screen === "scored" ? "Endless again" : "Endless"; onClicked: root.startGame(true) }
                }
            }
        }
    }

    // ── the leaderboard: endless points, each replayed and checked by this copy of the game
    Rectangle {
        id: boardPanel
        readonly property bool compact: root.screen === "play" || !root.boardBeside
        readonly property int rows: compact ? 5 : 12
        readonly property var net: root.scores.net && root.scores.net.light ? root.scores.net : null
        visible: root.screen === "play" ? root.width >= 640 : root.boardBeside
        x: compact ? parent.width - width - 14 : cardBox.x + cardBox.width + 16
        y: compact ? 54 : (parent.height - height) / 2
        width: compact ? 208 : 270; height: boardCol.implicitHeight + (compact ? 20 : 32); radius: compact ? 12 : 14
        color: compact ? root.ink : root.cSurface; border.color: compact ? "#33ffffff" : root.cLine
        readonly property color tText: compact ? "white" : root.cText
        readonly property color tSub: compact ? "#dfe5ff" : root.cSub
        readonly property color tFaint: compact ? "#9fabdc" : root.cFaint
        ColumnLayout {
            id: boardCol
            anchors { fill: parent; margins: boardPanel.compact ? 10 : 16 }
            spacing: boardPanel.compact ? 3 : 6
            RowLayout { spacing: 6
                Rectangle { visible: boardPanel.net !== null; implicitWidth: 8; implicitHeight: 8; radius: 4; color: !boardPanel.net || boardPanel.net.light === "green" ? "#39d98a" : boardPanel.net.light === "red" ? "#ff5050" : "#ffa030" }
                Text { color: boardPanel.tText; font.pixelSize: boardPanel.compact ? 14 : 16; font.bold: true; text: "Leaderboard" } }
            Text { visible: !!boardPanel.net && boardPanel.net.light !== "green"; Layout.fillWidth: true; color: boardPanel.tFaint; font.pixelSize: 11; wrapMode: Text.Wrap; textFormat: Text.PlainText
                text: boardPanel.net ? "Delivery: " + boardPanel.net.text + (boardPanel.net.fix && !boardPanel.compact ? ". " + boardPanel.net.fix.replace("press Reconnect", "press Reconnect in the Arcade") : "") : "" }
            Repeater {
                model: root.scores.entries || []
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true; spacing: 8; visible: modelData.rank <= boardPanel.rows
                    Text { Layout.preferredWidth: 24; color: boardPanel.tFaint; font.pixelSize: 13; text: "#" + modelData.rank }
                    Text { Layout.preferredWidth: 50; color: modelData.mine ? root.gold : boardPanel.tText; font.pixelSize: 14; font.bold: true; text: modelData.score }
                    Text { Layout.fillWidth: true; color: modelData.mine ? root.gold : boardPanel.tSub; font.pixelSize: 12; textFormat: Text.PlainText; elide: Text.ElideRight; maximumLineCount: 1; text: modelData.name ? modelData.name : "anonymous" }
                }
            }
            Text { visible: !(root.scores.entries && root.scores.entries.length); color: boardPanel.tSub; font.pixelSize: 13; Layout.fillWidth: true; wrapMode: Text.Wrap
                text: root.scores.ok === undefined || root.scores.status === "starting" ? "Loading scores…" : "No scores yet. Be the first." }
            Text { visible: !!root.scores.myBest && root.scores.myBest.rank > boardPanel.rows; color: root.gold; font.pixelSize: 13; text: root.scores.myBest ? "You: #" + root.scores.myBest.rank + " with " + root.scores.myBest.score : "" }
            Text { visible: root.screen === "play" && root.endless && !!root.st && !!(root.scores.entries && root.scores.entries.length); color: root.gold; font.pixelSize: 13; font.bold: true; text: root.st ? "Now: #" + root.rankFor(root.st.points) : "" }
            Text { visible: !boardPanel.compact; Layout.fillWidth: true; color: boardPanel.tFaint; font.pixelSize: 11; wrapMode: Text.Wrap; text: "Points from endless nights. Every score is replayed before it's listed." }
        }
    }
}
