import QtQuick
import QtQuick.Controls

// What the marks on a film's strip (Strip.qml) mean, drawn the same way.
Row {
    id: legend
    property bool all: true                 // the films table: also the marks it needs; a film's own page (false) has more of his moments
    spacing: 18
    component Mark: Row {
        property alias text: words.text
        property bool up: true
        property int tall: 8
        property bool faint: false
        property bool square: false
        property color color: up ? "#10b981" : "#e5484d"
        spacing: 6
        Item {
            width: 16; height: 22; anchors.verticalCenter: parent.verticalCenter; opacity: faint ? 0.45 : 1
            Rectangle { width: 16; height: 1; y: 11; color: "#5b6675" }
            Rectangle { visible: !faint; x: square ? 5 : 7; width: square ? 6 : 2; height: square ? 6 : tall; y: square ? 8.5 : up ? 11 - tall : 12; color: parent.parent.color }
        }
        Label { id: words; anchors.verticalCenter: parent.verticalCenter; color: "#a7afbc"; font.pixelSize: 14 }
    }
    Mark { text: "your kill"; tall: 6 }
    Mark { text: "several close together"; tall: 11; visible: legend.all }
    Mark { text: "you were shot down"; up: false; tall: 6 }
    Mark { text: "your assist"; tall: 5; color: "#8fd9bd"; visible: !legend.all }
    Mark { text: "you crashed or bailed"; up: false; tall: 6; color: "#f0883e"; visible: !legend.all }
    Mark { text: "a collision"; square: true; color: "#f5d90a"; visible: !legend.all }
    Mark { text: "faint: your kills aren't known"; faint: true; visible: legend.all }
}
