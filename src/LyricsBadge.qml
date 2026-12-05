import QtQuick
import QtQuick.Controls

// How good a song's lyrics are: word-timed, line-timed, maybe out of sync,
// or none. Compact shows a dot with the name as a tooltip.
Rectangle {
    id: badge

    property string status: ""
    property bool compact: false
    property real size: 14 // text size; the idle preview grows it with the screen

    readonly property var info: ({
        word: { color: theme.colors.green || theme.accent, text: qsTr("Word-timed lyrics") },
        line: { color: theme.colors.blue || theme.accent, text: qsTr("Line-timed lyrics") },
        suspect: { color: theme.colors.yellow || theme.accent, text: qsTr("Lyrics may be out of sync") },
        none: { color: theme.colors.muted || theme.foreground, text: qsTr("No lyrics") }
    })[status] || ({ color: "transparent", text: "" })

    visible: status !== "" && info.text !== ""
    implicitWidth: compact ? 10 : label.implicitWidth + size * 1.4
    implicitHeight: compact ? 10 : label.implicitHeight + size * 0.6
    radius: compact ? 5 : height / 2
    color: compact ? info.color : "transparent"
    border.width: compact ? 0 : 1
    border.color: info.color

    Label {
        id: label
        anchors.centerIn: parent
        visible: !badge.compact
        text: badge.info.text
        color: badge.info.color
        font.pixelSize: badge.size
    }
    HoverHandler { id: hover }
    ToolTip.visible: badge.compact && hover.hovered
    ToolTip.text: info.text
}
