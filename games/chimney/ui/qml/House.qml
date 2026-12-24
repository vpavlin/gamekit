// One house of the town, drawn once from the core's own measures (its walls, roof and chimney are
// exactly what the rules hit), then only moved. Chimney smoke, the glow and the star are on top.
import QtQuick

Item {
    id: house
    property var h: null            // [id, x, w, kind, wall, ridge, cx, top, smoke, look, served], units (16 = 1 px)
    property real s: 2              // screen px per world px
    property bool served: false
    property real t: 0              // seconds, for the smoke
    readonly property real wpx: h ? h[2] / 16 : 0
    readonly property int kind: h ? h[3] : 0
    readonly property real topPx: h ? Math.max(h[7], h[5], h[4]) / 16 : 0
    readonly property real cx: h ? h[6] / 16 : 0
    readonly property real chim: h ? h[7] / 16 : 0
    readonly property bool hearth: !!h && kind < 3
    readonly property bool smoke: !!h && h[8] === 1
    readonly property real pad: 14
    visible: h !== null
    width: wpx * s; height: 1        // its foot is at y 0

    Image {
        visible: house.kind === 4
        source: "img/park.png"
        width: 96 * house.s; height: 60 * house.s
        x: (house.wpx - 96) / 2 * house.s; y: -57 * house.s
        smooth: true; mipmap: true
    }
    Canvas {
        id: pic
        visible: house.kind !== 4
        x: -house.pad * house.s; y: -(house.topPx + 16) * house.s
        width: Math.ceil((house.wpx + 2 * house.pad) * house.s); height: Math.ceil((house.topPx + 24) * house.s)
        onPaint: {
            var c = getContext("2d"); c.reset()
            var h = house.h; if (!h || house.kind === 4) return
            c.scale(house.s, house.s); c.translate(house.pad, house.topPx + 16); // (0, 0) = the left foot; up is negative
            var w = h[2] / 16, wall = h[4] / 16, ridge = h[5] / 16, cx = h[6] / 16, top = h[7] / 16, look = h[9], kind = h[3]
            var seed = look, rnd = function () { seed = (seed * 1103 + 12345) % 65536; return seed / 65536 }
            var walls = [["#a8574a", "#7b3a36"], ["#c08a5a", "#8f5f3e"], ["#6f7fae", "#4c598a"], ["#b46a76", "#814556"], ["#7d9a8c", "#546f68"], ["#c7a36c", "#94744a"]][look % 6]
            if (kind === 2) walls = ["#8b5148", "#5d3334"]
            if (kind === 3) walls = ["#9aa3bd", "#6a7394"]
            var snow = "#f3f6ff", shade = "#b9c7ee", yy = 0
            function box(x, y, bw, bh, a, b) { var g = c.createLinearGradient(0, -y - bh, 0, -y); g.addColorStop(0, a); g.addColorStop(1, b); c.fillStyle = g; c.fillRect(x, -y - bh, bw, bh) }
            function cap(x, y, cw, th) { // snow lying on something flat
                c.fillStyle = snow; c.beginPath(); c.moveTo(x, -y); c.lineTo(x, -y - th * 0.6); c.quadraticCurveTo(x + cw * 0.25, -y - th * 1.5, x + cw * 0.5, -y - th); c.quadraticCurveTo(x + cw * 0.8, -y - th * 0.6, x + cw, -y - th * 0.7); c.lineTo(x + cw, -y)
                for (var k = 4; k >= 1; k--) c.quadraticCurveTo(x + cw * (k - 0.5) / 4, -y + th * (0.5 + 0.9 * ((look >> k) & 1)), x + cw * (k - 1) / 4, -y)
                c.closePath(); c.fill() }
            function lit(x, y, ww, wh, arch) {
                var on = rnd() < 0.72; c.fillStyle = "#3a2a33"; c.fillRect(x - 1.1, -y - wh - 1.1, ww + 2.2, wh + 2.2)
                var g = c.createLinearGradient(0, -y - wh, 0, -y); g.addColorStop(0, on ? "#ffe9a6" : "#39456f"); g.addColorStop(1, on ? "#ffb74d" : "#27305a"); c.fillStyle = g; c.fillRect(x, -y - wh, ww, wh)
                c.strokeStyle = "#3a2a33"; c.lineWidth = 0.8; c.beginPath(); c.moveTo(x + ww / 2, -y - wh); c.lineTo(x + ww / 2, -y); c.moveTo(x, -y - wh / 2); c.lineTo(x + ww, -y - wh / 2); c.stroke()
                c.fillStyle = snow; c.fillRect(x - 1.6, -y - 0.4, ww + 3.2, 1.6) }
            function stack(x, from, to, sw) { // a brick chimney with snow round its mouth
                box(x - sw, from, sw * 2, to - from, kind === 2 ? "#b06450" : "#b5503f", kind === 2 ? "#6d3a35" : "#8c3a30")
                c.strokeStyle = "rgba(70,20,16,.55)"; c.lineWidth = 0.7; c.beginPath()
                for (var y = from + 4, r = 0; y < to - 3; y += 5, r++) { c.moveTo(x - sw, -y); c.lineTo(x + sw, -y); var ox = r % 2 ? 0 : sw * 0.6; c.moveTo(x - ox, -y); c.lineTo(x - ox, -y - 5); c.moveTo(x + sw * 0.6 - ox * 0.2, -y); c.lineTo(x + sw * 0.6 - ox * 0.2, -y - 5) }
                c.stroke()
                if (kind === 2) { c.fillStyle = "#f3f6ff"; c.fillRect(x - sw, -to + 14, sw * 2, 5); c.fillStyle = "#d2333f"; c.fillRect(x - sw, -to + 19, sw * 2, 5) }
                c.fillStyle = "#2b1716"; c.fillRect(x - sw + 1, -to, sw * 2 - 2, 3.4)
                c.fillStyle = snow
                c.beginPath(); c.moveTo(x - sw - 2.4, -to + 4.4); c.quadraticCurveTo(x - sw - 3, -to - 1.4, x - sw + 1.6, -to - 0.6); c.lineTo(x - sw + 2, -to + 4.4); c.closePath(); c.fill()
                c.beginPath(); c.moveTo(x + sw + 2.4, -to + 4.4); c.quadraticCurveTo(x + sw + 3, -to - 1.4, x + sw - 1.6, -to - 0.6); c.lineTo(x + sw - 2, -to + 4.4); c.closePath(); c.fill()
                c.fillRect(x - sw - 2, -to + 3, sw * 2 + 4, 2.4) }
            // chimneys stand behind the front of the roof
            if (kind === 0 && top > 0) stack(cx, wall, top, 11)
            box(0, -4, w, wall + 4, walls[0], walls[1])
            if (kind === 0 || kind === 3) { // a pitched roof under snow
                c.fillStyle = shade; c.beginPath(); c.moveTo(-5, -wall + 3); c.lineTo(w / 2, -ridge - 1); c.lineTo(w + 5, -wall + 3); c.closePath(); c.fill()
                c.fillStyle = walls[0]; c.beginPath(); c.moveTo(5, -wall + 2); c.lineTo(w / 2, -ridge + 8); c.lineTo(w - 5, -wall + 2); c.closePath(); c.fill()
                c.strokeStyle = snow; c.lineWidth = 5; c.lineJoin = "round"; c.lineCap = "round"; c.beginPath(); c.moveTo(-4, -wall + 1); c.lineTo(w / 2, -ridge); c.lineTo(w + 4, -wall + 1); c.stroke()
                c.strokeStyle = "rgba(225,238,255,.85)"; c.lineWidth = 1.2; c.beginPath(); for (var i = 0; i < 9; i++) { var ix = 2 + i * (w - 4) / 8; c.moveTo(ix, -wall + 3); c.lineTo(ix, -wall + 6 + 4 * rnd()) } c.stroke()
            }
            if (kind === 1 || kind === 2) { c.fillStyle = walls[1]; c.fillRect(-2, -wall - 1, w + 4, 4.4) }
            // windows and a door
            var door = kind === 2 || kind === 3 ? 0 : 1, rows = Math.max(1, Math.floor((wall - 8) / 22)), cols = Math.max(2, Math.floor(w / 19)), step = w / cols
            for (var row = 0; row < rows; row++) for (var col = 0; col < cols; col++) {
                if (door && row === 0 && col === (look >> 6) % cols) {
                    c.fillStyle = "#3d2620"; c.fillRect(col * step + step / 2 - 5.5, -17, 11, 21); c.fillStyle = ["#2f7a58", "#b32c3a", "#2d5fa8"][look % 3]; c.fillRect(col * step + step / 2 - 4.5, -16, 9, 20)
                    c.strokeStyle = "#66c48a"; c.lineWidth = 1.8; c.beginPath(); c.arc(col * step + step / 2, -9.4, 2.6, 0, 7); c.stroke(); c.fillStyle = "#ff5d6c"; c.fillRect(col * step + step / 2 - 1, -7.6, 2, 2); continue }
                lit(col * step + step / 2 - 4, 7 + row * 22, 8, 10.5) }
            if (kind === 0 && ridge - wall > 22) { c.fillStyle = "#3a2a33"; c.beginPath(); c.arc(w / 2, -wall - (ridge - wall) * 0.28, 4.4, 0, 7); c.fill(); c.fillStyle = "#ffd884"; c.beginPath(); c.arc(w / 2, -wall - (ridge - wall) * 0.28, 3.3, 0, 7); c.fill() }
            // fairy lights along the eaves of every second house
            if (look & 256) { var lc = ["#ff6673", "#ffd35e", "#6fe0a8", "#7ad0ff"], n = Math.floor(w / 8); c.strokeStyle = "rgba(20,30,40,.7)"; c.lineWidth = 0.6; c.beginPath(); c.moveTo(0, -wall + 7)
                for (var q = 0; q < n; q++) c.quadraticCurveTo((q + 0.5) * w / n, -wall + 12, (q + 1) * w / n, -wall + 7); c.stroke()
                for (q = 0; q < n; q++) { c.fillStyle = lc[q % 4]; c.beginPath(); c.arc((q + 0.5) * w / n, -wall + 10.4, 1.5, 0, 7); c.fill() } }
            if (kind === 1 || kind === 2) { stack(cx, wall, top, 11); cap(-3, wall + 1, w + 6, 4.4) }
            if (kind === 3) { // the tower and its spire, as the rules have them: 15 px each way, the last 44 px narrow
                var sh = top - 44; box(cx - 15, -4, 30, sh + 4, "#a8b1cb", "#69728f"); c.fillStyle = "#565f80"; c.fillRect(cx - 16.4, -sh - 1, 32.8, 3)
                c.fillStyle = "#3f5a8f"; c.beginPath(); c.moveTo(cx - 15, -sh); c.lineTo(cx, -top); c.lineTo(cx + 15, -sh); c.closePath(); c.fill()
                c.fillStyle = snow; c.beginPath(); c.moveTo(cx, -top); c.lineTo(cx - 9, -top + 26); c.quadraticCurveTo(cx - 5, -top + 21, cx - 2, -top + 27); c.quadraticCurveTo(cx + 2, -top + 21, cx + 4, -top + 24); c.closePath(); c.fill()
                c.strokeStyle = "#ffe08a"; c.lineWidth = 1.5; c.beginPath(); c.moveTo(cx, -top - 9); c.lineTo(cx, -top); c.moveTo(cx - 3, -top - 6); c.lineTo(cx + 3, -top - 6); c.stroke()
                c.fillStyle = "#fff3cf"; c.beginPath(); c.arc(cx, -sh + 15, 7.6, 0, 7); c.fill(); c.strokeStyle = "#4a4030"; c.lineWidth = 1.2; c.stroke(); c.beginPath(); c.moveTo(cx, -sh + 15); c.lineTo(cx, -sh + 9.6); c.moveTo(cx, -sh + 15); c.lineTo(cx - 3, -sh + 13); c.stroke()
                for (yy = 30; yy < sh - 34; yy += 26) lit(cx - 4, yy, 8, 13) }
            c.fillStyle = "#e6ecff"; c.beginPath(); c.moveTo(-8, 5); c.quadraticCurveTo(w * 0.2, -5, w * 0.5, 1); c.quadraticCurveTo(w * 0.8, -5, w + 8, 5); c.closePath(); c.fill()
        }
        Connections { target: house; function onHChanged() { pic.requestPaint() } function onSChanged() { pic.requestPaint() } }
    }

    // a lit fire: a red glow in the mouth, and smoke
    Rectangle { visible: house.smoke; x: (house.cx - 9) * house.s; y: -(house.chim + 1) * house.s; width: 18 * house.s; height: 5 * house.s; radius: 2 * house.s
        color: Qt.rgba(1, 0.45 + 0.15 * Math.sin(house.t * 11), 0.12, 0.95) }
    Repeater {
        model: 4
        Rectangle {
            required property int index
            readonly property real p: (house.t * 0.55 + index / 4) % 1
            visible: house.smoke
            width: (9 + 20 * p) * house.s; height: width; radius: width / 2; color: "#dfe3ee"; opacity: 0.75 * (1 - p)
            x: (house.cx - 6 * p * p * 6) * house.s - width / 2; y: -(house.chim + 4 + 46 * p) * house.s - height / 2
        }
    }
    // an open chimney waits with a warm shine; one that has its present wears a star
    Rectangle { visible: house.hearth && !house.smoke && !house.served; x: (house.cx - 9) * house.s; y: -(house.chim + 0.5) * house.s; width: 18 * house.s; height: 3.4 * house.s; radius: 1.6 * house.s
        color: "#ffe28a"; opacity: 0.65 + 0.35 * Math.sin(house.t * 5) }
    Text { visible: house.served; text: "★"; color: "#ffe27a"; style: Text.Outline; styleColor: "#7a4d12"; font.pixelSize: Math.max(8, 20 * house.s); x: house.cx * house.s - width / 2; y: -(house.chim + 2) * house.s - height }
}
