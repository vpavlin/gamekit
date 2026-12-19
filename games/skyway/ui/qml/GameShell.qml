// gamekit's view shell (vendored into each game's ui/qml by sdk/vendor.sh: don't edit the copy).
// Everything a gamekit game's view has in common, so a game draws only its own picture:
//  - the start screen (icon, title, blurb, Play / Practice), the end screen (the check, the claim);
//  - the frame loop: about 30 frames a second while playing, at most two calls in flight, every
//    core call logos.callModuleAsync (never a blocking call in a view);
//  - P pause, Esc give up (a second Esc confirms), Enter start (not while a win waits to be claimed); the game's own keys go to keyFn;
//  - the side panel: the game's lines (panel), proofs of work, how big the claim has grown;
//  - the leaderboard (games with scores): the board, the player's name, Post score after a win;
//  - after a checked win: Claim RLN membership (claim / claimStatus).
//
// The game gives:
//   coreName, title, blurb, help                     what it is
//   inputFn()          -> the input object sent with each frame (the core's input() reads it)
//   prepareFn(info, done, fail)   after newGame: fetch what the picture needs once (a maze, a
//                      level), then call done() (or fail("why"))
//   keyFn(event, down) -> true if the game used the key
//   whyText(frame)     -> the end screen's line for a game that wasn't won (default: frame.why)
//   wonText(frame)     -> how a win is said ("You won in 93 s")
//   content            its picture (children laid out in the stage area, left of the panel)
//   panel              extra side-panel items
// and reads: info (newGame's reply), fr (the last frame), screen, paused, frameNo, frame(f) signal.

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Logos.Theme
import Logos.Controls

