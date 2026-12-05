import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "format.js" as Format

// Who sings next. A song can move to the top or leave the queue; both
// leaving and clearing can be undone with U.
Drawer {
    id: sheet

    signal message(string text, var undo)
    readonly property color muted: theme.colors.muted || theme.foreground

    // Undo keeps copies: a list read from engine.queue is a live view of it,
    // empty again once the song or the queue is gone.
    function remove(item, index) {
        const song = Object.assign({}, item.song)
        engine.unqueue(item.qid)
        sheet.message(qsTr("Removed: %1").arg(song.title || ""), function () {
            engine.reserve(song, false, index)
            sheet.message(qsTr("Queue restored"), null)
        })
    }
    function clear() {
        const items = Array.from(engine.queue, entry => ({ qid: entry.qid, song: Object.assign({}, entry.song) }))
        if (!items.length)
            return
        engine.clearQueue()
        sheet.message(qsTr("Queue cleared"), function () {
            engine.restoreQueue(items)
            sheet.message(qsTr("Queue restored"), null)
        })
    }

    edge: win.rightToLeft ? Qt.LeftEdge : Qt.RightEdge
    width: Math.min(parent.width * 0.5, Math.max(440, parent.width * 0.34))
    height: parent.height
    // Not modal: a modal popup blocks the window's Shortcuts, and every key
    // (Esc, Enter, Q, H...) is one. The dim still covers what is behind, takes
    // its clicks, and is the theme's background, not Material's grey.
    modal: false
    dim: true
    Overlay.modeless: Rectangle {
        color: Qt.alpha(theme.background, 0.72)
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: wheel => wheel.accepted = true }
    }
    interactive: false
    closePolicy: Popup.CloseOnPressOutside
    background: Rectangle { color: theme.colors.lighter_background || theme.background }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 12
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Queue")
                font.pixelSize: 24
                font.weight: Font.DemiBold
            }
            ToolButton {
                icon.source: "qrc:/icons/x.svg"
                icon.color: theme.foreground
                focusPolicy: Qt.NoFocus
                onClicked: sheet.close()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Close") + "  Esc"
            }
        }
        // On stage now.
        Label {
            Layout.fillWidth: true
            visible: engine.song.id !== undefined
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignLeft // explicit, so mirroring right-aligns it
            text: qsTr("Now: %1").arg(Format.songLine(engine.song))
            color: theme.accent
            font.pixelSize: 15
        }
        ListView {
            id: list
            objectName: "queueList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: engine.queue
            spacing: 4
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                width: ListView.view.width
                height: 60
                radius: theme.radius
                color: Qt.alpha(theme.foreground, 0.04)
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 4
                    spacing: 12
                    Label {
                        text: String(row.index + 1)
                        color: theme.accent
                        font.pixelSize: 18
                        font.weight: Font.Bold
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            horizontalAlignment: Text.AlignLeft
                            text: row.modelData.song.title || ""
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            horizontalAlignment: Text.AlignLeft
                            text: [row.modelData.song.artist, qsTr("No. %1").arg(row.modelData.song.number)].filter(s => s).join(" · ")
                            color: sheet.muted
                            font.pixelSize: 13
                        }
                    }
                    ToolButton {
                        visible: row.index > 0
                        icon.source: "qrc:/icons/top.svg"
                        icon.color: theme.foreground
                        focusPolicy: Qt.TabFocus
                        onClicked: engine.moveTop(row.modelData.qid)
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Move to top")
                    }
                    ToolButton {
                        icon.source: "qrc:/icons/x.svg"
                        icon.color: theme.foreground
                        focusPolicy: Qt.TabFocus
                        onClicked: sheet.remove(row.modelData, row.index)
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Remove from queue")
                    }
                }
            }
            Label {
                anchors.centerIn: parent
                width: parent.width * 0.9
                visible: list.count === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("Nobody is waiting. Reserve a song!")
                color: sheet.muted
                font.pixelSize: 16
            }
        }
        Button {
            text: qsTr("Clear queue")
            visible: list.count > 0
            flat: true
            focusPolicy: Qt.TabFocus
            Material.roundedScale: theme.radius
            onClicked: sheet.clear()
        }
    }
}
