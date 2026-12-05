import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

// "Are you sure?" for what can't be undone: Enter says yes, Esc no.
Popup {
    id: confirm

    property string title: ""
    property string text: ""
    property string yes: ""
    property var action: null

    function ask(title, text, yes, action) {
        confirm.title = title
        confirm.text = text
        confirm.yes = yes
        confirm.action = action
        open()
    }
    function accept() {
        const fn = action
        action = null
        close()
        if (fn)
            fn()
    }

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
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        Label {
            text: confirm.title
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }
        Label {
            Layout.preferredWidth: 440
            wrapMode: Text.Wrap
            text: confirm.text
            color: theme.colors.muted || theme.foreground
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: 8
            Button {
                text: qsTr("Cancel")
                flat: true
                focusPolicy: Qt.TabFocus
                Material.roundedScale: theme.radius
                onClicked: confirm.close()
            }
            Button {
                id: yesButton
                text: confirm.yes
                highlighted: true
                focusPolicy: Qt.TabFocus
                Material.accent: theme.colors.red || theme.accent
                Material.roundedScale: theme.radius
                onClicked: confirm.accept()
                contentItem: Label {
                    text: yesButton.text
                    color: theme.background
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }
    }
}
