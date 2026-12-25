import QtQuick
import QtQuick.Controls

// What the marks on a film's strip (Strip.qml) mean, drawn the same way.
Row {
    id: legend
    property bool all: true                 // also the marks only the films table has room to need
    spacing: 18
    component Mark: Row {
        property alias text: words.text
        property bool up: true
        property int tall: 8
        property bool faint: false
        spacing: 6
        Item {
            width: 16; height: 22; anchors.verticalCenter: parent.verticalCenter; opacity: faint ? 0.45 : 1
            Rectangle { width: 16; height: 1; y: 11; color: "#5b6675" }
            Rectangle { visible: !faint; x: 7; width: 2; height: tall; y: up ? 11 - tall : 12; color: up ? "#10b981" : "#e5484d" }
        }
        Label { id: words; anchors.verticalCenter: parent.verticalCenter; color: "#a7afbc"; font.pixelSize: 14 }
    }
    Mark { text: "your kill"; tall: 6 }
    Mark { text: "several close together"; tall: 11; visible: legend.all }
    Mark { text: "you were shot down"; up: false; tall: 6 }
    Mark { text: "faint: your kills aren't known"; faint: true; visible: legend.all }
}
