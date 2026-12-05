import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtMultimedia
import Kurakami
import "format.js" as Format

// The TV screen: the song book while nobody sings, then the title card, the
// lyrics two lines at a time with each word filling as it is sung, and the
// bar along the bottom. Video and CD+G graphics play behind the lyrics.
Item {
    id: stage

    // The app's engine, for children with an `engine` property of their own.
    readonly property var karaoke: engine
    property string entry: ""
    signal reserveRequested(var song)
    signal message(string text)

    readonly property string phase: engine.phase
    readonly property bool live: phase === "playing" || phase === "paused"
    readonly property color muted: theme.colors.muted || theme.foreground
    // Text scales with the window, so the lyrics read from the sofa at any size.
    readonly property real unit: Math.max(8, Math.min(width / 80, height / 45))

    // Song time, and the lyrics time it shows (song time minus the sync
    // offset), read once a frame while a song is on.
    property real songTime: -1
    readonly property real lyricTime: songTime - engine.lyricOffset
    property int page: -1
    property int nowLine: 0
    property int dots: 0
    property real nowMs: Date.now()

    function tick() {
        nowMs = Date.now()
        songTime = live ? engine.clock() : -1
        if (songTime < 0 || engine.lyrics.length === 0) {
            page = -1
            dots = 0
            return
        }
        const s = engine.stage(lyricTime)
        if (s.page !== page)
            page = s.page
        nowLine = s.now
        dots = s.dots
    }
    FrameAnimation {
        running: stage.phase !== "idle" && stage.visible
        onTriggered: stage.tick()
    }
    Connections {
        target: engine
        function onChanged() { stage.tick(); stage.noticeChanges() }
        function onLyricsChanged() { stage.page = -1; stage.tick() }
    }

    // ---------------------------------------------------------------- HUD
    // Key, tempo and vocal changes flash in the corner for two seconds.
    property var last: ({ rev: -1 })
    function noticeChanges() {
        const now = { rev: engine.rev, key: engine.key, tempo: engine.tempo, melody: engine.melody, chorus: engine.chorus }
        if (last.rev === now.rev && engine.song.id !== undefined) {
            const parts = []
            if (now.key !== last.key)
                parts.push(qsTr("Key %1").arg((now.key > 0 ? "+" : "") + now.key))
            if (now.tempo !== last.tempo)
                parts.push(qsTr("Tempo %1%").arg(Math.round(now.tempo * 100)))
            if (now.melody !== last.melody)
                parts.push(now.melody ? qsTr("Melody on") : qsTr("Melody off"))
            if (now.chorus !== last.chorus)
                parts.push(now.chorus ? qsTr("Chorus on") : qsTr("Chorus off"))
            if (parts.length)
                hud(parts.join(" · "))
        }
        last = now
    }
    function hud(text) {
        hudLabel.text = text
        hudBox.opacity = 1
        hudTimer.restart()
    }
    Timer { id: hudTimer; interval: 2000; onTriggered: hudBox.opacity = 0 }

    // ---------------------------------------------------------------- tap to sync
    property bool syncing: false
    property int syncLine: 0
    function lineText(i) {
        const l = engine.lyrics[i]
        return l ? l.map(w => w.text).join("").trim() : ""
    }
    function openSync() {
        if (!live || engine.lyrics.length === 0) {
            message(qsTr("Start a song first, then press T to sync its lyrics."))
            return
        }
        syncLine = Math.max(0, nowLine)
        syncing = true
    }
    function closeSync() { syncing = false }
    function moveSync(d) { syncLine = Math.max(0, Math.min(engine.lyrics.length - 1, syncLine + d)) }
    function applySync() {
        const i = syncLine
        syncing = false
        if (engine.syncLine(i))
            message(qsTr("Lyrics offset %1").arg(Format.signed(engine.lyricOffset)))
        else
            message(qsTr("Could not sync: the song has to be playing."))
    }
    onPhaseChanged: if (!live) syncing = false

    // ---------------------------------------------------------------- behind the lyrics
    Loader {
        id: video
        anchors.fill: parent
        // Only a video song loads the multimedia backend.
        active: engine.video !== "" && stage.live
        sourceComponent: Item {
            VideoOutput {
                id: videoOut
                anchors.fill: parent
                fillMode: VideoOutput.PreserveAspectFit
            }
            VideoSync {
                // Inside VideoSync, `engine` is its own property: name the app's through the stage.
                engine: stage.karaoke
                source: stage.karaoke.video
                videoSink: videoOut.videoSink
            }
        }
    }
    CdgView {
        id: cdg
        anchors.fill: parent
        anchors.margins: stage.unit * 2
        visible: source !== "" && stage.live
        source: stage.live ? engine.cdg : ""
        time: Math.max(0, stage.songTime)
    }

    // ---------------------------------------------------------------- idle: the song book
    IdleScreen {
        anchors.fill: parent
        visible: stage.phase === "idle"
        entry: stage.entry
        unit: stage.unit
        onReserveRequested: song => stage.reserveRequested(song)
    }

    // ---------------------------------------------------------------- intro: the title card
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width * 0.8, stage.unit * 70)
        visible: stage.phase === "prep" || stage.phase === "intro"
        spacing: stage.unit * 0.8

        Label {
            Layout.alignment: Qt.AlignHCenter
            text: engine.song.number !== undefined ? String(engine.song.number) : ""
            color: theme.accent
            font.pixelSize: stage.unit * 2.2
            font.weight: Font.DemiBold
        }
        Label {
            objectName: "introTitle"
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            text: engine.song.title || ""
            font.pixelSize: stage.unit * 4.4
            font.weight: Font.Bold
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: engine.song.artist || ""
            color: stage.muted
            font.pixelSize: stage.unit * 2.2
        }
        // The intro counting down.
        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: stage.unit
            Layout.preferredWidth: stage.unit * 24
            Layout.preferredHeight: Math.max(3, stage.unit * 0.3)
            radius: height / 2
            color: theme.colors.selection || stage.muted
            Rectangle {
                height: parent.height
                radius: parent.radius
                color: theme.accent
                width: parent.width * (engine.introLength > 0
                                       ? Math.max(0, Math.min(1, (engine.introEndsAt - stage.nowMs) / (engine.introLength * 1000))) : 0)
            }
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            visible: text !== ""
            color: theme.colors.yellow || theme.accent
            font.pixelSize: stage.unit * 1.3
            text: engine.song.lyrics === "none" ? qsTr("No lyrics for this song — press L to find them")
                : engine.song.lyrics === "suspect" ? qsTr("Lyrics may be out of sync — press T during the song to sync") : ""
        }
        Label {
            Layout.fillWidth: true
            Layout.topMargin: stage.unit
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            color: stage.muted
            font.pixelSize: stage.unit * 1.3
            text: engine.queue.length ? qsTr("Up next: %1").arg(Format.songLine(engine.queue[0].song))
                : stage.phase === "prep" ? qsTr("Preparing…") : ""
        }
    }

    // ---------------------------------------------------------------- the lyrics
    // A dark band behind them when a video or CD+G plays.
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: lyrics.verticalCenter
        height: lyrics.height + stage.unit * 4
        visible: lyrics.visible && (video.active || cdg.visible)
        color: theme.background
        opacity: 0.86 // busy video must not show through the words
    }
    Column {
        id: lyrics
        objectName: "lyrics"
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: video.active ? parent.height * 0.22 : 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: stage.unit * 3
        visible: stage.live && !stage.syncing && stage.page >= 0 && !cdg.visible
        spacing: stage.unit * 1.6

        // Count-in before the first line and after a long break.
        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            height: stage.unit
            spacing: stage.unit * 0.8
            Repeater {
                model: stage.dots
                delegate: Rectangle {
                    width: stage.unit
                    height: width
                    radius: width / 2
                    color: theme.accent
                }
            }
        }
        LyricLine {
            objectName: "line0"
            width: parent.width
            words: stage.page >= 0 && stage.page < engine.lyrics.length ? engine.lyrics[stage.page] : []
            time: stage.lyricTime
            current: stage.nowLine === stage.page
            pixelSize: Math.round(stage.unit * 3.6)
        }
        LyricLine {
            objectName: "line1"
            width: parent.width
            words: stage.page >= 0 && stage.page + 1 < engine.lyrics.length ? engine.lyrics[stage.page + 1] : []
            time: stage.lyricTime
            current: stage.nowLine === stage.page + 1
            pixelSize: Math.round(stage.unit * 3.6)
        }
    }

    // A song without lyrics still shows what plays.
    Label {
        anchors.centerIn: parent
        visible: stage.live && engine.lyrics.length === 0 && !cdg.visible && !video.active
        horizontalAlignment: Text.AlignHCenter
        text: (engine.song.title || "") + "\n" + qsTr("No lyrics for this song — press L to find them")
        color: stage.muted
        font.pixelSize: stage.unit * 1.8
    }

    // ---------------------------------------------------------------- tap to sync
    ColumnLayout {
        objectName: "sync"
        anchors.centerIn: parent
        width: parent.width * 0.86
        visible: stage.syncing
        spacing: stage.unit

        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            color: stage.muted
            font.pixelSize: stage.unit * 1.3
            text: qsTr("Tap to sync") + " · " + qsTr("Line %1 of %2").arg(stage.syncLine + 1).arg(engine.lyrics.length)
                  + " · " + qsTr("Offset now: %1").arg(Format.signed(engine.lyricOffset))
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            color: stage.muted
            font.pixelSize: stage.unit * 1.8
            text: stage.lineText(stage.syncLine - 1)
        }
        Label {
            objectName: "syncLine"
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: theme.accent
            font.pixelSize: stage.unit * 3.4
            font.weight: Font.Bold
            text: stage.lineText(stage.syncLine)
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            color: stage.muted
            font.pixelSize: stage.unit * 1.8
            text: stage.lineText(stage.syncLine + 1)
        }
        Label {
            Layout.fillWidth: true
            Layout.topMargin: stage.unit
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            font.pixelSize: stage.unit * 1.2
            text: qsTr("← → choose a line · Enter or T: this line starts now · Esc cancels")
        }
    }

    // ---------------------------------------------------------------- error
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(parent.width * 0.8, stage.unit * 70)
        visible: stage.phase === "error"
        spacing: stage.unit

        Label {
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("Song problem")
            color: theme.colors.red || theme.accent
            font.pixelSize: stage.unit * 3.4
            font.weight: Font.Bold
        }
        Label {
            objectName: "errorMessage"
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: engine.error
            font.pixelSize: stage.unit * 1.6
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            color: stage.muted
            font.pixelSize: stage.unit * 1.3
            text: qsTr("Skipping in %1 s").arg(Math.max(0, Math.ceil((engine.errorEndsAt - stage.nowMs) / 1000)))
        }
    }

    // ---------------------------------------------------------------- corner: HUD and number being typed
    Column {
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: stage.unit * 1.5
        spacing: stage.unit * 0.6

        Rectangle {
            id: hudBox
            anchors.right: parent.right
            width: hudLabel.implicitWidth + stage.unit * 2
            height: hudLabel.implicitHeight + stage.unit
            radius: theme.radius
            color: theme.colors.lighter_background || theme.background
            opacity: 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: 180 } }
            Label {
                id: hudLabel
                objectName: "hud"
                anchors.centerIn: parent
                font.pixelSize: stage.unit * 1.3
            }
        }
        // A number typed during a song: Enter reserves it.
        Rectangle {
            anchors.right: parent.right
            visible: stage.entry !== "" && stage.phase !== "idle"
            width: pill.implicitWidth + stage.unit * 2.4
            height: pill.implicitHeight + stage.unit
            radius: height / 2
            color: theme.accent
            Label {
                id: pill
                anchors.centerIn: parent
                text: stage.entry
                color: theme.accentForeground
                font.pixelSize: stage.unit * 1.8
                font.weight: Font.Bold
            }
        }
    }

    // ---------------------------------------------------------------- the bar
    StageBar {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        visible: stage.live
        unit: stage.unit
        time: Math.max(0, stage.songTime)
    }
}
