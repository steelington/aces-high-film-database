import QtQuick
import QtQuick.Controls

// The one button on a page that does the main thing.
Button {
    implicitHeight: 38; leftPadding: 20; rightPadding: 20; font.bold: true; opacity: enabled ? 1 : 0.45
    background: Rectangle { radius: 4; color: parent.down || parent.hovered ? "#5d7053" : "#4a5a42" }
}
