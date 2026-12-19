// Basecamp Battleship — turn-based two-player battleship over Logos Delivery.
//
// The view is thin: it asks basecamp_battleship_core for `state` on a timer and draws it; it sends
// create / join / place / shoot / leave / setName. The creator is started automatically when a
// joiner arrives; shots are answered by the opponent's client automatically (salt+bit).

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: root
    width: 1120
    height: 760
    focus: true

    // ── colours
    readonly property color cBg: "#141416"
    readonly property color cSurface: "#1c1c20"
    readonly property color cRaised: "#26262c"
    readonly property color cText: "#ececf1"
    readonly property color cSub: "#a8a8b3"
    readonly property color cFaint: "#74747f"
    readonly property color cLine: "#2e2e36"
    readonly property color cAccent: "#ff7a3d"
    readonly property color cOk: "#5fbf7f"
    readonly property color cBad: "#ef6f6c"
    readonly property color cCell: "#141a28"
    readonly property color cCellLine: "#2a3550"

    // ── the five ship shapes (base orientation, rot 0)
    readonly property var shipBase: [
        [[0, 0], [0, 1], [0, 2], [0, 3], [1, 3]],   // Carrier: a long L (5)
        [[0, 0], [0, 1], [0, 2], [1, 1]],           // Battleship: a T (4)
        [[0, 0], [0, 1], [0, 2]],                   // Cruiser: straight (3)
        [[0, 0], [1, 0], [1, 1]],                   // Submarine: a corner (3)
        [[0, 0], [0, 1]]                           // Destroyer: domino (2)
    ]
    readonly property var shipNames: ["Carrier", "Battleship", "Cruiser", "Submarine", "Destroyer"]
    readonly property var shipLens: [5, 4, 3, 3, 2]
    readonly property var shipCols: ["#5fbf7f", "#5b8def", "#f7a84a", "#f2e14c", "#b06ff2"]

    // ── core bridge
    readonly property string coreName: "basecamp_battleship_core"
    function _deliver(cb, raw) {
        if (cb) { try { cb(raw === undefined || raw === null ? "" : raw) } catch (e) { console.log("bb view: " + e) } }
    }
    function callVia(method, args, cb) {
        if (typeof logos === "undefined" || logos === null || typeof logos.callModuleAsync !== "function") {
            Qt.callLater(function () { root._deliver(cb, "") }); return
        }
        try {
            logos.callModuleAsync(root.coreName, method, args || [], function (res) { root._deliver(cb, res) }, 30000)
        } catch (e) { Qt.callLater(function () { root._deliver(cb, "") }) }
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
    property var st: ({ open: false })
    property bool busy: false
    property bool polling: false
    property string note: ""
    property string joinCode: ""
    property string nameInput: ""
    property bool nameLoaded: false
    // placement (local until Deploy)
    property var placedShips: []
    property int selType: 0
    property int rot: 0
    property int hoverCell: -1
    // optimistic shot: the clicked cell is shown at once, before the core answers
    property int pendingCell: -1
    property real nowMs: Date.now()
    readonly property bool inRoom: !!(root.st && root.st.open)
    readonly property bool started: !!(root.st && root.st.started)
    readonly property string phase: root.st ? (root.st.phase || "") : ""

    Timer { interval: 250; repeat: true; running: true; onTriggered: root.nowMs = Date.now() }
    Timer { interval: 450; repeat: true; running: true; triggeredOnStart: true; onTriggered: root.refresh() }

    function refresh() {
        if (root.polling) return
        root.polling = true
        callVia("state", [], function (raw) {
            root.polling = false
            var v = root.parse(raw)
            if (!v || v.ok === false) return
            root.st = v
            if (!root.nameLoaded && v.name) { root.nameInput = v.name; root.nameLoaded = true }
        })
    }
    function act(method, args) {
        if (root.busy) return
        root.busy = true; root.note = ""
        callVia(method, args, function (raw) {
            root.busy = false
            root.pendingCell = -1
            enemyCanvas.requestPaint()
            var v = root.parse(raw)
            if (!v) { root.note = "the core did not answer."; return }
            if (v.ok === false) { root.note = v.error || "that did not work"; return }
            if (v.open !== undefined && v.pub !== undefined) {
                root.st = v
                if (v.phase === "place" && root.placedShips.length === 0) { root.selType = 0; root.rot = 0 }
            } else if (v.name !== undefined) { root.nameInput = v.name; root.nameLoaded = true; root.note = "Name saved." }
            root.refresh()
        })
    }

    function splitCode(code) {
        if (!code) return ""
        if (code.length === 8) return code.substring(0, 4) + "-" + code.substring(4)
        return code
    }
    function shortRoom(code) {
        if (!code) return ""
        if (code.length === 64) return code.substring(0, 10) + "…"
        return root.splitCode(code)
    }
    function playerName(i) {
        var ps = (root.st && root.st.players) || []
        for (var k = 0; k < ps.length; k++) if (k === i && ps[k].name) return ps[k].name
        return i === 0 ? "the creator" : "the opponent"
    }
    function activeIdx() {
        if (!root.st || !root.st.started) return -1
        if (root.st.over) return -1
        if (root.phase === "shoot") return root.st.you
        if (root.phase === "wait") return 1 - root.st.you
        return -1
    }
    function fleetStateText(i) {
        if (!root.st || !root.st.started) return ""
        var fc = root.st.fleetCommitted || [false, false]
        return fc[i] ? "fleet deployed" : "placing fleet…"
    }

    // ── ship shapes in JS (same rotation as the rules)
    function shapeAt(type, r) {
        var cells = root.shipBase[type].map(function (c) { return [c[0], c[1]] })
        var turns = ((r % 4) + 4) % 4
        for (var t = 0; t < turns; t++) {
            var H = 0
            for (var i = 0; i < cells.length; i++) H = Math.max(H, cells[i][0] + 1)
            for (var j = 0; j < cells.length; j++) {
                var rr = cells[j][0], cc = cells[j][1]
                cells[j] = [cc, H - 1 - rr]
            }
            var minR = 99, minC = 99
            for (var k = 0; k < cells.length; k++) { minR = Math.min(minR, cells[k][0]); minC = Math.min(minC, cells[k][1]) }
            for (var m = 0; m < cells.length; m++) { cells[m][0] -= minR; cells[m][1] -= minC }
        }
        return cells
    }
    function shipCellsOf(type, row, col, r) {
        var sh = root.shapeAt(type, r), out = []
        for (var i = 0; i < sh.length; i++) {
            var rr = row + sh[i][0], cc = col + sh[i][1]
            if (rr < 0 || rr >= 10 || cc < 0 || cc >= 10) return null
            out.push(rr * 10 + cc)
        }
        return out
    }
    function cellsOfShipList(list) {
        var out = []
        for (var i = 0; i < list.length; i++) {
            var cs = root.shipCellsOf(list[i].type, list[i].row, list[i].col, list[i].rot || 0)
            if (cs) out = out.concat(cs)
        }
        return out
    }
    function canPlace(type, row, col, r) {
        var cs = root.shipCellsOf(type, row, col, r)
        if (!cs) return false
        var used = root.cellsOfShipList(root.placedShips)
        for (var i = 0; i < cs.length; i++) if (used.indexOf(cs[i]) >= 0) return false
        for (var j = 0; j < root.placedShips.length; j++) if (root.placedShips[j].type === type) return false
        return true
    }
    function nextFreeType() {
        for (var t = 0; t < 5; t++) {
            var used = false
            for (var i = 0; i < root.placedShips.length; i++) if (root.placedShips[i].type === t) used = true
            if (!used) return t
        }
        return 0
    }
    function placeAt(row, col) {
        if (!root.canPlace(root.selType, row, col, root.rot)) { root.note = "That shape does not fit there."; return }
        var list = root.placedShips.slice()
        list.push({ type: root.selType, row: row, col: col, rot: root.rot })
        root.placedShips = list
        root.note = ""
        root.selType = root.nextFreeType()
        placeCanvas.requestPaint()
    }
    function randomise() {
        var list = []
        var rng = function (n) { return Math.floor(Math.random() * n) }
        for (var t = 0; t < 5; t++) {
            var placed = false
            for (var tries = 0; tries < 800 && !placed; tries++) {
                var r = rng(4), row = rng(10), col = rng(10)
                var cs = root.shipCellsOf(t, row, col, r)
                if (!cs) continue
                var used = root.cellsOfShipList(list)
                var clash = false
                for (var i = 0; i < cs.length; i++) if (used.indexOf(cs[i]) >= 0) clash = true
                if (!clash) { list.push({ type: t, row: row, col: col, rot: r }); placed = true }
            }
        }
        root.placedShips = list
        root.selType = root.nextFreeType()
        root.note = ""
        placeCanvas.requestPaint()
    }
    function clearPlacement() { root.placedShips = []; root.selType = 0; root.rot = 0; root.note = ""; placeCanvas.requestPaint() }
    function deploy() {
        if (root.placedShips.length !== 5) { root.note = "Place all five ships first."; return }
        root.act("place", [JSON.stringify(root.placedShips)])
    }
    function timeLeftMs() {
        if (!root.st || !root.st.open || !root.st.started) return 0
        var total = root.st.turnTimeoutMs || 120000
        return Math.max(0, (root.st.turnStartMs || 0) + total - root.nowMs)
    }
    function fmtTime(ms) {
        var s = Math.ceil(ms / 1000), m = Math.floor(s / 60); s = s % 60
        return m + ":" + (s < 10 ? "0" : "") + s
    }
    function statusText() {
        if (!root.st || !root.st.open) return ""
        if (root.st.over) {
            if (root.st.winner < 0) return "No winner"
            return root.st.winner === root.st.you ? "You win!" : (root.playerName(root.st.winner) + " wins")
        }
        if (!root.st.started) return ""
        if (root.phase === "place") return "Place your fleet"
        if (root.phase === "waiting_fleet") return "Waiting for the opponent to deploy their fleet…"
        if (root.phase === "shoot") return "Your turn — pick a cell to fire at"
        if (root.phase === "answer") return "Incoming shot…"
        return "Waiting for " + root.playerName(1 - root.st.you) + "…"
    }

    Rectangle { anchors.fill: parent; color: root.cBg }

    // ── header
    Rectangle {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 60
        color: root.cSurface
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: root.cLine }
        RowLayout {
            anchors.fill: parent; anchors.leftMargin: 24; anchors.rightMargin: 24; spacing: 12
            Label { text: "Basecamp Battleship"; color: root.cText; font.pixelSize: 22; font.bold: true }
            Label { text: "turn-based battleship · Logos Delivery"; color: root.cSub; font.pixelSize: 13 }
            Item { Layout.fillWidth: true }
            Rectangle {
                width: 10; height: 10; radius: 5
                color: root.st && root.st.status === "online" ? root.cOk : root.cAccent
            }
            Label {
                text: {
                    var s = root.st ? root.st.status || "" : ""
                    if (s === "online") return "Delivery online"
                    if (s === "idle" || s === "") return "no room"
                    return s
                }
                color: root.cSub; font.pixelSize: 12
            }
        }
    }

    // ── lobby
    Item {
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: parent.bottom }
        visible: !root.inRoom
        ColumnLayout {
            anchors.centerIn: parent
            width: 500
            spacing: 12
            Label { text: "Play a friend"; color: root.cText; font.pixelSize: 26; font.bold: true; textFormat: Text.PlainText }
            Label {
                text: "Hide your five ships on a 10×10 grid, then fire at your opponent's. One player creates a room and shares the code; the other joins — the game starts as soon as they do. Everything travels over Logos Delivery, so a game can take minutes or days."
                color: root.cSub; font.pixelSize: 13; wrapMode: Text.WordWrap; Layout.fillWidth: true
            }
            Rectangle { height: 1; Layout.fillWidth: true; color: root.cLine; Layout.topMargin: 4 }
            RowLayout {
                spacing: 10
                Label { text: "Your name"; color: root.cSub; font.pixelSize: 13; Layout.preferredWidth: 90 }
                StyledField {
                    Layout.fillWidth: true; text: root.nameInput; maximumLength: 24
                    placeholderText: "a nickname"; onTextEdited: root.nameInput = text
                }
                StyledButton {
                    text: "Save"; enabled: root.nameInput.trim() !== "" && !root.busy
                    onClicked: root.act("setName", [root.nameInput.trim()])
                }
            }
            Rectangle { height: 1; Layout.fillWidth: true; color: root.cLine; Layout.topMargin: 4 }
            StyledButton {
                primary: true; text: "Create a room"; enabled: !root.busy
                Layout.preferredHeight: 44; Layout.fillWidth: true
                onClicked: root.act("create", [])
            }
            RowLayout {
                spacing: 10
                StyledField {
                    id: codeField
                    Layout.fillWidth: true; text: root.joinCode; maximumLength: 64
                    placeholderText: "ROOM ID (64 HEX)"; font.pixelSize: 13
                    onTextEdited: { root.joinCode = text.toUpperCase().replace(/[^0-9A-F]/g, ""); text = root.joinCode }
                }
                StyledButton {
                    text: "Join room"; enabled: root.joinCode.length === 64 && !root.busy
                    Layout.preferredHeight: 44; onClicked: root.act("join", [root.joinCode])
                }
            }
            ColumnLayout {
                visible: ((root.st && root.st.tables) || []).length > 0
                Layout.fillWidth: true; spacing: 6
                Rectangle { height: 1; Layout.fillWidth: true; color: root.cLine; Layout.topMargin: 4 }
                Label { text: "OPEN TABLES"; color: root.cFaint; font.pixelSize: 11; font.letterSpacing: 1 }
                Repeater {
                    model: (root.st && root.st.tables) || []
                    delegate: Rectangle {
                        Layout.fillWidth: true; height: 42; radius: 10
                        color: root.cSurface; border.color: root.cLine; border.width: 1
                        RowLayout {
                            anchors.fill: parent; anchors.leftMargin: 14; anchors.rightMargin: 8; spacing: 8
                            Label { text: (modelData.name || "player") + "  ·  " + root.shortRoom(modelData.room); color: root.cText; font.pixelSize: 13; Layout.fillWidth: true; textFormat: Text.PlainText; elide: Text.ElideRight }
                            StyledButton { text: "Join"; enabled: !root.busy; implicitHeight: 30; onClicked: root.act("join", [modelData.room]) }
                        }
                    }
                }
            }
            Label { visible: root.note !== ""; text: root.note; color: root.cAccent; font.pixelSize: 13; wrapMode: Text.WordWrap; Layout.fillWidth: true }
            Label { visible: !!(root.st && root.st.pub); text: root.st && root.st.pub ? ("your key: " + root.st.pub.substring(0, 16) + "…") : ""; color: root.cFaint; font.pixelSize: 11 }
        }
    }

    // ── waiting room (room open, not started)
    Item {
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: parent.bottom }
        visible: root.inRoom && !root.started
        ColumnLayout {
            anchors.centerIn: parent
            spacing: 12
            Label {
                text: root.st && root.st.you === 0 ? "Waiting for an opponent"
                      : root.st && root.st.you === 1 ? "Waiting for " + (root.st.creatorName || "the creator") + " to start the game…"
                      : "Waiting for the match to start…"
                color: root.cText; font.pixelSize: 22; font.bold: true; Layout.alignment: Qt.AlignHCenter
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                Layout.maximumWidth: 560
            }
            Label {
                text: root.st && root.st.you === 0
                    ? "Share this room code — they type it into Join room. The game starts as soon as they join:"
                    : "The game starts as soon as the creator's client sees the join…"
                color: root.cSub; font.pixelSize: 13
            }
            Label {
                property string roomCode: root.st ? (root.st.room || "") : ""
                text: root.splitCode(roomCode)
                color: root.cAccent; font.bold: true; Layout.alignment: Qt.AlignHCenter
                font.pixelSize: roomCode.length === 64 ? 12 : 44
                font.letterSpacing: roomCode.length === 64 ? 1 : 4
                font.family: roomCode.length === 64 ? "monospace" : ""
                wrapMode: Text.WrapAnywhere
                Layout.maximumWidth: 620
            }
            StyledButton { text: "Leave room"; enabled: !root.busy; Layout.alignment: Qt.AlignHCenter; Layout.preferredWidth: 160; onClicked: root.act("leave", []) }
        }
    }

    // ── game area (started)
    Item {
        anchors { left: parent.left; right: parent.right; top: header.bottom; bottom: parent.bottom }
        visible: root.inRoom && root.started

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 14
            spacing: 10

            // players + room, centred
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 14
                Repeater {
                    model: (root.st && root.st.players) || []
                    delegate: Rectangle {
                        width: 250; height: 62; radius: 12
                        property bool active: index === root.activeIdx()
                        color: active ? root.cRaised : root.cSurface
                        border.color: active ? root.cAccent : root.cLine
                        border.width: active ? 2 : 1
                        ColumnLayout {
                            anchors.fill: parent; anchors.leftMargin: 14; anchors.rightMargin: 14; anchors.topMargin: 8; spacing: 2
                            RowLayout {
                                spacing: 8
                                Rectangle { width: 14; height: 14; radius: 7; color: index === 0 ? "#5fbf7f" : "#5b8def" }
                                Label { text: (modelData.name || ("player " + (index + 1))) + (modelData.you ? "  (you)" : ""); color: root.cText; font.pixelSize: 14; font.bold: !!modelData.you; textFormat: Text.PlainText; elide: Text.ElideRight; Layout.maximumWidth: 150 }
                                Item { Layout.fillWidth: true }
                                Label { visible: parent.parent.parent.active; text: "TO MOVE"; color: root.cAccent; font.pixelSize: 10; font.bold: true; font.letterSpacing: 1 }
                            }
                            Label { text: root.fleetStateText(index); color: root.fleetStateText(index) === "fleet deployed" ? root.cOk : root.cSub; font.pixelSize: 11 }
                        }
                    }
                }
                Rectangle {
                    width: 130; height: 62; radius: 12; color: root.cSurface; border.color: root.cLine; border.width: 1
                    ColumnLayout {
                        anchors.centerIn: parent; spacing: 0
                        Label { text: "ROOM"; color: root.cFaint; font.pixelSize: 10; font.letterSpacing: 1; Layout.alignment: Qt.AlignHCenter }
                        Label { text: root.shortRoom(root.st ? root.st.room : ""); color: root.cText; font.pixelSize: 18; font.bold: true; font.letterSpacing: 1; Layout.alignment: Qt.AlignHCenter }
                    }
                }
            }

            // status + timer
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 14
                Label {
                    id: statusLabel
                    text: root.statusText()
                    color: root.st && root.st.over ? (root.st.winner === root.st.you ? root.cOk : root.cBad) : root.cText
                    font.pixelSize: root.st && root.st.over ? 22 : 16
                    font.bold: !!(root.st && root.st.over)
                    textFormat: Text.PlainText
                }
                Label {
                    visible: root.phase === "shoot" || root.phase === "wait"
                    text: root.timeLeftMs() <= 0 ? "time's up — " + (root.phase === "shoot" ? "the round fails" : "waiting for them")
                          : root.fmtTime(root.timeLeftMs())
                    color: root.timeLeftMs() <= 15000 ? root.cBad : root.cSub
                    font.pixelSize: 15; font.bold: root.timeLeftMs() <= 15000
                                        font.family: "monospace"
                }
            }

            // ── placement
            RowLayout {
                visible: root.phase === "place"
                Layout.fillWidth: true; Layout.fillHeight: true
                spacing: 26
                Item { Layout.fillWidth: true }
                Item {
                    width: 380; height: 380
                    Canvas {
                        id: placeCanvas
                        anchors.fill: parent
                        property var ships: root.placedShips
                        property int hover: root.hoverCell
                        onShipsChanged: requestPaint()
                        onHoverChanged: requestPaint()
                        onPaint: {
                            var ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            var cell = width / 10
                            var shipOf = {}
                            for (var i = 0; i < root.placedShips.length; i++) {
                                var sp = root.placedShips[i]
                                var cs = root.shipCellsOf(sp.type, sp.row, sp.col, sp.rot || 0) || []
                                for (var k = 0; k < cs.length; k++) shipOf[cs[k]] = sp.type
                            }
                            for (var r = 0; r < 10; r++) for (var c = 0; c < 10; c++) {
                                var x = c * cell, y = r * cell, idx = r * 10 + c
                                ctx.fillStyle = root.cCell
                                ctx.fillRect(x + 1, y + 1, cell - 2, cell - 2)
                                if (idx in shipOf) {
                                    ctx.fillStyle = root.shipCols[shipOf[idx]]
                                    ctx.fillRect(x + 3, y + 3, cell - 6, cell - 6)
                                }
                                ctx.strokeStyle = root.cCellLine; ctx.lineWidth = 1
                                ctx.strokeRect(x + 1, y + 1, cell - 2, cell - 2)
                            }
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        onPositionChanged: function (mouse) { root.hoverCell = Math.floor(mouse.y / (height / 10)) * 10 + Math.floor(mouse.x / (width / 10)) }
                        onExited: root.hoverCell = -1
                        onClicked: function (mouse) {
                            if (root.busy) return
                            var cell = width / 10
                            root.placeAt(Math.floor(mouse.y / cell), Math.floor(mouse.x / cell))
                        }
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 300
                    spacing: 8
                    Label {
                        text: {
                            var fc = (root.st && root.st.fleetCommitted) || [false, false]
                            var opp = 1 - (root.st ? root.st.you : 0)
                            return fc[opp] ? ("✔ " + root.playerName(opp) + " has deployed their fleet — place yours!") : (root.playerName(opp) + " is still placing their fleet")
                        }
                        color: ((root.st && root.st.fleetCommitted && root.st.fleetCommitted[1 - root.st.you]) ? root.cAccent : root.cSub)
                        font.pixelSize: 13; wrapMode: Text.WordWrap; Layout.fillWidth: true; textFormat: Text.PlainText
                    }
                    Label { text: "YOUR SHIPS"; color: root.cFaint; font.pixelSize: 11; font.letterSpacing: 1 }
                    Repeater {
                        model: 5
                        delegate: Rectangle {
                            Layout.fillWidth: true; height: 44; radius: 10
                            property bool used: {
                                for (var i = 0; i < root.placedShips.length; i++) if (root.placedShips[i].type === index) return true
                                return false
                            }
                            color: (!used && root.selType === index) ? root.cRaised : root.cSurface
                            border.color: (!used && root.selType === index) ? root.cAccent : root.cLine
                            border.width: 1
                            RowLayout {
                                anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10; spacing: 8
                                Canvas {
                                    width: 52; height: 30
                                    onPaint: {
                                        var ctx = getContext("2d")
                                        ctx.clearRect(0, 0, width, height)
                                        var sh = root.shapeAt(index, 0)
                                        var maxR = 1, maxC = 1
                                        for (var i = 0; i < sh.length; i++) { maxR = Math.max(maxR, sh[i][0] + 1); maxC = Math.max(maxC, sh[i][1] + 1) }
                                        var u = Math.min((width - 4) / maxC, (height - 4) / maxR)
                                        var ox = 2, oy = (height - u * maxR) / 2
                                        ctx.fillStyle = root.shipCols[index]
                                        for (var k = 0; k < sh.length; k++) ctx.fillRect(ox + sh[k][1] * u + 1, oy + sh[k][0] * u + 1, u - 2, u - 2)
                                    }
                                    Component.onCompleted: requestPaint()
                                }
                                Label { text: root.shipNames[index] + " (" + root.shipLens[index] + ")"; color: used ? root.cFaint : root.cText; font.pixelSize: 13; Layout.fillWidth: true }
                                Label { visible: used; text: "placed"; color: root.cOk; font.pixelSize: 10 }
                            }
                            MouseArea { anchors.fill: parent; onClicked: if (!used) root.selType = index }
                        }
                    }
                    RowLayout {
                        spacing: 8
                        StyledButton { text: "Rotate (" + root.rot + "×)"; onClicked: root.rot = (root.rot + 1) % 4; Layout.fillWidth: true }
                        Label { text: root.rot === 0 ? "0°" : root.rot === 1 ? "90°" : root.rot === 2 ? "180°" : "270°"; color: root.cSub; font.pixelSize: 12 }
                    }
                    RowLayout {
                        spacing: 8
                        StyledButton { text: "Randomise"; onClicked: root.randomise(); Layout.fillWidth: true }
                        StyledButton { text: "Clear"; onClicked: root.clearPlacement(); Layout.fillWidth: true }
                    }
                    StyledButton {
                        primary: true; text: "Deploy fleet"
                        enabled: root.placedShips.length === 5 && !root.busy
                        Layout.fillWidth: true; Layout.preferredHeight: 42
                        onClicked: root.deploy()
                    }
                    Label { visible: root.note !== ""; text: root.note; color: root.cAccent; font.pixelSize: 12; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                }
                Item { Layout.fillWidth: true }
            }

            // ── play: the two grids, centred
            RowLayout {
                visible: root.phase !== "place"
                Layout.alignment: Qt.AlignHCenter
                spacing: 22
                ColumnLayout {
                    spacing: 4
                    Label { text: "YOUR FLEET"; color: root.cFaint; font.pixelSize: 11; font.letterSpacing: 1; Layout.alignment: Qt.AlignHCenter }
                    Canvas {
                        id: myCanvas
                        width: 360; height: 360
                        property string key: JSON.stringify([root.st && root.st.myShips, root.st && root.st.incoming]) || ""
                        onKeyChanged: requestPaint()
                        onPaint: {
                            var ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            var cell = width / 10
                            var ships = (root.st && root.st.myShips) || []
                            var shipOf = {}
                            for (var i = 0; i < ships.length; i++) {
                                var cs = root.shipCellsOf(ships[i].type, ships[i].row, ships[i].col, ships[i].rot || 0) || []
                                for (var k = 0; k < cs.length; k++) shipOf[cs[k]] = ships[i].type
                            }
                            var inc = (root.st && root.st.incoming) || []
                            var hit = {}, miss = {}
                            for (var j = 0; j < inc.length; j++) {
                                if (inc[j].hit === 1 || inc[j].hit === true) hit[inc[j].cell] = true
                                else miss[inc[j].cell] = true
                            }
                            for (var r = 0; r < 10; r++) for (var c = 0; c < 10; c++) {
                                var x = c * cell, y = r * cell, idx = r * 10 + c
                                ctx.fillStyle = root.cCell
                                ctx.fillRect(x + 1, y + 1, cell - 2, cell - 2)
                                if (idx in shipOf) {
                                    ctx.fillStyle = root.shipCols[shipOf[idx]]
                                    ctx.fillRect(x + 3, y + 3, cell - 6, cell - 6)
                                }
                                if (idx in hit) {
                                    ctx.strokeStyle = root.cBad; ctx.lineWidth = 3
                                    ctx.beginPath(); ctx.moveTo(x + 8, y + 8); ctx.lineTo(x + cell - 8, y + cell - 8); ctx.stroke()
                                    ctx.beginPath(); ctx.moveTo(x + cell - 8, y + 8); ctx.lineTo(x + 8, y + cell - 8); ctx.stroke()
                                } else if (idx in miss) {
                                    ctx.fillStyle = "rgba(255,255,255,0.45)"
                                    ctx.beginPath(); ctx.arc(x + cell / 2, y + cell / 2, 3, 0, 2 * Math.PI); ctx.fill()
                                }
                                ctx.strokeStyle = root.cCellLine; ctx.lineWidth = 1
                                ctx.strokeRect(x + 1, y + 1, cell - 2, cell - 2)
                            }
                        }
                    }
                }
                ColumnLayout {
                    spacing: 4
                    Label { text: root.phase === "over" ? "ENEMY WATERS — REVEALED" : "ENEMY WATERS"; color: root.cFaint; font.pixelSize: 11; font.letterSpacing: 1; Layout.alignment: Qt.AlignHCenter }
                    Item {
                        width: 360; height: 360
                        Canvas {
                            id: enemyCanvas
                            anchors.fill: parent
                            property string key: JSON.stringify([root.st && root.st.outgoing, root.st && root.st.enemyShips, root.st && root.st.over, root.pendingCell]) || ""
                            onKeyChanged: requestPaint()
                            onPaint: {
                                var ctx = getContext("2d")
                                ctx.clearRect(0, 0, width, height)
                                var cell = width / 10
                                var out = (root.st && root.st.outgoing) || []
                                var hit = {}, miss = {}, sent = {}
                                for (var j = 0; j < out.length; j++) {
                                    if (out[j].hit === 1 || out[j].hit === true) hit[out[j].cell] = true
                                    else if (out[j].hit === 0 || out[j].hit === false) miss[out[j].cell] = true
                                    else sent[out[j].cell] = true
                                }
                                var es = (root.st && root.st.over && root.st.enemyShips) || []
                                var shipOf = {}
                                for (var i = 0; i < es.length; i++) {
                                    var cs = root.shipCellsOf(es[i].type, es[i].row, es[i].col, es[i].rot || 0) || []
                                    for (var k = 0; k < cs.length; k++) shipOf[cs[k]] = es[i].type
                                }
                                for (var r = 0; r < 10; r++) for (var c = 0; c < 10; c++) {
                                    var x = c * cell, y = r * cell, idx = r * 10 + c
                                    ctx.fillStyle = root.cCell
                                    ctx.fillRect(x + 1, y + 1, cell - 2, cell - 2)
                                    if (idx in shipOf) {
                                        ctx.fillStyle = "rgba(176,111,242,0.40)"
                                        ctx.fillRect(x + 3, y + 3, cell - 6, cell - 6)
                                    }
                                    if (idx in hit) {
                                        ctx.strokeStyle = root.cBad; ctx.lineWidth = 3
                                        ctx.beginPath(); ctx.moveTo(x + 8, y + 8); ctx.lineTo(x + cell - 8, y + cell - 8); ctx.stroke()
                                        ctx.beginPath(); ctx.moveTo(x + cell - 8, y + 8); ctx.lineTo(x + 8, y + cell - 8); ctx.stroke()
                                    } else if (idx in miss) {
                                        ctx.fillStyle = "rgba(255,255,255,0.45)"
                                        ctx.beginPath(); ctx.arc(x + cell / 2, y + cell / 2, 3, 0, 2 * Math.PI); ctx.fill()
                                    } else if (idx in sent) {
                                        // sent, waiting for the opponent's answer: a green dot
                                        ctx.strokeStyle = root.cOk; ctx.lineWidth = 2
                                        ctx.beginPath(); ctx.arc(x + cell / 2, y + cell / 2, 6, 0, 2 * Math.PI); ctx.stroke()
                                    } else if (idx === root.pendingCell) {
                                        // clicked, not yet confirmed sent: a grey dot at once
                                        ctx.fillStyle = "rgba(200,200,210,0.8)"
                                        ctx.beginPath(); ctx.arc(x + cell / 2, y + cell / 2, 6, 0, 2 * Math.PI); ctx.fill()
                                    }
                                    ctx.strokeStyle = root.cCellLine; ctx.lineWidth = 1
                                    ctx.strokeRect(x + 1, y + 1, cell - 2, cell - 2)
                                }
                            }
                        }
                        MouseArea {
                            anchors.fill: parent
                            enabled: root.phase === "shoot" && !root.busy && root.pendingCell < 0
                            onClicked: function (mouse) {
                                if (root.phase !== "shoot" || root.busy || root.pendingCell >= 0) return
                                var cell = width / 10
                                var col = Math.floor(mouse.x / cell), row = Math.floor(mouse.y / cell)
                                if (col < 0 || col > 9 || row < 0 || row > 9) return
                                root.pendingCell = row * 10 + col
                                enemyCanvas.requestPaint()
                                root.act("shoot", ["" + (row * 10 + col)])
                            }
                        }
                    }
                }
            }

            Label { visible: root.note !== ""; text: root.note; color: root.cAccent; font.pixelSize: 12; Layout.alignment: Qt.AlignHCenter; wrapMode: Text.WordWrap }

            Item { Layout.fillHeight: true }
            StyledButton {
                Layout.alignment: Qt.AlignHCenter
                text: root.phase === "over" ? "Leave room" : "Resign"; enabled: !root.busy; Layout.preferredWidth: 160
                onClicked: root.act("leave", [])
            }
        }
    }
}
