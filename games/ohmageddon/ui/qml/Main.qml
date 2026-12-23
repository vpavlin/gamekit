// Ohmageddon: the view over ohmageddon_core. RtShell (gamekit) has the menu, the connection, the standings and
// the frame loop; here is the arena, what the hands do and what the player needs to see. Looking around happens
// here, so it never waits.
import QtQuick
import QtQuick.Layouts

RtShell {
    id: root
    core: "ohmageddon_core"
    title: "Ohmageddon"; tagline: "An electric arena for up to eight. Join a match, or start one."
    entering: "Entering the arena…"; practice: "Practise against bots"; meanwhile: "bots keep you company"
    keys: [["W A S D", "move"], ["Mouse or arrows", "aim"], ["Click or Shift", "fire"], ["Right click or F", "taser"], ["1–4", "weapons"], ["Esc", "menu"]]
    help: "W A S D move · Space jump · mouse or arrow keys aim\nleft click or Shift fire · right click or F taser · 1–4 or Q weapon"
    columns: ["Zaps", "Outs"]; alone: "blew a fuse"
    verb: function (m) { return ["", "blasted", "railed", "shorted", "tased"][m.w] || "" }
    mouseLook: true; pictureChoice: true; dressesUp: true
    hostWith: ({ bots: root.bots }); practiceWith: ({ bots: root.bots === 0 ? 4 : root.bots + 1 })
    options: Component { RowLayout { spacing: 6; Text { text: "Bots"; color: root.cText; font.pixelSize: 14 } Repeater { model: [0, 3, 5]; RtChip { required property int modelData; text: modelData === 0 ? "None" : modelData === 3 ? "A few" : "Many"; on: root.bots === modelData; onClicked: root.bots = modelData } } Item { Layout.fillWidth: true } } }
    settings: Component { ColumnLayout { spacing: 12
        RtSlide { name: "Mouse speed"; lo: 0.2; hi: 3; value: root.sens; show: root.sens.toFixed(1); onMoved: function (v) { root.sens = Math.round(v * 10) / 10 } onDone: root.save() }
        RtSlide { name: "Field of view"; lo: 70; hi: 120; value: root.fov; show: Math.round(root.fov) + "°"; onMoved: function (v) { root.fov = Math.round(v) } onDone: root.save() }
        RtToggle { name: "Invert mouse"; on: root.invert; onFlipped: { root.invert = !root.invert; root.save() } }
        RtToggle { name: "Help arrows aim"; on: root.assist; onFlipped: { root.assist = !root.assist; root.save() } }
        RtToggle { name: "Less flashing"; on: root.calm; onFlipped: { root.calm = !root.calm; root.save() } }
    } }

    readonly property var weapons: [{ n: "Blaster", c: "#ffd14d" }, { n: "Railgun", c: "#59d9ff" }, { n: "EMP", c: "#a57aff" }, { n: "Taser", c: "#c8ecff" }]
    property int bots: 3
    property real sens: 1; property real fov: 95; property bool invert: false; property bool calm: false; property bool assist: true      // calm: less flashing; assist: arrow keys slow down and lean towards somebody in sight
    function save() { root.keep({ sens: root.sens, fov: root.fov, invert: root.invert, calm: root.calm, assist: root.assist }) }
    onRestored: function (v) { if (v.sens) root.sens = v.sens; if (v.fov) root.fov = v.fov; if (v.invert !== undefined) root.invert = v.invert; if (v.calm !== undefined) root.calm = v.calm; if (v.assist !== undefined) root.assist = v.assist }

    // ---- your hands
    property real yaw: 0; property real pitch: 0
    property int want: 1; property int held: 0; property bool fire: false; property bool zap: false
    onEntered: { root.lookN = -99; root.want = 1 }
    onReleased: { root.held = 0; root.looks = 0; root.fire = false; root.zap = false }
    // Aiming with the arrow keys: for a touchpad, or no mouse at all. Slow at first, so a tap is a small step.
    property int looks: 0; property real since: 0; property real nudged: 0; property real was: 0      // 1 left, 2 right, 4 up, 8 down
    function lookBit(k) { return k === Qt.Key_Left ? 1 : k === Qt.Key_Right ? 2 : k === Qt.Key_Up ? 4 : k === Qt.Key_Down ? 8 : 0 }
    onTimeChanged: {
        const dt = Math.min(0.1, root.time - root.was); root.was = root.time; if (!root.handsOn || !root.f || !root.f.alive || dt <= 0) return
        if (root.looks) { root.since += dt; root.byKeys = true; root.nudged = 0 } else root.since = 0
        if (!root.byKeys) return        // somebody with a mouse: hands off their aim
        const side = (root.looks & 2 ? 1 : 0) - (root.looks & 1 ? 1 : 0), up = (root.looks & 4 ? 1 : 0) - (root.looks & 8 ? 1 : 0), n = root.assist ? root.f.near : undefined
        let off = 9, tilt = 0; if (n) { off = n[0] - root.yaw; if (off > Math.PI) off -= 2 * Math.PI; if (off < -Math.PI) off += 2 * Math.PI; tilt = n[1] - root.pitch }
        const quick = Math.min(1, 0.22 + root.since * 2.2) * root.sens * (Math.abs(off) < 0.12 ? 0.45 : 1); let y = root.yaw + side * 3.1 * quick * dt
        if (Math.abs(off) < 0.2 && side * off >= 0) y += off * Math.min(1, dt * 7)      // lean, but never against the player
        if (y > Math.PI) y -= 2 * Math.PI; if (y < -Math.PI) y += 2 * Math.PI; root.yaw = y
        const level = up ? up * 1.6 * quick * dt : Math.abs(off) < 0.26 ? tilt * Math.min(1, dt * 7) : root.assist ? -root.pitch * Math.min(1, dt * 1.5) : 0
        root.pitch = Math.max(-1.5, Math.min(1.5, root.pitch + level))
    }
    onTurned: function (dx, dy) {
        if (root.byKeys) { root.nudged += Math.abs(dx) + Math.abs(dy); if (root.nudged < 40) return; root.byKeys = false }        // a palm on the touchpad isn't aiming
        const k = 0.0021 * root.sens
        let y = root.yaw + dx * k; if (y > Math.PI) y -= 2 * Math.PI; if (y < -Math.PI) y += 2 * Math.PI
        root.yaw = y; root.pitch = Math.max(-1.5, Math.min(1.5, root.pitch - dy * k * (root.invert ? -1 : 1)))
    }
    onPressed: function (b) { if (b === Qt.LeftButton) root.fire = true; else root.zap = true }
    onLifted: function (b) { if (b === Qt.LeftButton) root.fire = false; else root.zap = false }
    onWheeled: function (way) { root.nextWeapon(way) }
    function bit(k) { return k === Qt.Key_W ? 1 : k === Qt.Key_S ? 2 : k === Qt.Key_A ? 4 : k === Qt.Key_D ? 8 : k === Qt.Key_Space ? 16 : 0 }
    function pickWeapon(n) { if (!root.f) return; if (!(root.f.own >> n & 1) || root.f.ammo[n - 1] === 0) return; root.want = n }
    function nextWeapon(d) { for (let i = 1; i <= 4; i++) { const n = ((root.want - 1 + d * i) % 4 + 4) % 4 + 1; if (root.f && (root.f.own >> n & 1) && root.f.ammo[n - 1] !== 0) { root.want = n; return } } }
    onKeyDown: function (e) {
        const b = root.bit(e.key), l = root.lookBit(e.key); if (b) { root.held |= b; return } if (l) { if (!e.isAutoRepeat && root.f && root.f.alive) { root.looks |= l; root.byKeys = true; root.nudged = 0; root.yaw += l === 1 ? -0.025 : l === 2 ? 0.025 : 0; root.pitch = Math.max(-1.5, Math.min(1.5, root.pitch + (l === 4 ? 0.02 : l === 8 ? -0.02 : 0))) } return }      // a tap is a step, however short
        if (e.isAutoRepeat) return
        if (e.key >= Qt.Key_1 && e.key <= Qt.Key_4) root.pickWeapon(e.key - Qt.Key_0)
        else if (e.key === Qt.Key_Q) root.nextWeapon(1)
        else if (e.key === Qt.Key_F || e.key === Qt.Key_E) root.zap = true
        else if (e.key === Qt.Key_Shift) root.fire = true
        else e.accepted = false
    }
    onKeyUp: function (e) { const b = root.bit(e.key); if (b) root.held &= ~b; else if (root.lookBit(e.key)) root.looks &= ~root.lookBit(e.key); else if (e.key === Qt.Key_Shift) root.fire = false; else if (e.key === Qt.Key_F || e.key === Qt.Key_E) root.zap = false }
    hands: function (on) {
        return { b: on ? (root.held | (root.fire || root.zap ? 32 : 0)) : 0, w: root.zap && on ? 4 : root.want, y: Math.round(root.yaw * 1e4) / 1e4, p: Math.round(root.pitch * 1e4) / 1e4 }
    }

    // ---- what happened since the last frame
    property int lookN: -99
    onTook: function (f, was) {
        if (f.look[0] !== root.lookN) { root.lookN = f.look[0]; root.yaw = f.look[1]; root.pitch = 0; root.want = 1 }
        if (was) {
            if (f.hits !== was.hits) hitMark.restart()
            if (f.kills !== was.kills) { killMark.restart(); let who = ""; for (const x of f.feed) if (x.mine) who = x.who; if (who) { pickNote.text = "You fried " + who; pickShow.restart() } }
            if (f.hurt[0] !== was.hurt[0] && f.hurt[2] < 400) { hurtArc.from = f.hurt[1]; hurtFlash.restart() }
            if (f.pick[0] !== was.pick[0]) { pickNote.text = ["", "+ charge", "+ insulation", "Railgun", "EMP launcher", "+ full insulation"][f.pick[1]] || ""; pickShow.restart(); if ((f.pick[1] === 3 || f.pick[1] === 4) && root.want === 1) root.want = f.pick[1] === 3 ? 2 : 3 }
        }
        if (root.want !== 1 && root.want !== 4 && f.ammo[root.want - 1] === 0) root.want = 1
        if (f.auto) { root.yaw = f.auto[0]; root.pitch = f.auto[1] }
    }

    // ==== the arena
    Item {
        id: game
        anchors.fill: parent
        readonly property var f: root.f
        View3D {
            id: view
            anchors.fill: parent
            scale3d: root.sharp; detail: root.detail; time: root.time; festive: root.festive
            yaw: root.yaw; pitch: root.pitch; fov: root.fov - (game.f && game.f.w === 2 && root.fire ? 6 : 0)
            eyeX: game.f ? game.f.eye[0] : 0; eyeY: game.f ? game.f.eye[1] : 6; eyeZ: game.f ? game.f.eye[2] : 0
            players: game.f ? game.f.P : []; looks: game.f ? game.f.Q : []; shots: game.f ? game.f.S : []; blasts: game.f ? game.f.E : []; beams: game.f ? game.f.B : []
            itemMask: game.f ? game.f.items : 0
            weapon: game.f && game.f.alive ? game.f.w : 0
            hand: game.f ? Qt.vector4d(game.f.hand[0], game.f.hand[1], game.f.hand[2], game.f.hand[3]) : Qt.vector4d(0, 0, 0, 0)
        }

        // hurt: a red edge, and which way it came from
        Rectangle { id: hurtTint; anchors.fill: parent; color: "transparent"; border.width: Math.max(18, root.height * 0.05); border.color: "#ff3b30"; opacity: 0 }
        Item {
            id: hurtArc
            property real from: 0
            anchors.centerIn: parent; width: 220; height: 220; opacity: Math.min(1, hurtTint.opacity * (root.calm ? 7 : 2.4))
            rotation: (hurtArc.from - root.yaw) * 180 / Math.PI
            Rectangle { width: 64; height: 7; radius: 3; color: "#ff5146"; anchors.horizontalCenter: parent.horizontalCenter; y: 0 }
        }
        SequentialAnimation { id: hurtFlash; NumberAnimation { target: hurtTint; property: "opacity"; to: root.calm ? 0.14 : 0.40; duration: 30 } NumberAnimation { target: hurtTint; property: "opacity"; to: 0; duration: 420 } }
        // shocked: your own circuits misbehave
        Repeater {
            model: game.f && game.f.shock > 0 && game.f.alive && !root.calm ? 7 : 0
            Rectangle { required property int index; readonly property real r: { const k = Math.floor(root.time * 2.5 + index / 7); return Math.abs(Math.sin(k * 12.9 + index * 7.7)) }  x: 0; width: game.width; y: r * game.height; height: 2 + (index % 3) * 5; color: index % 2 ? "#a57aff" : "#c8ecff"; opacity: 0.12 + 0.14 * r }
        }
        Rectangle { anchors.fill: parent; visible: game.f !== null && game.f.shock > 0 && game.f.alive; color: "transparent"; border.width: 10; border.color: "#a57aff"; opacity: 0.55 }
        Rectangle { anchors.fill: parent; visible: game.f !== null && game.f.alive && game.f.hp <= 30; color: "transparent"; border.width: Math.max(14, root.height * 0.03); border.color: "#ff3b30"; opacity: 0.18 }      // nearly out
        Rectangle { anchors.fill: parent; visible: game.f !== null && !game.f.alive && !game.f.pause; color: "#8a08060a" }

        // crosshair
        Item {
            id: cross
            anchors.centerIn: parent
            visible: game.f !== null && game.f.alive && root.handsOn && !root.board && !game.f.pause
            readonly property color c: game.f && game.f.aim ? root.players8[game.f.aim[1]] : "#f2ffffff"
            Repeater { model: 4; Rectangle { required property int index; width: 2; height: 8; radius: 1; color: cross.c; x: -1; y: -4; transform: [ Translate { y: -10 }, Rotation { angle: index * 90; origin.x: 1; origin.y: 4 } ] } }
            Rectangle { width: 3; height: 3; radius: 1.5; x: -1.5; y: -1.5; color: cross.c }
            Repeater { id: marks; model: 4; Rectangle { required property int index; width: 2.5; height: 11; radius: 1; color: killMark.running ? "#ff5146" : "white"; x: -1.25; y: -5.5; opacity: hitGlow.v; transform: [ Translate { y: -13 }, Rotation { angle: 45 + index * 90; origin.x: 1.25; origin.y: 5.5 } ] } }
            Text { anchors.horizontalCenter: parent.horizontalCenter; y: 26; textFormat: Text.PlainText; text: game.f && game.f.aim ? game.f.aim[0] : ""; color: cross.c; font.pixelSize: 13; style: Text.Outline; styleColor: "#90000000" }
        }
        QtObject { id: hitGlow; property real v: 0 }
        NumberAnimation { id: hitMark; target: hitGlow; property: "v"; from: 1; to: 0; duration: 220 }
        SequentialAnimation { id: killMark; NumberAnimation { target: hitGlow; property: "v"; from: 1; to: 0; duration: 520 } }

        // top: the score and the clock
        Row {
            anchors.horizontalCenter: parent.horizontalCenter; y: 12; spacing: 10
            visible: game.f !== null && game.f.score !== undefined
            Rectangle { width: 58; height: 44; radius: 8; color: "#b0101014"; border.color: root.roster.length && game.f ? root.players8[root.mine().color] : "white"; border.width: 2; Column { anchors.centerIn: parent; Text { anchors.horizontalCenter: parent.horizontalCenter; text: game.f && game.f.score !== undefined ? game.f.score : ""; color: "white"; font.pixelSize: 17; font.bold: true } Text { anchors.horizontalCenter: parent.horizontalCenter; text: "you"; color: "#c0c0c8"; font.pixelSize: 11 } } }
            Rectangle { width: 86; height: 44; radius: 8; color: "#b0101014"; Column { anchors.centerIn: parent; Text { anchors.horizontalCenter: parent.horizontalCenter; text: game.f ? root.clock(game.f.left) : ""; color: game.f && game.f.left < 30000 && !game.f.pause ? "#ffb84d" : "white"; font.pixelSize: 17; font.bold: true } Text { anchors.horizontalCenter: parent.horizontalCenter; text: game.f ? "first to " + game.f.goal : ""; color: "#c0c0c8"; font.pixelSize: 11 } } }
            Rectangle { width: 58; height: 44; radius: 8; color: "#b0101014"; border.width: root.rival ? 1 : 0; border.color: root.rival ? root.players8[root.rival.color] : "white"; Column { anchors.centerIn: parent; Text { anchors.horizontalCenter: parent.horizontalCenter; text: game.f ? game.f.rival : ""; color: "white"; font.pixelSize: 17; font.bold: true } Text { width: 52; horizontalAlignment: Text.AlignHCenter; elide: Text.ElideRight; textFormat: Text.PlainText; text: root.rival ? root.rival.name : ""; color: "#c0c0c8"; font.pixelSize: 11 } } }
        }
        // bottom left: charge and insulation
        Column {
            x: 20; anchors.bottom: parent.bottom; anchors.bottomMargin: root.tight ? 70 : 18; spacing: 6
            visible: game.f !== null && game.f.alive
            Repeater {
                model: [{ n: "INSULATION", v: game.f ? game.f.sh : 0, c: "#7a94ff" }, { n: "CHARGE", v: game.f ? game.f.hp : 0, c: game.f && game.f.hp <= 30 ? "#ff5146" : "#58e08a" }]
                Rectangle {
                    required property var modelData; required property int index
                    visible: index === 1 || modelData.v > 0
                    width: 200; height: index === 1 ? 34 : 22; radius: 6; color: "#b0101014"; clip: true
                    Rectangle { height: parent.height; width: parent.width * Math.min(1, modelData.v / 100); color: modelData.c; opacity: 0.55 }
                    Text { x: 10; anchors.verticalCenter: parent.verticalCenter; text: modelData.n; color: "white"; font.pixelSize: 11; font.bold: true }
                    Text { anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter; text: modelData.v; color: index === 1 && modelData.v <= 30 ? "#ff7a70" : "white"; font.pixelSize: index === 1 ? 26 : 14; font.bold: true }
                }
            }
        }
        // bottom right: what you carry
        Row {
            anchors.right: parent.right; anchors.rightMargin: 20; anchors.bottom: parent.bottom; anchors.bottomMargin: 18; spacing: 6
            visible: game.f !== null && game.f.alive
            Repeater {
                model: 4
                Rectangle {
                    required property int index
                    readonly property bool has: game.f !== null && (game.f.own >> (index + 1) & 1) === 1 && game.f.ammo[index] !== 0
                    readonly property bool on: game.f !== null && game.f.w === index + 1
                    width: root.narrow ? 58 : 78; height: 44; radius: 6; color: on ? "#e0202028" : "#c0101014"; border.width: on ? 2 : 0; border.color: root.weapons[index].c
                    Text { x: 7; y: 5; text: index + 1; color: "#a0a0aa"; font.pixelSize: 11; opacity: has ? 1 : 0.55 }
                    Text { anchors.horizontalCenter: parent.horizontalCenter; y: 6; text: game.f && game.f.ammo[index] >= 0 ? game.f.ammo[index] : "∞"; color: root.weapons[index].c; font.pixelSize: 15; font.bold: true; opacity: has ? 1 : 0.55 }
                    Text { anchors.horizontalCenter: parent.horizontalCenter; y: 26; text: root.weapons[index].n; color: "white"; font.pixelSize: 12; opacity: has ? 1 : 0.55 }
                }
            }
        }
        Text { id: pickNote; textFormat: Text.PlainText; anchors.horizontalCenter: parent.horizontalCenter; y: parent.height * 0.68; color: "white"; font.pixelSize: 17; font.bold: true; opacity: 0; style: Text.Outline; styleColor: "#80000000" }
        SequentialAnimation { id: pickShow; PropertyAction { target: pickNote; property: "opacity"; value: 1 } PauseAnimation { duration: 900 } NumberAnimation { target: pickNote; property: "opacity"; to: 0; duration: 300 } }
        Column {      // out for a moment
            anchors.horizontalCenter: parent.horizontalCenter; y: parent.height * 0.36; spacing: 6
            visible: game.f !== null && !game.f.alive && !game.f.pause && root.lookN > 0
            Text { anchors.horizontalCenter: parent.horizontalCenter; textFormat: Text.PlainText; text: game.f && game.f.killer ? "Fried by " + game.f.killer : "You blew a fuse"; color: "white"; font.pixelSize: 26; font.bold: true }
            Text { anchors.horizontalCenter: parent.horizontalCenter; text: game.f ? "Back in " + Math.ceil(game.f.back / 1000) : ""; color: "#d0d0d8"; font.pixelSize: 16 }
        }
    }
}
