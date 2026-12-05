import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Nobody is singing: type a song's number (the big box) or pick it from the
// book beside it. The book runs in number order and follows the number being
// typed, jumping ahead when that number is past what is loaded.
Item {
    id: idle

    property string entry: ""
    property real unit: 12
    signal reserveRequested(var song)

    readonly property color muted: theme.colors.muted || theme.foreground
    readonly property var preview: entry !== "" ? backend.songByNumber(Number(entry)) : ({})
    readonly property bool found: preview.id !== undefined

    // The typed number in the book: highlight it, or move the book there.
    function follow() {
        const n = Number(entry)
        if (entry === "") {
            book.currentIndex = -1
            if (backend.book.from >= 0)
                backend.book.startAt(-1) // back to the start of the book
            return
        }
        const row = backend.book.rowOfNumber(n)
        if (row >= 0) {
            book.currentIndex = row
            book.positionViewAtIndex(row, ListView.Center)
            return
        }
        book.currentIndex = -1
        if (found)
            jump.restart() // wait for the next digit before moving the book
    }
    onEntryChanged: follow()
    Timer {
        id: jump
        interval: 250
        onTriggered: {
            if (idle.found && backend.book.rowOfNumber(Number(idle.entry)) < 0) {
                backend.book.startAt(Number(idle.entry))
                idle.follow()
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: idle.unit * 3
        spacing: idle.unit * 3

        // ---------------------------------------------------------------- the number
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: idle.unit * 1.4

            Item { Layout.fillHeight: true }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Song number")
                color: idle.muted
                font.pixelSize: idle.unit * 1.5
            }
            Rectangle {
                objectName: "numberBox"
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: Math.max(idle.unit * 26, digits.implicitWidth + idle.unit * 4)
                Layout.preferredHeight: idle.unit * 9
                radius: theme.radius
                color: theme.colors.lighter_background || theme.background
                border.width: 2
                border.color: idle.entry !== "" ? theme.accent : (theme.colors.selection || idle.muted)

                Label {
                    id: digits
                    objectName: "entry"
                    anchors.centerIn: parent
                    text: idle.entry
                    font.pixelSize: idle.unit * 6
                    font.weight: Font.Bold
                    font.features: { "tnum": 1 }
                }
                // A caret, so the box reads as the place to type.
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    x: idle.entry !== "" ? digits.x + digits.width + idle.unit * 0.4 : (parent.width - width) / 2
                    width: Math.max(2, idle.unit * 0.25)
                    height: idle.unit * 5
                    color: theme.accent
                    SequentialAnimation on opacity {
                        loops: Animation.Infinite
                        running: idle.visible
                        NumberAnimation { to: 0; duration: 530; easing.type: Easing.InOutQuad }
                        NumberAnimation { to: 1; duration: 530; easing.type: Easing.InOutQuad }
                    }
                }
            }
            // What the number is.
            ColumnLayout {
                objectName: "preview"
                Layout.fillWidth: true
                // A fixed height, so the number box stays put as songs show here.
                Layout.fillHeight: false
                Layout.minimumHeight: idle.unit * 8
                Layout.maximumHeight: idle.unit * 8
                spacing: idle.unit * 0.3
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    visible: idle.found
                    text: idle.preview.title || ""
                    font.pixelSize: idle.unit * 2.4
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    visible: idle.found
                    text: idle.preview.artist || ""
                    color: idle.muted
                    font.pixelSize: idle.unit * 1.6
                }
                LyricsBadge {
                    Layout.alignment: Qt.AlignHCenter
                    visible: idle.found
                    status: idle.preview.lyrics || ""
                    size: Math.max(14, idle.unit * 1.2)
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    visible: idle.entry !== "" && !idle.found
                    text: qsTr("No song with that number")
                    color: theme.colors.red || theme.accent
                    font.pixelSize: idle.unit * 1.5
                }
            }
            Item { Layout.fillHeight: true }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("Press / to browse the song book")
                color: idle.muted
                font.pixelSize: idle.unit * 1.2
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: qsTr("H for keyboard shortcuts")
                color: idle.muted
                font.pixelSize: idle.unit * 1.1
            }
        }

        // ---------------------------------------------------------------- the book
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: Math.min(idle.unit * 46, idle.width * 0.42)
            radius: theme.radius
            color: theme.colors.lighter_background || theme.background

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: idle.unit * 1.4
                spacing: idle.unit * 0.6

                Label {
                    text: qsTr("Song book")
                    font.pixelSize: idle.unit * 1.8
                    font.weight: Font.DemiBold
                }
                Label {
                    objectName: "songCount"
                    text: backend.scanning ? qsTr("Scanning… %1").arg(backend.scanCount)
                                           : qsTr("%Ln songs in the book", "", backend.facets.total || 0)
                    color: idle.muted
                    font.pixelSize: idle.unit * 1.1
                }
                ListView {
                    id: book
                    objectName: "book"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.topMargin: idle.unit * 0.4
                    clip: true
                    model: backend.book
                    currentIndex: -1
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    onAtYEndChanged: if (atYEnd && backend.book.more) backend.book.loadMore()
                    Connections {
                        target: backend.book
                        function onCountChanged() { idle.follow() }
                    }

                    delegate: ItemDelegate {
                        id: row
                        required property int index
                        required property var songId
                        required property var number
                        required property string title
                        required property string artist
                        required property string lyrics
                        width: ListView.view.width
                        height: idle.unit * 4.2
                        focusPolicy: Qt.NoFocus
                        highlighted: ListView.isCurrentItem
                        onClicked: idle.reserveRequested({ id: row.songId, number: row.number, title: row.title, artist: row.artist })
                        background: Rectangle {
                            radius: theme.radius
                            color: row.highlighted ? (theme.colors.selection || theme.accent) : row.hovered ? Qt.alpha(theme.foreground, 0.06) : "transparent"
                        }
                        contentItem: RowLayout {
                            spacing: idle.unit
                            Label {
                                Layout.preferredWidth: idle.unit * 6
                                text: String(row.number)
                                color: theme.accent
                                font.pixelSize: idle.unit * 1.4
                                font.weight: Font.Bold
                                font.features: { "tnum": 1 }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 0
                                Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    horizontalAlignment: Text.AlignLeft
                                    text: row.title
                                    font.pixelSize: idle.unit * 1.3
                                    font.weight: Font.DemiBold
                                }
                                Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    horizontalAlignment: Text.AlignLeft
                                    text: row.artist
                                    color: idle.muted
                                    font.pixelSize: idle.unit * 1.1
                                }
                            }
                            LyricsBadge { status: row.lyrics; compact: true }
                        }
                    }
                    Label {
                        anchors.centerIn: parent
                        width: parent.width * 0.9
                        visible: book.count === 0
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: idle.muted
                        font.pixelSize: idle.unit * 1.3
                        text: (backend.facets.total || 0) === 0 ? qsTr("No songs yet. Press S to add a folder in Settings.")
                                                                : qsTr("No songs match")
                    }
                }
            }
        }
    }
}
