import QtQuick

// One lyric line, centered, each word filling with the accent as it is sung.
// A line too wide for the screen shrinks to fit rather than wrapping, so the
// two lines on screen never change places. Lyrics keep their own direction
// whatever the app's language is.
Item {
    id: line

    property var words: []      // [{start, end, text}], text with its trailing space
    property real time: 0       // lyrics time now
    property bool current: false
    property int pixelSize: 40

    implicitHeight: row.implicitHeight
    LayoutMirroring.enabled: false
    LayoutMirroring.childrenInherit: true

    Row {
        id: row
        anchors.horizontalCenter: parent.horizontalCenter
        scale: Math.min(1, line.width / Math.max(1, implicitWidth))
        opacity: line.current ? 1 : 0.62
        Behavior on opacity { NumberAnimation { duration: 200 } }

        Repeater {
            model: line.words
            delegate: Item {
                id: word
                required property var modelData
                readonly property string text: String(modelData.text).replace(/\s+$/, "")
                readonly property bool spaced: text.length < String(modelData.text).length
                readonly property real fill: Math.max(0, Math.min(1, (line.time - modelData.start)
                                                                     / Math.max(0.05, modelData.end - modelData.start)))
                implicitWidth: base.implicitWidth + (spaced ? space.implicitWidth : 0)
                implicitHeight: base.implicitHeight

                Text {
                    id: base
                    text: word.text
                    color: theme.foreground
                    font.pixelSize: line.pixelSize
                    font.weight: Font.Bold
                }
                // The sung part: the same word in the accent, clipped to how
                // far the singer is through it.
                Item {
                    width: base.implicitWidth * word.fill
                    height: base.implicitHeight
                    clip: true
                    Text {
                        text: word.text
                        color: theme.accent
                        font: base.font
                    }
                }
                Text {
                    id: space
                    visible: false
                    text: " "
                    font: base.font
                }
            }
        }
    }
}
