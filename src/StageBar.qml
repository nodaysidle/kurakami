import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "format.js" as Format

// Along the bottom while a song plays: how far it is, the transport, the
// time, and who sings next.
Rectangle {
    id: bar

    property real unit: 12
    property real time: 0
    readonly property real duration: engine.duration
    readonly property real position: duration > 0 ? Math.min(time, duration) : time
    readonly property color muted: theme.colors.muted || theme.foreground

    implicitHeight: content.implicitHeight + unit * 1.6
    color: Qt.alpha(theme.background, 0.86)

    // Progress, along the top edge of the bar.
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: Math.max(3, bar.unit * 0.25)
        color: theme.colors.selection || bar.muted
        Rectangle {
            height: parent.height
            color: theme.accent
            width: bar.duration > 0 ? parent.width * Math.max(0, Math.min(1, bar.position / bar.duration)) : 0
        }
    }

    RowLayout {
        id: content
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: bar.unit * 1.5
        anchors.rightMargin: bar.unit * 1.5
        spacing: bar.unit

        RoundButton {
            icon.source: "qrc:/icons/restart.svg"
            icon.color: theme.foreground
            flat: true
            focusPolicy: Qt.NoFocus
            onClicked: engine.restart()
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Restart") + "  R"
        }
        RoundButton {
            objectName: "pauseButton"
            icon.source: engine.phase === "playing" ? "qrc:/icons/pause.svg" : "qrc:/icons/play.svg"
            icon.color: theme.foreground
            flat: true
            focusPolicy: Qt.NoFocus
            onClicked: engine.pause()
            ToolTip.visible: hovered
            ToolTip.text: (engine.phase === "playing" ? qsTr("Pause") : qsTr("Play")) + "  Space"
        }
        RoundButton {
            icon.source: "qrc:/icons/next.svg"
            icon.color: theme.foreground
            flat: true
            focusPolicy: Qt.NoFocus
            onClicked: engine.next()
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Next song") + "  N"
        }
        Label {
            Layout.leftMargin: bar.unit * 0.5
            text: Format.clock(bar.position) + "  /  −" + Format.clock(Math.max(0, bar.duration - bar.position))
            font.pixelSize: bar.unit * 1.2
            font.features: { "tnum": 1 }
        }
        // What is set away from normal for this song.
        Label {
            Layout.leftMargin: bar.unit
            visible: text !== ""
            color: theme.accent
            font.pixelSize: bar.unit * 1.1
            text: [engine.key !== 0 ? qsTr("Key %1").arg((engine.key > 0 ? "+" : "") + engine.key) : "",
                   engine.tempo !== 1 ? qsTr("Tempo %1%").arg(Math.round(engine.tempo * 100)) : "",
                   engine.lyricOffset !== 0 ? qsTr("Lyrics offset %1").arg(Format.signed(engine.lyricOffset)) : ""]
                  .filter(s => s !== "").join(" · ")
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideRight
            color: bar.muted
            font.pixelSize: bar.unit * 1.2
            text: engine.queue.length ? qsTr("Up next: %1").arg(Format.songLine(engine.queue[0].song)) : ""
        }
    }
}
