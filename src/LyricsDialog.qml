import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "format.js" as Format

// Find a song's lyrics on lrclib.net and pick one, or have speech
// recognition time them (or write them down) from the song's own audio.
Popup {
    id: dialog

    signal message(string text)

    property var song: ({})
    readonly property color muted: theme.colors.muted || theme.foreground
    readonly property var search: backend.lyricsSearch
    readonly property bool mine: search.songId === song.id
    readonly property var timing: backend.timing
    readonly property bool timingMine: timing.id === song.id
    readonly property var speechLangs: [
        { code: "auto", name: qsTr("Detect") }, { code: "en", name: "English" }, { code: "it", name: "Italiano" },
        { code: "tl", name: "Tagalog" }, { code: "es", name: "Español" }, { code: "fr", name: "Français" },
        { code: "de", name: "Deutsch" }, { code: "pt", name: "Português" }, { code: "ja", name: "日本語" }, { code: "ko", name: "한국어" }
    ]

    function openFor(s) {
        song = s
        artist.text = s.artist || ""
        title.text = s.title || ""
        const code = String(s.lang || "").toLowerCase()
        const i = speechLangs.findIndex(l => l.code === code)
        speechLang.currentIndex = i >= 0 ? i : 0
        open()
        runSearch()
    }
    function runSearch() {
        backend.searchLyrics(song.id, artist.text.trim(), title.text.trim())
    }
    function use(index) {
        const r = backend.saveLyrics(song.id, index)
        if (r.ok) {
            message(qsTr("Lyrics saved"))
            close()
        } else {
            message(qsTr("Could not save the lyrics. Try another match."))
        }
    }
    function statusText() {
        if (!mine)
            return ""
        if (search.running)
            return qsTr("Searching…")
        if (search.error === "network")
            return qsTr("Check your internet connection and try again.")
        if (search.error === "timeout")
            return qsTr("The lyrics search took too long. Try again, or search with only the title.")
        if (search.error)
            return qsTr("The lyrics service did not answer. Try again, or search with only the title.")
        if ((search.candidates || []).length === 0)
            return qsTr("No matches. Try only the title.")
        return ""
    }
    function speechNote() {
        if (song.kind !== "audio" && song.kind !== "video")
            return qsTr("Only for audio and video songs: this one carries its own lyrics.")
        if (!backend.whisperReady)
            return qsTr("Not installed. Run kurakami --setup-whisper once (about 1 GB, everything stays on this computer).")
        return song.lyrics === "none"
            ? qsTr("This song has no lyrics: listens to it on this computer and writes down what is sung, word-timed. Some words may be wrong. Takes about a minute.")
            : qsTr("Listens to the song on this computer and times the lyrics it already has, word by word. Takes about a minute.")
    }
    function speechStatus() {
        if (!timingMine)
            return ""
        if (timing.running)
            return qsTr("Listening… this takes about a minute. You can close this window meanwhile.")
        if (timing.error)
            return qsTr("Speech recognition failed: %1").arg(timing.error)
        if (timing.result === "timed")
            return qsTr("Lyrics timed: %1% of the words heard").arg(Math.round((timing.share || 0) * 100))
        if (timing.result === "transcribed")
            return qsTr("Lyrics written down from the audio: some words may be wrong")
        return ""
    }
    function startSpeech() {
        const error = backend.timeLyrics(song.id, speechLangs[speechLang.currentIndex].code)
        if (error === "busy")
            message(qsTr("Another song is being timed. Try again in a minute."))
    }

    anchors.centerIn: Overlay.overlay
    width: Math.min(parent.width - 80, 860)
    height: Math.min(parent.height - 80, 760)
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
    padding: 24
    closePolicy: Popup.CloseOnPressOutside
    onAboutToShow: artist.forceActiveFocus()
    background: Rectangle {
        color: theme.colors.lighter_background || theme.background
        border.color: theme.colors.selection || theme.accent
        radius: theme.radius
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Find lyrics")
                font.pixelSize: 22
                font.weight: Font.DemiBold
            }
            ToolButton {
                icon.source: "qrc:/icons/x.svg"
                icon.color: theme.foreground
                focusPolicy: Qt.NoFocus
                onClicked: dialog.close()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Close") + "  Esc"
            }
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignLeft
            elide: Text.ElideRight
            text: qsTr("No. %1").arg(dialog.song.number) + " · " + Format.songLine(dialog.song)
            color: dialog.muted
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            TextField {
                id: artist
                objectName: "lyricsArtist"
                Layout.fillWidth: true
                placeholderText: qsTr("Artist")
                Material.roundedScale: theme.radius
                onAccepted: dialog.runSearch()
            }
            TextField {
                id: title
                Layout.fillWidth: true
                placeholderText: qsTr("Title")
                Material.roundedScale: theme.radius
                onAccepted: dialog.runSearch()
                Keys.onDownPressed: if (results.count) { results.currentIndex = 0; results.forceActiveFocus() }
            }
            Button {
                id: searchButton
                text: qsTr("Search")
                highlighted: true
                enabled: !(dialog.mine && dialog.search.running)
                focusPolicy: Qt.TabFocus
                Material.roundedScale: theme.radius
                onClicked: dialog.runSearch()
                contentItem: Label {
                    text: searchButton.text
                    color: theme.accentForeground
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
        Label {
            objectName: "lyricsStatus"
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignLeft
            visible: text !== ""
            wrapMode: Text.Wrap
            text: dialog.statusText()
            color: dialog.mine && dialog.search.error ? (theme.colors.red || theme.accent) : dialog.muted
        }

        ListView {
            id: results
            objectName: "candidates"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 6
            model: dialog.mine ? (dialog.search.candidates || []) : []
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            Keys.onReturnPressed: dialog.use(currentIndex)
            Keys.onEnterPressed: dialog.use(currentIndex)
            Keys.onUpPressed: currentIndex > 0 ? decrementCurrentIndex() : title.forceActiveFocus()
            Keys.onDownPressed: incrementCurrentIndex()
            delegate: ItemDelegate {
                id: cand
                required property var modelData
                required property int index
                width: ListView.view.width
                focusPolicy: Qt.NoFocus
                highlighted: ListView.isCurrentItem && results.activeFocus
                onClicked: dialog.use(index)
                background: Rectangle {
                    radius: theme.radius
                    color: cand.highlighted ? (theme.colors.selection || theme.accent) : cand.hovered ? Qt.alpha(theme.foreground, 0.08) : Qt.alpha(theme.foreground, 0.04)
                }
                contentItem: ColumnLayout {
                    spacing: 2
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Label {
                            Layout.fillWidth: true
                            horizontalAlignment: Text.AlignLeft
                            elide: Text.ElideRight
                            text: Format.songLine(cand.modelData) + (cand.modelData.album ? "  ·  " + cand.modelData.album : "")
                            font.weight: Font.DemiBold
                        }
                        Label {
                            text: cand.modelData.synced ? qsTr("synced") : qsTr("plain")
                            color: cand.modelData.synced ? (theme.colors.green || theme.accent) : (theme.colors.yellow || theme.accent)
                            font.pixelSize: 13
                        }
                        Label {
                            visible: cand.modelData.delta !== undefined && cand.modelData.delta !== null
                            text: qsTr("Δ %1 s").arg(Math.round(cand.modelData.delta || 0))
                            color: dialog.muted
                            font.pixelSize: 13
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        maximumLineCount: 2
                        wrapMode: Text.Wrap
                        text: (cand.modelData.preview || []).join(" / ")
                        color: dialog.muted
                        font.pixelSize: 13
                    }
                }
            }
        }

        // Speech recognition.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: speech.implicitHeight + 24
            radius: theme.radius
            color: Qt.alpha(theme.foreground, 0.04)
            ColumnLayout {
                id: speech
                anchors.fill: parent
                anchors.margins: 12
                spacing: 6
                Label {
                    text: qsTr("Time with speech recognition")
                    font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignLeft
                    wrapMode: Text.Wrap
                    text: dialog.speechNote()
                    color: dialog.muted
                    font.pixelSize: 13
                }
                RowLayout {
                    spacing: 12
                    visible: (dialog.song.kind === "audio" || dialog.song.kind === "video") && backend.whisperReady
                    Label { text: qsTr("Sung in") }
                    ComboBox {
                        id: speechLang
                        Layout.preferredWidth: 200
                        model: dialog.speechLangs
                        textRole: "name"
                        valueRole: "code"
                        Material.roundedScale: theme.radius
                    }
                    Button {
                        text: qsTr("Listen and time")
                        enabled: !dialog.timing.running
                        flat: true
                        focusPolicy: Qt.TabFocus
                        Material.roundedScale: theme.radius
                        onClicked: dialog.startSpeech()
                    }
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignLeft
                    visible: text !== ""
                    wrapMode: Text.Wrap
                    text: dialog.speechStatus()
                    color: dialog.timingMine && dialog.timing.error ? (theme.colors.red || theme.accent) : theme.accent
                    font.pixelSize: 13
                }
            }
        }
    }
}
