import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// Settings: language and intro, the song folders, importing from the inbox,
// the MIDI SoundFont, the checks, and the rare dangerous things at the end.
Drawer {
    id: sheet

    signal message(string text)
    signal confirm(string title, string text, string yes, var action)

    readonly property color muted: theme.colors.muted || theme.foreground
    readonly property var cfg: backend.config
    // Groups in the inbox the user unticked; everything else is imported.
    property var unticked: ({})

    function save(key, value) {
        const error = backend.setConfig(key, value)
        if (error !== "")
            message(qsTr("Could not save that setting"))
    }

    edge: win.rightToLeft ? Qt.LeftEdge : Qt.RightEdge
    width: Math.min(parent.width * 0.7, Math.max(620, parent.width * 0.5))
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
    onAboutToShow: page.forceActiveFocus()
    background: Rectangle { color: theme.colors.lighter_background || theme.background }

    component Heading: Label {
        Layout.topMargin: 20
        font.pixelSize: 18
        font.weight: Font.DemiBold
        color: theme.accent
    }
    component Note: Label {
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        color: sheet.muted
        font.pixelSize: 14
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 24
        spacing: 8
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignLeft
                text: qsTr("Settings")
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

        ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true

            ColumnLayout {
                id: page
                width: scroll.availableWidth
                spacing: 8

                // ------------------------------------------------ general
                Heading { text: qsTr("General"); Layout.topMargin: 0 }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 16
                    Label { text: qsTr("Language") }
                    ComboBox {
                        objectName: "language"
                        Layout.preferredWidth: 220
                        model: [{ code: "en", name: "English" }, { code: "tl", name: "Tagalog" }]
                        textRole: "name"
                        valueRole: "code"
                        currentIndex: sheet.cfg.lang === "tl" ? 1 : 0
                        Material.roundedScale: theme.radius
                        onActivated: sheet.save("lang", currentValue)
                    }
                    Label { text: qsTr("Intro screen (seconds)") }
                    SpinBox {
                        from: 0
                        to: 30
                        value: sheet.cfg.intro || 0
                        editable: true
                        Material.roundedScale: theme.radius
                        onValueModified: sheet.save("intro", value)
                    }
                }
                CheckBox {
                    text: qsTr("Hide duplicate songs (keep the best format)")
                    checked: !!sheet.cfg.dedupe
                    onToggled: sheet.save("dedupe", checked)
                }

                // ------------------------------------------------ library
                Heading { text: qsTr("Library") }
                Repeater {
                    model: sheet.cfg.folders || []
                    delegate: RowLayout {
                        id: folder
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 12
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignLeft
                                elide: Text.ElideMiddle
                                text: backend.displayPath(folder.modelData.path)
                                font.pixelSize: 15
                            }
                            Label {
                                text: ["#" + folder.modelData.start, folder.modelData.lang, folder.modelData.country].filter(s => s).join(" · ")
                                color: sheet.muted
                                font.pixelSize: 13
                            }
                        }
                        ToolButton {
                            icon.source: "qrc:/icons/x.svg"
                            icon.color: theme.foreground
                            focusPolicy: Qt.TabFocus
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Remove folder")
                            onClicked: {
                                const path = folder.modelData.path // the row may be gone by the time Remove is pressed
                                sheet.confirm(qsTr("Remove this folder?"),
                                              qsTr("Its songs leave the book until you add the folder again. Re-adding it with the same start number keeps their numbers."),
                                              qsTr("Remove"), () => backend.removeFolder(path))
                            }
                        }
                    }
                }
                Note {
                    visible: (sheet.cfg.folders || []).length === 0
                    text: qsTr("No folders yet. Add the folder your karaoke files live in.")
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 3
                    columnSpacing: 12
                    TextField {
                        id: folderPath
                        objectName: "folderPath"
                        Layout.columnSpan: 3
                        Layout.fillWidth: true
                        placeholderText: qsTr("Folder path")
                        Material.roundedScale: theme.radius
                    }
                    TextField {
                        id: folderStart
                        Layout.fillWidth: true
                        placeholderText: qsTr("Start number")
                        text: String(backend.nextStart())
                        validator: IntValidator { bottom: 1 }
                        Material.roundedScale: theme.radius
                    }
                    TextField {
                        id: folderLang
                        Layout.fillWidth: true
                        placeholderText: qsTr("Language code")
                        maximumLength: 8
                        Material.roundedScale: theme.radius
                    }
                    TextField {
                        id: folderCountry
                        Layout.fillWidth: true
                        placeholderText: qsTr("Country code")
                        maximumLength: 8
                        Material.roundedScale: theme.radius
                    }
                }
                RowLayout {
                    spacing: 12
                    Button {
                        id: addFolder
                        text: qsTr("Add folder & scan")
                        highlighted: true
                        enabled: folderPath.text.trim() !== ""
                        focusPolicy: Qt.TabFocus
                        Material.roundedScale: theme.radius
                        contentItem: Label {
                            text: addFolder.text
                            color: theme.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        onClicked: {
                            const error = backend.addFolder(folderPath.text, Number(folderStart.text) || 1, folderLang.text, folderCountry.text)
                            if (error === "notdir") {
                                sheet.message(qsTr("That folder does not exist"))
                                return
                            }
                            folderPath.text = folderLang.text = folderCountry.text = ""
                            folderStart.text = String(backend.nextStart())
                        }
                    }
                    Button {
                        text: qsTr("Scan for new songs")
                        flat: true
                        enabled: !backend.scanning
                        focusPolicy: Qt.TabFocus
                        Material.roundedScale: theme.radius
                        onClicked: backend.rescan()
                    }
                    Label {
                        objectName: "scanStatus"
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        color: backend.scanError !== "" ? (theme.colors.red || theme.accent) : sheet.muted
                        text: backend.scanError !== "" ? qsTr("Scan failed: %1").arg(backend.scanError)
                            : backend.scanning ? qsTr("Scanning… %1").arg(backend.scanCount)
                            : qsTr("%Ln songs in the book", "", backend.facets.total || 0)
                    }
                }

                // ------------------------------------------------ import
                Heading { text: qsTr("Import") }
                TextField {
                    Layout.fillWidth: true
                    placeholderText: qsTr("Inbox folder")
                    text: sheet.cfg.inbox || ""
                    Material.roundedScale: theme.radius
                    onEditingFinished: if (text !== (sheet.cfg.inbox || "")) sheet.save("inbox", text)
                }
                RowLayout {
                    spacing: 12
                    Button {
                        text: qsTr("Check inbox")
                        flat: true
                        enabled: !backend.importing
                        focusPolicy: Qt.TabFocus
                        Material.roundedScale: theme.radius
                        onClicked: { sheet.unticked = ({}); backend.checkInbox() }
                    }
                    Button {
                        id: importButton
                        text: qsTr("Import selected")
                        highlighted: true
                        enabled: !backend.importing && (backend.inbox.groups || []).length > 0
                        focusPolicy: Qt.TabFocus
                        Material.roundedScale: theme.radius
                        contentItem: Label {
                            text: importButton.text
                            color: theme.accentForeground
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        onClicked: {
                            const names = (backend.inbox.groups || []).map(g => g.name).filter(n => !sheet.unticked[n])
                            const error = backend.importInbox(names)
                            if (error === "busy")
                                sheet.message(qsTr("An import is already running."))
                            else if (error === "nothing")
                                sheet.message(qsTr("Select at least one item first."))
                            else if (error !== "")
                                sheet.message(error)
                        }
                    }
                }
                Note {
                    visible: backend.inbox.dest !== undefined
                    text: qsTr("Imported songs are moved into %1").arg(backend.displayPath(backend.inbox.dest || ""))
                }
                Repeater {
                    model: backend.inbox.groups || []
                    delegate: CheckBox {
                        required property var modelData
                        Layout.fillWidth: true
                        checked: !sheet.unticked[modelData.name]
                        text: modelData.name + "  ·  " + (modelData.kind === "cdg" ? qsTr("CD+G") : modelData.kind === "chorus" ? qsTr("Chorus folder") : qsTr("Song"))
                              + (modelData.hasLrc ? "  ·  " + qsTr("has lyrics") : "")
                        onToggled: {
                            const u = Object.assign({}, sheet.unticked)
                            if (checked)
                                delete u[modelData.name]
                            else
                                u[modelData.name] = true
                            sheet.unticked = u
                        }
                    }
                }
                Note {
                    visible: backend.inbox.inbox !== undefined && (backend.inbox.groups || []).length === 0
                    text: qsTr("Nothing to import in %1.").arg(backend.inbox.inbox || "")
                }
                Note {
                    visible: (backend.inbox.skipped || []).length > 0
                    text: qsTr("Skipped (no artist in the name): %1").arg((backend.inbox.skipped || []).join(", "))
                }
                Note {
                    visible: backend.importing
                    text: qsTr("Importing…")
                }
                Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignLeft
                    visible: backend.importLog.length > 0
                    wrapMode: Text.Wrap
                    text: backend.importLog.join("\n")
                    font.family: "monospace"
                    font.pixelSize: 13
                    color: sheet.muted
                }

                // ------------------------------------------------ audio
                Heading { text: qsTr("Audio") }
                TextField {
                    Layout.fillWidth: true
                    placeholderText: qsTr("SoundFont for MIDI")
                    text: sheet.cfg.soundfont || ""
                    Material.roundedScale: theme.radius
                    onEditingFinished: if (text !== (sheet.cfg.soundfont || "")) sheet.save("soundfont", text)
                }

                // ------------------------------------------------ checks
                Heading { text: qsTr("Diagnostics") }
                Button {
                    text: qsTr("Run checks")
                    flat: true
                    enabled: !backend.doctorRunning
                    focusPolicy: Qt.TabFocus
                    Material.roundedScale: theme.radius
                    onClicked: backend.runDoctor()
                }
                Label {
                    objectName: "doctor"
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignLeft
                    visible: text !== ""
                    wrapMode: Text.WrapAnywhere
                    text: backend.doctorReport
                    font.family: "monospace"
                    font.pixelSize: 13
                    textFormat: Text.PlainText
                }

                // ------------------------------------------------ advanced
                Heading { text: qsTr("Advanced") }
                Note { text: qsTr("Rebuilding renumbers every song: printed numbers stop working.") }
                RowLayout {
                    spacing: 12
                    TextField {
                        id: rebuildWord
                        Layout.preferredWidth: 260
                        placeholderText: qsTr("Type REBUILD to confirm")
                        Material.roundedScale: theme.radius
                    }
                    Button {
                        text: qsTr("Rebuild database")
                        enabled: rebuildWord.text.trim() === "REBUILD" && !backend.scanning
                        flat: true
                        focusPolicy: Qt.TabFocus
                        Material.foreground: theme.colors.red || theme.accent
                        Material.roundedScale: theme.radius
                        onClicked: {
                            rebuildWord.text = ""
                            backend.rebuild()
                            sheet.message(qsTr("Rebuilding the song book…"))
                        }
                    }
                }
                Button {
                    Layout.topMargin: 12
                    text: qsTr("Quit Kurakami")
                    flat: true
                    focusPolicy: Qt.TabFocus
                    Material.foreground: theme.colors.red || theme.accent
                    Material.roundedScale: theme.radius
                    onClicked: sheet.confirm(qsTr("Quit Kurakami?"), qsTr("Playback stops and the window closes."), qsTr("Quit"), () => Qt.quit())
                }
                Item { Layout.preferredHeight: 24 }
            }
        }
    }
}
