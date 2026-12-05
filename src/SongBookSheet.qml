import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// The song book: search every song, filter by language or by missing lyrics,
// reserve with Enter (Shift+Enter sings it next), L finds its lyrics.
Drawer {
    id: sheet

    signal reserve(var song, bool top)
    signal findLyrics(var song)

    readonly property color muted: theme.colors.muted || theme.foreground
    readonly property var selectedLangs: backend.config.lang_filter || []

    function focusSearch() {
        search.forceActiveFocus()
        search.selectAll()
    }
    function move(d) {
        if (list.count === 0)
            return
        list.currentIndex = list.currentIndex < 0 ? (d > 0 ? 0 : list.count - 1)
                                                  : Math.max(0, Math.min(list.count - 1, list.currentIndex + d))
        list.positionViewAtIndex(list.currentIndex, ListView.Contain)
        list.forceActiveFocus() // arrows hand the keyboard to the list, so L and H work
    }
    function current() { return backend.songs.at(Math.max(0, list.currentIndex)) }
    function reserveCurrent(top) {
        if (list.count > 0)
            sheet.reserve(current(), top)
    }
    function lyricsForCurrent() {
        if (list.currentIndex >= 0)
            sheet.findLyrics(current())
    }
    // A folder's language code as a name: the language alone, not the
    // country Qt picks for it ("en" is English, not American English).
    function langName(code) {
        const names = { en: "English", tl: "Tagalog", fil: "Filipino" }
        const c = String(code).toLowerCase()
        if (names[c])
            return names[c]
        const locale = Qt.locale(c)
        return locale.name !== "C" && locale.nativeLanguageName ? locale.nativeLanguageName : code
    }

    edge: win.rightToLeft ? Qt.LeftEdge : Qt.RightEdge
    width: Math.min(parent.width * 0.62, Math.max(560, parent.width * 0.46))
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
    // Before the slide-in, so letters typed right after / land in the search.
    onAboutToShow: {
        backend.songs.reload()
        list.currentIndex = -1
        focusSearch()
    }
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
                text: qsTr("Song book")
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
        TextField {
            id: search
            objectName: "search"
            Layout.fillWidth: true
            placeholderText: qsTr("Search songs")
            Material.roundedScale: theme.radius
            onTextChanged: searchDelay.restart()
            Timer { id: searchDelay; interval: 120; onTriggered: { backend.songs.text = search.text.trim(); list.currentIndex = -1 } }
        }
        Flow {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: backend.facets.lang || []
                delegate: Button {
                    required property string modelData
                    text: sheet.langName(modelData)
                    checkable: true
                    checked: sheet.selectedLangs.indexOf(modelData) >= 0
                    flat: !checked
                    focusPolicy: Qt.TabFocus
                    Material.roundedScale: theme.radius
                    onClicked: backend.toggleLangFilter(modelData)
                }
            }
            Button {
                objectName: "missingOnly"
                text: qsTr("Missing lyrics (%1)").arg(backend.facets.missing || 0)
                checkable: true
                checked: backend.songs.missing
                flat: !checked
                focusPolicy: Qt.TabFocus
                Material.roundedScale: theme.radius
                onClicked: backend.songs.missing = !backend.songs.missing
            }
        }

        ListView {
            id: list
            objectName: "songs"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: backend.songs
            currentIndex: -1
            keyNavigationEnabled: false
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            onAtYEndChanged: if (atYEnd && backend.songs.more) backend.songs.loadMore()

            delegate: ItemDelegate {
                id: row
                required property int index
                required property var songId
                required property var number
                required property string title
                required property string artist
                required property string lang
                required property string lyrics
                readonly property var song: ({ id: songId, number: number, title: title, artist: artist, lang: lang, lyrics: lyrics })
                width: ListView.view.width
                height: ListView.isCurrentItem ? 104 : 60
                focusPolicy: Qt.NoFocus
                highlighted: ListView.isCurrentItem
                onClicked: list.currentIndex = index
                onDoubleClicked: sheet.reserve(song, false)
                background: Rectangle {
                    radius: theme.radius
                    color: row.highlighted ? (theme.colors.selection || theme.accent) : row.hovered ? Qt.alpha(theme.foreground, 0.06) : "transparent"
                }
                contentItem: ColumnLayout {
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 12
                        Label {
                            Layout.preferredWidth: 72
                            text: String(row.number)
                            color: theme.accent
                            font.pixelSize: 17
                            font.weight: Font.Bold
                            font.features: { "tnum": 1 }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                horizontalAlignment: Text.AlignLeft // explicit, so mirroring right-aligns it
                                text: row.title
                                font.pixelSize: 16
                                font.weight: Font.DemiBold
                            }
                            Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                horizontalAlignment: Text.AlignLeft
                                text: [row.artist, row.lang ? sheet.langName(row.lang) : ""].filter(s => s).join(" · ")
                                color: sheet.muted
                                font.pixelSize: 14
                            }
                        }
                        LyricsBadge { status: row.lyrics }
                    }
                    RowLayout {
                        Layout.leftMargin: 84
                        visible: row.highlighted
                        spacing: 8
                        Button {
                            id: addButton
                            text: qsTr("Add to queue")
                            highlighted: true
                            focusPolicy: Qt.TabFocus
                            Material.roundedScale: theme.radius
                            onClicked: sheet.reserve(row.song, false)
                            contentItem: Label {
                                text: addButton.text
                                color: theme.accentForeground
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                            }
                        }
                        Button {
                            text: qsTr("Sing next")
                            flat: true
                            focusPolicy: Qt.TabFocus
                            Material.roundedScale: theme.radius
                            onClicked: sheet.reserve(row.song, true)
                        }
                        Button {
                            text: qsTr("Find lyrics")
                            flat: true
                            focusPolicy: Qt.TabFocus
                            Material.roundedScale: theme.radius
                            onClicked: sheet.findLyrics(row.song)
                        }
                    }
                }
            }
            Label {
                anchors.centerIn: parent
                visible: list.count === 0
                text: qsTr("No songs match")
                color: sheet.muted
                font.pixelSize: 16
            }
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignLeft
            wrapMode: Text.Wrap
            text: qsTr("↑↓ select · Enter add to queue · Shift+Enter sing next · L find lyrics")
            color: sheet.muted
            font.pixelSize: 13
        }
    }
}
