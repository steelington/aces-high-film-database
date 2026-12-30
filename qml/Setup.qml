import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

// Setting up, and later "My films and names": the films folders, the player's names, and adding the films. A new player
// sees it as three steps, in order, with the reason beside a step that can't be done yet.
Flickable {
    id: setup
    required property var theme
    required property var st
    property bool first: false              // nothing in the library yet
    required property var days              // Main's: two typed dates as {from, to}, or {bad: what is wrong}
    required property var niceDate
    signal askFolder()
    signal see()                            // done here: show me my films
    readonly property var ix: st.indexing || ({})
    readonly property var counts: st.counts || ({})
    readonly property string savedNames: (st.myNames || []).join(", ")
    readonly property bool working: ix.running === true
    function fileName(p) { return p ? p.split(/[\\\/]/).pop() : "" }
    function minutes(s) { const m = Math.max(1, Math.round(s / 60)); return m >= 60 ? Math.floor(m / 60) + " h " + (m % 60) + " min" : m + " min" }
    function count(n) { return Math.round(n || 0).toLocaleString(Qt.locale("en_US"), "f", 0) }
    // Which films to add, by date: kept in the library, so Add new films goes by it too.
    readonly property var range: st.addRange || ({})
    readonly property var spans: [{label: "All my films", months: 0}, {label: "The last month", months: 1}, {label: "The last 3 months", months: 3}, {label: "The last 6 months", months: 6},
                                  {label: "The last 12 months", months: 12}, {label: "The last 2 years", months: 24}, {label: "Between two dates...", months: -1}]
    readonly property int chosen: range.from || range.to ? spans.length - 1 : Math.max(0, spans.findIndex(s => s.months === (range.months || 0)))
    property string badDates: ""
    // Keeps what is chosen; false if a typed date can't be read.
    function keepRange() {
        badDates = ""
        const s = spans[which.currentIndex]
        if (s.months >= 0) { if (which.currentIndex !== chosen) core.invoke("setAddRange", s.months ? {months: s.months} : {}, "setup"); return true }
        const d = days(addFrom.text, addTo.text)
        if (d.bad) { badDates = d.bad; return false }
        if (d.from && d.to && d.from > d.to) { badDates = "The first date is after the second one."; return false }
        if (d.from !== (range.from || "") || d.to !== (range.to || "") || range.months) core.invoke("setAddRange", {from: d.from, to: d.to}, "setup")
        return true
    }
    contentHeight: steps.implicitHeight + 20; clip: true
    ScrollBar.vertical: ScrollBar {}

    component Step: Label { color: theme.cream; font.pixelSize: 18; font.bold: true; Layout.topMargin: 14 }
    component Note: Label { color: theme.muted; font.pixelSize: 14; wrapMode: Text.WordWrap; Layout.fillWidth: true }
    component Bar: ProgressBar { Layout.fillWidth: true; Layout.preferredHeight: 8; palette.dark: theme.green }

    ColumnLayout {
        id: steps
        width: Math.min(setup.width - 24, 820); x: Math.max(0, (setup.width - width) / 2); spacing: 8
        RowLayout {
            Layout.fillWidth: true; Layout.topMargin: 10
            Label { text: setup.first ? "Three steps to find any fight in your films" : "My films and names"; color: theme.cream; font.pixelSize: 24; font.bold: true; Layout.fillWidth: true }
            Button { visible: setup.first; text: "Help"; onClicked: core.openHelp() }
        }
        Note { visible: setup.first; text: "AH Film Database looks through each of your films once. After that you can find a fight, press Play, and the film viewer opens at that moment. Your films are never changed." }

        Step { text: "1.  Where are your films?" }
        Repeater {
            model: st.folders || []
            RowLayout {
                Layout.fillWidth: true; spacing: 6
                Label { text: modelData; color: theme.text; elide: Text.ElideMiddle; Layout.fillWidth: true }
                Button { text: "Remove"; implicitHeight: 30; enabled: !setup.working; onClicked: core.invoke("removeFolder", {path: modelData}, "setup")
                         ToolTip.visible: hovered; ToolTip.text: "Stop looking in this folder. The films themselves aren't touched." }
            }
        }
        RowLayout {
            spacing: 8
            Go { visible: !!st.suggestedFolder && (st.folders || []).length === 0; text: "Use " + st.suggestedFolder; onClicked: core.invoke("addFolder", {path: st.suggestedFolder}, "setup") }
            Button { visible: !!st.suggestedFolder && (st.folders || []).length > 0; text: "Add " + st.suggestedFolder; onClicked: core.invoke("addFolder", {path: st.suggestedFolder}, "setup") }
            Button { text: (st.folders || []).length ? "Add another folder..." : st.suggestedFolder ? "Choose a different folder..." : "Choose a folder..."; onClicked: setup.askFolder() }
        }
        Note { text: "Usually the films folder inside your Aces High III folder. Folders inside it are included." }

        Step { text: "2.  Your pilot name in the game" }
        TextField { id: names; Layout.fillWidth: true; Layout.maximumWidth: 420; text: setup.savedNames; placeholderText: "For example: Redbaron, Redbaron2"
                    onEditingFinished: if (text !== setup.savedNames) core.invoke("setMyNames", {names: text}, "names") }
        Note { text: "So it knows which kills and sorties are yours. If you've flown under other names, add them too, with commas between." }

        Step { text: "3.  Add your films" }
        RowLayout {
            spacing: 8
            Label { text: "Which ones?"; color: theme.text }
            ComboBox { id: which; implicitWidth: 210; enabled: !setup.working; model: setup.spans; textRole: "label"; currentIndex: setup.chosen
                       onActivated: { if (setup.spans[currentIndex].months < 0) addFrom.forceActiveFocus(); else setup.keepRange() } }
            TextField { id: addFrom; visible: setup.spans[which.currentIndex].months < 0; enabled: !setup.working; implicitWidth: 120; placeholderText: "1 Mar 2024"; text: setup.range.from ? setup.niceDate(setup.range.from) : ""; onEditingFinished: setup.keepRange() }
            Label { visible: addFrom.visible; text: "to"; color: theme.text }
            TextField { id: addTo; visible: addFrom.visible; enabled: !setup.working; implicitWidth: 120; placeholderText: "today"; text: setup.range.to ? setup.niceDate(setup.range.to) : ""; onEditingFinished: setup.keepRange() }
        }
        Label { visible: setup.badDates !== ""; text: setup.badDates; color: theme.amber; font.pixelSize: 14 }
        Note { text: "The newest are added first. The dates are the files' own, usually the day you recorded them. You can add the rest later: choose All my films and add again." }
        CheckBox { id: deep; text: "Also work out which kills happened near you (slow)"; enabled: !setup.working }
        Note { Layout.leftMargin: 34; Layout.topMargin: -6
               text: "A film holds the kill messages of the whole arena, and most of those fights were too far away to be in it. This finds the ones that are: about 30 seconds a film, so it can run overnight. You can do it later." }
        RowLayout {
            spacing: 12
            Go {
                id: add
                text: setup.working ? "Stop" : setup.first ? "Add my films" : "Add new films"; implicitHeight: 42; implicitWidth: 170
                enabled: setup.working || (!st.busy && (st.folders || []).length > 0)
                onClicked: { if (!setup.working && !setup.keepRange()) return
                             if (!setup.working && names.text !== setup.savedNames) core.invoke("setMyNames", {names: names.text}, "names")
                             core.invoke(setup.working ? "stopIndex" : "index", {deep: deep.checked}, "setup") }
            }
            Label { visible: !add.enabled && !st.busy; text: "First choose where your films are (step 1)."; color: theme.amber; font.pixelSize: 14 }
            Label { visible: add.enabled && !setup.working && names.text.trim() === ""; text: "Without your name (step 2) it can't show your own kills and sorties."; color: theme.amber; font.pixelSize: 14 }
            Button { visible: !setup.first && !setup.working; text: "Back to my films"; implicitHeight: 42; onClicked: setup.see() }
        }
        Note { visible: !setup.working; text: "Close Aces High first. The film viewer starts by itself, out of the way, and reads each new film: about 4 seconds each. You can stop at any time and carry on later." }

        // The work, a bar for each part of it.
        ColumnLayout {
            visible: setup.working; Layout.fillWidth: true; spacing: 6
            Label { color: theme.text; text: ix.phase === "finding" ? "Finding your films... " + count(ix.found) + " so far"
                                           : "Checking which are new: " + count(Math.min(ix.checked || 0, ix.found || 0)) + " of " + count(ix.found) }
            Bar { indeterminate: ix.phase === "finding"; from: 0; to: Math.max(1, ix.found || 0); value: ix.phase === "reading" ? (ix.found || 0) : (ix.checked || 0) }
            Label { color: ix.phase === "reading" ? theme.text : theme.muted
                    text: ix.phase === "deep" || ix.phase === "shots" ? "Films added" : ix.phase !== "reading" ? "Adding the new ones: waiting"
                          : "Adding the new ones: " + count(ix.read) + " of " + count(ix.toRead) + ((ix.toRead || 0) > (ix.read || 0) ? ", about " + minutes(ix.secondsLeft || 0) + " left" : "") }
            Bar { from: 0; to: Math.max(1, ix.toRead || 0); value: ix.phase === "reading" ? (ix.read || 0) : ix.phase === "deep" || ix.phase === "shots" ? to : 0 }
            Label { visible: (ix.shotsTotal || 0) > 0; color: ix.phase === "shots" ? theme.text : theme.muted
                    text: "Measuring how hard your shots were: " + count(ix.shotsDone) + " of " + count(ix.shotsTotal) + " films" + (ix.phase === "shots" && (ix.shotsSecondsLeft || 0) > 60 ? ", about " + minutes(ix.shotsSecondsLeft) + " left" : "") }
            Bar { visible: (ix.shotsTotal || 0) > 0; from: 0; to: Math.max(1, ix.shotsTotal || 0); value: ix.shotsDone || 0 }
            Label { visible: ix.deep === true; color: ix.phase === "deep" ? theme.text : theme.muted
                    text: ix.phase !== "deep" ? "Working out the kills near you: waiting"
                          : "Working out the kills near you: " + count(ix.deepDone) + " of " + count(ix.deepTotal) + ((ix.deepTotal || 0) > (ix.deepDone || 0) ? ", about " + minutes(ix.deepSecondsLeft || 0) + " left" : "") }
            Bar { visible: ix.deep === true; from: 0; to: Math.max(1, ix.deepTotal || 0); value: ix.deepDone || 0 }
            Note { text: fileName(ix.current) + "\n" + count(ix.indexed) + " added, " + (ix.updated ? count(ix.updated) + " brought up to date, " : "") + count(ix.skipped) + " already known, " + count(ix.failed) + " couldn't be read" }
            Note { text: "You can search the films already added while this runs. Play works again when it's done." }
        }
        Note { visible: !setup.working && !setup.first
               text: count(counts.films) + " films in the library" + ((counts.files || 0) > (counts.films || 0) ? " (" + count(counts.files) + " files: some are copies of the same film)" : "")
                     + (counts.failed ? ". " + count(counts.failed) + " files couldn't be read" : "")
                     + (ix.left ? ". " + count(ix.left) + (ix.left === 1 ? " film was" : " films were") + " left out, outside the dates chosen in step 3" : "")
                     + ". Kills near you worked out for " + count(counts.deep) + " of them." }

        Step { text: "Film viewer"; font.pixelSize: 15 }
        RowLayout {
            Layout.fillWidth: true; spacing: 8
            Label { Layout.fillWidth: true; elide: Text.ElideMiddle; font.pixelSize: 14; color: st.viewerFound ? theme.muted : theme.amber
                    text: st.viewerFound ? st.viewerPath : "Not found. Choose ahfilm.exe: it's in the ah64 folder inside your Aces High III folder." }
            Button { text: st.viewerFound ? "Change..." : "Choose..."; implicitHeight: 30; highlighted: !st.viewerFound; enabled: !setup.working && !st.busy; onClicked: viewerDialog.open() }
        }
        Note { visible: st.viewerTooOld === true; color: theme.amber
               text: "This film viewer is too old to add films. Update Aces High III, then try again. Searching and playing still work." }
    }
    FileDialog { id: viewerDialog; title: "Choose the film viewer, ahfilm.exe"; nameFilters: ["Aces High film viewer (ahfilm*.exe)"]
                 onAccepted: core.invoke("setViewer", {path: selectedFile.toString()}, "setup") }
}
