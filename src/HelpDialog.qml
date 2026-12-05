import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Every key, in two columns.
Popup {
    id: help

    readonly property var keys: [
        { keys: "0 – 9", action: qsTr("type a song number") },
        { keys: "Enter", action: qsTr("reserve the song") },
        { keys: "Backspace", action: qsTr("delete a digit") },
        { keys: "Space", action: qsTr("pause / skip the intro") },
        { keys: "N / R", action: qsTr("next song / restart") },
        { keys: "+ / −", action: qsTr("key up / down") },
        { keys: "[ / ]", action: qsTr("slower / faster") },
        { keys: ", / .", action: qsTr("lyrics earlier / later") },
        { keys: "< / >", action: qsTr("bigger lyric steps") },
        { keys: "T", action: qsTr("tap to sync the lyrics") },
        { keys: "L", action: qsTr("find lyrics") },
        { keys: "M / C", action: qsTr("melody / chorus") },
        { keys: "↑ / ↓", action: qsTr("volume up / down") },
        { keys: "/  Tab", action: qsTr("song book") },
        { keys: "Q", action: qsTr("queue") },
        { keys: "S", action: qsTr("settings") },
        { keys: "H", action: qsTr("keyboard shortcuts") },
        { keys: "F", action: qsTr("fullscreen") },
        { keys: "U", action: qsTr("undo") },
        { keys: "Esc", action: qsTr("close / cancel") }
    ]

    anchors.centerIn: Overlay.overlay
    // Not modal: a modal popup blocks the window's Shortcuts, and every key
    // (Esc, Enter, Q, H...) is one. The dim still covers what is behind, takes
    // its clicks, and is the theme's background, not Material's grey.
    modal: false
    dim: true
    Overlay.modeless: Rectangle {
        color: Qt.alpha(theme.background, 0.72)
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: wheel => wheel.accepted = true }
    }
    focus: true
    padding: 28
    closePolicy: Popup.CloseOnPressOutside
    background: Rectangle {
        color: theme.colors.lighter_background || theme.background
        border.color: theme.colors.selection || theme.accent
        radius: theme.radius
    }

    ColumnLayout {
        spacing: 16
        // A popup is not an Item and doesn't inherit the window's mirroring,
        // so its content opts in.
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        Label {
            text: qsTr("Keyboard shortcuts")
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }
        GridLayout {
            columns: 2
            columnSpacing: 48
            rowSpacing: 8
            flow: GridLayout.TopToBottom
            rows: Math.ceil(help.keys.length / 2)
            Repeater {
                model: help.keys
                delegate: RowLayout {
                    required property var modelData
                    spacing: 16
                    Label {
                        Layout.preferredWidth: 96
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                        font.pixelSize: 15
                    }
                    Label { text: modelData.action; font.pixelSize: 15 }
                }
            }
        }
    }
}