Item {
    id: shell
    focus: true

    property string coreName: ""
    property string title: ""
    property string blurb: ""
    property string help: ""
    property url icon: Qt.resolvedUrl("../icon.png")
    property string unitName: "chunks"      // what the proofs of work are for, in the game's words
    property var inputFn: function () { return ({}) }
    property var prepareFn: function (info, done, fail) { done() }
    property var keyFn: function (event, down) { return false }
    property var whyText: function (f) { return f.why === "time is up" ? "Time is up." : f.why }
    property var wonText: function (f) { return "You won in " + f.seconds + " s" }
    property real panelWidth: 300
    default property alias content: stage.data
    property alias panel: panelSlot.data
    readonly property alias stage: stage

    function tok(v, fb) { return (v === undefined || v === null) ? fb : v }
    readonly property var pal: (typeof Theme !== "undefined" && Theme.palette) ? Theme.palette : ({})
    readonly property color cBg: tok(pal.background, "#121614")
    readonly property color cText: tok(pal.text, "#e8efe9")
    readonly property color cSub: tok(pal.textSecondary, "#a5b3a8")
    readonly property color cFaint: tok(pal.textTertiary, "#6f7d72")
    readonly property color cOk: tok(pal.success, "#5fbf7f")
    readonly property color cBad: tok(pal.error, "#ef6f6c")
    readonly property color cWarn: tok(pal.warning, "#e8b04a")

    // ── state
    property string screen: "start"      // start | starting | play | over
    property string message: ""
    property var info: null
    property var fr: null
    property bool paused: false
    property bool confirmQuit: false   // Esc was pressed once: the game is paused, asking whether to give up
    readonly property bool claimable: !!(shell.info && shell.info.claimable)
    readonly property bool claimBusy: shell.claimSt.state === "asking" || shell.claimSt.state === "pending"
    // A checked, claimable win whose membership isn't claimed yet: Enter must not throw it away.
    readonly property bool claimWaiting: shell.checkedWin && shell.claimable && (!shell.claimSt.state || shell.claimSt.state === "failed")
    property int frameNo: 0
    property int inFlight: 0
    property int seq: 0
    property int drawn: 0
    readonly property bool activeNow: Qt.application.state === Qt.ApplicationActive && shell.visible
    readonly property var proofs: shell.fr && shell.fr.proofs ? shell.fr.proofs : ({})
    readonly property var check: shell.fr && shell.fr.check ? shell.fr.check : ({})
    readonly property bool checkedWin: !!(shell.fr && shell.fr.won && shell.check.state === "done" && shell.check.result && shell.check.result.ok)
    signal frame(var f)
    signal started()

    // ── the leaderboard (games with scores): read every few seconds while it's on screen
    property var board: null             // leaderboard()
    property string posted: ""           // what happened to this game's score: "", "posting", "posted", or why not
    property string nickEdit: ""         // the name as typed
    property string savedNick: ""        // the name the core has (it signs this one into a post)
    property bool nickLoaded: false
    property string postedNick: ""       // the name this game's score was posted under
    readonly property bool hasBoard: !!(shell.board && shell.board.status && shell.board.status !== "none")
    function fmtScore(v) {
        if (!shell.board) return String(v)
        if (shell.board.unit === "ticks") return (v / (shell.info && shell.info.tickHz ? shell.info.tickHz : 30)).toFixed(1) + " s"
        return v + " " + shell.board.unit
    }
    function refreshBoard() {
        call("leaderboard", [], function (raw) {
            const b = shell.parse(raw)
            if (!b || !b.ok) return
            shell.board = b
            // Once: a name the player has since emptied must not come back.
            if (!shell.nickLoaded && b.nickname !== undefined) {
                shell.nickLoaded = true; shell.savedNick = b.nickname
                if (shell.nickEdit === "") shell.nickEdit = b.nickname
            }
        })
    }
    function postScore() {
        if (!shell.info) return
        const gameId = shell.info.gameId
        shell.posted = "posting"
        // The name first: what is typed is what gets posted, Save pressed or not. The same game posted
        // again under another name renames it on every board.
        shell.saveNick(function () {
            call("postScore", [gameId], function (raw) {
                if (!shell.info || shell.info.gameId !== gameId) return
                const r = shell.parse(raw)
                if (r && r.ok) shell.postedNick = r.name || ""
                shell.posted = r && r.ok ? "posted" : ((r && r.error) || "no answer")
                shell.refreshBoard()
            })
        })
    }
    // ── claiming an RLN membership with a win
    property var claimSt: ({ state: "" })
    function claimMembership() {
        if (!shell.info) return
        shell.claimSt = { state: "asking" }
        call("claim", [shell.info.gameId], function (raw) {
            const r = shell.parse(raw)
            shell.claimSt = r && r.ok ? r : { state: "failed", message: (r && r.error) || "no answer" }
        })
    }
    Timer {
        interval: 3000; repeat: true
        running: shell.activeNow && !!shell.info && (shell.claimSt.state === "asking" || shell.claimSt.state === "pending")
        onTriggered: shell.call("claimStatus", [shell.info.gameId], function (raw) {
            const r = shell.parse(raw)
            if (r && r.ok && r.state) shell.claimSt = r
        })
    }
    function saveNick(then) {
        const typed = shell.nickEdit
        call("setNickname", [typed], function (raw) {
            const r = shell.parse(raw)
            if (r && r.ok) {
                shell.nickLoaded = true; shell.savedNick = r.name
                if (shell.nickEdit === typed) shell.nickEdit = r.name   // not while the player types on
            }
            if (then) then(); else shell.refreshBoard()
        })
    }
    // The player's name. Enter and Esc stay in the field: neither may start or end a game.
    component NameField: TextField {
        id: nameField
        signal entered()
        Layout.fillWidth: true
        text: shell.nickEdit
        maximumLength: 24
        placeholderText: "anonymous"
        placeholderTextColor: shell.cFaint
        color: shell.cText
        font.pixelSize: 12
        background: Rectangle { color: "#1a201c"; border.color: nameField.activeFocus ? shell.cFaint : "#2a332d"; radius: 4 }
        onTextEdited: shell.nickEdit = text
        Keys.onReturnPressed: function (e) { e.accepted = true; nameField.entered() }
        Keys.onEnterPressed: function (e) { e.accepted = true; nameField.entered() }
        Keys.onEscapePressed: function (e) { e.accepted = true; shell.forceActiveFocus() }
        // Typing breaks the binding above: follow the name when it changes elsewhere.
        Connections { target: shell; function onNickEditChanged() { if (nameField.text !== shell.nickEdit) nameField.text = shell.nickEdit } }
    }
    Timer {
        interval: shell.screen === "play" ? 15000 : 4000; repeat: true; triggeredOnStart: true
        running: shell.activeNow && shell.coreName !== ""
        onTriggered: shell.refreshBoard()
    }

    // The board: rank, name, score; this player's games marked.
    component BoardList: ColumnLayout {
        property int rows: 10
        spacing: 3
        // Delivery's light, next to the title; below it what is wrong and what to do, when something is.
        readonly property var net: shell.board && shell.board.net && shell.board.net.light ? shell.board.net : null
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Rectangle {
                visible: parent.parent.net !== null
                implicitWidth: 8; implicitHeight: 8; radius: 4
                color: !visible || parent.parent.net.light === "green" ? "#39d98a" : parent.parent.net.light === "red" ? "#ff5050" : "#ffa030"
            }
            Text {
                text: "Leaderboard" + (shell.board && shell.board.status !== "online" && (String(shell.board.status).indexOf("error") === 0 || !shell.board.net) ? "  (" + (shell.board.status || "") + ")" : "")
                color: shell.cText; font.pixelSize: 14; font.bold: true; wrapMode: Text.Wrap; Layout.fillWidth: true
            }
        }
        Text {
            visible: !!(parent.net && parent.net.light !== "green")
            text: visible ? "Delivery: " + parent.net.text + (parent.net.fix ? ". " + parent.net.fix.replace("press Reconnect", "press Reconnect in the Arcade") : "") : ""
            textFormat: Text.PlainText
            color: shell.cFaint; font.pixelSize: 11; wrapMode: Text.Wrap; Layout.fillWidth: true
        }
        Text {
            visible: !!(shell.board && shell.board.entries && shell.board.entries.length === 0)
            text: shell.board && shell.board.status === "online" ? "No scores yet: be the first." : "Scores arrive over Logos Delivery once it's up."
            color: shell.cFaint; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true
        }
        Repeater {
            model: shell.board && shell.board.entries ? Math.min(rows, shell.board.entries.length) : 0
            delegate: RowLayout {
                required property int index
                readonly property var e: shell.board.entries[index]
                Layout.fillWidth: true
                spacing: 8
                Text { text: "#" + e.rank; color: shell.cFaint; font.pixelSize: 12; Layout.preferredWidth: 30 }
                Text { text: (e.name || "anonymous") + (e.mine ? "  (you)" : ""); textFormat: Text.PlainText; elide: Text.ElideRight; color: e.mine ? shell.cOk : shell.cSub; font.pixelSize: 12; Layout.fillWidth: true }
                Text { text: shell.fmtScore(e.score); color: shell.cText; font.pixelSize: 12 }
            }
        }
        Text {
            visible: !!(shell.board && shell.board.myBest && shell.board.myBest.rank > rows)
            text: shell.board && shell.board.myBest ? "Your best: #" + shell.board.myBest.rank + ", " + shell.fmtScore(shell.board.myBest.score) : ""
            color: shell.cOk; font.pixelSize: 12
        }
    }

    // ── core bridge
    function call(method, args, cb) {
        if (typeof logos === "undefined" || logos === null || typeof logos.callModuleAsync !== "function") { if (cb) Qt.callLater(function () { cb("") }); return }
        try { logos.callModuleAsync(shell.coreName, method, args || [], function (res) { if (cb) { try { cb(res) } catch (e) { console.warn(shell.coreName + " view: " + e) } } }, 30000) }
        catch (e) { if (cb) Qt.callLater(function () { cb("") }) }
    }
    function parse(raw) {
        var v = raw
        for (var i = 0; i < 3 && typeof v === "string"; i++) {
            var s = v.trim(); if (s === "") return null
            try { v = JSON.parse(s) } catch (e) { return null }
        }
        return (v && typeof v === "object") ? v : null
    }

    function start(practice) {
        shell.forceActiveFocus()
        shell.screen = "starting"; shell.message = ""; shell.fr = null; shell.paused = false; shell.confirmQuit = false; shell.posted = ""; shell.postedNick = ""; shell.claimSt = { state: "" }
        if (shell.nickEdit !== shell.savedNick) shell.saveNick()   // typed, Save not pressed
        call("newGame", [practice ? "{\"practice\":true}" : "{}"], function (raw) {
            const r = shell.parse(raw)
            if (!r || !r.ok) { shell.screen = "start"; shell.message = (r && r.error) || (shell.coreName + " did not answer."); return }
            shell.info = r
            shell.prepareFn(r, function () {
                shell.screen = "play"
                shell.started()
                shell.forceActiveFocus()
            }, function (why) { shell.screen = "start"; shell.message = why })
        })
    }
    function giveUp() {
        // A game that is over (a win waiting for its check) is not given up: that would throw the win away.
        if (!shell.info || shell.screen !== "play" || (shell.fr && shell.fr.over)) return
        call("abandon", [shell.info.gameId], null)
        shell.screen = "over"; shell.message = "You gave up."
    }
    function tick() {
        if (!shell.info || shell.inFlight >= 2) return
        const n = ++shell.seq
        shell.inFlight++
        call("frame", [shell.info.gameId, JSON.stringify(shell.inputFn())], function (raw) {
            shell.inFlight--
            const f = shell.parse(raw)
            if (!f || !f.ok || n < shell.drawn) return
            shell.drawn = n
            shell.frameNo++
            shell.fr = f
            shell.frame(f)
            if (f.over && (!f.won || (f.check && f.check.state === "done"))) {
                shell.screen = "over"
                shell.message = f.won ? "" : shell.whyText(f)
            }
        })
    }
    Timer {
        interval: 33; repeat: true
        running: (shell.screen === "play" || (shell.screen === "over" && shell.fr && shell.fr.won && shell.check.state !== "done")) && (!shell.paused || (shell.fr && shell.fr.over)) && shell.activeNow
        onTriggered: shell.tick()
    }

    Keys.onPressed: function (e) {
        if (e.isAutoRepeat) { e.accepted = true; return }
        const k = e.key
        if (shell.keyFn(e, true)) {}
        else if (k === Qt.Key_P && shell.screen === "play" && !(shell.fr && shell.fr.over)) { shell.paused = !shell.paused; shell.confirmQuit = false }
        else if (k === Qt.Key_Escape && shell.screen === "play" && !(shell.fr && shell.fr.over)) {
            // One stray Esc must not throw a game away: the first pauses and asks, the second gives up.
            if (shell.confirmQuit) { shell.confirmQuit = false; shell.paused = false; shell.giveUp() }
            else { shell.paused = true; shell.confirmQuit = true }
        }
        else if ((k === Qt.Key_Return || k === Qt.Key_Enter) && (shell.screen === "start" || (shell.screen === "over" && !shell.claimBusy && !shell.claimWaiting))) shell.start(false)
        else return
        e.accepted = true
    }
    Keys.onReleased: function (e) { if (!e.isAutoRepeat && shell.keyFn(e, false)) e.accepted = true }

    Rectangle { anchors.fill: parent; color: shell.cBg }

    // ── the game's picture
    Item {
        id: stage
        visible: shell.screen === "play" || shell.screen === "over"
        x: 20; y: 20
        width: shell.width - shell.panelWidth - 64
        height: shell.height - 40
        Rectangle {
            anchors.fill: parent
            visible: shell.paused
            color: "#a0000000"
            z: 100
            Rectangle {   // a card behind the words, so they don't run over the picture
                anchors.centerIn: parent
                width: pauseCol.width + 48; height: pauseCol.height + 40
                radius: 12; color: shell.cBg; border.color: shell.cFaint
            }
            Column {
                id: pauseCol
                anchors.centerIn: parent
                width: Math.min(parent.width - 88, 420)
                spacing: 10
                Text { width: parent.width; horizontalAlignment: Text.AlignHCenter; text: shell.confirmQuit ? "Give up this game?" : "Paused (P)"; color: shell.cText; font.pixelSize: 24; wrapMode: Text.Wrap }
                Text {
                    visible: shell.confirmQuit
                    width: parent.width; horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap
                    text: "This game ends here and can't be claimed. Esc again to give up, P to keep playing."
                    color: shell.cSub; font.pixelSize: 14
                }
            }
        }
    }

    // ── the side panel (scrolls when the window is too low for it)
    Flickable {
        id: side
        visible: shell.screen === "play" || shell.screen === "over"
        x: shell.width - shell.panelWidth - 20
        y: 20
        width: shell.panelWidth + 14     // the scroll bar sits beside the panel
        height: shell.height - 20
        contentWidth: width
        contentHeight: sideColumn.implicitHeight + 20
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        // The end of a game: its result and the buttons come into view; a new game starts at the top.
        function showResult() { contentY = shell.screen === "over" ? Math.max(0, Math.min(overPart.y - 12, contentHeight - height)) : 0 }
        Timer { id: toResult; interval: 100; onTriggered: side.showResult() }   // after the layout has the new heights
        Connections { target: shell; function onScreenChanged() { toResult.restart() } function onCheckedWinChanged() { toResult.restart() } }
        ScrollBar.vertical: ScrollBar { policy: side.contentHeight > side.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
        ColumnLayout {
            id: sideColumn
            width: shell.panelWidth
            spacing: 10
            Text { text: shell.title; color: shell.cText; font.pixelSize: 22; font.bold: true }
            Text {
                text: shell.info && shell.info.claimable ? "Seeded from public randomness (round " + shell.info.beacon.id + ")" : "Practice (not claimable)"
                color: shell.cFaint; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true
            }
            ColumnLayout { id: panelSlot; Layout.fillWidth: true; spacing: 8 }
            Text {
                text: "Proof of work: " + Math.round(shell.proofs.hashRate || 0) + " tries/s" + (shell.proofs.digesting ? " (working)" : "")
                color: shell.cFaint; font.pixelSize: 12
            }
            Text {
                readonly property real used: shell.fr && shell.fr.maxClaimBytes ? shell.fr.claimBytes / shell.fr.maxClaimBytes : 0
                visible: used > 0.75
                text: used >= 1 ? "This game is now too long to claim a membership with." : "This game is getting long: past about " + Math.round(used * 100) + " % of what a claim can carry."
                color: used >= 1 ? shell.cBad : shell.cWarn; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true
            }
            Text { text: shell.help; visible: shell.help !== ""; color: shell.cFaint; font.pixelSize: 11; wrapMode: Text.Wrap; Layout.fillWidth: true }

            ColumnLayout {
                id: overPart
                visible: shell.screen === "over"
                Layout.fillWidth: true
                spacing: 8
                Item { height: 8 }
                Text {
                    text: shell.fr && shell.fr.won ? (shell.check.state === "done" ? (shell.checkedWin ? shell.wonText(shell.fr) + ", and the game checks out." : shell.wonText(shell.fr) + ", but the check failed: " + (shell.check.result ? shell.check.result.reason : "?")) : "You won! Checking the game…") : shell.message
                    color: shell.fr && shell.fr.won ? (shell.check.state === "done" && !shell.checkedWin ? shell.cBad : shell.cOk) : shell.cText; font.pixelSize: 16; font.bold: true; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                Text {
                    visible: shell.checkedWin && !(shell.info && shell.info.claimable)
                    text: "This was a practice game: it isn't seeded from a public beacon, so it can't be claimed or posted."
                    color: shell.cSub; font.pixelSize: 13; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                // Claim an RLN membership with the win: this Basecamp's RLN module asks the gifter, which
                // checks the game and pays for the registration.
                RowLayout {
                    spacing: 10
                    visible: shell.checkedWin && !!(shell.info && shell.info.claimable)
                    LogosButton {
                        text: shell.claimSt.state === "active" ? "Membership active" : shell.claimSt.state === "asking" || shell.claimSt.state === "pending" ? "Claiming…" : "Claim RLN membership"
                        enabled: shell.claimSt.state === "" || shell.claimSt.state === "failed" || shell.claimSt.state === undefined
                        variant: enabled ? LogosButton.Variant.Primary : LogosButton.Variant.Secondary
                        onClicked: shell.claimMembership()
                    }
                }
                Text {
                    visible: shell.checkedWin && !!(shell.info && shell.info.claimable)
                    text: ({ "": "A win can claim an RLN membership: the right to send on Logos Delivery, free, paid for by the game's gifter.",
                             asking: "Asking the gifter: it replays your game and checks its proofs, then registers a membership on the LEZ testnet. This takes a minute or two.",
                             pending: "Requested: waiting for the membership to go active. This can take several minutes.",
                             active: "Your membership is active. Restart Basecamp to start using it: a running Logos Delivery node can't switch it on.",
                             failed: "The claim didn't go through: " + (shell.claimSt.message || "?") })[shell.claimSt.state || ""] || ""
                    color: shell.claimSt.state === "failed" ? shell.cBad : shell.claimSt.state === "active" ? shell.cOk : shell.cSub
                    font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    visible: shell.hasBoard && shell.checkedWin && !!(shell.info && shell.info.claimable)
                    Text { text: "Your name"; color: shell.cSub; font.pixelSize: 12 }
                    NameField { onEntered: { if (postButton.enabled) shell.postScore(); shell.forceActiveFocus() } }
                }
                RowLayout {
                    spacing: 10
                    visible: shell.hasBoard && shell.checkedWin
                    LogosButton {
                        id: postButton
                        Layout.preferredWidth: 160
                        readonly property bool renamed: shell.posted === "posted" && shell.nickEdit.trim() !== shell.postedNick
                        text: shell.posted === "posting" ? "Posting…" : renamed ? "Post new name" : shell.posted === "posted" ? "Score posted" : "Post score"
                        enabled: shell.posted !== "posting" && (shell.posted !== "posted" || renamed) && !!(shell.info && shell.info.claimable)
                        variant: enabled && !shell.claimWaiting ? LogosButton.Variant.Primary : LogosButton.Variant.Secondary
                        onClicked: { shell.postScore(); shell.forceActiveFocus() }
                    }
                    Text { text: shell.info && shell.info.claimable ? "as " + (shell.nickEdit.trim() || "anonymous") : "Practice games can't be posted."; color: shell.cFaint; font.pixelSize: 12; elide: Text.ElideRight; Layout.fillWidth: true }
                }
                Text {
                    visible: shell.posted !== "" && shell.posted !== "posted" && shell.posted !== "posting"
                    text: "Not posted: " + shell.posted
                    color: shell.cBad; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                LogosButton {
                    text: "Play again"
                    // The main action once nothing is left to claim or post.
                    variant: !shell.claimWaiting && !(postButton.visible && postButton.enabled) ? LogosButton.Variant.Primary : LogosButton.Variant.Secondary
                    onClicked: shell.start(false)
                }
                Text {
                    visible: shell.claimWaiting || shell.claimBusy
                    text: shell.claimBusy ? "Keep this screen until the claim is through: Enter won't start a new game meanwhile." : "Enter starts a new game once you've claimed (or use Play again)."
                    color: shell.cFaint; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true
                }
                Item { height: 8 }
                BoardList { visible: shell.hasBoard; Layout.fillWidth: true; rows: 10 }
            }
            BoardList { visible: shell.hasBoard && shell.screen === "play"; Layout.fillWidth: true; rows: 3 }
        }
    }

    // ── start
    ColumnLayout {
        visible: shell.screen === "start" || shell.screen === "starting"
        anchors.centerIn: parent
        width: Math.min(560, shell.width - 80)
        spacing: 14
        Image { source: shell.icon; Layout.preferredWidth: 112; Layout.preferredHeight: 112; Layout.alignment: Qt.AlignHCenter; fillMode: Image.PreserveAspectFit; smooth: false }
        Text { text: shell.title; color: shell.cText; font.pixelSize: 32; font.bold: true; Layout.alignment: Qt.AlignHCenter }
        Text { text: shell.blurb; color: shell.cSub; font.pixelSize: 14; wrapMode: Text.Wrap; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: 12
            LogosButton { text: "Practice"; enabled: shell.screen === "start"; onClicked: shell.start(true) }
            LogosButton { text: shell.screen === "starting" ? "Starting…" : "Play"; enabled: shell.screen === "start"; variant: LogosButton.Variant.Primary; onClicked: shell.start(false) }
        }
        Text { text: shell.message; visible: shell.message !== ""; color: shell.cBad; font.pixelSize: 13; wrapMode: Text.Wrap; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
        ColumnLayout {
            visible: shell.hasBoard
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: Math.min(380, shell.width - 80)
            spacing: 8
            Item { height: 6 }
            BoardList { Layout.fillWidth: true; rows: 10 }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Text { text: "Your name"; color: shell.cSub; font.pixelSize: 12 }
                NameField { onEntered: { shell.saveNick(); shell.forceActiveFocus() } }
                LogosButton { text: "Save"; Layout.preferredWidth: 80; onClicked: { shell.saveNick(); shell.forceActiveFocus() } }
            }
        }
        Text { text: "Built on gamekit, the Logos game SDK."; color: shell.cFaint; font.pixelSize: 11; Layout.alignment: Qt.AlignHCenter }
    }
}
