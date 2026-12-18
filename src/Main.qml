import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Pdf

ApplicationWindow {
    id: win
    width: 960
    height: 680
    minimumWidth: 640
    minimumHeight: 460
    visible: true
    title: reading ? backend.bookTitle + " — Blitz" : "Blitz"
    color: theme.background

    Material.theme: theme.dark ? Material.Dark : Material.Light
    Material.background: theme.background
    Material.foreground: theme.foreground
    Material.accent: theme.accent
    Material.roundedScale: theme.radius

    property bool helpVisible: false
    property bool reading: false
    property bool speedMode: true
    property bool playing: false
    property int pos: 0
    // Letter keys must still type into the feed URL field.
    property bool typing: urlField.activeFocus || searchField.activeFocus

    Settings { property alias wpm: wpmSlider.value }

    Connections {
        target: backend
        function onProgressLoaded(page) {
            win.pos = backend.firstWordOfPage(page)
            if (!win.speedMode)
                pdfView.goToPage(page)
        }
        function onBookChanged() { win.reading = true; win.pos = 0; win.playing = false; win.speedMode = backend.wordCount > 0 }
    }

    // The page Kavita should show as read; the last word counts as the whole book.
    property int readingPage: !reading ? -1
        : !speedMode ? pdfView.currentPage
        : pos >= backend.wordCount - 1 ? pdfDoc.pageCount
        : backend.pageOfWord(pos)
    onReadingPageChanged: backend.saveProgress(readingPage)

    // Speech reads one sentence ahead of the flash: the timer holds on the
    // sentence's last word until the voice finishes, then the next one starts.
    property int speechEnd: 0
    function speakFrom() {
        if (!playing || !tts.enabled)
            return
        speechEnd = backend.sentenceEnd(pos)
        tts.speak(backend.text(pos, speechEnd), wpmSlider.value)
    }
    // After a jump, drop the sentence being read and start at the new spot.
    function jumpTo(p) {
        pos = Math.max(0, Math.min(backend.wordCount - 1, p))
        tts.stop()
        speakFrom()
    }
    onPlayingChanged: playing ? speakFrom() : tts.stop()
    Connections {
        target: tts
        function onFinished() {
            if (!win.playing || !tts.enabled)
                return
            if (win.speechEnd >= backend.wordCount) {
                win.pos = backend.wordCount - 1
                win.playing = false
            } else {
                win.pos = win.speechEnd
                win.speakFrom()
            }
        }
        function onEnabledChanged() { tts.enabled ? win.speakFrom() : tts.stop() }
    }

    function step(delta) { jumpTo(pos + delta) }
    function toggleMode() {
        playing = false
        if (speedMode) {
            pdfView.goToPage(backend.pageOfWord(pos))
        } else if (backend.wordCount > 0) {
            // Resume where the eyes were, unless the page did not change.
            if (pdfView.currentPage !== backend.pageOfWord(pos))
                pos = backend.firstWordOfPage(pdfView.currentPage)
        } else {
            return
        }
        speedMode = !speedMode
    }

    Shortcut { sequence: "?"; enabled: !typing; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Q"; enabled: !typing; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: win.playing = !win.playing }
    Shortcut { sequence: "M"; enabled: reading; context: Qt.ApplicationShortcut; onActivated: toggleMode() }
    Shortcut { sequence: "Up"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: wpmSlider.value += 25 }
    Shortcut { sequence: "Down"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: wpmSlider.value -= 25 }
    Shortcut { sequence: "Left"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: step(-1) }
    Shortcut { sequence: "Right"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: step(1) }
    Shortcut { sequence: "Shift+Left"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: step(-50) }
    Shortcut { sequence: "Shift+Right"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: step(50) }
    Shortcut { sequence: "Esc"; context: Qt.ApplicationShortcut; onActivated: win.helpVisible ? win.helpVisible = false : win.typing ? list.forceActiveFocus() : backToLibrary() }
    Shortcut { sequences: ["Ctrl+F", "/"]; enabled: !typing; context: Qt.ApplicationShortcut; onActivated: win.focusSearch() }
    Shortcut { sequence: "Backspace"; enabled: !reading && !typing; context: Qt.ApplicationShortcut; onActivated: backend.back() }

    property bool editingUrl: false
    function editUrl() {
        editingUrl = true
        urlField.forceActiveFocus()
        urlField.selectAll()
    }
    function loadUrl() {
        editingUrl = false
        backend.feedUrl = urlField.text.trim()
        backend.reload()
        list.forceActiveFocus()
    }

    function focusSearch() {
        backToLibrary()
        searchField.forceActiveFocus()
        searchField.selectAll()
    }

    Component.onCompleted: {
        // A PDF given on the command line was opened before this window existed.
        if (backend.bookUrl.toString() !== "") {
            reading = true
            speedMode = backend.wordCount > 0
        } else if (startInSearch) {
            // Opened with --search (the Super + Shift + R binding).
            focusSearch()
        } else if (backend.feedUrl !== "") {
            backend.reload()
        }
    }

    function backToLibrary() {
        playing = false
        reading = false
        if (backend.entries.length === 0 && backend.feedUrl !== "")
            backend.reload()
    }

    Timer {
        // The interval is rebound on every word, so punctuation holds longer.
        interval: 60000 / wpmSlider.value * backend.pauseFactor(win.pos)
        running: win.playing && win.reading && win.speedMode
        repeat: true
        onTriggered: {
            if (tts.enabled && win.pos >= win.speechEnd - 1)
                return
            if (win.pos >= backend.wordCount - 1)
                win.playing = false
            else
                win.pos++
        }
    }

    // Library
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        visible: !win.reading
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            Button {
                text: qsTr("Back")
                flat: true
                enabled: backend.canGoBack
                onClicked: backend.back()
            }
            TextField {
                id: searchField
                Layout.fillWidth: true
                enabled: backend.canSearch
                placeholderText: backend.canSearch ? qsTr("Search books (Ctrl+F)") : qsTr("Load a library to search it")
                onAccepted: { backend.search(text); list.forceActiveFocus() }
            }
            ToolButton {
                text: "⋮"
                font.pixelSize: 20
                onClicked: libraryMenu.popup()
                Menu {
                    id: libraryMenu
                    MenuItem { text: qsTr("Reload library"); onTriggered: backend.reload() }
                    MenuItem { text: qsTr("Change library URL…"); onTriggered: win.editUrl() }
                }
            }
        }

        // The feed URL only shows until a library loads, or when asked for from the menu.
        RowLayout {
            Layout.fillWidth: true
            visible: win.editingUrl || (backend.entries.length === 0 && !backend.busy)
            TextField {
                id: urlField
                Layout.fillWidth: true
                placeholderText: qsTr("OPDS feed URL, e.g. https://books.example.com/api/opds/<api key>")
                text: backend.feedUrl
                onAccepted: win.loadUrl()
            }
            Button {
                text: qsTr("Load")
                highlighted: true
                onClicked: win.loadUrl()
            }
        }

        Label {
            Layout.fillWidth: true
            visible: backend.error !== ""
            text: backend.error
            color: Material.color(Material.Red, Material.Shade300)
            wrapMode: Text.Wrap
        }

        BusyIndicator { Layout.alignment: Qt.AlignHCenter; visible: backend.busy; running: visible }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: backend.entries
            focus: !win.typing
            keyNavigationEnabled: true
            ScrollBar.vertical: ScrollBar {}
            Keys.onReturnPressed: backend.activate(currentIndex)
            delegate: ItemDelegate {
                required property var modelData
                required property int index
                width: ListView.view.width
                highlighted: ListView.isCurrentItem
                opacity: modelData.kind === "other" ? 0.5 : 1
                text: modelData.kind === "nav" ? modelData.title + "  ›"
                    : modelData.kind === "pdf" ? modelData.title
                    : qsTr("%1 (not a PDF)").arg(modelData.title)
                onClicked: backend.activate(index)
            }
        }
    }

    // Reader
    Item {
        anchors.fill: parent
        visible: win.reading

        PdfDocument { id: pdfDoc; source: backend.bookUrl }

        PdfMultiPageView {
            id: pdfView
            anchors.fill: parent
            anchors.bottomMargin: bar.height
            visible: !win.speedMode
            document: pdfDoc
        }

        Item {
            id: flash
            anchors.fill: parent
            anchors.bottomMargin: bar.height
            visible: win.speedMode

            property string word: backend.word(win.pos)
            property int pivot: backend.pivot(win.pos)
            property int size: Math.min(width / 10, 72)

            // Guide ticks mark the fixation column so the eye never moves.
            Repeater {
                model: [-1, 1]
                Rectangle {
                    required property int modelData
                    width: 2; height: flash.size * 0.5
                    color: theme.accent
                    opacity: 0.6
                    x: flash.width / 2 - 1
                    y: flash.height / 2 + modelData * flash.size * 1.1 - height / 2
                }
            }

            Text {
                id: pivotLetter
                anchors.centerIn: parent
                text: flash.word.charAt(flash.pivot)
                color: theme.accent
                font.pixelSize: flash.size
                font.bold: true
            }
            Text {
                anchors.right: pivotLetter.left
                anchors.baseline: pivotLetter.baseline
                text: flash.word.substring(0, flash.pivot)
                color: theme.foreground
                font.pixelSize: flash.size
            }
            Text {
                anchors.left: pivotLetter.right
                anchors.baseline: pivotLetter.baseline
                text: flash.word.substring(flash.pivot + 1)
                color: theme.foreground
                font.pixelSize: flash.size
            }

            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 24
                visible: !win.playing
                text: backend.wordCount > 0 ? qsTr("Space to play · M to read normally · ? for keys")
                                            : backend.error
                opacity: 0.6
            }
        }

        Rectangle {
            id: bar
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 56
            color: theme.surface

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 12

                Button { text: qsTr("Library"); flat: true; onClicked: win.backToLibrary() }
                Button {
                    text: win.speedMode ? qsTr("Read normally") : qsTr("Speed read")
                    flat: true
                    enabled: backend.wordCount > 0
                    onClicked: win.toggleMode()
                }
                Button {
                    visible: win.speedMode
                    text: win.playing ? qsTr("Pause") : qsTr("Play")
                    highlighted: true
                    onClicked: win.playing = !win.playing
                }
                Slider {
                    id: wpmSlider
                    visible: win.speedMode
                    Layout.preferredWidth: 180
                    from: 100; to: 1000; stepSize: 25; value: 300
                }
                Label { visible: win.speedMode; text: qsTr("%1 wpm").arg(wpmSlider.value) }
                Button {
                    visible: win.speedMode
                    text: tts.enabled ? qsTr("Voice: on") : qsTr("Voice")
                    flat: true
                    onClicked: voicePopup.open()
                    Popup {
                        id: voicePopup
                        y: -height - 8
                        padding: 12
                        ColumnLayout {
                            spacing: 4
                            Switch { text: qsTr("Read aloud (local)"); checked: tts.enabled; onToggled: tts.enabled = checked }
                            Repeater {
                                model: tts.voices
                                delegate: RowLayout {
                                    required property var modelData
                                    RadioButton {
                                        Layout.fillWidth: true
                                        text: modelData.name
                                        checked: tts.voice === modelData.id
                                        onClicked: tts.voice = modelData.id
                                    }
                                    Button {
                                        visible: !modelData.installed
                                        text: qsTr("Download")
                                        flat: true
                                        onClicked: tts.download(modelData.id)
                                    }
                                }
                            }
                            Label { visible: tts.status !== ""; text: tts.status; opacity: 0.7; wrapMode: Text.Wrap; Layout.maximumWidth: 280 }
                        }
                    }
                }
                Slider {
                    // Scrubbing through the book; it follows playback.
                    visible: win.speedMode
                    Layout.fillWidth: true
                    from: 0; to: Math.max(1, backend.wordCount - 1)
                    value: win.pos
                    onMoved: win.jumpTo(Math.round(value))
                }
                Item { visible: !win.speedMode; Layout.fillWidth: true }
                Label {
                    text: win.speedMode
                        ? qsTr("p. %1/%2").arg(backend.pageOfWord(win.pos) + 1).arg(pdfDoc.pageCount)
                        : qsTr("p. %1/%2").arg(pdfView.currentPage + 1).arg(pdfDoc.pageCount)
                    opacity: 0.7
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: win.helpVisible
        color: Qt.alpha(theme.background, 0.92)
        Column {
            anchors.centerIn: parent
            spacing: 6
            Repeater {
                model: [
                    ["Space", qsTr("Play / pause (and speech)")],
                    ["M", qsTr("Switch between speed reading and normal reading")],
                    ["↑ / ↓", qsTr("Faster / slower (25 wpm)")],
                    ["← / →", qsTr("One word back / forward")],
                    ["Shift + ← / →", qsTr("50 words back / forward")],
                    ["Ctrl+F or /", qsTr("Search the library")],
                    ["Esc", qsTr("Back to the library")],
                    ["Enter / Backspace", qsTr("Open / up one level in the library")],
                    ["?", qsTr("This help")],
                    ["Q", qsTr("Quit")]
                ]
                delegate: Row {
                    required property var modelData
                    spacing: 24
                    Label { width: 160; text: modelData[0]; color: theme.accent; font.bold: true }
                    Label { text: modelData[1] }
                }
            }
        }
    }
}
