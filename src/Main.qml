import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "format.js" as Format

ApplicationWindow {
    id: win
    width: 1280
    height: 760
    minimumWidth: 800
    minimumHeight: 500
    visible: true
    title: "Kurakami"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color muted: theme.colors.muted || theme.foreground
    readonly property color panel: theme.colors.lighter_background || theme.background

    // What has the keyboard: the stage, tap-to-sync, or the sheet or dialog on
    // top. Every key below is enabled for the layers it belongs to and no
    // others, so a key never reaches the stage under an open sheet, and a key
    // two layers use is one Shortcut that asks which layer is on top (two
    // enabled Shortcuts with one key would both stay silent).
    property var layers: []
    readonly property string layer: layers.length ? layers[layers.length - 1] : (stage.syncing ? "sync" : "stage")
    function pushLayer(name) { layers = layers.filter(l => l !== name).concat([name]) }
    function popLayer(name) { layers = layers.filter(l => l !== name) }
    // A text field has the keyboard: letters and digits are typed, not keys.
    readonly property bool typing: activeFocusItem !== null && ("cursorPosition" in activeFocusItem)
    readonly property bool onStage: layer === "stage"

    // The song number being typed, on the idle screen or over a song.
    property string entry: ""
    function typeDigit(d) { entry = (entry + d).slice(0, 8) }
    function reserveEntry() {
        if (!entry)
            return
        const n = Number(entry)
        entry = ""
        const song = backend.songByNumber(n)
        if (song.id === undefined || !backend.reserveNumber(n, false))
            flash(qsTr("Song not found"))
        else
            flash(qsTr("Reserved: %1").arg(Format.songLine(song)))
    }
    function reserveSong(song, top) {
        if (backend.reserveId(song.id, top))
            flash(qsTr("Reserved: %1").arg(Format.songLine(song)))
        else
            flash(qsTr("Song not found"))
    }

    // One message at a time at the bottom; some can be undone with U.
    property var undoAction: null
    function flash(message, undo) {
        toast.text = message
        undoAction = undo || null
        toast.shown = true
        toastTimer.interval = undo ? 7000 : 2600
        toastTimer.restart()
    }
    function undo() {
        const fn = undoAction
        if (!fn)
            return
        undoAction = null
        toast.shown = false
        fn()
    }
    function nudge(delta) {
        if (engine.changeSync(delta))
            flash(qsTr("Lyrics offset %1").arg(Format.signed(engine.lyricOffset)))
    }
    function openLyrics(song) {
        if (!song || song.id === undefined)
            flash(qsTr("Nothing is playing"))
        else
            lyricsDialog.openFor(song)
    }
    function toggleFullscreen() { visibility = visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen }
    function changeVolume(delta) {
        engine.setVolume(engine.volume + delta)
        stage.hud(qsTr("Volume %1").arg(engine.volume))
    }
    function closeLayer(name) {
        const popup = { book: songBook, queue: queueSheet, settings: settingsSheet, lyrics: lyricsDialog, help: helpDialog, confirm: confirmDialog }[name]
        if (popup)
            popup.close()
    }

    Timer { id: toastTimer; onTriggered: { toast.shown = false; win.undoAction = null } }

    // ---------------------------------------------------------------- keys
    Shortcut { sequence: "0"; enabled: win.onStage; onActivated: win.typeDigit("0") }
    Shortcut { sequence: "1"; enabled: win.onStage; onActivated: win.typeDigit("1") }
    Shortcut { sequence: "2"; enabled: win.onStage; onActivated: win.typeDigit("2") }
    Shortcut { sequence: "3"; enabled: win.onStage; onActivated: win.typeDigit("3") }
    Shortcut { sequence: "4"; enabled: win.onStage; onActivated: win.typeDigit("4") }
    Shortcut { sequence: "5"; enabled: win.onStage; onActivated: win.typeDigit("5") }
    Shortcut { sequence: "6"; enabled: win.onStage; onActivated: win.typeDigit("6") }
    Shortcut { sequence: "7"; enabled: win.onStage; onActivated: win.typeDigit("7") }
    Shortcut { sequence: "8"; enabled: win.onStage; onActivated: win.typeDigit("8") }
    Shortcut { sequence: "9"; enabled: win.onStage; onActivated: win.typeDigit("9") }
    Shortcut { sequence: "Backspace"; enabled: win.onStage && win.entry !== ""; onActivated: win.entry = win.entry.slice(0, -1) }

    Shortcut {
        sequence: "Escape"
        onActivated: {
            if (win.layer === "stage")
                win.entry = ""
            else if (win.layer === "sync")
                stage.closeSync()
            else
                win.closeLayer(win.layer)
        }
    }
    // Text fields in Settings and Find lyrics keep their own Return.
    Shortcut {
        sequence: "Return"
        enabled: win.layer === "stage" ? win.entry !== "" : ["book", "sync", "confirm"].indexOf(win.layer) >= 0
        onActivated: win.enter(false)
    }
    Shortcut {
        sequence: "Enter"
        enabled: win.layer === "stage" ? win.entry !== "" : ["book", "sync", "confirm"].indexOf(win.layer) >= 0
        onActivated: win.enter(false)
    }
    Shortcut { sequence: "Shift+Return"; enabled: win.layer === "book"; onActivated: win.enter(true) }
    function enter(top) {
        if (layer === "stage")
            reserveEntry()
        else if (layer === "book")
            songBook.reserveCurrent(top)
        else if (layer === "sync")
            stage.applySync()
        else if (layer === "confirm")
            confirmDialog.accept()
    }

    Shortcut { sequence: "Space"; enabled: win.onStage; onActivated: engine.pause() }
    Shortcut { sequence: "N"; enabled: win.onStage; onActivated: engine.next() }
    Shortcut { sequence: "R"; enabled: win.onStage; onActivated: engine.restart() }
    Shortcut { sequence: "+"; enabled: win.onStage; onActivated: engine.changeKey(1) }
    Shortcut { sequence: "="; enabled: win.onStage; onActivated: engine.changeKey(1) }
    Shortcut { sequence: "-"; enabled: win.onStage; onActivated: engine.changeKey(-1) }
    Shortcut { sequence: "]"; enabled: win.onStage; onActivated: engine.changeTempo(0.05) }
    Shortcut { sequence: "["; enabled: win.onStage; onActivated: engine.changeTempo(-0.05) }
    Shortcut { sequence: "<"; enabled: win.onStage; onActivated: win.nudge(-2) }
    Shortcut { sequence: ">"; enabled: win.onStage; onActivated: win.nudge(2) }
    Shortcut { sequence: "M"; enabled: win.onStage; onActivated: engine.toggleLayer("melody") }
    Shortcut { sequence: "C"; enabled: win.onStage; onActivated: engine.toggleLayer("chorus") }
    Shortcut { sequence: "F"; enabled: win.onStage; onActivated: win.toggleFullscreen() }
    Shortcut {
        sequence: "S"
        enabled: win.onStage || (win.layer === "settings" && !win.typing)
        onActivated: settingsSheet.opened ? settingsSheet.close() : settingsSheet.open()
    }
    Shortcut {
        sequence: "Q"
        enabled: win.onStage || win.layer === "queue"
        onActivated: queueSheet.opened ? queueSheet.close() : queueSheet.open()
    }
    Shortcut { sequence: "U"; enabled: !win.typing && win.undoAction !== null; onActivated: win.undo() }
    Shortcut { sequence: "Tab"; enabled: win.onStage && engine.phase === "idle"; onActivated: songBook.open() }
    Shortcut {
        sequence: "/"
        enabled: win.onStage || (win.layer === "book" && !win.typing)
        onActivated: songBook.opened ? songBook.focusSearch() : songBook.open()
    }
    Shortcut {
        sequence: "H"
        enabled: (win.onStage || win.layer === "book" || win.layer === "help") && !win.typing
        onActivated: helpDialog.opened ? helpDialog.close() : helpDialog.open()
    }
    Shortcut {
        sequence: "L"
        enabled: (win.onStage || win.layer === "book") && !win.typing
        onActivated: win.layer === "book" ? songBook.lyricsForCurrent() : win.openLyrics(engine.song)
    }
    Shortcut {
        sequence: "T"
        enabled: win.onStage || win.layer === "sync"
        onActivated: win.layer === "sync" ? stage.applySync() : stage.openSync()
    }
    Shortcut {
        sequence: ","
        enabled: win.onStage || win.layer === "sync"
        onActivated: win.layer === "sync" ? stage.moveSync(-1) : win.nudge(-0.25)
    }
    Shortcut {
        sequence: "."
        enabled: win.onStage || win.layer === "sync"
        onActivated: win.layer === "sync" ? stage.moveSync(1) : win.nudge(0.25)
    }
    Shortcut { sequence: "Left"; enabled: win.layer === "sync"; onActivated: stage.moveSync(-1) }
    Shortcut { sequence: "Right"; enabled: win.layer === "sync"; onActivated: stage.moveSync(1) }
    Shortcut {
        sequence: "Up"
        enabled: win.onStage || win.layer === "book"
        onActivated: win.layer === "book" ? songBook.move(-1) : win.changeVolume(5)
    }
    Shortcut {
        sequence: "Down"
        enabled: win.onStage || win.layer === "book"
        onActivated: win.layer === "book" ? songBook.move(1) : win.changeVolume(-5)
    }

    // ---------------------------------------------------------------- the window

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        StageView {
            id: stage
            objectName: "stage"
            anchors.fill: parent
            entry: win.entry
            onReserveRequested: song => win.reserveSong(song, false)
            onMessage: text => win.flash(text)
        }

        // The bottom message, with Undo when there is one.
        Rectangle {
            id: toast
            property alias text: toastLabel.text
            property bool shown: false
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: shown ? 104 : 64
            width: toastRow.implicitWidth + 40
            height: 52
            radius: theme.radius
            color: win.panel
            border.color: theme.colors.selection || theme.accent
            opacity: shown ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: 160 } }
            Behavior on anchors.bottomMargin { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }

            RowLayout {
                id: toastRow
                anchors.centerIn: parent
                spacing: 16
                Label { id: toastLabel; objectName: "toast"; font.pixelSize: 17 }
                Button {
                    visible: win.undoAction !== null
                    text: qsTr("Undo")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: win.undo()
                }
            }
        }
    }

    // ---------------------------------------------------------------- sheets and dialogs
    SongBookSheet {
        id: songBook
        objectName: "songBook"
        onAboutToShow: win.pushLayer("book")
        onClosed: win.popLayer("book")
        onReserve: (song, top) => win.reserveSong(song, top)
        onFindLyrics: song => win.openLyrics(song)
    }
    QueueSheet {
        id: queueSheet
        objectName: "queue"
        onAboutToShow: win.pushLayer("queue")
        onClosed: win.popLayer("queue")
        onMessage: (text, undo) => win.flash(text, undo)
    }
    SettingsSheet {
        id: settingsSheet
        objectName: "settings"
        onAboutToShow: win.pushLayer("settings")
        onClosed: win.popLayer("settings")
        onMessage: text => win.flash(text)
        onConfirm: (title, text, yes, action) => confirmDialog.ask(title, text, yes, action)
    }
    LyricsDialog {
        id: lyricsDialog
        objectName: "lyricsDialog"
        onAboutToShow: win.pushLayer("lyrics")
        onClosed: win.popLayer("lyrics")
        onMessage: text => win.flash(text)
    }
    HelpDialog {
        id: helpDialog
        objectName: "help"
        onAboutToShow: win.pushLayer("help")
        onClosed: win.popLayer("help")
    }
    ConfirmDialog {
        id: confirmDialog
        objectName: "confirm"
        onAboutToShow: win.pushLayer("confirm")
        onClosed: win.popLayer("confirm")
    }
}
