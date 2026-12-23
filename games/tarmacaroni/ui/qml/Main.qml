// Tarmacaroni: the view over tarmacaroni_core. RtShell (gamekit) has the menu, the connection, the standings and
// the frame loop; here is the kitchen table, the cars on it and four keys.
import QtQuick
import QtQuick.Layouts

RtShell {
    id: root
    core: "tarmacaroni_core"
    title: "Tarmacaroni"; tagline: "Toy cars across the kitchen table, for up to eight. Join a race, or start one."
    word: "race"; words: "races"; next: "Next race"; entering: "Rolling to the grid…"; practice: "Practise against bots"; meanwhile: "bots keep you company"
    keys: [["W", "go"], ["S", "brake"], ["A D", "steer"], ["Esc", "menu"]]
    help: "W A S D or the arrow keys drive · brake into a bend to slide\nchilli makes you faster, olive oil makes you slip"
    columns: ["Points", "Wins"]; youWin: "You're first this time"; wins: "leads"
    hidePointer: true; dressesUp: true; onFestiveChanged: table.requestPaint()
    hostWith: ({ bots: root.bots }); practiceWith: ({ bots: root.bots === 0 ? 3 : root.bots + 2 })
    options: Component { RowLayout { spacing: 6; Text { text: "Bots"; color: root.cText; font.pixelSize: 14 } Repeater { model: [0, 3, 5]; RtChip { required property int modelData; text: modelData === 0 ? "None" : modelData === 3 ? "A few" : "Many"; on: root.bots === modelData; onClicked: root.bots = modelData } } Item { Layout.fillWidth: true } } }

    property int bots: 3
    property int held: 0; property int seenTrack: -1; property var road: null
    function bit(k) { return k === Qt.Key_W || k === Qt.Key_Up ? 1 : k === Qt.Key_S || k === Qt.Key_Down || k === Qt.Key_Space ? 2 : k === Qt.Key_A || k === Qt.Key_Left ? 4 : k === Qt.Key_D || k === Qt.Key_Right ? 8 : 0 }
    onKeyDown: function (e) { const b = root.bit(e.key); if (b) root.held |= b; else e.accepted = false }
    onKeyUp: function (e) { root.held &= ~root.bit(e.key) }
    onReleased: root.held = 0
    onEntered: { root.seenTrack = -1; root.road = null }
    hands: function (on) { return { b: on ? root.held : 0, track: root.seenTrack } }
    // fairy lights on the macaroni: where, and which of four colours
    readonly property var lights: { const r = root.road, o = []; if (!r || !root.festive) return o; const n = r.pts.length / 2; for (let i = 0; i < n; i += 7) for (const s of [-1, 1]) { const b = (i + 1) % n, z = (i + n - 1) % n, dx = r.pts[b * 2] - r.pts[z * 2], dy = r.pts[b * 2 + 1] - r.pts[z * 2 + 1], l = Math.hypot(dx, dy); o.push([r.pts[i * 2] - dy / l * s * (r.half + 0.9), r.pts[i * 2 + 1] + dx / l * s * (r.half + 0.9), (i / 7 + (s > 0 ? 2 : 0)) % 4]) } return o }
    property int blink: 0; Timer { interval: 450; repeat: true; running: root.festive && root.mode === "playing"; onTriggered: root.blink = (root.blink + 1) % 4 }
    onTook: function (f, was) {
        if (f.track) { root.road = f.track; root.seenTrack = f.track.n; table.requestPaint(); small.requestPaint() }
        const me = f.cars[0], ahead = f.speed / 4 * 0.16      // look a little down the road, and at the table rather than past its edge
        const tx = cam.within(me[1] + Math.cos(me[3]) * ahead, root.width, 150), ty = cam.within(me[2] + Math.sin(me[3]) * ahead, root.height, 96)
        if (!was) { cam.px = tx; cam.py = ty } else { cam.px += (tx - cam.px) * 0.14; cam.py += (ty - cam.py) * 0.14 }
        if (was && f.lap > was.lap && f.lap > 1) { shout.text = f.lap === f.laps ? "Last lap!" : "Lap " + f.lap; shouting.restart() }
        if (was && f.done && !was.done) { shout.text = root.nth(f.place) + "!"; shouting.restart() }
        if (was && f.phase === 1 && was.phase === 0) { shout.text = "Go!"; shouting.restart() }
    }
    function nth(n) { return n + (n === 1 ? "st" : n === 2 ? "nd" : n === 3 ? "rd" : "th") }
    function nameOf(id) { for (const p of root.roster) if (p.id === id) return p.name; return "" }

    // ==== the table
    Rectangle { anchors.fill: parent; color: "#3b2a20" }
    Item {
        id: cam
        property real px: 75; property real py: 48
        readonly property real u: Math.max(root.width / 66, root.height / 42)      // pixels per unit
        function within(v, view, table) { const h = view / cam.u / 2 - 4; return h * 2 > table ? table / 2 : Math.max(h, Math.min(table - h, v)) }
        anchors.fill: parent
        Item {
            id: world
            x: cam.width / 2 - cam.px * cam.u; y: cam.height / 2 - cam.py * cam.u; scale: cam.u / table.k; transformOrigin: Item.TopLeft
            Canvas {      // painted once a track
                id: table
                readonly property real k: 14        // pixels per unit, here and for the cars
                readonly property int fine: cam.u > 17 ? 2 : 1      // painted twice as fine for a big screen
                readonly property real w: 150 * k; readonly property real h: 96 * k
                width: w * fine; height: h * fine; scale: 1 / fine; transformOrigin: Item.TopLeft; renderTarget: Canvas.Image; onFineChanged: requestPaint()
                function way(c, r, off) { const p = r.pts, n = p.length / 2; c.beginPath(); for (let i = 0; i <= n; i++) { const a = i % n, b = (i + 1) % n, z = (i + n - 1) % n; let dx = p[b * 2] - p[z * 2], dy = p[b * 2 + 1] - p[z * 2 + 1]; const l = Math.hypot(dx, dy); const x = (p[a * 2] - dy / l * off) * k, y = (p[a * 2 + 1] + dx / l * off) * k; if (i) c.lineTo(x, y); else c.moveTo(x, y) } }
                onPaint: {
                    const c = getContext("2d"); c.reset(); const r = root.road; if (!r) return; c.scale(fine, fine); let seed = 7; const rnd = function () { seed = (seed * 16807) % 2147483647; return seed / 2147483647 }
                    for (let i = 0; i < 12; i++) { c.fillStyle = ["#a9764a", "#a16f44", "#b07d50"][i % 3]; c.fillRect(0, i * h / 12, w, h / 12 + 1); c.fillStyle = "#5a3a24"; c.fillRect(0, i * h / 12, w, 2); c.fillRect((i * 5 % 9 + 1) / 10 * w, i * h / 12, 2, h / 12) }      // planks
                    c.strokeStyle = "#22402512"; c.lineWidth = 1.5; for (let i = 0; i < 160; i++) { const x = rnd() * w, y = rnd() * h, l = 60 + rnd() * 160; c.beginPath(); c.moveTo(x, y); c.quadraticCurveTo(x + l / 2, y + rnd() * 6 - 3, x + l, y); c.stroke() }      // grain
                    // things people leave on a table, where there's room
                    const free = function (x, y, need) { for (let i = 0; i < r.pts.length; i += 6) if (Math.hypot(r.pts[i] - x, r.pts[i + 1] - y) < need + r.half + 1) return false; return true }, put = []
                    for (let i = 0; i < 4000 && put.length < 26; i++) { const s = put.length < 5 ? 6 : put.length < 10 ? 3 : 1.4, x = s + rnd() * (150 - 2 * s), y = s + rnd() * (96 - 2 * s); if (!free(x, y, s)) continue; let ok = true; for (const q of put) if (Math.hypot(q[0] - x, q[1] - y) < q[2] + s + 0.6) ok = false; if (ok) { put.push([x, y, s]); thing(c, x * k, y * k, s * k, rnd) } }
                    c.lineJoin = "round"; way(c, r, 0); c.strokeStyle = "#40000000"; c.lineWidth = (r.half * 2 + 2.2) * k; c.stroke(); way(c, r, 0); c.strokeStyle = "#d8ccb4"; c.lineWidth = (r.half * 2 + 0.6) * k; c.stroke(); way(c, r, 0); c.strokeStyle = "#ece2cd"; c.lineWidth = (r.half * 2 - 0.8) * k; c.stroke()      // a road of flour
                    c.setLineDash ? c.setLineDash([]) : 0
                    const n = r.pts.length / 2; for (let i = 0; i < n; i += 4) { const a = i, b = (i + 1) % n; c.beginPath(); c.moveTo(r.pts[a * 2] * k, r.pts[a * 2 + 1] * k); c.lineTo(r.pts[b * 2] * k, r.pts[b * 2 + 1] * k); c.strokeStyle = "#b9a888"; c.lineWidth = 0.25 * k; c.stroke() }
                    for (let i = 0; i < r.oil.length; i += 2) { const x = r.oil[i] * k, y = r.oil[i + 1] * k, g = c.createRadialGradient(x - 8, y - 8, 2, x, y, r.spill * k); g.addColorStop(0, "#f0f7e58a"); g.addColorStop(0.7, "#d0c9b43a"); g.addColorStop(1, "#80a08c20"); c.fillStyle = g; c.beginPath(); for (let a = 0; a <= 40; a++) { const t = a / 40 * 2 * Math.PI, q = r.spill * k * (0.93 + 0.1 * Math.sin(t * 5 + i)); if (a) c.lineTo(x + Math.cos(t) * q, y + Math.sin(t) * q); else c.moveTo(x + q, y) } c.fill() }
                    for (let i = 0; i < r.chilli.length; i += 2) { const x = r.chilli[i] * k, y = r.chilli[i + 1] * k; let best = 0, d = 1e9; for (let j = 0; j < n; j++) { const q = Math.hypot(r.pts[j * 2] * k - x, r.pts[j * 2 + 1] * k - y); if (q < d) { d = q; best = j } } const b = (best + 2) % n; c.save(); c.translate(x, y); c.rotate(Math.atan2(r.pts[b * 2 + 1] - r.pts[best * 2 + 1], r.pts[b * 2] - r.pts[best * 2])); for (const o of [-1, 0, 1]) { c.beginPath(); c.moveTo((o * 1.3 - 0.6) * k, -1.5 * k); c.quadraticCurveTo((o * 1.3 + 1.4) * k, 0, (o * 1.3 - 0.6) * k, 1.5 * k); c.quadraticCurveTo((o * 1.3 + 0.5) * k, 0, (o * 1.3 - 0.6) * k, -1.5 * k); c.fillStyle = "#d8301e"; c.fill() } c.restore() }
                    // the line, and macaroni all the way round
                    { const q = 0, b = 1; c.save(); c.translate(r.pts[q] * k, r.pts[q + 1] * k); c.rotate(Math.atan2(r.pts[b * 2 + 1] - r.pts[1], r.pts[b * 2] - r.pts[0])); for (let i = 0; i < 2; i++) for (let j = 0; j < 12; j++) { c.fillStyle = (i + j) % 2 ? "#2a2a30" : "#ffffff"; c.fillRect((i - 1) * 0.75 * k, (-r.half + j * r.half / 6) * k, 0.75 * k, r.half / 6 * k) } c.restore() }
                    for (const side of [-1, 1]) { let run = 0, lx = 0, ly = 0; for (let i = 0; i <= n; i++) { const a = i % n, b = (i + 1) % n, z = (i + n - 1) % n; const dx = r.pts[b * 2] - r.pts[z * 2], dy = r.pts[b * 2 + 1] - r.pts[z * 2 + 1], l = Math.hypot(dx, dy), x = r.pts[a * 2] - dy / l * side * r.half, y = r.pts[a * 2 + 1] + dx / l * side * r.half; if (i) run += Math.hypot(x - lx, y - ly); lx = x; ly = y; if (run < 1.55 && i) continue; run = 0; c.save(); c.translate(x * k, y * k); c.rotate(Math.atan2(dy, dx) + (rnd() - 0.5) * 0.5); c.lineCap = "round"; for (const s of [["#8a5a10", 0.86], ["#f3b93a", 0.66], ["#ffe08a", 0.2]]) { c.beginPath(); c.arc(0, side * 0.75 * k, 0.85 * k, side > 0 ? -2.5 : 0.65, side > 0 ? -0.65 : 2.5); c.strokeStyle = s[0]; c.lineWidth = s[1] * k; c.stroke() } c.restore() } }
                }
                function sweet(c, x, y, s, rnd) {      // gingerbread people and candy canes
                    c.save(); c.translate(x, y); c.rotate(rnd() * 1.2 - 0.6); c.lineCap = "round"; c.lineJoin = "round"
                    if (s > 2 * k) {
                        const body = function (col, w, dx) { c.strokeStyle = c.fillStyle = col; c.lineWidth = s * w; c.beginPath(); c.arc(dx, -s * 0.55 + dx, s * (0.16 + w / 2), 0, 7); c.fill(); c.beginPath(); c.moveTo(dx, -s * 0.2 + dx); c.lineTo(dx, s * 0.2 + dx); c.moveTo(-s * 0.5 + dx, -s * 0.12 + dx); c.lineTo(s * 0.5 + dx, -s * 0.12 + dx); c.moveTo(-s * 0.28 + dx, s * 0.72 + dx); c.lineTo(dx, s * 0.16 + dx); c.lineTo(s * 0.28 + dx, s * 0.72 + dx); c.stroke() }
                        body("#40000000", 0.36, s * 0.06); body("#a5622c", 0.36, 0); body("#c17a3a", 0.29, 0)
                        c.strokeStyle = "white"; c.lineWidth = s * 0.035; for (const p of [[-0.56, -0.22, -0.56, -0.02], [0.56, -0.22, 0.56, -0.02], [-0.4, 0.66, -0.2, 0.74], [0.2, 0.74, 0.4, 0.66]]) { c.beginPath(); c.moveTo(p[0] * s, p[1] * s); c.lineTo(p[2] * s, p[3] * s); c.stroke() }
                        c.beginPath(); c.arc(0, -s * 0.54, s * 0.13, 0.4, 2.74); c.stroke(); c.fillStyle = "white"; for (const p of [[-0.09, -0.62], [0.09, -0.62]]) { c.beginPath(); c.arc(p[0] * s, p[1] * s, s * 0.035, 0, 7); c.fill() } c.fillStyle = "#d8301e"; for (const v of [-0.14, 0.06]) { c.beginPath(); c.arc(0, v * s, s * 0.055, 0, 7); c.fill() }
                    } else {
                        const cane = function (col, w, dx) { c.strokeStyle = col; c.lineWidth = w; c.beginPath(); c.moveTo(s * 0.35 + dx, s + dx); c.lineTo(s * 0.35 + dx, -s * 0.4 + dx); c.arc(-s * 0.05 + dx, -s * 0.4 + dx, s * 0.4, 0, Math.PI, true); c.stroke() }
                        cane("#40000000", s * 0.34, s * 0.08); cane("#c9202a", s * 0.34, 0); cane("#ffffff", s * 0.26, 0); c.strokeStyle = "#d8303a"; c.lineWidth = s * 0.11; c.lineCap = "butt"; for (let i = 0; i < 6; i++) { const v = s * (0.85 - i * 0.25); c.beginPath(); c.moveTo(s * 0.22, v + s * 0.07); c.lineTo(s * 0.48, v - s * 0.07); c.stroke() }
                    }
                    c.restore()
                }
                function thing(c, x, y, s, rnd) {
                    if (root.festive && s < 5 * k) { sweet(c, x, y, s, rnd); return }
                    c.save(); c.translate(x, y); c.fillStyle = "#38000000"; c.beginPath(); c.arc(s * 0.08, s * 0.1, s, 0, 7); c.fill()
                    if (s > 5 * k) {      // a plate of spaghetti
                        c.fillStyle = "#f4f2ee"; c.beginPath(); c.arc(0, 0, s, 0, 7); c.fill(); c.strokeStyle = "#5f86b8"; c.lineWidth = s * 0.05; c.beginPath(); c.arc(0, 0, s * 0.88, 0, 7); c.stroke(); c.strokeStyle = "#e9c25a"; c.lineWidth = s * 0.045; for (let i = 0; i < 26; i++) { c.beginPath(); c.arc((rnd() - 0.5) * s * 0.6, (rnd() - 0.5) * s * 0.6, s * (0.15 + rnd() * 0.25), rnd() * 6, rnd() * 6 + 3); c.stroke() } c.fillStyle = "#c8351f"; c.beginPath(); c.arc(0, 0, s * 0.3, 0, 7); c.fill(); c.fillStyle = "#7a4326"; for (const p of [[0.1, 0.05], [-0.14, 0.02], [0.02, -0.15]]) { c.beginPath(); c.arc(p[0] * s, p[1] * s, s * 0.1, 0, 7); c.fill() }
                    } else if (s > 2 * k) {      // a tomato, sliced or whole
                        c.fillStyle = "#d63a26"; c.beginPath(); c.arc(0, 0, s, 0, 7); c.fill(); if (rnd() < 0.5) { c.fillStyle = "#f08a6a"; for (let i = 0; i < 5; i++) { const a = i * 1.257; c.beginPath(); c.arc(Math.cos(a) * s * 0.5, Math.sin(a) * s * 0.5, s * 0.24, 0, 7); c.fill() } } else { c.fillStyle = "#3f7d3a"; for (let i = 0; i < 5; i++) { const a = i * 1.257; c.beginPath(); c.moveTo(0, 0); c.lineTo(Math.cos(a - 0.25) * s * 0.3, Math.sin(a - 0.25) * s * 0.3); c.lineTo(Math.cos(a) * s * 0.55, Math.sin(a) * s * 0.55); c.lineTo(Math.cos(a + 0.25) * s * 0.3, Math.sin(a + 0.25) * s * 0.3); c.fill() } }
                    } else { c.fillStyle = "#4b8f45"; c.rotate(rnd() * 6); c.beginPath(); c.moveTo(-s, 0); c.quadraticCurveTo(0, -s * 0.9, s, 0); c.quadraticCurveTo(0, s * 0.9, -s, 0); c.fill(); c.strokeStyle = "#a5d08f"; c.lineWidth = 1.5; c.beginPath(); c.moveTo(-s, 0); c.lineTo(s, 0); c.stroke() }      // basil
                    c.restore()
                }
            }
            Repeater {
                model: root.lights
                Rectangle { required property var modelData; readonly property bool on: modelData[2] !== root.blink; readonly property color c: ["#ff4a3a", "#ffd24a", "#4ade6a", "#5aa8ff"][modelData[2]]; x: modelData[0] * table.k - 9; y: modelData[1] * table.k - 9; width: 18; height: 18; radius: 9; color: on ? Qt.rgba(c.r, c.g, c.b, 0.35) : "transparent"; Rectangle { anchors.centerIn: parent; width: 9; height: 9; radius: 4.5; color: parent.on ? Qt.lighter(parent.c, 1.25) : Qt.darker(parent.c, 1.8); border.color: "#40000000" } }
            }
            Repeater {
                model: 8
                Item {
                    id: car
                    required property int index
                    readonly property var q: root.f && root.f.cars.length > index ? root.f.cars[index] : null
                    readonly property color c: q ? root.players8[q[0]] : "white"
                    visible: q !== null; x: q ? q[1] * table.k : 0; y: q ? q[2] * table.k : 0; z: index === 0 ? 2 : 1
                    Item {
                        rotation: car.q ? car.q[3] * 180 / Math.PI : 0
                        Rectangle { x: -18; y: -9; width: 40; height: 24; radius: 9; color: "#50000000" }
                        Rectangle { visible: !!car.q && car.q[7]; x: -34 - Math.random() * 8; y: -5; width: 20; height: 10; radius: 5; color: "#ffb020" }
                        Repeater { model: [[-14, -13], [8, -13], [-14, 9], [8, 9]]; Rectangle { required property var modelData; x: modelData[0]; y: modelData[1]; width: 9; height: 5; radius: 2; color: "#17171b" } }
                        Rectangle { x: -20; y: -11; width: 40; height: 22; radius: 8; color: car.c; border.color: Qt.darker(car.c, 1.6); border.width: 1.5 }
                        Rectangle { x: -20; y: -2.5; width: 40; height: 5; color: "#d0ffffff" }
                        Rectangle { x: -10; y: -8.5; width: 18; height: 17; radius: 5; color: Qt.lighter(car.c, 1.15); border.color: "#2b3a4a"; border.width: 3 }
                        Item {      // home from the market with a tree on the roof, and a red nose
                            visible: root.festive
                            Rectangle { x: 18; y: -4.5; width: 9; height: 9; radius: 4.5; color: "#ff2a1e"; border.color: "#ffb0a0"; border.width: 1 }
                            Canvas { x: -33; y: -16; width: 52; height: 32; scale: 0.68; onPaint: { const c = getContext("2d"); c.reset(); c.fillStyle = "#6b4423"; c.fillRect(44, 13.5, 8, 5); for (const t of [[46, 14], [35, 11.5], [24, 9]]) { c.fillStyle = "#145c28"; c.beginPath(); c.moveTo(t[0], 16 - t[1]); c.lineTo(t[0] - 20, 16); c.lineTo(t[0], 16 + t[1]); c.quadraticCurveTo(t[0] - 5, 16, t[0], 16 - t[1]); c.fill(); c.fillStyle = "#2a8a42"; c.beginPath(); c.moveTo(t[0] - 2, 16 - t[1] * 0.72); c.lineTo(t[0] - 17, 16); c.lineTo(t[0] - 2, 16 + t[1] * 0.72); c.quadraticCurveTo(t[0] - 7, 16, t[0] - 2, 16 - t[1] * 0.72); c.fill() } const b = ["#ff4a3a", "#ffd24a", "#5ab4ff", "#ffffff"]; [[40, 9], [41, 22], [33, 15], [29, 10], [28, 21], [20, 15], [37, 17]].forEach(function (p, i) { c.fillStyle = b[i % 4]; c.beginPath(); c.arc(p[0], p[1], 2, 0, 7); c.fill() }); c.fillStyle = "#ffd24a"; c.beginPath(); for (let i = 0; i < 10; i++) { const a = Math.PI + i * Math.PI / 5, r = i % 2 ? 2 : 5; c.lineTo(5 + Math.cos(a) * r, 16 + Math.sin(a) * r) } c.closePath(); c.fill(); c.strokeStyle = "#d8c8a0"; c.lineWidth = 1.2; for (const x of [26, 38]) { c.beginPath(); c.moveTo(x, 6); c.lineTo(x, 26); c.stroke() } } }
                        }
                        Rectangle { x: 16; y: -8; width: 4; height: 4; radius: 2; color: "#fff6c8" } Rectangle { x: 16; y: 4; width: 4; height: 4; radius: 2; color: "#fff6c8" }
                    }
                    Text { visible: car.index > 0; anchors.horizontalCenter: parent.horizontalCenter; y: -36; textFormat: Text.PlainText; text: car.q ? root.nameOf(car.q[0]) : ""; color: "white"; font.pixelSize: 13; font.bold: true; style: Text.Outline; styleColor: "#c0000000" }
                }
            }
        }
    }

    Repeater {      // snow in the kitchen: it's that time of year
        model: root.festive && root.f !== null ? 36 : 0
        Rectangle { required property int index; readonly property real s: 4 + index * 7 % 5; readonly property real t: root.time * (0.05 + s * 0.012) + index * 0.618; x: ((index * 0.381966 + Math.sin(root.time * 0.7 + index) * 0.012) % 1) * root.width; y: (t % 1) * (root.height + 20) - 10; width: s; height: s; radius: s / 2; color: "white"; opacity: 0.7 }
    }

    // ==== what a driver wants to know
    Row {
        anchors.horizontalCenter: parent.horizontalCenter; y: 12; spacing: 10; visible: root.f !== null && !root.tight
        Repeater {
            model: root.f ? [[root.nth(root.f.place), "of " + root.f.cars.length], [root.f.lap + "/" + root.f.laps, "lap"], [root.f.phase === 1 ? root.clock(root.f.left) : "–", "left"]] : []
            Rectangle { required property var modelData; width: 78; height: 46; radius: 8; color: "#b0101014"; Column { anchors.centerIn: parent; Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData[0]; color: "white"; font.pixelSize: 19; font.bold: true } Text { anchors.horizontalCenter: parent.horizontalCenter; text: modelData[1]; color: "#c0c0c8"; font.pixelSize: 11 } } }
        }
    }
    Rectangle { x: 20; anchors.bottom: parent.bottom; anchors.bottomMargin: 18; width: 92; height: 52; radius: 8; color: "#b0101014"; visible: root.f !== null; Column { anchors.centerIn: parent; Text { anchors.horizontalCenter: parent.horizontalCenter; text: root.f ? root.f.speed : ""; color: "white"; font.pixelSize: 24; font.bold: true } Text { anchors.horizontalCenter: parent.horizontalCenter; text: "cm/s"; color: "#c0c0c8"; font.pixelSize: 11 } } }
    Rectangle {      // the whole track, small
        anchors.right: parent.right; anchors.rightMargin: 20; anchors.bottom: parent.bottom; anchors.bottomMargin: 18; width: 170; height: 112; radius: 8; color: "#b0101014"; visible: root.f !== null && !root.tight
        Canvas { id: small; anchors.fill: parent; anchors.margins: 5; onPaint: { const c = getContext("2d"); c.reset(); const r = root.road; if (!r) return; const s = width / r.w; c.beginPath(); for (let i = 0; i < r.pts.length; i += 4) { if (i) c.lineTo(r.pts[i] * s, r.pts[i + 1] * s); else c.moveTo(r.pts[i] * s, r.pts[i + 1] * s) } c.closePath(); c.strokeStyle = "#90ffffff"; c.lineWidth = 4; c.stroke() } }
        Repeater { model: root.f ? root.f.cars : []; Rectangle { required property var modelData; required property int index; readonly property real s: small.width / 150; width: index === 0 ? 10 : 7; height: width; radius: width / 2; x: 5 + modelData[1] * s - width / 2; y: 5 + modelData[2] * s - height / 2; color: root.players8[modelData[0]]; border.color: index === 0 ? "white" : "transparent"; border.width: 1.5 } }
    }
    Text { id: count; anchors.horizontalCenter: parent.horizontalCenter; y: parent.height * 0.26; visible: root.f !== null && root.f.phase === 0 && root.f.left < 3000; text: root.f ? Math.ceil(root.f.left / 1000) : ""; color: "white"; font.pixelSize: 96; font.bold: true; style: Text.Outline; styleColor: "#90000000" }
    Text { id: shout; anchors.horizontalCenter: parent.horizontalCenter; y: parent.height * 0.28; color: "white"; font.pixelSize: 60; font.bold: true; opacity: 0; style: Text.Outline; styleColor: "#90000000" }
    SequentialAnimation { id: shouting; PropertyAction { target: shout; property: "opacity"; value: 1 } PauseAnimation { duration: 900 } NumberAnimation { target: shout; property: "opacity"; to: 0; duration: 400 } }
    Text { anchors.horizontalCenter: parent.horizontalCenter; y: parent.height * 0.2; visible: root.f !== null && root.f.done && root.f.phase === 1; text: "Waiting for the others"; color: "white"; font.pixelSize: 16; style: Text.Outline; styleColor: "#90000000" }
}
