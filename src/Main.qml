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
    title: reading ? backend.bookTitle + " — Thopter Reader" : "Thopter Reader"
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
                win.goToPage(page)
        }
        function onBookChanged() {
            win.reading = true; win.pos = 0; win.playing = false; win.speedMode = backend.wordCount > 0
            // Otherwise the search box keeps the keyboard and swallows Space and M.
            reader.forceActiveFocus()
        }
    }

    // The page Kavita should show as read; the last word counts as the whole book.
    property int readingPage: !reading ? -1
        : !speedMode ? (normalAtEnd ? backend.pageCount : normalPage)
        : pos >= backend.wordCount - 1 ? backend.pageCount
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
    property int normalPage: backend.isEpub ? epubView.currentSection : pdfView.currentPage
    // Seeing the end counts as finished; the last page or section may never reach the top.
    property bool normalAtEnd: backend.isEpub ? epubView.contentHeight > 0 && epubView.atYEnd
        : backend.pageCount > 0 && pdfView.currentPage >= backend.pageCount - 1
    function goToPage(page) {
        if (backend.isEpub)
            epubView.positionViewAtIndex(page, ListView.Beginning)
        else
            pdfView.goToPage(page)
    }
    function nextChapter() {
        playing = false
        backend.nextChapter()
    }
    function toggleMode() {
        playing = false
        if (speedMode) {
            // Shown first, as a hidden list has nothing laid out to position.
            speedMode = false
            goToPage(backend.pageOfWord(pos))
        } else if (backend.wordCount > 0) {
            // Resume where the eyes were, unless the page did not change.
            if (normalPage !== backend.pageOfWord(pos))
                pos = backend.firstWordOfPage(normalPage)
            speedMode = true
        }
    }

    Shortcut { sequence: "?"; enabled: !typing; context: Qt.ApplicationShortcut; onActivated: win.helpVisible = !win.helpVisible }
    Shortcut { sequence: "Q"; enabled: !typing; context: Qt.ApplicationShortcut; onActivated: Qt.quit() }
    Shortcut { sequence: "Space"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: win.playing = !win.playing }
    Shortcut { sequence: "N"; enabled: reading && backend.hasNext && !backend.busy; context: Qt.ApplicationShortcut; onActivated: win.nextChapter() }
    Shortcut { sequence: "M"; enabled: reading; context: Qt.ApplicationShortcut; onActivated: toggleMode() }
    Shortcut { sequence: "Up"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: wpmSlider.value += 25 }
    Shortcut { sequence: "Down"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: wpmSlider.value -= 25 }
    Shortcut { sequence: "Left"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: step(-1) }
    Shortcut { sequence: "Right"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: step(1) }
    Shortcut { sequence: "Shift+Left"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: step(-50) }
    Shortcut { sequence: "Shift+Right"; enabled: reading && speedMode; context: Qt.ApplicationShortcut; onActivated: step(50) }
    Shortcut { sequence: "Up"; enabled: reading && !speedMode && backend.isEpub; context: Qt.ApplicationShortcut; onActivated: epubScroll.decrease() }
    Shortcut { sequence: "Down"; enabled: reading && !speedMode && backend.isEpub; context: Qt.ApplicationShortcut; onActivated: epubScroll.increase() }
    Shortcut { sequence: "L"; enabled: reading && !typing; context: Qt.ApplicationShortcut; onActivated: backToLibrary() }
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
        // A book given on the command line was opened before this window existed.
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
        list.forceActiveFocus()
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
            textFormat: Text.PlainText
            color: Material.color(Material.Red, Material.Shade300)
            wrapMode: Text.Wrap
        }

        BusyIndicator { Layout.alignment: Qt.AlignHCenter; visible: backend.busy; running: visible }

        GridView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: backend.entries
            focus: !win.typing
            keyNavigationEnabled: true
            cellWidth: Math.floor(width / Math.max(1, Math.floor(width / 180)))
            cellHeight: 300
            ScrollBar.vertical: ScrollBar {}
            Keys.onReturnPressed: backend.activate(currentIndex)
            // Flickable's own wheel step is far shorter than other desktop apps'.
            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: (event) => {
                    // Touchpads report pixels, wheels report 120 per notch (144 px, three rows).
                    const dy = event.pixelDelta.y !== 0 ? event.pixelDelta.y * 3 : event.angleDelta.y * 1.2
                    const end = list.originY + Math.max(0, list.contentHeight - list.height)
                    list.cancelFlick()
                    list.contentY = Math.max(list.originY, Math.min(end, list.contentY - dy))
                }
            }
            delegate: ItemDelegate {
                id: card
                required property var modelData
                required property int index
                width: list.cellWidth - 8
                height: list.cellHeight - 8
                padding: 8
                highlighted: GridView.isCurrentItem
                opacity: modelData.kind === "other" ? 0.5 : 1
                Accessible.name: modelData.title
                onClicked: backend.activate(index)
                background: Rectangle {
                    color: theme.surface
                    radius: 8
                    border.width: card.highlighted || card.hovered ? 2 : 0
                    border.color: theme.accent
                }
                contentItem: ColumnLayout {
                    spacing: 6
                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Image {
                            id: cover
                            anchors.fill: parent
                            source: card.modelData.image || ""
                            sourceSize.width: 360
                            asynchronous: true
                            fillMode: Image.PreserveAspectFit
                        }
                        Label {
                            anchors.centerIn: parent
                            visible: cover.status !== Image.Ready
                            text: card.modelData.kind === "nav" ? "›" : card.modelData.kind.toUpperCase()
                            textFormat: Text.PlainText
                            font.pixelSize: 32
                            opacity: 0.4
                        }
                        AbstractButton {
                            // Filled when finished; click to change it.
                            readonly property bool done: (backend.readRevision, backend.isRead(card.index))
                            anchors.top: parent.top
                            anchors.right: parent.right
                            width: 28; height: 28
                            visible: (card.modelData, backend.canMark(card.index))
                            Accessible.name: done ? qsTr("Mark unfinished") : qsTr("Mark finished")
                            onClicked: backend.setRead(card.index, !done)
                            background: Rectangle { radius: 14; color: "#99000000" }
                            contentItem: Item {
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 16; height: 16; radius: 8
                                    color: parent.parent.done ? "white" : "transparent"
                                    border.width: 2
                                    border.color: "white"
                                }
                            }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 52
                        text: card.modelData.kind === "other" ? qsTr("%1 (not a PDF or EPUB)").arg(card.modelData.title)
                            : card.modelData.resume ? qsTr("Continue: %1").arg(card.modelData.title)
                            : card.modelData.title
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                    }
                }
            }
        }
    }

    // Reader
    Item {
        id: reader
        anchors.fill: parent
        visible: win.reading

        Label {
            id: header
            anchors.left: parent.left
            anchors.right: parent.right
            height: 40
            leftPadding: 12; rightPadding: 12
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: backend.bookTitle
            textFormat: Text.PlainText
            elide: Text.ElideRight
            opacity: 0.7
        }

        Label {
            anchors.top: header.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 12; anchors.rightMargin: 12
            z: 1
            visible: backend.error !== ""
            text: backend.error
            textFormat: Text.PlainText
            color: Material.color(Material.Red, Material.Shade300)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }

        PdfDocument { id: pdfDoc; source: backend.isEpub ? "" : backend.bookUrl }

        PdfMultiPageView {
            id: pdfView
            anchors.fill: parent
            anchors.topMargin: header.height
            anchors.bottomMargin: bar.height
            visible: !win.speedMode && !backend.isEpub
            document: pdfDoc
        }

        ListView {
            id: epubView
            anchors.fill: parent
            anchors.topMargin: header.height
            anchors.bottomMargin: bar.height
            visible: !win.speedMode && backend.isEpub
            clip: true
            model: backend.isEpub ? backend.pageCount : 0
            property int currentSection: Math.max(0, indexAt(width / 2, contentY + 1))
            ScrollBar.vertical: ScrollBar { id: epubScroll; stepSize: 80 / Math.max(1, epubView.contentHeight) }
            delegate: Text {
                required property int index
                // Centered with padding, as a delegate's x is lost when the list is built hidden.
                width: epubView.width
                leftPadding: Math.max(24, (epubView.width - 720) / 2)
                rightPadding: leftPadding
                // Never zero tall: an empty section (a cover page) would confuse indexAt.
                height: Math.max(1, implicitHeight)
                topPadding: text === "" ? 0 : 24
                bottomPadding: text === "" ? 0 : 24
                text: (backend.bookUrl, backend.sectionText(index))
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: theme.foreground
                font.pixelSize: 18
                lineHeight: 1.3
            }
        }

        Item {
            id: flash
            anchors.fill: parent
            anchors.topMargin: header.height
            anchors.bottomMargin: bar.height
            visible: win.speedMode

            property string word: (backend.bookUrl, backend.word(win.pos))
            property int pivot: (backend.bookUrl, backend.pivot(win.pos))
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

            // One weight for every letter, as on speed-reader.com: only the colour marks the pivot.
            // The baseline comes from the font alone, so a word with fallback glyphs cannot shift it.
            FontMetrics { id: metrics; font.pixelSize: flash.size; font.weight: Font.Medium }
            Text {
                id: pivotLetter
                anchors.horizontalCenter: parent.horizontalCenter
                y: Math.round(flash.height / 2 + metrics.xHeight / 2) - baselineOffset
                text: flash.word.charAt(flash.pivot)
                textFormat: Text.PlainText
                color: theme.accent
                font: metrics.font
            }
            Text {
                anchors.right: pivotLetter.left
                anchors.baseline: pivotLetter.baseline
                text: flash.word.substring(0, flash.pivot)
                textFormat: Text.PlainText
                color: theme.foreground
                font: metrics.font
            }
            Text {
                anchors.left: pivotLetter.right
                anchors.baseline: pivotLetter.baseline
                text: flash.word.substring(flash.pivot + 1)
                textFormat: Text.PlainText
                color: theme.foreground
                font: metrics.font
            }

            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 24
                visible: !win.playing
                text: backend.wordCount > 0 ? qsTr("Space to play · M to read normally · ? for keys")
                                            : backend.error
                textFormat: Text.PlainText
                opacity: 0.6
            }
        }

        // Above the bar, which has no room left at the minimum width.
        Button {
            anchors.right: parent.right
            anchors.bottom: bar.top
            anchors.margins: 12
            visible: backend.hasNext
            enabled: !backend.busy
            text: qsTr("Next chapter")
            onClicked: win.nextChapter()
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
                                        visible: !modelData.installed || !tts.runtimeInstalled
                                        text: modelData.installed ? qsTr("Install Piper") : (tts.runtimeInstalled ? qsTr("Download") : qsTr("Download + Piper"))
                                        flat: true
                                        onClicked: tts.download(modelData.id)
                                    }
                                    Label { visible: modelData.installed && tts.runtimeInstalled; text: qsTr("installed"); opacity: 0.6 }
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
                        ? qsTr("p. %1/%2").arg(backend.pageOfWord(win.pos) + 1).arg(backend.pageCount)
                        : qsTr("p. %1/%2").arg(win.normalPage + 1).arg(backend.pageCount)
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
                    ["N", qsTr("Finish this chapter and open the next")],
                    ["↑ / ↓", qsTr("Faster / slower (25 wpm)")],
                    ["← / →", qsTr("One word back / forward")],
                    ["Shift + ← / →", qsTr("50 words back / forward")],
                    ["Ctrl+F or /", qsTr("Search the library")],
                    ["L or Esc", qsTr("Back to the library")],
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
