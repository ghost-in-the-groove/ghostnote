// SPDX-License-Identifier: AGPL-3.0-or-later
// The pages of a score on a desk, or the strips of one endless page (the
// continuous view), scrolled vertically or horizontally and zoomed smoothly.
import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import QtQuick.Shapes
import Ghostnote.App

Item {
    id: root

    required property ScoreDocument document
    // What is at the document's caret, read and edited.
    required property CaretEditor editor
    property AudioController chordAudio: null
    property bool rememberChords: false

    ScoreGestures {
        id: scoreGestures
        document: root.document
    }

    // Play loops what is selected, once a drag that selects is over.
    Binding {
        target: root.chordAudio
        property: "passage"
        value: scoreGestures.passage
        when: root.chordAudio && !selectionDrag.dragging
        restoreMode: Binding.RestoreNone
    }

    /// Selects measures `first` to `last`, the caret at the first of them.
    function selectMeasures(first: int, last: int) {
        scoreGestures.selectMeasure(last, false);
        scoreGestures.selectMeasure(first, true);
    }

    function loopMeasures(first: int, last: int) {
        const span = document.loopSpan(first, last);
        if (span.length === 2 && chordAudio)
            chordAudio.setLoop(span[0], span[1]);
    }

    /// 1 shows pages at their paper size (96 logical pixels per inch).
    property real zoom: 1.0
    readonly property real minZoom: 0.25
    readonly property real maxZoom: 4.0
    /// The page's colours (ADR-0289), the theme's own page or the one chosen
    /// for its kind; what is drawn over the page takes them too.
    readonly property color paper: Theme.page
    /// The staves' lines, dimmer than the ink on a dark page so that the
    /// notes and the fret numbers stand out from them (ADR-0174).
    readonly property color staffInk: Theme.pageStaff
    readonly property color ink: Theme.pageInk
    /// A dark page on the dark desk has no shadow to stand out by: a
    /// hairline round it.
    readonly property bool outlined: Theme.dark && Theme.pageDark
    /// Seconds into the song where playback stands; negative for nowhere.
    property real cursorSeconds: -1
    /// Whether playback plays: the cursor then shows wherever it is.
    property bool playing: false
    /// Dim notes belonging to voices other than the caret's active voice;
    /// off, every voice shows in full, voices 2 to 4 in their colours.
    property bool extendOnWriteAdvance: false
    property bool showVoiceGaps: true
    property bool fillOnWriteAdvance: false
    property bool dimInactiveVoices: true
    /// Off, they show in the ink of the notes instead.
    property bool voiceColours: true
    readonly property list<color> voiceInks: dimInactiveVoices || !voiceColours
                                             ? []
                                             : [Theme.voiceHue(2, true), Theme.voiceHue(3, true),
                                                Theme.voiceHue(4, true)]
    /// Set while playback is stopped once the score was touched: the caret
    /// put somewhere by a click or the keys, which take playback with them,
    /// or the song edited. The caret then marks the place and the cursor
    /// hides, until playback plays or is moved by something else, as the
    /// song string does (ADR-0173).
    property bool cursorParked: false
    /// Where playback stood when the cursor was parked.
    property real parkedAt: -1
    /// Set while parking moves playback itself.
    property bool parking: false
    /// An edit's layout moves the caret's box once more: playback goes to
    /// where it is then.
    property bool parkPending: false
    // Playback moved by something else than the caret shows its cursor again.
    // A device that opens tells the same place to within a frame.
    onCursorSecondsChanged: {
        if (cursorParked && !parking && Math.abs(cursorSeconds - parkedAt) > 0.001)
            cursorParked = false;
    }
    /// Scroll so that the cursor's system stays in view as it moves.
    property bool followCursor: false
    /// The lines drawn over the page, the caret's frame and the playback
    /// cursor: the page's accent as a line, lighter on a dark page, where the
    /// accent itself is too dim to read as one (ADR-0173).
    readonly property color markColor: Theme.pageAccentInk
    /// Marks where the layout is adjusted (ADR-0152) over the pages shown,
    /// read from their boxes: turning them on or off lays nothing out and
    /// paints no page again.
    property bool layoutMarks: false
    /// Whether a note one clicks shows its techniques beside it (ADR-0476).
    property bool noteTechniques: true
    property bool hearDrag: false
    /// Whether a drag of the mouse over a page chooses notes or moves them.
    readonly property bool dragsNotes: !layoutMarks && !playing
    /// Whether the way on is a new measure: the caret at the end of the last
    /// one, with the setting that adds it.
    readonly property bool atEnd: extendOnWriteAdvance && !playing && document && document.canExtendWriting

    /// The drag under way over the score, one at a time: the item that carries
    /// it, from beginDrag() to endDrag(). Its cancel() lets go of it without
    /// changing the song, whatever the pointer does until it is pressed again:
    /// Escape, any change of the song, another song and another drag all end it there.
    property Item activeDrag: null
    /// The song it drags, still that one while another takes its place.
    property ScoreDocument dragSong: null
    // Let go of, or gone with its item while it was held (the grips of a measure
    // the caret left, a page scrolled away), a drag gives up what it was trying.
    // One that makes it does so before endDrag().
    onActiveDragChanged: {
        if (!activeDrag)
            dragSong?.cancelPreview();
        offerLoupe(-1, Qt.point(0, 0), ({}));
    }

    function beginDrag(item: Item) {
        if (activeDrag !== item)
            activeDrag?.cancel();
        dragSong = document;
        activeDrag = item;
    }
    function endDrag(item: Item) {
        if (activeDrag === item)
            activeDrag = null;
    }
    /// The far end of the selection when (`x`, `y`) of page `page` is on one of
    /// its ends: "page", "x" and "y"; empty anywhere else.
    function selectionAnchor(page: int, x: real, y: real): var {
        if (!scoreGestures.hasBeats && !document.hasSelection)
            return {};
        for (const part of scoreGestures.selectedAreas(page)) {
            const area = part.area;
            if (y < area.y || y > area.y + area.height)
                continue;
            const last = part.last && Math.abs(x - area.x - area.width) < 0.6;
            if (!last && !(part.first && Math.abs(x - area.x) < 0.6))
                continue;
            for (let p = 0; p < document.pageCount; ++p) {
                const far = scoreGestures.selectedAreas(p).find(each => last ? each.first : each.last)?.area;
                if (far)
                    return { page: p, x: last ? far.x : far.x + far.width,
                             y: p === document.caretPage && !scoreGestures.hasBeats
                                ? document.caretRect.y : far.y + far.height / 2 };
            }
        }
        return {};
    }
    /// What makes the chord explorer, to be made ahead (ADR-0494).
    readonly property alias chordExplorerLoader: explorerLoader
    /// What `loader` makes, to open it, made now if it has not been yet: the
    /// popups over the score are made the first time they open (START-1). They
    /// are about its caret, so the score has the keyboard before them, and
    /// again as they close unless something else was pressed (ADR-0482).
    function made(loader: Loader): QtObject {
        loader.asynchronous = false;
        loader.active = true;
        if (loader.status !== Loader.Ready)
            return null;
        if (!loader.item.visible)
            root.forceActiveFocus();
        return loader.item;
    }
    /// Opens the card of `grip` (ScoreDocument::caretGrips()) at x, y.
    function openGripCard(grip, x: real, y: real) {
        const card = made(gripCardLoader);
        if (!card)
            return;
        card.grip = grip;
        card.x = Math.max(8, Math.min(width - card.width - 8, x));
        card.y = Math.max(8, Math.min(height - card.implicitHeight - 8, y));
        card.open();
    }
    readonly property var playbackMark: Theme.marks.playback
    /// A click on the score asks to move playback there.
    signal seekRequested(real seconds)
    /// Where the cursor stands (ScoreDocument.cursorAt), empty when hidden.
    /// Reading pageCount makes it follow relayouts too.
    readonly property var cursor: cursorSeconds >= 0 && (playing || !cursorParked)
                                  && document.pageCount > 0
                                  ? document.cursorAt(cursorSeconds) : ({})
    readonly property bool cursorShown: cursor.page !== undefined
    /// The measure shaded across its system: the one playing while the cursor
    /// shows, the caret's otherwise; -1 for none.
    readonly property int shadedMeasure: cursorShown ? document.measureAt(cursorSeconds)
                                                     : document.caretPage >= 0
                                                       ? document.caretMeasure : -1
    /// Where playback goes after the measure playing when it leaves the order
    /// of the page (ADR-0198), outlined while that measure plays; -1 for none.
    readonly property int jumpMeasure: playing && cursorShown && document.pageCount > 0
                                       ? document.jumpAt(cursorSeconds) : -1
    /// The A-B loop (ADR-0172), in seconds as the transport has it: a band over
    /// its measures while it loops, over A's while B is still to come.
    property bool looping: false
    property bool loopMarked: false
    property real loopFrom: 0
    property real loopTo: 0
    readonly property int loopFirst: (looping || loopMarked) && document.pageCount > 0
                                     ? document.measureAt(loopFrom) : -1
    // B at a measure's start ends the loop with the measure before.
    readonly property int loopLast: looping && loopFirst >= 0
                                    ? Math.max(loopFirst, document.measureAt(
                                                   Math.max(loopFrom, loopTo - 0.001)))
                                    : loopFirst

    // Playback that starts shows the cursor wherever it is, and the view goes
    // to it whatever was scrolled by hand.
    onPlayingChanged: {
        if (!playing)
            return;
        cursorParked = false;
        parkPending = false;
        followAgain();
    }

    /// Hides the cursor while playback is stopped, after taking playback to
    /// `seconds` when that is a time in the song: the caret marks the place.
    /// With a passage selected it goes to its start, from where Play loops it.
    function parkAt(seconds: real) {
        if (playing)
            return;
        parking = true;
        if (seconds >= 0)
            seekRequested(scoreGestures.passage[0] ?? seconds);
        parking = false;
        parkedAt = cursorSeconds;
        cursorParked = true;
    }
    /// Moves playback to the caret's beat while it is stopped, as a click on
    /// that beat would, and hides the cursor.
    function parkAtCaret() {
        if (playing || document.caretPage < 0)
            return;
        const caret = document.caretRect;
        parkAt(document.secondsAt(document.caretPage, caret.x + caret.width / 2,
                                  caret.y + caret.height / 2));
    }
    /// The caret moved or the score was edited at it, by the keys or a
    /// command: while playback is stopped the caret marks where it starts,
    /// now and once the edit is laid out.
    function touched() {
        if (playing)
            return;
        parkPending = document.busy;
        parkAtCaret();
    }
    /// The page under the middle of the view, from 1.
    readonly property int currentPage: Math.max(1, Math.min(document.pageCount,
                                                           Math.floor(centre) + 1))

    // Logical pixels per staff space at zoom 1.
    readonly property real unit: document.staffSpace * 96 / 25.4
    property real shownZoom: zoom
    readonly property real pageWidth: document.pageSize.width * unit * shownZoom
    readonly property real pageHeight: document.pageSize.height * unit * shownZoom
    /// Between pages; the strips of the continuous view touch (ADR-0057).
    readonly property real gap: document.showsStrips ? 0 : 24
    readonly property real sideMargin: 32
    // Where each page starts, in staff spaces from the top of the first, and
    // where the last ends.
    readonly property var tops: document.pageTops
    // Where the middle of the view is, in pages from the top of the first.
    property real centre: 0
    property bool zooming: false

    // Reading direction changes only the placement of existing display lists.
    property WindowState settings: null
    property bool horizontal: settings ? settings.horizontalReading : false
    function readHorizontally(on: bool) {
        if (settings)
            settings.horizontalReading = on;
        else
            horizontal = on;
    }
    readonly property real stride: pageWidth + gap
    readonly property real rowWidth: Math.max(0, (tops.length - 1) * stride - gap)
    readonly property real firstLeft: (list.contentWidth - (horizontal ? rowWidth : pageWidth)) / 2
    readonly property real tallest: {
        if (!horizontal)
            return 0;
        if (!document.showsStrips)
            return document.pageSize.height;
        let height = 0;
        for (let i = 1; i < tops.length; ++i)
            height = Math.max(height, tops[i] - tops[i - 1]);
        return height;
    }

    function pageX(page: int): real {
        return firstLeft + (horizontal ? page * stride : 0);
    }
    function boundedX(x: real): real {
        return Math.max(0, Math.min(list.contentWidth - list.width, x));
    }
    function updateCentre() {
        if (zooming)
            return;
        centre = horizontal ? (list.contentX + list.width / 2 - firstLeft) / Math.max(1, stride)
                            : pagesAt(list.contentY - list.originY + list.height / 2);
    }
    function restoreCentre() {
        if (horizontal)
            list.contentX = boundedX(firstLeft + centre * stride - list.width / 2);
        else
            list.contentY = list.originY + yAt(centre) - list.height / 2;
    }
    function orient() {
        pendingHold = null;
        returnBand = null;
        list.cancelFlick();
        scrollX.stop();
        scrollY.stop();
        followX.stop();
        followY.stop();
        list.contentX = horizontal ? boundedX(pageX(document.caretPage) - sideMargin) : 0;
        list.contentY = -list.topMargin;
        if (playing && followCursor)
            followAgain();
        else
            revealCaret(true);
        updateCentre();
    }
    onHorizontalChanged: Qt.callLater(orient)

    /// Where page `page` starts, in pixels from the top of the first; for
    /// pageCount, where the last ends and a gap after it.
    function pageY(page: int): real {
        if (horizontal || tops.length === 0)
            return 0;
        const at = Math.max(0, Math.min(page, tops.length - 1));
        return tops[at] * unit * shownZoom + at * gap;
    }
    /// How high page `page` is in pixels.
    function pageExtent(page: int): real {
        if (page < 0 || page + 1 >= tops.length)
            return 0;
        return (tops[page + 1] - tops[page]) * unit * shownZoom;
    }
    /// The first page whose bottom is at or below `minY`, or pageCount when none.
    function firstPageEndingAtOrAfter(minY: real): int {
        const count = tops.length - 1;
        if (count <= 0)
            return 0;
        if (pageY(count - 1) + pageExtent(count - 1) < minY)
            return count;
        let low = 0;
        let high = count - 1;
        while (low < high) {
            const middle = (low + high) >> 1;
            if (pageY(middle) + pageExtent(middle) >= minY)
                high = middle;
            else
                low = middle + 1;
        }
        return low;
    }
    /// The last page whose top is at or above `maxY`, or -1 when none.
    function lastPageStartingAtOrBefore(maxY: real): int {
        const count = tops.length - 1;
        if (count <= 0 || pageY(0) > maxY)
            return -1;
        let low = 0;
        let high = count - 1;
        while (low < high) {
            const middle = (low + high + 1) >> 1;
            if (pageY(middle) <= maxY)
                low = middle;
            else
                high = middle - 1;
        }
        return low;
    }
    /// The page `y` pixels from the top of the first is on, and how far down
    /// it (with the gap after it), in pages.
    function pagesAt(y: real): real {
        const count = tops.length - 1;
        if (count <= 0)
            return 0;
        let low = 0;
        let high = count - 1;
        while (low < high) {
            const middle = (low + high + 1) >> 1;
            if (pageY(middle) <= y)
                low = middle;
            else
                high = middle - 1;
        }
        const span = pageExtent(low) + gap;
        return low + (span > 0 ? (y - pageY(low)) / span : 0);
    }
    /// The inverse of pagesAt().
    function yAt(pages: real): real {
        const page = Math.max(0, Math.floor(pages));
        return pageY(page) + (pages - page) * (pageExtent(page) + gap);
    }

    /// Whether the view is still moving by itself: scrolling after the caret
    /// or the playback cursor, or zooming to fit.
    readonly property bool settling: scrollY.running || scrollX.running || followY.running
                                     || followX.running || refit.running || shownZoom !== zoom
                                     || pendingHold !== null
    /// Whether one of the sheets over the score is open.
    readonly property bool sheetOpen: [explorerLoader, sectionLoader, batchLoader, fillPreview, creditEditor,
                                       measurePopupLoader, chordPopupLoader, textPopupLoader,
                                       symbolMenuLoader]
                                      .some(loader => loader.item?.visible ?? false)
    /// What the zoom follows as the room for the pages changes: the page's
    /// width up to the reading zoom ("page", as a song opens), the page's
    /// width ("width"), or nothing once it was chosen by hand ("").
    property string fit: "page"
    /// The largest a song opens at (ADR-0133): its page across the view, but
    /// no larger than this on a wide screen.
    readonly property real readingZoom: 1.5

    function setZoom(value: real) {
        zoom = Math.max(minZoom, Math.min(maxZoom, value));
    }
    /// Sets the zoom without zooming into it: a window that opens puts back
    /// the zoom it had, and each frame of a zoom paints the pages again.
    function putZoom(value: real) {
        zoomMotion.enabled = false;
        setZoom(value);
        zoomMotion.enabled = true;
    }
    function zoomIn() {
        fit = "";
        setZoom(zoom * 1.25);
    }
    function zoomOut() {
        fit = "";
        setZoom(zoom / 1.25);
    }
    /// The zoom at which a page fills the width of the view.
    function widthZoom(): real {
        return (list.width - 2 * sideMargin) / (document.pageSize.width * unit);
    }
    function fitWidth() {
        fit = "width";
        setZoom(widthZoom());
    }
    /// The page across the view, up to the reading zoom.
    function fitPage() {
        fit = "page";
        setZoom(Math.min(readingZoom, widthZoom()));
    }
    /// Fits a song just opened as the zoom was last chosen: its page across
    /// the view, its width, or the zoom chosen by hand kept (ADR-0137).
    function fitSong() {
        if (fit === "width")
            fitWidth();
        else if (fit === "page")
            fitPage();
    }
    /// Fits again once the view has its new width: a panel that slides in or
    /// out changes it on every frame, and each zoom paints the pages again.
    onWidthChanged: {
        if (fit.length > 0 && document.pageCount > 0)
            refit.restart();
    }

    Timer {
        id: refit

        interval: 90
        onTriggered: {
            if (root.fit === "width")
                root.setZoom(root.widthZoom());
            else if (root.fit === "page")
                root.setZoom(Math.min(root.readingZoom, root.widthZoom()));
        }
    }
    function toTop() {
        heldAtTop = true;
        if (horizontal)
            list.contentX = 0;
        list.contentY = list.originY - list.topMargin;
    }
    /// Whether the view shows the top of the first page.
    function atTop(): bool {
        return (!horizontal || list.contentX <= 1) && list.contentY <= list.originY - list.topMargin + 1;
    }
    /// Set when the zoom starts to change with the view at its top, or the
    /// view is sent there meanwhile: it then stays at the top, so that a song
    /// that opens, or a window that changes size, shows the title whole
    /// instead of zooming into the middle of what was in view.
    property bool heldAtTop: false
    property bool keepCaretOnZoom: false
    onZoomChanged: {
        heldAtTop = atTop();
        if (horizontal && !playing && document.caretPage >= 0) {
            const point = caretPoint();
            keepCaretOnZoom = point.x >= 0 && point.x <= list.width
                              && point.y >= 0 && point.y <= list.height;
        } else {
            keepCaretOnZoom = false;
        }
    }

    // Each song keeps its place while another is shown (ADR-0160): where the
    // view's middle was, in pages, goes back to the middle when it shows again.
    // One left at its top is shown from its top, however high the view is then.
    property ScoreDocument shownSong: null
    function cancelScoreEdits() {
        activeDrag?.cancel();
        staffCaret.leave();
        for (const popup of [sectionLoader, batchLoader, fillPreview, creditEditor]) {
            if (popup)
                popup.active = false;
        }
    }
    onDocumentChanged: {
        cancelScoreEdits();
        pendingHold = null;
        returnBand = null;
        if (shownSong)
            shownSong.viewCentre = atTop() ? -1 : centre;
        shownSong = document;
        Qt.callLater(showPlace);
    }
    /// The shown song where it was left, or at its top, as the first time.
    function showPlace() {
        // A scroll on its way was for the song before, or for where playback
        // stood in it: the cursor is followed again once it goes on from here.
        for (const motion of [scrollX, scrollY, followX, followY])
            motion.stop();
        if (!playing) {
            followedSystem = systemOf(cursor);
            heldByHand = true;
            scrolledByHandAt = 0;
        }
        if (document.pageCount === 0)
            return; // laid out later: it opens at its top then
        fitSong();
        if (document.viewCentre < 0) {
            toTop();
            return;
        }
        heldAtTop = false;
        centre = document.viewCentre;
        restoreCentre();
    }

    // Keyboard entry: the caret follows the keys and stays in view.
    property bool revealPending: false
    /// Another track or view was asked for: once its pages come, the view
    /// goes to the caret on them at once. A scroll would start from where the
    /// pages before stood, which says nothing about the new ones.
    property bool jumpPending: false

    // When an edit carries the staff onto another page, load the destination
    // band before moving the viewport. The old page stays on screen meanwhile.
    property var pendingHold: null
    // A break can leave the preceding system far above a large blank margin.
    // Keep that one painted band while its sheet is buffered for a return.
    property Item returnBand: null

    function finishHold() {
        const hold = pendingHold;
        if (!hold)
            return;
        const sheet = sheets.itemAt(hold.page);
        if (!sheet || !sheet.readyAt(hold.staffY))
            return;
        list.contentY = hold.y;
        pendingHold = null;
    }

    function reveal() {
        pendingHold = null;
        revealPending = true;
        revealCaret();
        touched();
    }
    /// Scrolls the caret into view, or puts it there at once when `jump`.
    function revealCaret(jump = false) {
        const page = document.caretPage;
        if (page < 0 || pageHeight <= 0)
            return;
        const scale = unit * shownZoom;
        const caret = document.caretRect;
        bringIntoView(list.originX + pageX(page) + caret.x * scale, list.originY + pageY(page) + caret.y * scale,
                      caret.width * scale, caret.height * scale, jump);
    }
    /// Scrolls the least that shows a control of the page the keys went to.
    function revealItem(item: Item) {
        const at = item.mapToItem(list.contentItem, 0, 0);
        bringIntoView(at.x, at.y, item.width, item.height, false);
    }
    /// Scrolls the least that shows a rectangle of the pages with some room
    /// round it, or puts it there at once when `jump`.
    function bringIntoView(left: real, top: real, across: real, down: real, jump: bool) {
        const margin = 56;
        let y = scrollY.running ? scrollY.to : list.contentY;
        let x = scrollX.running ? scrollX.to : list.contentX;
        const bottom = top + down;
        if (top - margin < y)
            y = top - margin;
        else if (bottom + margin > y + list.height)
            y = bottom + margin - list.height;
        const right = left + across;
        if (left - margin < x)
            x = Math.max(list.originX, left - margin);
        else if (right + margin > x + list.width)
            x = right + margin - list.width;
        x = boundedX(x);
        y = Math.max(-list.topMargin, Math.min(list.contentHeight + list.bottomMargin - list.height, y));
        if (jump) {
            scrollY.stop();
            scrollX.stop();
            list.contentY = y;
            list.contentX = x;
        } else if (y !== list.contentY || x !== list.contentX) {
            scrollTo(y, x);
        }
    }
    /// Where the caret's bottom left is in the view.
    function caretPoint(): point {
        const scale = unit * shownZoom;
        const caret = document.caretRect;
        const page = document.caretPage;
        const x = list.originX + pageX(page) + caret.x * scale - list.contentX;
        const y = list.y + list.originY + pageY(page) + (caret.y + caret.height) * scale
                  - list.contentY;
        return Qt.point(x, y);
    }
    /// Opens the measure popup near (x, y), inside the view.
    function openMeasurePopup(x: real, y: real) {
        const popup = made(measurePopupLoader);
        if (!popup)
            return;
        popup.focusFor("", null);
        popup.x = Math.max(8, Math.min(width - popup.width - 8, x));
        popup.y = Math.max(8, Math.min(height - popup.implicitHeight - 8, y));
        popup.open();
    }
    /// Moves `popup` up or left until all of it is inside the view.
    function keepInside(popup) {
        popup.x = Math.max(8, Math.min(width - popup.width - 8, popup.x));
        popup.y = Math.max(8, Math.min(height - popup.height - 8, popup.y));
    }

    function openMeasurePopupAtCaret() {
        if (document.caretPage < 0)
            return;
        const at = caretPoint();
        openMeasurePopup(at.x - 24, at.y + 12);
    }
    /// Opens the chord symbol popup under the caret's beat, so that the
    /// symbol above the staff shows as it changes; over it when there is no
    /// room below (ADR-0080).
    function exploreChord(symbol: string) {
        if (document.caretPage >= 0)
            made(explorerLoader)?.start(symbol);
    }
    function openChordPopupAtCaret() {
        openWordsPopupAtCaret(made(chordPopupLoader));
    }
    /// Opens the beat text popup the same way (ADR-0081).
    function openTextPopupAtCaret() {
        openWordsPopupAtCaret(made(textPopupLoader));
    }
    /// Opens the volume and pan of the caret's beat (ADR-0193) under it, or
    /// over it when there is no room below; at the top of the view while no
    /// page shows the caret yet (a track just asked for).
    function openMixPopupAtCaret() {
        const popup = made(mixPopupLoader);
        if (!popup)
            return;
        if (document.caretPage < 0) {
            popup.x = Math.max(8, width - popup.width - 16);
            popup.y = 8;
            popup.open();
            return;
        }
        openWordsPopupAtCaret(popup);
    }
    /// Asks for the page of the settings with a guitar's symbols, at this one.
    signal symbolSettingsRequested(string symbol)

    /// A click on the note at (x, y) of page `page`, in staff spaces: it is
    /// chosen, offers its techniques, and playback starts there. False when
    /// there is no note.
    function pickNote(page: int, x: real, y: real, modifiers: int): bool {
        if (!ScoreNotePicker.tap(document, page, Qt.point(x, y), modifiers))
            return false;
        noteHandles.hold();
        const time = document.secondsAt(page, x, y);
        if (time >= 0)
            parkAt(time);
        return true;
    }

    /// Opens the menu of a guitar's symbol (ADR-0476) drawn in `box` of page
    /// `page`: under it, or over it when there is no room below, so that the
    /// symbol shows as it changes.
    function openSymbolMenu(symbol: string, page: int, box: rect) {
        const popup = made(symbolMenuLoader);
        if (!popup)
            return;
        const scale = unit * shownZoom;
        const middle = list.originX + pageX(page) + (box.x + box.width / 2) * scale - list.contentX;
        const top = list.y + list.originY + pageY(page) + box.y * scale - list.contentY;
        popup.over = top - 12;
        popup.under = top + box.height * scale + 12;
        popup.middle = middle;
        popup.show(symbol);
    }
    /// The same at the caret, for its note's first symbol; false when the
    /// note has none.
    function openSymbolMenuAtCaret(): bool {
        if (document.caretPage < 0)
            return false;
        const popup = made(symbolMenuLoader);
        if (!popup || popup.symbols.length === 0)
            return false;
        const caret = document.caretRect;
        openSymbolMenu(popup.symbols[0], document.caretPage, caret);
        return true;
    }

    /// Edits `symbol` (ScoreDocument::symbolAt()) of page `page` where it is
    /// drawn (ADR-0130): the chord symbol or the text of its beat in their
    /// popups, any other (signatures, clef, tempo, section) in the measure
    /// popup for the affected measure and staff.
    function editSymbol(page: int, symbol: var) {
        if (symbol.kind === undefined)
            return;
        const scale = unit * shownZoom;
        const box = symbol.rect;
        if (symbol.kind === "chord" || symbol.kind === "text") {
            // The caret goes to the symbol's beat: a chord's name is centred
            // over it, a text starts at it. Both stand above their staff.
            const x = symbol.kind === "chord" ? box.x + box.width / 2 : box.x + 0.1;
            if (!document.placeCaret(page, x, box.y + box.height + 2))
                return;
            if (symbol.kind === "chord")
                openChordPopupAtCaret();
            else
                openTextPopupAtCaret();
            return;
        }
        const track = symbol.track ?? document.caretTrack;
        const staff = symbol.staff ?? 0;
        const measure = symbol.measure ?? document.caretMeasure;
        if (track >= 0 && measure >= 0)
            document.caretToNote(track, staff, measure, 0, 0, 0);
        const left = list.originX + pageX(page) + box.x * scale
                     - list.contentX;
        const top = list.y + list.originY + pageY(page) + box.y * scale - list.contentY;
        const below = top + box.height * scale + 10;
        const popup = made(measurePopupLoader);
        if (!popup)
            return;
        popup.focusFor(symbol.kind, symbol);
        popup.x = Math.max(8, Math.min(width - popup.width - 8, left - 14));
        popup.y = below + popup.implicitHeight <= height - 8
                ? below : Math.max(8, top - popup.implicitHeight - 10);
        popup.open();
    }
    function openWordsPopupAtCaret(popup) {
        if (!popup || document.caretPage < 0)
            return;
        if (typeof popup.opening === "function")
            popup.opening();
        const at = caretPoint();
        const top = at.y - document.caretRect.height * unit * shownZoom;
        const below = at.y + 12;
        popup.x = Math.max(8, Math.min(width - popup.width - 8, at.x - 24));
        popup.y = below + popup.implicitHeight <= height - 8
                ? below : Math.max(8, top - popup.implicitHeight - 12);
        popup.open();
    }
    /// Shows the top of the next page (`step` 1) or of the one before (-1),
    /// as a scroll by hand that following playback waits for: what Page Down,
    /// Page Up and a foot pedal do (ADR-0199). The page is the one at the
    /// top of the view, or the one a turn still under way goes to.
    function turnPage(step: int) {
        const count = tops.length - 1;
        if (count <= 0)
            return;
        if (horizontal) {
            const x = scrollX.running ? scrollX.to : list.contentX;
            const at = Math.round((x - firstLeft + sideMargin) / Math.max(1, stride));
            const page = Math.max(0, Math.min(count - 1, at + step));
            scrolledByHand();
            scrollTo(-list.topMargin, boundedX(pageX(page) - sideMargin));
            return;
        }
        const y = (scrollY.running ? scrollY.to : list.contentY) - list.originY;
        // The margin over the first page is that page.
        const at = Math.max(0, Math.floor(pagesAt(y + 1)));
        const page = Math.max(0, Math.min(count - 1, step > 0 ? at + step : (
            y > pageY(at) + 1 ? at : at + step)));
        const highest = list.originY - list.topMargin;
        const lowest = list.originY + list.contentHeight + list.bottomMargin - list.height;
        scrolledByHand();
        scrollTo(Math.max(highest, Math.min(Math.max(highest, lowest), list.originY + pageY(page))),
                 list.contentX);
    }
    function scrollTo(y: real, x: real) {
        pendingHold = null;
        scrollY.stop();
        scrollX.stop();
        scrollY.to = y;
        scrollX.to = x;
        scrollY.start();
        scrollX.start();
    }

    focus: true
    activeFocusOnTab: true
    // One control for a reader and the keys: what is on its pages, the
    // keys reach through the caret (ADR-0235).
    Accessible.role: Accessible.Pane
    Accessible.name: qsTr("Score")

    function tryGapAdvance(): bool {
        const preview = document.advanceGapPreview(extendOnWriteAdvance);
        if (!preview)
            return false;
        if (document.caretMeasure + 1 === document.measureCount) {
            const dialog = made(fillPreview);
            dialog.title = preview;
            dialog.open();
        } else if (document.fillAndAdvance(false)) {
            reveal();
        }
        return true;
    }

    Loader {
        id: fillPreview
        active: false
        sourceComponent: AppDialog {
            parent: Overlay.overlay
            anchors.centerIn: parent
            width: Math.min(420, parent ? parent.width : 420)
            focus: true
            standardButtons: Dialog.Ok | Dialog.Cancel
            onAccepted: {
                if (!root.playing && root.fillOnWriteAdvance
                        && root.document.fillAndAdvance(root.extendOnWriteAdvance))
                    root.reveal();
            }
        }
    }

    // Every drag over the score: Escape, an undo, a redo and any other change of
    // the song let go of it, for it holds measures and notes by their places.
    HeldDrag {
        held: root.activeDrag !== null
        history: root.document
        onEscaped: root.activeDrag?.cancel()
        onStepping: root.activeDrag?.cancel()
    }
    Connections {
        target: root.dragSong
        function onSongChanged() { root.activeDrag?.cancel(); }
    }

    // The score's keys are ScoreKeys' (ADR-0032, ADR-0050): the view brings the
    // caret into view after what they did.
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Escape)
            noteHandles.release();
        if (staffCaret.press(event.key, event.modifiers, event.text)) {
            root.reveal();
            event.accepted = true;
        } else if (event.key === Qt.Key_Menu
                   || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
            // The keys of a menu open what a right click there would.
            if (!root.openSymbolMenuAtCaret())
                root.openMeasurePopupAtCaret();
            event.accepted = true;
        } else if (event.key === Qt.Key_Right && event.modifiers === Qt.NoModifier
                   && root.atEnd) {
            if (!event.isAutoRepeat && root.document.extendWriting(false))
                root.reveal();
            event.accepted = true;
        } else if (!root.playing && root.fillOnWriteAdvance
                   && event.key === Qt.Key_Right && event.modifiers === Qt.NoModifier
                   && !event.isAutoRepeat && root.tryGapAdvance()) {
            event.accepted = true;
        } else if (scoreKeys.press(event.key, event.modifiers, event.text)) {
            // A note moved to another pitch takes the caret with it.
            if (event.modifiers & Qt.AltModifier)
                staffCaret.follow();
            event.accepted = true;
        } else if (event.key === Qt.Key_Escape && (scoreGestures.clearBeats() || staffCaret.active)) {
            staffCaret.leave();
            event.accepted = true;
        }
    }

    // The caret on the notation (ADR-0491): it marks the note to write.
    StaffCaret {
        id: staffCaret

        document: root.document
        editor: root.editor
        addsMeasures: root.extendOnWriteAdvance && !root.playing
        onTook: message => root.sayAtCaret(message)
    }
    Binding {
        target: staffCaret
        property: "aids"
        value: root.settings?.writing
        when: root.settings !== null
    }
    /// The note the caret marks on the notation, "E5"; empty on a tablature.
    readonly property string staffNote: staffCaret.active ? staffCaret.place.name ?? "" : ""
    /// Where it is and what it takes, and the keys that do something with it.
    readonly property string staffStatus: staffCaret.status
    readonly property var staffKeys: staffCaret.keys

    /// Tells by the caret what an edit did to notes that were there, with a
    /// button that takes it back.
    function sayAtCaret(message: string, undoable = true) {
        const page = document.caretPage;
        const tip = page < 0 ? null : made(undoTipLoader);
        if (!tip)
            return;
        const scale = unit * shownZoom;
        const column = document.caretColumn;
        const at = list.contentItem.mapToItem(root, list.originX + pageX(page) + (column.x + column.width / 2) * scale,
                                              list.originY + pageY(page) + (column.y + column.height) * scale + 34);
        tip.show(message, at, undoable);
    }
    Connections {
        target: root.editor
        function onNotesDeleted(message) { root.sayAtCaret(message); }
    }
    /// Beside a crowded chord the pointer rests on, its notes at a size one can
    /// hit: `under` as ScoreNotePicker.under() has it.
    function offerLoupe(page: int, at: point, under: var) {
        const crowd = under.crowd ?? [];
        if (crowd.length === 0 || activeDrag) {
            loupeWait.stop();
            if (loupeLoader.item?.visible)
                loupeLeave.start();
            return;
        }
        loupeLeave.stop();
        const loupe = loupeLoader.item;
        if (loupe?.visible && loupe.page === page && Math.abs(loupe.place.x - at.x) < 2)
            return;
        loupeWait.page = page;
        loupeWait.at = at;
        loupeWait.crowd = crowd;
        loupeWait.restart();
    }
    Timer {
        id: loupeWait

        property int page: -1
        property point at
        property var crowd: []

        interval: 220
        onTriggered: {
            const loupe = root.made(loupeLoader);
            const scale = root.unit * root.shownZoom;
            loupe?.show(page, at, crowd, list.contentItem.mapToItem(
                root, list.originX + root.pageX(page) + (at.x + 2) * scale, list.originY + root.pageY(page) + at.y * scale));
        }
    }
    Timer {
        id: loupeLeave

        interval: 260
        onTriggered: {
            if (loupeLoader.item && !loupeLoader.item.hovered)
                loupeLoader.item.visible = false;
            else if (loupeLoader.item?.visible)
                restart();
        }
    }
    Loader {
        id: loupeLoader

        active: false
        z: 4
        sourceComponent: ChordLoupe {
            objectName: "chordLoupe"
            parent: root
            z: 4
            document: root.document
            onChosen: root.forceActiveFocus()
        }
    }
    Loader {
        id: undoTipLoader

        active: false
        anchors.fill: parent
        z: 3
        sourceComponent: Item {
            function show(text: string, at: point, undoable: bool) { tip.show(text, at, undoable); }

            UndoTip {
                id: tip

                objectName: "undoTip"
                document: root.document
            }
        }
    }

    ScoreKeys {
        id: scoreKeys

        document: root.document
        editor: root.editor
        onCaretMoved: root.reveal()
        onPageTurned: step => root.turnPage(step)
    }

    Connections {
        target: root.document

        // A song just opened or started: typing goes to it. One saved under a
        // new name leaves the keyboard, and what is held, where they were.
        function onSongReplaced() {
            root.cancelScoreEdits();
            root.forceActiveFocus();
        }
        // Another track or view lays the pages out anew, maybe with another
        // staff size (ADR-0171): the caret comes back into view once they are,
        // and the playback cursor's system while it plays.
        function onTrackChanged() {
            root.revealPending = !root.playing;
            root.jumpPending = root.revealPending;
        }
        function onViewChanged() {
            root.revealPending = !root.playing;
            root.jumpPending = root.revealPending;
        }
        function onLayoutChanged() {
            root.pendingHold = null;
        }
        // An edit's layout moved the caret's staff: scroll as far, so that it
        // stays where it was on screen, when it was in view.
        function onCaretHeld(spaces: real, pages: int) {
            if (root.zooming || root.pageHeight <= 0)
                return;
            const scale = root.unit * root.shownZoom;
            if (root.horizontal && pages !== 0) {
                root.revealCaret(true);
                return;
            }
            const shift = spaces * scale + pages * root.gap;
            const caret = root.document.caretRect;
            const y = scrollY.running ? scrollY.to : (list.beforeClamp ?? list.contentY);
            const top = list.originY + root.pageY(root.document.caretPage) + caret.y * scale - shift;
            if (shift === 0 || top < y || top + caret.height * scale > y + list.height)
                return;
            scrollY.stop();
            followY.stop();
            const highest = list.originY - list.topMargin;
            const lowest = list.originY + list.contentHeight + list.bottomMargin - list.height;
            const to = Math.max(highest, Math.min(Math.max(highest, lowest), y + shift));
            if (pages !== 0) {
                const from = sheets.itemAt(root.document.caretPage - pages);
                if (pages > 0 && from)
                    root.returnBand = from.lastPainted();
                root.pendingHold = { page: root.document.caretPage, y: to,
                                     staffY: (caret.y + caret.height / 2) * scale };
                root.finishHold();
            } else {
                list.contentY = to;
            }
        }
        function onCaretChanged() {
            list.beforeClamp = null;
            // The caret of another track or view waits for its pages: those
            // shown meanwhile are the ones it leaves.
            if (root.jumpPending && !root.document.busy) {
                root.revealCaret(true);
                root.jumpPending = false;
                root.revealPending = false;
            } else if (root.revealPending && !root.jumpPending) {
                root.revealCaret();
                root.revealPending = root.document.busy;
            }
            if (root.parkPending) {
                root.parkPending = false;
                root.parkAtCaret();
            }
        }
        // An edit from a panel, an undo or a redo hides the cursor as the keys
        // do, and leaves playback where it is: it was not made at the caret.
        function onScoreEdited() {
            root.parkAt(-1);
        }
    }

    NumberAnimation {
        id: scrollY

        target: list
        property: "contentY"
        duration: Theme.motion(160)
        easing.type: Easing.OutCubic
    }
    NumberAnimation {
        id: scrollX

        target: list
        property: "contentX"
        duration: Theme.motion(160)
        easing.type: Easing.OutCubic
    }

    Behavior on shownZoom {
        id: zoomMotion

        NumberAnimation {
            duration: Theme.motion(180)
            easing.type: Easing.OutCubic
        }
    }

    // Following the cursor (ADR-0170). The system it is in comes into view
    // whole when it is not, near the top so that the systems after it show
    // below; a system taller than the view comes in from its top. The cursor
    // moves every frame while playing, so a scroll already under way towards
    // the same place goes on rather than starting again.
    //
    // Scrolling by hand holds following off: from then on the view follows
    // only once the cursor goes into another system, and not before
    // followPause milliseconds have gone by since the last scroll by hand.
    readonly property int followPause: 1500
    /// Whether a scroll by hand holds following off.
    property bool heldByHand: false
    property real scrolledByHandAt: 0
    property string followedSystem: ""

    function scrolledByHand() {
        pendingHold = null;
        returnBand = null;
        heldByHand = true;
        scrolledByHandAt = Date.now();
        followY.stop();
        followX.stop();
    }
    /// Follows the cursor from where it is now, whatever was scrolled by hand.
    function followAgain() {
        heldByHand = false;
        followedSystem = "";
        follow();
    }
    onCursorChanged: follow()
    onFollowCursorChanged: followAgain()

    /// The system a cursor stands in, empty for none.
    function systemOf(place): string {
        return place.page === undefined ? "" : place.page + ":" + place.y.toFixed(3);
    }
    function follow() {
        // The cursor itself, not cursorShown: this runs as the cursor changes,
        // maybe before cursorShown follows it.
        if (!followCursor || cursor.page === undefined || zooming)
            return;
        const system = systemOf(cursor);
        const entered = system !== followedSystem;
        followedSystem = system;
        if (list.moving || (heldByHand && Date.now() - scrolledByHandAt < followPause))
            return;
        const scale = unit * shownZoom;
        const top = pageY(cursor.page) + (cursor.y - 6) * scale;
        const height = (cursor.height + 12) * scale;
        // Where the view is, or where it is going.
        const y = followY.running ? followY.to : list.contentY;
        const shown = top >= y && top + height <= y + list.height;
        if (!shown && (entered || !heldByHand || followY.running)) {
            heldByHand = false;
            const lead = Math.max(0, Math.min(list.height / 5, (list.height - height) / 2));
            const highest = list.originY - list.topMargin;
            const lowest = list.originY + list.contentHeight + list.bottomMargin - list.height;
            const to = Math.max(highest, Math.min(Math.max(highest, lowest), top - lead));
            if (!followY.running || Math.abs(followY.to - to) > 1) {
                followY.stop();
                followY.to = to;
                followY.start();
            }
        }
        const x = pageX(cursor.page) + cursor.x * scale;
        const left = followX.running ? followX.to : list.contentX;
        if (list.contentWidth > list.width && (x < left + 40 || x > left + list.width - 40)) {
            const to = Math.max(0, Math.min(list.contentWidth - list.width, x - list.width / 3));
            if (!followX.running || Math.abs(followX.to - to) > 1) {
                followX.stop();
                followX.to = to;
                followX.start();
            }
        }
    }

    NumberAnimation {
        id: followY

        target: list
        property: "contentY"
        duration: Theme.motion(420)
        easing.type: Easing.InOutCubic
    }
    NumberAnimation {
        id: followX

        target: list
        property: "contentX"
        duration: Theme.motion(420)
        easing.type: Easing.InOutCubic
    }

    // Keep the page under the middle of the view in place while zooming, or
    // the top of the first page when the view was there.
    onShownZoomChanged: {
        pendingHold = null;
        returnBand = null;
        zooming = true;
        if (heldAtTop)
            toTop();
        else
            restoreCentre();
        zooming = false;
        if (heldAtTop)
            updateCentre();
        if (horizontal && shownZoom === zoom) {
            if (playing && followCursor)
                follow();
            else if (keepCaretOnZoom)
                revealCaret(true);
        }
    }

    // Keep paper coordinates fixed. Gaps between sheets are screen pixels
    // and must not grow with the zoom factor.
    function zoomAround(mouse: point, value: real) {
        if (document.pageCount === 0)
            return;
        const x = list.contentX + mouse.x;
        const y = list.contentY - list.originY + mouse.y;
        const index = Math.max(0, Math.min(document.pageCount - 1,
            Math.floor(horizontal ? (x - firstLeft) / Math.max(1, stride) : pagesAt(y))));
        const left = pageX(index);
        const dx = (x - left) / shownZoom;
        const dy = (y - pageY(index)) / shownZoom;
        fit = "";
        scrolledByHand();
        putZoom(value);
        list.panTo(pageX(index) + dx * shownZoom - mouse.x,
                   list.originY + pageY(index) + dy * shownZoom - mouse.y);
    }

    DragHandler {
        acceptedButtons: Qt.MiddleButton
        target: null
        cursorShape: Qt.ClosedHandCursor
        property point start
        onActiveChanged: {
            if (active) {
                root.scrolledByHand();
                start = Qt.point(list.contentX, list.contentY);
            }
        }
        onActiveTranslationChanged: {
            if (active)
                list.panTo(start.x - activeTranslation.x, start.y - activeTranslation.y);
        }
    }

    /// Whether every measure is numbered over its barline, in place of the
    /// number a system starts with. The marks of the layout and their grips
    /// stand where they would.
    readonly property bool numberRow: !layoutMarks

    // Selecting with the mouse (ADR-0491): beat by beat, as text is, when the
    // drag starts inside a staff, or between it and its tablature; the notes a
    // box takes in when it starts anywhere else, or with Shift. It stays on the
    // view, so that the page it started on may be scrolled away and unloaded
    // meanwhile.
    Item {
        id: selectionDrag

        objectName: "selectionDrag"
        anchors.fill: parent
        z: 8
        Accessible.ignored: true

        readonly property bool dragging: root.activeDrag === selectionDrag
        property bool boxed: false
        /// It started on a note that was not chosen first, which stays put.
        property bool fromNote: false
        property int told: 0
        /// The chord a drag up or down goes along, note by note; sideways it
        /// goes on to the beats.
        property var column: ({})
        // Where it started, in staff spaces on its page, and the pointer.
        property int fromPage: 0
        property point from
        property point at
        /// The pointer moved since the selection last followed it.
        property bool stale: false

        function begin(page: int, start: point, loose: bool, anchored: bool) {
            fromPage = page;
            from = start;
            boxed = loose || (!anchored && !scoreGestures.onStaff(page, start.x, start.y));
            fromNote = false;
            column = boxed || anchored ? ({}) : ScoreNotePicker.chordColumn(root.document, page, start);
            at = tracker.point.position;
            root.forceActiveFocus();
            root.scrolledByHand();
            staffCaret.leave();
            root.beginDrag(selectionDrag);
            root.document.holdEditPlace(true);
            extend();
        }
        /// The pointer is let go of, or the drag taken back: what follows the
        /// selection beside the score does now, and not at every step.
        function end() {
            root.endDrag(selectionDrag);
            root.dragSong?.holdEditPlace(false);
        }
        function extend() {
            stale = false;
            if (root.document.pageCount === 0)
                return;
            const x = list.contentX + at.x;
            const y = list.contentY - list.originY + at.y;
            const page = Math.max(0, Math.min(root.document.pageCount - 1, Math.floor(
                root.horizontal ? (x - root.firstLeft) / Math.max(1, root.stride) : root.pagesAt(y))));
            const scale = root.unit * root.shownZoom;
            const to = Qt.point((x - root.pageX(page)) / scale, (y - root.pageY(page)) / scale);
            const down = to.y - from.y;
            if (boxed) {
                ScoreNotePicker.selectBox(root.document, fromPage, from, page, to, root.horizontal);
            } else if (column.left !== undefined && page === fromPage && Math.abs(to.x - from.x) < 2.2
                       && Math.abs(down) > Math.abs(to.x - from.x)) {
                scoreGestures.clearBeats();
                ScoreNotePicker.selectBox(root.document, page, Qt.point(column.left, from.y - 0.6 * Math.sign(down)),
                                          page, Qt.point(column.right, to.y + 0.3 * Math.sign(down)), false);
            } else {
                scoreGestures.selectBeats(fromPage, from, page, to);
            }
        }
        function cancel() {
            end();
            // Another song may show by now: its selection stays.
            if (!scoreGestures.clearBeats())
                root.dragSong?.clearSelection();
        }

        PointHandler {
            id: tracker

            acceptedDevices: PointerDevice.Mouse
            acceptedButtons: Qt.LeftButton
            onPointChanged: {
                if (active && selectionDrag.dragging) {
                    selectionDrag.at = point.position;
                    selectionDrag.stale = true;
                }
            }
            onActiveChanged: {
                if (active || !selectionDrag.dragging)
                    return;
                if (selectionDrag.stale)
                    selectionDrag.extend();
                selectionDrag.end();
                if (!selectionDrag.boxed || scoreGestures.passage.length > 0)
                    root.touched(); // it plays from where the selection starts
                // Twice in a run is enough to learn it.
                if (selectionDrag.fromNote && root.settings?.writingNotices === "all" && selectionDrag.told < 2) {
                    ++selectionDrag.told;
                    root.sayAtCaret(qsTr("To move a note, click it first"), false);
                }
            }
        }
        // Once a frame, however often the pointer says where it is. Near an
        // edge the view goes on by itself, faster the closer it is to it.
        FrameAnimation {
            /// Pixels a second at `at`, along an edge as long as `size`.
            function speed(at: real, size: real): real {
                const depth = Math.max(40 - at, at - size + 40, 0);
                return Math.min(2400, 12 * depth + 0.25 * depth * depth) * (at < size / 2 ? -1 : 1);
            }

            running: selectionDrag.dragging
            onTriggered: {
                const seconds = Math.min(frameTime, 0.05);
                const dx = speed(selectionDrag.at.x, root.width) * seconds;
                const dy = speed(selectionDrag.at.y, root.height) * seconds;
                const shown = Qt.point(list.contentX, list.contentY);
                if (dx !== 0 || dy !== 0)
                    list.panTo(shown.x + dx, shown.y + dy);
                if (selectionDrag.stale || list.contentX !== shown.x || list.contentY !== shown.y)
                    selectionDrag.extend();
            }
        }
        Loader {
            readonly property real scale: root.unit * root.shownZoom
            readonly property real startX: root.pageX(selectionDrag.fromPage) + selectionDrag.from.x * scale - list.contentX
            readonly property real startY: list.originY + root.pageY(selectionDrag.fromPage)
                                        + selectionDrag.from.y * scale - list.contentY

            active: selectionDrag.dragging && selectionDrag.boxed
            x: Math.min(startX, selectionDrag.at.x)
            y: Math.min(startY, selectionDrag.at.y)
            width: Math.abs(selectionDrag.at.x - startX)
            height: Math.abs(selectionDrag.at.y - startY)
            sourceComponent: Shape {
                id: box

                objectName: "selectionBox"

                ShapePath {
                    strokeColor: Theme.marks.selection.edge
                    strokeWidth: 1.5
                    strokeStyle: ShapePath.DashLine
                    dashPattern: [4, 3]
                    fillColor: Qt.alpha(Theme.marks.selection.colour, 0.1)
                    PathRectangle {
                        width: box.width
                        height: box.height
                    }
                }
            }
        }
    }

    // The pages, each where pageY() puts it. A page, and each band of it, is
    // loaded only near the view, so that only those near it hold a texture.
    Flickable {
        id: list
        objectName: "pages"

        // How far above and below the view pages and their bands stay
        // loaded: a page, but no more than the view's own height, so that at
        // a high zoom only the bands in and next to the view hold a texture
        // (ADR-0248).
        // Dock changes can temporarily leave the viewport with no height.
        // Keep the last valid loading range until its geometry settles.
        property real viewportHeight: 0
        readonly property real buffer: Math.min(root.pageHeight, viewportHeight)
        // Change the delegate range only at a page boundary while panning.
        readonly property int firstSheet: root.horizontal
                ? Math.floor((contentX - root.firstLeft) / Math.max(1, root.stride)) - 1 : 0
        readonly property int lastSheet: root.horizontal
                ? Math.floor((contentX + width - root.firstLeft) / Math.max(1, root.stride)) + 1 : 0
        property int loadedFirst: 0
        property int loadedLast: -1
        readonly property point loadedRange: root.horizontal
            ? Qt.point(Math.max(0, firstSheet), Math.min(root.tops.length - 2, lastSheet))
            : Qt.point(root.firstPageEndingAtOrAfter(contentY - buffer),
                       root.lastPageStartingAtOrBefore(contentY + viewportHeight + buffer))
        readonly property int firstLoadedPage: loadedRange.x
        readonly property int lastLoadedPage: loadedRange.y

        function syncLoadedSheets(): void {
            const first = loadedRange.x;
            const last = loadedRange.y;
            const count = sheets.count;
            const oldFirst = Math.max(0, loadedFirst);
            const oldLast = Math.min(count - 1, loadedLast);
            for (let i = oldFirst; i <= oldLast; ++i) {
                if (i < first || i > last) {
                    const sheet = sheets.itemAt(i);
                    if (sheet)
                        sheet.loaded = false;
                }
            }
            const newFirst = Math.max(0, first);
            const newLast = Math.min(count - 1, last);
            for (let i = newFirst; i <= newLast; ++i) {
                const sheet = sheets.itemAt(i);
                if (sheet && !sheet.loaded)
                    sheet.loaded = true;
            }
            loadedFirst = first;
            loadedLast = last;
        }
        onLoadedRangeChanged: syncLoadedSheets()
        Component.onCompleted: syncLoadedSheets()

        anchors.fill: parent
        topMargin: 24
        bottomMargin: 24
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.AutoFlickIfNeeded
        // A drag of the mouse chooses or moves notes; the wheel, the middle
        // button and a finger scroll.
        acceptedButtons: root.dragsNotes ? Qt.NoButton : Qt.LeftButton
        contentWidth: Math.max(width, (root.horizontal ? root.rowWidth : root.pageWidth) + 2 * root.sideMargin)
        // Flickable clamps contentY synchronously when the final page goes
        // away. The caretHeld signal follows layoutChanged and needs the
        // position from before that clamp.
        property var beforeClamp: null
        readonly property real span: root.horizontal ? root.tallest * root.unit * root.shownZoom
                                                     : Math.max(0, root.pageY(root.tops.length - 1) - root.gap)
        contentHeight: 0
        onSpanChanged: {
            beforeClamp = span < contentHeight && contentY > span + bottomMargin - height
                          ? contentY : null;
            contentHeight = span;
        }

        onContentYChanged: {
            if (!root.horizontal)
                root.updateCentre();
        }
        onContentXChanged: {
            if (root.horizontal)
                root.updateCentre();
        }
        onWidthChanged: {
            if (root.horizontal)
                root.updateCentre();
        }
        onHeightChanged: {
            if (height > 0) {
                viewportHeight = height;
                root.updateCentre();
            }
        }

        WheelHandler {
            enabled: root.horizontal
            target: null
            acceptedModifiers: Qt.NoModifier
            onWheel: event => {
                if (event.pixelDelta.x || event.pixelDelta.y || !event.angleDelta.y) {
                    event.accepted = false;
                    return;
                }
                root.scrolledByHand();
                list.contentX = root.boundedX(list.contentX - event.angleDelta.y);
                event.accepted = true;
            }
        }

        // Ctrl + wheel (or a pinch on a touchpad) zooms. The handler belongs
        // to the pages, so it takes the wheel before they do: a Flickable
        // scrolls with the wheel whatever keys are held, and lets it go on to
        // the items under it only at the top or the bottom of the song.
        WheelHandler {
            objectName: "zoomWheel"
            target: null
            acceptedModifiers: Qt.ControlModifier
            onWheel: event => {
                const delta = event.angleDelta.y || event.pixelDelta.y;
                root.zoomAround(point.position, root.zoom * Math.pow(1.0015, delta));
            }
        }
        function panTo(x: real, y: real) {
            contentX = Math.max(originX, Math.min(originX + contentWidth - width, x));
            contentY = Math.max(originY - topMargin,
                                Math.min(originY + contentHeight + bottomMargin - height, y));
            root.updateCentre();
        }

        // A drag, a flick or the wheel: scrolled by hand.
        onMovementStarted: root.scrolledByHand()

        ScrollBar.vertical: Scroll {
            follows: false
            onPressedChanged: {
                if (pressed)
                    root.scrolledByHand();
            }
        }
        ScrollBar.horizontal: Scroll {
            follows: false
            onPressedChanged: {
                if (pressed)
                    root.scrolledByHand();
            }
        }

        // The continuous view's strips lie on one sheet with one shadow, so
        // that no seam shows between them. The sheet is as dim as the strips
        // in a dark theme, also where a strip is not loaded yet.
        RectangularShadow {
            anchors.fill: scroll
            visible: scroll.visible
            offset.y: 3
            radius: 2
            blur: 18
            spread: 0
            color: Theme.pageShadow
        }
        Rectangle {
            id: scroll

            visible: root.document.showsStrips && root.document.pageCount > 0
            x: root.firstLeft
            width: root.horizontal ? root.rowWidth : root.pageWidth
            height: list.contentHeight
            radius: 2
            color: Theme.pageVeiled ? Theme.veiledPage : root.paper
        }

        // Preserve the existing sheets and their painted bands when a break
        // changes the number of pages. A numeric model resets every delegate.
        Repeater {
            id: sheets

            readonly property int pageCount: root.document.pageCount

            function fit(): void {
                if (sheetSlots.count > pageCount)
                    sheetSlots.remove(pageCount, sheetSlots.count - pageCount);
                while (sheetSlots.count < pageCount)
                    sheetSlots.append({});
                list.syncLoadedSheets();
            }

            onPageCountChanged: fit()
            Component.onCompleted: fit()
            model: ListModel {
                id: sheetSlots
            }

            delegate: Item {
                id: sheet

                required property int index
                /// The symbol under the pointer on this page that a click
                /// edits (ScoreDocument::symbolAt()); empty while there is none.
                property var symbol: ({})
                readonly property bool arriving: root.pendingHold?.page === index
                property bool loaded: false

                x: loaded || arriving ? (root.horizontal ? root.pageX(index) : 0) : 0
                y: loaded || arriving ? root.pageY(index) : 0
                width: loaded || arriving ? (root.horizontal ? root.pageWidth : list.contentWidth) : 0
                height: loaded || arriving ? root.pageExtent(index) : 0

                function lastPainted(): Item {
                    if (!sheetLoader.item)
                        return null;
                    const rows = sheetLoader.item.rows;
                    let last = null;
                    for (let i = 0; i < rows.count; ++i) {
                        const row = rows.itemAt(i);
                        if (row?.ready && (!last || row.y > last.y))
                            last = row;
                    }
                    return last;
                }
                function readyAt(staffY: real): bool {
                    if (!sheetLoader.item)
                        return false;
                    const rows = sheetLoader.item.rows;
                    for (let i = 0; i < rows.count; ++i) {
                        const row = rows.itemAt(i);
                        if (row && row.y <= staffY && staffY < row.y + row.height)
                            return row.ready;
                    }
                    return true;
                }

                Loader {
                    id: sheetLoader
                    anchors.fill: parent
                    active: sheet.arriving || sheet.loaded
                    sourceComponent: sheetContent
                }

                Component {
                    id: sheetContent

                    Item {
                        id: content

                        readonly property alias rows: bands
                        /// Moves when a layout changes this page, and stays
                        /// when it hands it back as it was: what is read off
                        /// the page alone follows it, not every layout.
                        readonly property int revision: root.document.pageRevisions[sheet.index] ?? 0

                        // A soft shadow under the paper, drawn analytically on the GPU.
                        RectangularShadow {
                            anchors.fill: paper
                            visible: !root.document.showsStrips
                            offset.y: 3
                            radius: 2
                            blur: 18
                            spread: 0
                            color: Theme.pageShadow
                        }

                        Item {
                            id: paper

                            width: root.pageWidth
                            height: sheet.height
                            anchors.horizontalCenter: parent.horizontalCenter
                            // Its clicks put the caret, open what is under it
                            // or put a note: what the score's keys and the
                            // commands do from the keyboard (ADR-0235).
                            Accessible.ignored: true

                            Rectangle {
                                anchors.fill: parent
                                visible: !root.document.showsStrips
                                radius: 2
                                color: root.paper
                            }

                            // The page in bands, one a system (ADR-0248): only
                            // the bands near the view are loaded and hold a
                            // texture, and an edit paints again only the bands
                            // it changed. Between them the paper shows.
                            Repeater {
                                id: bands

                                // The top and the bottom of each band, in staff
                                // spaces from the top of the page, as the last
                                // layout cut them.
                                readonly property var edges: content.revision > 0
                                                             ? root.document.bandEdges(sheet.index)
                                                             : []

                                // One slot a band. Bands come and go at the end,
                                // so that a system joining or leaving the page
                                // does not make the other bands' items again.
                                function fit(): void {
                                    const count = edges.length / 2;
                                    if (slots.count > count)
                                        slots.remove(count, slots.count - count);
                                    while (slots.count < count)
                                        slots.append({});
                                }

                                onEdgesChanged: fit()
                                Component.onCompleted: fit()

                                model: ListModel {
                                    id: slots
                                }

                                delegate: Item {
                                    id: bandSlot

                                    required property int index
                                    // A staff space in pixels, and where the band
                                    // starts in staff spaces.
                                    readonly property real staffSpace: root.unit * root.shownZoom
                                    readonly property real topEdge: bands.edges[2 * index] ?? 0

                                    y: topEdge * staffSpace
                                    width: paper.width
                                    height: ((bands.edges[2 * index + 1] ?? topEdge) - topEdge)
                                            * staffSpace

                                    readonly property bool ready: bandLoader.item?.painted ?? false
                                    onReadyChanged: {
                                        if (arriving && ready)
                                            root.finishHold();
                                    }
                                    readonly property bool arriving: sheet.arriving
                                        && y <= root.pendingHold?.staffY && root.pendingHold?.staffY < y + height

                                    Loader {
                                        id: bandLoader
                                        anchors.fill: parent
                                        active: bandSlot.arriving || bandSlot === root.returnBand
                                                || sheet.y + bandSlot.y + bandSlot.height
                                                >= list.contentY - list.buffer
                                                && sheet.y + bandSlot.y
                                                <= list.contentY + list.viewportHeight + list.buffer

                                        sourceComponent: ScorePage {
                                            document: root.document
                                            index: sheet.index
                                            // Its own `band` is not the slot: named by id.
                                            band: bandSlot.index
                                            paper: root.paper
                                            ink: root.ink
                                            staff: root.staffInk
                                            activeVoice: root.dimInactiveVoices && root.document
                                                         ? root.document.caretVoice : 0
                                            voiceInks: root.voiceInks
                                            measureNumbers: !root.numberRow
                                            triedInk: root.markColor
                                        }
                                    }
                                }
                            }

                            // In a dark theme a light page is dimmed, so that it
                            // does not glare on the dark desk.
                            Rectangle {
                                anchors.fill: parent
                                radius: root.document.showsStrips ? 0 : 2
                                visible: Theme.pageVeiled && !root.document.showsStrips
                                color: Theme.pageVeil
                            }

                            // A dark page on the dark desk: its hairline over
                            // the bands, which are painted to its edges.
                            Rectangle {
                                anchors.fill: parent
                                radius: 2
                                visible: root.outlined && !root.document.showsStrips
                                color: "transparent"
                                border.width: 1
                                border.color: Theme.line
                            }

                            // The measure playing, or the caret's while playback is
                            // stopped: shaded across its system, every staff of every
                            // track and voice shown.
                            Rectangle {
                                readonly property real scale: root.unit * root.shownZoom
                                readonly property rect box: root.shadedMeasure >= 0
                                                            && root.document.pageCount > 0
                                                            ? root.document.measureBox(
                                                                  sheet.index, root.shadedMeasure)
                                                            : Qt.rect(0, 0, 0, 0)

                                // One tint at a time: what is selected has its own.
                                readonly property bool selected: root.document.selectionRevision >= 0
                                                                 && scoreGestures.beatsRevision >= 0
                                                                 && scoreGestures.covers(root.shadedMeasure)

                                objectName: "measureShade"
                                visible: box.width > 0 && !selected && Theme.caretLook !== "dim"
                                x: box.x * scale
                                y: box.y * scale
                                width: box.width * scale
                                height: box.height * scale
                                radius: 0.3 * scale
                                color: Theme.marks.measure.wash
                            }

                            // Where playback goes next when it leaves the order of
                            // the page (ADR-0198): outlined, "Next" over its corner,
                            // while the measure before the jump plays.
                            Rectangle {
                                readonly property real scale: root.unit * root.shownZoom
                                readonly property rect box: root.jumpMeasure >= 0
                                                            ? root.document.measureBox(
                                                                  sheet.index, root.jumpMeasure)
                                                            : Qt.rect(0, 0, 0, 0)

                                objectName: "jumpOutline"
                                visible: box.width > 0
                                x: box.x * scale
                                y: box.y * scale
                                width: box.width * scale
                                height: box.height * scale
                                radius: 3
                                color: "transparent"
                                border.color: Theme.pageAccentInk
                                border.width: 2

                                Rectangle {
                                    x: 0
                                    y: -height - 2
                                    width: jumpLabel.implicitWidth + 10
                                    height: jumpLabel.implicitHeight + 2
                                    radius: height / 2
                                    color: Theme.pageAccent

                                    Text {
                                        id: jumpLabel

                                        anchors.centerIn: parent
                                        text: qsTr("Next")
                                        font.pixelSize: Theme.fontCaption
                                        font.bold: true
                                        color: Theme.pageAccentText
                                    }
                                }
                            }

                            // The A-B loop (ADR-0172): a band over the top of what
                            // it repeats, a system at a time, as the song string
                            // draws it; to the end of A's measure while B is to
                            // come.
                            Repeater {
                                model: root.loopFirst >= 0 && root.document.pageCount > 0
                                       ? scoreGestures.loopSpans(sheet.index, root.loopFirst, root.loopLast,
                                                                 root.loopFrom, root.looping ? root.loopTo : -1)
                                       : []

                                delegate: Rectangle {
                                    required property rect modelData
                                    readonly property rect span: modelData
                                    readonly property real scale: root.unit * root.shownZoom

                                    objectName: "loopSpan"
                                    x: span.x * scale
                                    y: (span.y + span.height / 2) * scale - height / 2
                                    width: span.width * scale
                                    height: Math.max(3, 0.6 * scale)
                                    radius: height / 2
                                    color: Theme.pageDark
                                           ? Qt.alpha(Theme.pageAccentInk, root.looping ? 0.6 : 0.35)
                                           : Qt.alpha(Theme.pageAccent, root.looping ? 0.4 : 0.22)
                                }
                            }

                            Repeater {
                                model: root.looping && root.chordAudio ? 2 : 0
                                delegate: Rectangle {
                                    id: endpoint
                                    required property int index
                                    readonly property bool first: index === 0
                                    readonly property int measure: first ? root.loopFirst : root.loopLast
                                    readonly property real factor: root.unit * root.shownZoom
                                    readonly property rect area: root.document.selectionRevision >= 0
                                        ? scoreGestures.loopSpans(sheet.index, measure, measure, root.loopFrom,
                                                                  root.loopTo)[0] ?? Qt.rect(0, 0, 0, 0)
                                        : Qt.rect(0, 0, 0, 0)
                                    visible: area.width > 0
                                    activeFocusOnTab: true
                                    Accessible.role: Accessible.Slider
                                    Accessible.name: (first ? "A " : "B ") + (measure + 1)
                                    border.width: activeFocus ? 2 : 0
                                    border.color: Theme.pageAccentInk
                                    function adjust(target: int) {
                                        if (target < 0 || target >= root.document.measureCount)
                                            return;
                                        if (first)
                                            root.loopMeasures(Math.min(target, root.loopLast), root.loopLast);
                                        else
                                            root.loopMeasures(root.loopFirst, Math.max(target, root.loopFirst));
                                    }
                                    Keys.onLeftPressed: adjust(measure - 1)
                                    Keys.onRightPressed: adjust(measure + 1)
                                    Keys.onEscapePressed: root.forceActiveFocus()
                                    z: 6
                                    x: (area.x + (first ? 0 : area.width)) * factor - width / 2
                                       + (handle.dragging ? handle.delta.x : 0)
                                    y: (area.y + area.height / 2) * factor - height / 2
                                       + (handle.dragging ? handle.delta.y : 0)
                                    width: 18
                                    height: 18
                                    radius: 9
                                    color: Theme.pageAccent
                                    Text {
                                        anchors.centerIn: parent
                                        text: endpoint.first ? "A" : "B"
                                        color: Theme.pageAccentText
                                        font.bold: true
                                        font.pixelSize: 11
                                    }
                                    MouseArea {
                                        id: handle
                                        readonly property bool dragging: root.activeDrag === handle
                                        property point delta
                                        property point start
                                        function cancel() {
                                            root.endDrag(handle);
                                        }
                                        anchors.fill: parent
                                        preventStealing: true
                                        cursorShape: dragging ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                                        onPressed: mouse => {
                                            root.forceActiveFocus();
                                            delta = Qt.point(0, 0);
                                            start = mapToItem(paper, mouse.x, mouse.y);
                                            root.beginDrag(handle);
                                        }
                                        onCanceled: cancel()
                                        onPositionChanged: mouse => {
                                            const at = mapToItem(paper, mouse.x, mouse.y);
                                            delta = Qt.point(at.x - start.x, at.y - start.y);
                                        }
                                        onReleased: {
                                            // A press that goes nowhere moves no end: the
                                            // handle stands over the measure beside too.
                                            const moved = dragging && Math.hypot(delta.x, delta.y)
                                                                      >= Qt.styleHints.startDragDistance;
                                            root.endDrag(handle);
                                            if (!moved)
                                                return;
                                            const x = (start.x + delta.x) / endpoint.factor;
                                            const y = (start.y + delta.y) / endpoint.factor;
                                            const target = scoreGestures.measureUnder(sheet.index, x, y);
                                            endpoint.adjust(target);
                                        }
                                    }
                                }
                            }

                            // Changes to the score leave the player's selection alone.
                            Repeater {
                                model: root.document.hasHighlights && root.document.selectionRevision >= 0
                                       ? root.document.highlightBoxes(sheet.index) : []

                                delegate: Rectangle {
                                    required property rect modelData
                                    readonly property real scale: root.unit * root.shownZoom

                                    objectName: "changedMeasure"
                                    Accessible.ignored: true
                                    x: modelData.x * scale
                                    y: modelData.y * scale
                                    width: modelData.width * scale
                                    height: modelData.height * scale
                                    radius: 3
                                    color: Qt.alpha(Theme.pageAccent, Theme.pageDark ? 0.18 : 0.09)

                                    Rectangle {
                                        anchors.bottom: parent.bottom
                                        width: parent.width
                                        height: 2
                                        color: Theme.pageAccentInk
                                    }
                                }
                            }

                            // What is selected, measures or beats, an even wash
                            // with a stop at each end (ADR-0491). Its items are
                            // kept, and stretch, while it is on as many systems.
                            Repeater {
                                id: selection

                                readonly property var areas: root.document.selectionRevision >= 0
                                                             && scoreGestures.beatsRevision >= 0
                                                             && content.revision > 0
                                                             ? scoreGestures.selectedAreas(sheet.index) : []

                                model: areas.length
                                delegate: Rectangle {
                                    id: selected

                                    required property int index
                                    readonly property var modelData: selection.areas[index]
                                                                     ?? ({ area: Qt.rect(0, 0, 0, 0), first: false, last: false })
                                    readonly property real scale: root.unit * root.shownZoom

                                    objectName: "selectedArea"
                                    x: modelData.area.x * scale
                                    y: modelData.area.y * scale
                                    width: modelData.area.width * scale
                                    height: modelData.area.height * scale
                                    radius: 0.3 * scale
                                    color: Theme.marks.selection.wash
                                    border.color: Qt.alpha(Theme.marks.selection.edge, 0.55)
                                    border.width: Math.max(1, 0.12 * scale)

                                    Repeater {
                                        model: 2

                                        Rectangle {
                                            required property int index

                                            visible: index === 0 ? selected.modelData.first : selected.modelData.last
                                            x: (index === 0 ? 0 : selected.width) - width / 2
                                            width: Math.max(2, 0.28 * selected.scale)
                                            height: selected.height
                                            radius: width / 2
                                            color: Theme.marks.selection.edge
                                        }
                                    }
                                }
                            }

                            // The gaps of the short voices (ADR-0021), each in its
                            // voice's colour, from after its last beat to the
                            // barline: a bar with the voice's number above the
                            // staff for voices 1 and 3, under it for 2 and 4, and
                            // for the caret's voice a light wash across the staff
                            // too. Another voice's gap is a faint outline, as
                            // strong as the caret's while every voice shows. Over
                            // the page and never in it, so never printed. Its
                            // items are kept while an edit leaves as many gaps
                            // on the page.
                            Repeater {
                                id: gaps

                                // Read at each layout, which finds the short
                                // voices before it tells of its pages.
                                readonly property var marks: root.showVoiceGaps && root.document.pageCount > 0
                                                             ? root.document.gapMarks(sheet.index) : []

                                model: marks.length
                                delegate: Item {
                                    id: gap

                                    required property int index
                                    readonly property var mark: gaps.marks[index] ?? ({
                                        track: 0, staff: 0, measure: 0, voice: 1, remaining: "", polyphonic: false,
                                        x: 0, y: 0, width: 0, height: 0, barY: 0, barHeight: 0
                                    })
                                    readonly property real scale: root.unit * root.shownZoom
                                    readonly property int voice: mark.voice
                                    readonly property color hue: Theme.voiceHue(voice, true)
                                    readonly property bool caretVoice: root.document.caretVoice === voice
                                    readonly property bool strong: caretVoice || !root.dimInactiveVoices
                                    // Fit the whole marker inside the clear strip.
                                    // Keep just the line if the digit would be illegible.
                                    readonly property real room: mark.barHeight * scale
                                    readonly property real thickness: Math.min(room, Math.max(3, 0.45 * scale))
                                    readonly property real badgeSize: Math.min(width, room) >= 10
                                                                      ? Math.min(width, room, 18, Math.max(12, 1.3 * scale))
                                                                      : 0

                                    objectName: "gapMark"
                                    Accessible.role: Accessible.StaticText
                                    Accessible.name: qsTr("Voice %1 · %2 left in this measure")
                                                     .arg(gap.voice).arg(mark.remaining)
                                    x: mark.x * scale
                                    y: mark.y * scale
                                    width: mark.width * scale
                                    height: mark.height * scale

                                    Rectangle {
                                        anchors.fill: parent
                                        visible: gap.caretVoice
                                        radius: 3
                                        color: Theme.gapWash
                                        clip: true
                                        // Another voice can still have notes inside this gap.
                                        Repeater {
                                            id: hatches
                                            model: gap.caretVoice && !gap.mark.polyphonic
                                                   ? Math.min(8, Math.floor(gap.width / 10)) : 0
                                            delegate: Rectangle {
                                                required property int index
                                                x: (index + 0.5) * gap.width / Math.max(1, hatches.count)
                                                y: -gap.height / 4
                                                height: gap.height * 1.5
                                                width: 1
                                                rotation: 24
                                                color: Theme.gapHatch
                                            }
                                        }
                                    }
                                    // Which voice it is matters with two of them: one
                                    // alone has only its shade (ADR-0503).
                                    Rectangle {
                                        id: line

                                        objectName: "gapLine"
                                        visible: gap.mark.polyphonic && gap.thickness >= 1
                                        x: gap.badgeSize / 2
                                        width: Math.max(gap.thickness, parent.width - x)
                                        height: gap.thickness
                                        y: (gap.mark.barY - gap.mark.y) * gap.scale - height / 2
                                        radius: height / 2
                                        color: gap.strong ? gap.hue : "transparent"
                                        border.width: gap.strong ? 0 : 1
                                        border.color: Qt.alpha(gap.hue, 0.6)
                                        opacity: gap.strong ? 0.9 : 0.75
                                    }
                                    Rectangle {
                                        id: badge

                                        visible: line.visible && gap.badgeSize > 0
                                        width: gap.badgeSize
                                        height: width
                                        radius: width / 2
                                        y: line.y + line.height / 2 - height / 2
                                        color: gap.strong ? gap.hue : Theme.page
                                        border.width: gap.strong ? 0 : 1
                                        border.color: gap.hue
                                        opacity: gap.strong ? 1.0 : 0.75

                                        Text {
                                            anchors.centerIn: parent
                                            text: gap.voice
                                            font.pixelSize: Math.max(1, Math.round(parent.height * 0.62))
                                            font.weight: Font.DemiBold
                                            color: gap.strong ? Theme.voiceBadgeText(gap.voice) : gap.hue
                                        }
                                    }
                                    // Fills it with rests: the badge of a voice, and
                                    // where there is none, what is missing in words
                                    // while the pointer or the keyboard is there.
                                    AbstractButton {
                                        id: filler

                                        readonly property bool worded: !gap.mark.polyphonic

                                        visible: badge.visible || worded
                                        opacity: !worded || visualFocus || hovered
                                                 || (gapHover.hovered && !root.activeDrag && !root.playing) ? 1 : 0
                                        hoverEnabled: true
                                        // Unseen, it is the notes under it that are clicked.
                                        containmentMask: QtObject {
                                            function contains(at: point): bool {
                                                return filler.opacity > 0 && at.x >= 0 && at.y >= 0
                                                        && at.x < filler.width && at.y < filler.height;
                                            }
                                        }
                                        objectName: "fillVoiceGap"
                                        x: worded ? Math.min((gap.width - width) / 2, paper.width - gap.x - width - 4)
                                                  : badge.x - 2
                                        y: worded ? -height : badge.y - 2
                                        width: worded ? offer.implicitWidth + 20 : badge.width + 4
                                        height: worded ? offer.implicitHeight + 10 : width
                                        enabled: !root.playing && !root.document.busy
                                        background: Rectangle {
                                            color: filler.worded ? Theme.surface : "transparent"
                                            radius: filler.worded ? Theme.radiusSmall : width / 2
                                            border.color: filler.worded && !filler.visualFocus ? Theme.line : gap.hue
                                            border.width: filler.worded || filler.hovered || filler.visualFocus ? 1 : 0
                                        }
                                        Row {
                                            id: offer

                                            visible: filler.worded
                                            anchors.centerIn: parent
                                            spacing: 8

                                            PlainLabel {
                                                text: gap.mark.missing ?? ""
                                                font.pixelSize: Theme.fontSmall
                                                color: Theme.ink
                                            }
                                            PlainLabel {
                                                text: qsTr("Fill")
                                                font.pixelSize: Theme.fontSmall
                                                font.weight: Font.DemiBold
                                                color: Theme.accentInk
                                            }
                                        }
                                        // Never the control of a measure out of sight.
                                        onVisualFocusChanged: {
                                            if (visualFocus)
                                                root.revealItem(this);
                                        }
                                        Accessible.name: qsTr("Fill %1 in voice %2 with rests")
                                                         .arg(gap.mark.remaining).arg(gap.voice)
                                        ToolTip.visible: hovered && !worded
                                        ToolTip.delay: Theme.tipDelay
                                        ToolTip.text: Accessible.name
                                        onClicked: {
                                            const mark = gap.mark;
                                            root.forceActiveFocus();
                                            root.document.fillGap(mark.track, mark.staff, mark.measure, gap.voice);
                                        }
                                    }
                                    HoverHandler {
                                        id: gapHover
                                    }

                                    ToolTip.visible: gapHover.hovered && gap.mark.polyphonic
                                    ToolTip.delay: Theme.tipDelay
                                    ToolTip.text: gap.Accessible.name
                                }
                            }

                            // The layout adjustments (ADR-0152), while they are shown:
                            // a sign above the system for each, its shape the kind's,
                            // over the page and never in it, so never printed. A
                            // room stands over its column, a spacing ends at its
                            // measure's barline, a break or a keep starts at its
                            // measure.
                            Repeater {
                                model: root.layoutMarks && root.document.pageCount > 0
                                       ? root.document.layoutMarks(sheet.index) : []

                                delegate: Icon {
                                    required property var modelData
                                    readonly property real scale: root.unit * root.shownZoom
                                    readonly property string kind: modelData.kind
                                    readonly property real at: modelData.x * scale

                                    objectName: "layoutMark"
                                    width: Math.max(14, Math.min(24, 2 * scale))
                                    height: width
                                    x: kind === "room" ? at - width / 2
                                                       : kind === "spacing" ? at - width : at
                                    y: modelData.y * scale - height - 2
                                    lineWidth: 2
                                    color: root.markColor
                                    path: kind === "room"
                                          ? (modelData.value > 0 ? Icons.roomMore : Icons.roomLess)
                                          : kind === "spacing"
                                            ? (modelData.value > 100 ? Icons.looser : Icons.tighter)
                                            : kind === "systemBreak" ? Icons.systemBreak
                                                                     : kind === "pageBreak"
                                                                       ? Icons.pageBreak
                                                                       : Icons.keepWith
                                }
                            }

                            // Every measure's number, over its barline (ADR-0491).
                            // Its items are kept while an edit leaves as many
                            // measures on the page.
                            Repeater {
                                id: numbers

                                objectName: "measureNumbers"
                                readonly property real scale: root.unit * root.shownZoom
                                readonly property var places: root.numberRow && content.revision > 0
                                                              ? scoreGestures.measureNumbers(sheet.index) : []

                                model: places.length
                                delegate: Text {
                                    required property int index
                                    readonly property var place: numbers.places[index] ?? ({ number: 0, x: 0, y: 0 })

                                    x: place.x * numbers.scale - width / 2
                                    y: place.y * numbers.scale - baselineOffset
                                    text: place.number
                                    color: root.staffInk
                                    font.pixelSize: Math.max(6, 1.45 * numbers.scale)
                                }
                            }

                            // A caret that dims the rest: all but the measure one is
                            // in and what is selected, under a veil of the paper.
                            Repeater {
                                model: Theme.caretLook === "dim" && content.revision > 0
                                       && root.document.selectionRevision >= 0 && scoreGestures.beatsRevision >= 0
                                       ? scoreGestures.veils(sheet.index, root.shadedMeasure) : []

                                delegate: Rectangle {
                                    required property rect modelData
                                    readonly property real scale: root.unit * root.shownZoom

                                    objectName: "caretVeil"
                                    x: modelData.x * scale
                                    y: modelData.y * scale
                                    width: modelData.width * scale
                                    height: modelData.height * scale
                                    color: Qt.alpha(Theme.pageVeiled ? Theme.veiledPage : root.paper, 0.58)
                                }
                            }

                            ScoreNoteTools {
                                id: noteTools

                                anchors.fill: parent
                                document: root.document
                                pageIndex: sheet.index
                                unit: root.unit * root.shownZoom
                                selecting: root.dragsNotes
                                           && (!root.activeDrag || root.activeDrag === noteTools)
                                inBeats: scoreGestures.hasBeats
                                moves: root.settings?.noteDrag ?? "chosen"
                                onSelectionStarted: (from, modifiers, onNote) => {
                                    if (anchor.page !== undefined) {
                                        selectionDrag.begin(anchor.page, Qt.point(anchor.x, anchor.y), false, true);
                                        return;
                                    }
                                    selectionDrag.begin(sheet.index, Qt.point(from.x / unit, from.y / unit),
                                                        (modifiers & Qt.ShiftModifier) !== 0, false);
                                    selectionDrag.fromNote = onNote;
                                }
                                onMoved: message => {
                                    staffCaret.follow(); // the caret on the staff goes with its note
                                    root.sayAtCaret(message);
                                }
                                onDraggingChanged: {
                                    if (dragging) {
                                        root.beginDrag(noteTools);
                                        root.forceActiveFocus();
                                    } else {
                                        root.endDrag(noteTools);
                                    }
                                }
                                onAudition: key => {
                                    if (root.hearDrag && root.chordAudio)
                                        root.chordAudio.auditionMidi(key);
                                }
                            }

                            // The grips of the caret's measure while the adjustments
                            // are shown (ADR-0152): one above each column, for its
                            // room, and one above the closing barline, for the
                            // measure's spacing. A drag shows what it does without
                            // editing the song, a step a quarter staff space or 10 %,
                            // and makes it one undo step when let go; the pointer
                            // over a grip lights what it moves. Items for the caret's
                            // measure only, kept as the caret moves.
                            Item {
                                id: grips

                                readonly property var list: root.layoutMarks
                                                            && root.document.caretPage === sheet.index
                                                            ? root.document.caretGrips : []
                                readonly property real scale: root.unit * root.shownZoom
                                readonly property real markSize: Math.max(14, Math.min(24, 2 * scale))
                                /// The grip hovered or dragged, whose band is lit.
                                property int lit: -1

                                anchors.fill: parent

                                Rectangle {
                                    readonly property var grip: grips.lit >= 0
                                                                && grips.lit < grips.list.length
                                                                ? grips.list[grips.lit] : null
                                    readonly property bool room: grip !== null && grip.kind === "room"

                                    objectName: "gripBand"
                                    visible: grip !== null
                                    x: !grip ? 0 : (room ? grip.x - 0.4 : grip.left) * grips.scale
                                    width: !grip ? 0 : (room ? 2 : grip.x - grip.left) * grips.scale
                                    y: grip ? grip.bandY * grips.scale : 0
                                    height: grip ? grip.bandHeight * grips.scale : 0
                                    radius: 3
                                    color: Qt.alpha(root.markColor, 0.1)
                                    border.color: Qt.alpha(root.markColor, 0.45)
                                    border.width: 1
                                }

                                Repeater {
                                    model: grips.list.length

                                    delegate: MouseArea {
                                        id: handle

                                        required property int index
                                        readonly property var info: grips.list[index] ?? ({})
                                        readonly property bool room: info.kind === "room"
                                        readonly property bool hot: containsMouse || pressed
                                        readonly property bool dragging: root.activeDrag === handle
                                        // The caret gone to another measure with as
                                        // many grips, this one is of that measure.
                                        readonly property int measure: root.document.caretMeasure
                                        onMeasureChanged: if (dragging) cancel()
                                        // Where the press was in the view, what the
                                        // grip held then, the measure's width for its
                                        // spacing, and the value shown last.
                                        property real pressX: 0
                                        property int base: 0
                                        property real span: 1
                                        property int shown: 0
                                        // Not before the hand has gone 3 px: a
                                        // click slips by one or two.
                                        property bool moved: false

                                        function cancel() {
                                            root.endDrag(handle);
                                        }

                                        objectName: "layoutGrip"
                                        width: 24
                                        height: 24
                                        // The Layout menu's commands do from the
                                        // keys what a grip does by the pointer
                                        // (ADR-0235).
                                        Accessible.ignored: true
                                        x: (info.x ?? 0) * grips.scale - width / 2
                                        y: (info.top ?? 0) * grips.scale - grips.markSize - 4 - height
                                        hoverEnabled: true
                                        preventStealing: true
                                        cursorShape: Qt.SizeHorCursor
                                        onHotChanged: {
                                            if (hot)
                                                grips.lit = index;
                                            else if (grips.lit === index)
                                                grips.lit = -1;
                                        }
                                        onPressed: mouse => {
                                            root.forceActiveFocus();
                                            pressX = mapToItem(root, mouse.x, mouse.y).x;
                                            base = info.value ?? 0;
                                            shown = base;
                                            moved = false;
                                            span = Math.max(1, ((info.x ?? 0) - (info.left ?? 0))
                                                            * grips.scale);
                                            root.beginDrag(handle);
                                        }
                                        onPositionChanged: mouse => {
                                            if (!pressed || !dragging)
                                                return;
                                            const dx = mapToItem(root, mouse.x, mouse.y).x - pressX;
                                            if (!moved && Math.abs(dx) < 3)
                                                return;
                                            moved = true;
                                            const value = room
                                                ? Math.max(-8, Math.min(40, base + Math.round(
                                                                            dx / (0.25 * grips.scale))))
                                                : Math.max(50, Math.min(200, Math.round(
                                                                            base * (span + dx) / span / 10) * 10));
                                            if (value === shown)
                                                return;
                                            shown = value;
                                            if (room)
                                                root.document.previewRoom(info.column, value);
                                            else
                                                root.document.previewSpacing(value);
                                        }
                                        onReleased: {
                                            if (!dragging)
                                                return;
                                            root.document.commitPreview();
                                            root.endDrag(handle);
                                        }
                                        onCanceled: {
                                            if (dragging)
                                                cancel();
                                        }
                                        onDoubleClicked: {
                                            const at = mapToItem(root, width / 2, height);
                                            root.openGripCard(info, at.x - 60, at.y + 6);
                                        }

                                        Rectangle {
                                            anchors.centerIn: parent
                                            width: handle.room ? 10 : 6
                                            height: handle.room ? 10 : 16
                                            radius: handle.room ? 5 : 3
                                            color: handle.hot ? root.markColor : root.paper
                                            border.color: root.markColor
                                            border.width: 1.5
                                        }
                                    }
                                }
                            }

                            // The symbol under the pointer that a click edits
                            // (ADR-0130): lit over the page, which is not painted again.
                            Rectangle {
                                readonly property real scale: root.unit * root.shownZoom
                                readonly property rect box: sheet.symbol.rect ?? Qt.rect(0, 0, 0, 0)

                                objectName: "symbolHighlight"
                                visible: sheet.symbol.kind !== undefined
                                x: box.x * scale - 3
                                y: box.y * scale - 3
                                width: box.width * scale + 6
                                height: box.height * scale + 6
                                radius: 4
                                color: Qt.alpha(Theme.pageAccent, 0.12)
                                border.color: Qt.alpha(Theme.pageAccent, 0.55)
                                border.width: 1
                            }

                            // The caret: where typing goes. A soft band says its beat
                            // across the staff, the notation and the tablature alike,
                            // and a cell on the band the string (or the drum, or the
                            // whole of a staff of notation). It glides between beats
                            // on a page, and keeps up with zooming without gliding.
                            Item {
                                id: caret

                                readonly property real scale: root.unit * root.shownZoom
                                readonly property rect cell: root.document.caretRect
                                readonly property rect column: root.document.caretColumn
                                // Faint while the keys go elsewhere.
                                readonly property bool lit: root.activeFocus
                                // On notation alone the cell is the band: its frame.
                                readonly property bool whole: cell.height >= column.height - 0.01
                                readonly property int voice: root.document ? root.document.caretVoice : 1
                                readonly property int occupiedCount: root.document
                                                                     ? root.document.caretMeasureVoiceCount
                                                                     : 0
                                readonly property bool showVoiceCue: voice > 1 || occupiedCount > 1
                                readonly property var look: Theme.marks.caret
                                readonly property color bandColor: showVoiceCue ? Theme.voiceHue(voice, true)
                                                                                : look.colour
                                readonly property color frameColor: showVoiceCue ? Theme.voiceHue(voice, true)
                                                                                 : look.edge
                                /// Its string's cell filled, the number in it kept readable.
                                readonly property bool filled: Theme.caretLook === "filled" && lit && !whole

                                objectName: "caret"
                                opacity: root.playing ? 0.32 : 1
                                visible: root.document.caretPage === sheet.index
                                x: cell.x * scale
                                width: cell.width * scale

                                Behavior on x {
                                    enabled: root.shownZoom === root.zoom
                                    NumberAnimation {
                                        duration: Theme.motion(90)
                                        easing.type: Easing.OutCubic
                                    }
                                }

                                Rectangle {
                                    objectName: "caretBand"
                                    y: caret.column.y * caret.scale
                                    width: caret.width
                                    height: caret.column.height * caret.scale
                                    radius: Math.min(width / 2, 0.6 * caret.scale)
                                    color: Qt.alpha(caret.bandColor, caret.look.wash.a * (caret.lit ? 1 : 0.42))
                                    // A faint edge parts it from the measure's shade.
                                    border.width: Theme.caretLook === "soft" ? Math.max(1, 0.1 * caret.scale) : 0
                                    border.color: Qt.alpha(caret.frameColor, caret.lit ? 0.4 : 0.17)
                                }
                                // A frame round the fret number or the note, never
                                // over it (ADR-0173): a line thin enough for the
                                // room between a number and the numbers on the
                                // strings next to it, half of it outside the cell.
                                // Filled, the number is painted again over it.
                                Rectangle {
                                    id: caretCell

                                    readonly property real line: caret.lit
                                        ? Math.max(1, Math.min(2, (Theme.caretLook === "dim" ? 0.2 : 0.14)
                                                                  * caret.scale)) : 1

                                    objectName: "caretCell"
                                    // A note waiting on a string shows which.
                                    visible: !staffCaret.active || staffCaret.onString
                                    x: -line / 2
                                    y: caret.cell.y * caret.scale - line / 2
                                    width: caret.width + line
                                    height: caret.cell.height * caret.scale + line
                                    radius: Math.min(width, height) * 0.24
                                    color: caret.filled ? caret.bandColor : "transparent"
                                    border.color: Qt.alpha(caret.frameColor, caret.lit ? 1.0 : 0.5)
                                    border.width: caret.filled ? 0 : line

                                    Loader {
                                        readonly property rect area: Qt.rect(caret.cell.x - 1, caret.cell.y - 0.5,
                                                                             caret.cell.width + 2, caret.cell.height + 1)

                                        active: caret.filled && caret.visible && !staffCaret.active
                                        x: caretCell.line / 2 - caret.scale
                                        y: caretCell.line / 2 - 0.5 * caret.scale
                                        width: area.width * caret.scale
                                        height: area.height * caret.scale
                                        sourceComponent: NoteInk {
                                            objectName: "caretInk"
                                            document: root.document
                                            page: sheet.index
                                            area: parent.area
                                            colour: caret.bandColor
                                            text: caret.showVoiceCue ? Theme.voiceBadgeText(caret.voice)
                                                                     : caret.look.text
                                        }
                                    }

                                    // An insertion edge precedes the beat; replacement frames it.
                                    Rectangle {
                                        visible: root.document.insertMode
                                        anchors.right: parent.left
                                        anchors.rightMargin: 2
                                        width: 3
                                        height: parent.height
                                        radius: 1
                                        color: caret.frameColor
                                    }

                                    Behavior on y {
                                        enabled: root.shownZoom === root.zoom
                                        NumberAnimation {
                                            duration: Theme.motion(90)
                                            easing.type: Easing.OutCubic
                                        }
                                    }
                                }
                                // Asked for, the active voice's name on the caret in polyphonic measures
                                // or when typing into voices 2 to 4: past the band's end, never
                                // on the string next to the cell.
                                Rectangle {
                                    readonly property real bandTop: Math.min(caret.column.y * caret.scale, caretCell.y)
                                    readonly property real bandEnd: Math.max((caret.column.y + caret.column.height)
                                                                             * caret.scale,
                                                                             caretCell.y + caretCell.height)

                                    objectName: "caretVoiceBadge"
                                    visible: caret.showVoiceCue && (root.settings?.caretVoiceName ?? false)
                                    x: -Math.max(0, (width - caretCell.width) / 2)
                                    y: bandTop < height + 3 ? bandEnd + 3 : bandTop - height - 3
                                    width: Math.max(20, voiceBadgeLabel.implicitWidth + 8)
                                    height: 15
                                    radius: 4
                                    color: Qt.alpha(Theme.voiceHue(caret.voice, true),
                                                    caret.lit ? 0.94 : 0.72)

                                    Label {
                                        id: voiceBadgeLabel

                                        anchors.centerIn: parent
                                        text: qsTr("V%1").arg(caret.voice)
                                        textFormat: Text.PlainText
                                        font.pixelSize: 10
                                        font.weight: Font.Bold
                                        color: Theme.voiceBadgeText(caret.voice)
                                    }
                                }
                            }

                            // The note the caret marks on the notation: a notehead
                            // to come, with the ledger lines it needs, or a ring
                            // round the one that is there.
                            Loader {
                                active: staffCaret.active && staffCaret.place.name !== undefined
                                        && root.document.caretPage === sheet.index
                                sourceComponent: Item {
                                    id: staffHead

                                    readonly property real scale: root.unit * root.shownZoom
                                    readonly property var place: staffCaret.place
                                    readonly property real space: (place.space ?? 1) * scale
                                    readonly property real line: Math.max(1, 0.14 * space)
                                    readonly property color ink: Qt.alpha(caret.frameColor, caret.lit ? 1 : 0.5)
                                    readonly property int above: Math.max(0, Math.floor((place.top - place.y) / place.space + 0.01))
                                    readonly property int below: Math.max(0, Math.floor((place.y - place.bottom) / place.space + 0.01))

                                    objectName: "staffCaret"
                                    opacity: root.playing ? 0.32 : 1
                                    x: (place.x ?? 0) * scale
                                    y: (place.y ?? 0) * scale

                                    Repeater {
                                        model: staffHead.above + staffHead.below

                                        Rectangle {
                                            required property int index
                                            readonly property real at: index < staffHead.above
                                                ? staffHead.place.top - (index + 1) * staffHead.place.space
                                                : staffHead.place.bottom + (index - staffHead.above + 1) * staffHead.place.space

                                            x: -staffHead.space
                                            y: (at - staffHead.place.y) * staffHead.scale - height / 2
                                            width: 2 * staffHead.space
                                            height: staffHead.line
                                            color: staffHead.ink
                                        }
                                    }
                                    MusicSymbol {
                                        visible: staffHead.place.there !== true
                                        symbol: root.document.inputValue === 1 ? "\uE0A2"
                                              : root.document.inputValue === 2 ? "\uE0A3" : "\uE0A4"
                                        size: 4 * staffHead.space
                                        color: staffHead.ink
                                        x: -width / 2
                                        y: -height / 2
                                    }
                                    Rectangle {
                                        visible: staffHead.place.there === true
                                        x: -width / 2
                                        y: -height / 2
                                        width: 2.1 * staffHead.space
                                        height: 1.8 * staffHead.space
                                        radius: height / 2
                                        color: "transparent"
                                        border.color: staffHead.ink
                                        border.width: Math.max(1.5, 0.2 * staffHead.space)
                                    }
                                }
                            }

                            Loader {
                                active: root.document.caretPage === sheet.index
                                        && (staffCaret.active || staffCaret.twin.width > 0)
                                anchors.fill: parent
                                sourceComponent: StaffPlan {
                                    opacity: root.playing ? 0.32 : 1
                                    staff: staffCaret
                                    scale: root.unit * root.shownZoom
                                    paper: Theme.page
                                    ink: Qt.alpha(caret.frameColor, caret.lit ? 1 : 0.5)
                                    wash: Qt.alpha(caret.bandColor, caret.look.wash.a * (caret.lit ? 1 : 0.42))
                                    column: caret.column
                                }
                            }

                            ScoreBarline {
                                id: barline
                                objectName: "scoreBarline"
                                view: root
                                gestures: scoreGestures
                                pageIndex: sheet.index
                            }

                            // What a click there chooses, before it is pressed.
                            Repeater {
                                model: root.activeDrag || !pointer.hovered || root.document.busy
                                       ? [] : pointer.under.boxes ?? []

                                delegate: Rectangle {
                                    required property rect modelData
                                    readonly property real scale: root.unit * root.shownZoom

                                    objectName: "noteUnderPointer"
                                    x: modelData.x * scale
                                    y: modelData.y * scale
                                    width: modelData.width * scale
                                    height: modelData.height * scale
                                    radius: height / 3
                                    color: "transparent"
                                    border.color: Theme.marks.selection.edge
                                    border.width: Math.max(1, 0.1 * scale)
                                }
                            }
                            Rectangle {
                                objectName: "nameUnderPointer"
                                visible: !root.activeDrag && pointer.hovered && !root.document.busy
                                         && (pointer.under.name ?? "") !== "" && !noteTools.dragging
                                x: Math.min(pointer.point.position.x + 14, paper.width - width - 4)
                                y: pointer.point.position.y + 16
                                width: underName.implicitWidth + 12
                                height: underName.implicitHeight + 6
                                radius: Theme.radiusSmall
                                color: Theme.surface
                                border.color: Theme.line

                                PlainLabel {
                                    id: underName

                                    anchors.centerIn: parent
                                    text: pointer.under.name ?? ""
                                    font.pixelSize: Theme.fontSmall
                                    color: Theme.ink
                                }
                            }

                            // The pointer over the page finds the symbol under it.
                            HoverHandler {
                                id: pointer

                                /// Over the staves a drag selects by beats, as text is.
                                property bool overStaff: false
                                property bool overNote: false
                                /// Over a string the note marked could go on.
                                property bool overString: false
                                /// Over an end of the selection, which a drag moves.
                                property bool overEnd: false
                                /// What a click would choose (ScoreNotePicker.under()).
                                property var under: ({})

                                cursorShape: barline.visible ? Qt.SizeHorCursor
                                             : list.dragging ? Qt.ClosedHandCursor
                                             : noteTools.dragging ? (noteTools.copying ? Qt.DragCopyCursor
                                                                                       : Qt.ClosedHandCursor)
                                             : selectionDrag.dragging ? (selectionDrag.boxed ? Qt.CrossCursor
                                                                                             : Qt.IBeamCursor)
                                             : sheet.symbol.kind !== undefined ? Qt.PointingHandCursor
                                             : !root.dragsNotes ? Qt.ArrowCursor
                                             : point.modifiers & Qt.ShiftModifier ? Qt.CrossCursor
                                             : overEnd ? Qt.SizeHorCursor
                                             : overString ? Qt.PointingHandCursor
                                             : overNote ? (under.chosen || noteTools.moves === "any"
                                                           ? Qt.OpenHandCursor : Qt.PointingHandCursor)
                                             : overStaff ? Qt.IBeamCursor : Qt.ArrowCursor
                                onPointChanged: {
                                    const scale = root.unit * root.shownZoom;
                                    const x = point.position.x / scale;
                                    const y = point.position.y / scale;
                                    barline.locate(x, y);
                                    if (root.activeDrag)
                                        return;
                                    sheet.symbol = root.document.symbolAt(sheet.index, x, y);
                                    overStaff = scoreGestures.onStaff(sheet.index, x, y);
                                    overString = staffCaret.over(sheet.index, x, y);
                                    overEnd = root.dragsNotes
                                              && root.selectionAnchor(sheet.index, x, y).page !== undefined;
                                    under = root.dragsNotes && !overString
                                            ? ScoreNotePicker.under(root.document, sheet.index, Qt.point(x, y), 10 / scale)
                                            : ({});
                                    overNote = under.name !== undefined;
                                    root.offerLoupe(sheet.index, Qt.point(x, y), under);
                                }
                                onHoveredChanged: {
                                    if (!hovered) {
                                        barline.hideTarget();
                                        sheet.symbol = ({});
                                        overString = staffCaret.over(-1, 0, 0);
                                        under = ({});
                                        root.offerLoupe(-1, Qt.point(0, 0), ({}));
                                    }
                                }
                            }

                            // A right click opens the menu of the guitar's symbol
                            // under it (ADR-0476), or else the measure.
                            TapHandler {
                                acceptedButtons: Qt.RightButton
                                onTapped: eventPoint => {
                                    const scale = root.unit * root.shownZoom;
                                    if (barline.visible && barline.containsMouse)
                                        return;
                                    root.forceActiveFocus();
                                    const symbol = root.document.pickGuitarSymbol(
                                                     sheet.index, eventPoint.position.x / scale,
                                                     eventPoint.position.y / scale);
                                    if (symbol.kind !== undefined) {
                                        root.openSymbolMenu(symbol.kind, sheet.index, symbol.rect);
                                        return;
                                    }
                                    if (root.document.placeCaret(sheet.index, eventPoint.position.x / scale,
                                                                 eventPoint.position.y / scale)) {
                                        const at = paper.mapToItem(root, eventPoint.position.x,
                                                                   eventPoint.position.y);
                                        root.openMeasurePopup(at.x + 8, at.y + 8);
                                    }
                                }
                            }

                            // A click on a symbol edits it where it is (ADR-0178); a
                            // click anywhere else puts the caret on the beat and string
                            // under it and moves playback to that note. On a staff of
                            // notation it marks a pitch there, which a second click
                            // writes while the mouse does. Touch drags still scroll. One tap
                            // handler, so none takes the click from another.
                            TapHandler {
                                id: leftClick

                                acceptedButtons: Qt.LeftButton
                                gesturePolicy: TapHandler.ReleaseWithinBounds
                                grabPermissions: root.dragsNotes && point.device?.type === PointerDevice.Mouse
                                                 ? PointerHandler.TakeOverForbidden
                                                 : PointerHandler.ApprovesTakeOverByAnything
                                onPressedChanged: {
                                    if (!pressed) {
                                        // A button held long ends in no tap, but the drag
                                        // it made does; a cancelled one is over by then.
                                        Qt.callLater(noteTools.drop);
                                        return;
                                    }
                                    noteTools.anchor = root.selectionAnchor(sheet.index, point.position.x / noteTools.unit,
                                                                            point.position.y / noteTools.unit);
                                    noteTools.begin(point.position, point.modifiers,
                                                    point.device?.type === PointerDevice.Mouse);
                                }
                                onPointChanged: {
                                    if (pressed)
                                        noteTools.updatePointer(point.position);
                                }
                                onCanceled: noteTools.cancel()
                                onTapped: eventPoint => {
                                    if (noteTools.finish(eventPoint.position))
                                        return;
                                    const scale = root.unit * root.shownZoom;
                                    const x = eventPoint.position.x / scale;
                                    const y = eventPoint.position.y / scale;
                                    root.forceActiveFocus();
                                    if (barline.visible && barline.containsMouse)
                                        return;
                                    const symbol = root.document.symbolAt(sheet.index, x, y);
                                    if (symbol.kind !== undefined) {
                                        root.editSymbol(sheet.index, symbol);
                                        return;
                                    }
                                    if (noteTools.selecting
                                            && root.pickNote(sheet.index, x, y, leftClick.point.modifiers)) {
                                        staffCaret.mark(sheet.index, x, y, true);
                                        if (leftClick.tapCount === 2) {
                                            const menu = root.made(noteMenuLoader);
                                            if (menu) {
                                                menu.present(paper, eventPoint.position.x, eventPoint.position.y);
                                            }
                                        }
                                        return;
                                    }
                                    if (leftClick.point.modifiers & Qt.ShiftModifier) {
                                        const measure = scoreGestures.measureUnder(sheet.index, x, y);
                                        if (measure >= 0) {
                                            scoreGestures.selectMeasure(measure, true);
                                            return;
                                        }
                                    }
                                    if (staffCaret.write(sheet.index, x, y)
                                            || staffCaret.pick(sheet.index, x, y)) {
                                        root.reveal();
                                        return;
                                    }
                                    if (leftClick.tapCount === 2) {
                                        const credit = scoreGestures.creditUnder(sheet.index, x, y);
                                        if (credit >= 0) {
                                            root.made(creditEditor)?.edit(credit, paper.mapToItem(root, x * scale, y * scale));
                                            return;
                                        }
                                        // On the notation a second click may write.
                                        const measure = staffCaret.active && staffCaret.aids.mouse ? -1
                                                        : scoreGestures.measureUnder(sheet.index, x, y);
                                        if (measure >= 0) {
                                            scoreGestures.selectMeasure(measure, false);
                                            return;
                                        }
                                    }
                                    const seconds = root.document.secondsAt(sheet.index, x, y);
                                    const placed = root.document.placeCaret(sheet.index, x, y,
                                                                            staffCaret.holdsGap());
                                    if (placed)
                                        staffCaret.mark(sheet.index, x, y, false);
                                    if (seconds < 0)
                                        return;
                                    // Stopped, the caret marks where playback starts.
                                    if (placed && !root.playing)
                                        root.parkAt(seconds);
                                    else
                                        root.seekRequested(seconds);
                                }
                            }
                        }
                    }
                }
            }
        }

        // The dark sheet's hairline on the dark desk, over its strips, which
        // are painted to their edges.
        Rectangle {
            anchors.fill: scroll
            radius: scroll.radius
            visible: scroll.visible && root.outlined
            color: "transparent"
            border.width: 1
            border.color: Theme.line
        }
    }

    // The popups over the score are made the first time they open, then
    // kept: the welcome pane shows none of them (START-1, ADR-0247). Each is
    // parented to the view, as it is when declared in it.
    Loader {
        id: noteMenuLoader

        active: false
        sourceComponent: NoteOptions {
            document: root.document
            editor: root.editor
        }
    }

    function nameSection() {
        made(sectionLoader)?.request();
    }

    Loader {
        id: sectionLoader
        active: false
        sourceComponent: SectionPassageDialog {
            objectName: "nameSectionDialog"
            document: root.document
        }
    }

    function openMeasureBatch(mode: int) {
        made(batchLoader)?.request(mode);
    }

    Loader {
        id: batchLoader
        active: false
        sourceComponent: MeasureBatchDialog {
            objectName: "measureBatchDialog"
            document: root.document
            onBatchApplied: root.reveal()
        }
    }

    Loader {
        id: measurePopupLoader

        objectName: "measurePopupLoader"
        active: false
        sourceComponent: MeasurePopup {
            id: measurePopup
            onNameSectionRequested: root.nameSection()
            onBatchRequested: root.openMeasureBatch(0)
            objectName: "measurePopup"
            parent: root

            document: root.document
            editor: root.editor
            // It knows its height once it shows: kept inside the view then.
            onOpened: root.keepInside(measurePopup)
            onHeightChanged: {
                if (visible)
                    root.keepInside(measurePopup);
            }
        }
    }

    Loader {
        id: symbolMenuLoader

        objectName: "symbolMenuLoader"
        active: false
        sourceComponent: SymbolMenu {
            id: symbolMenu

            /// The symbol on the view: what the menu stands under, or over.
            property real over
            property real under
            property real middle

            objectName: "symbolMenu"
            parent: root
            document: root.document
            settings: root.settings
            x: Math.max(8, Math.min(root.width - width - 8, middle - width / 2))
            y: under + implicitHeight <= root.height - 8 ? under
                                                         : Math.max(8, Math.min(root.height - implicitHeight - 8,
                                                                                over - implicitHeight))
            onSettingsRequested: symbol => root.symbolSettingsRequested(symbol)
        }
    }

    Loader {
        id: explorerLoader

        active: false
        sourceComponent: ChordExplorer {
            editor: root.editor
            sound: root.chordAudio
            remember: root.rememberChords
        }
    }

    Loader {
        id: chordPopupLoader

        objectName: "chordPopupLoader"
        active: false
        sourceComponent: WordsPopup {
            id: chordPopup
            canExplore: true
            onExplore: symbol => {
                chordPopup.close();
                root.exploreChord(symbol);
            }
            objectName: "chordPopup"
            parent: root

            title: qsTr("Chord symbol")
            placeholder: qsTr("Am7, C/G, N.C.…")
            hint: root.editor.caretFretted ? qsTr("Enter names it; the beat's frets draw its diagram.")
                                             : qsTr("Enter names it; an empty name takes it away.")
            removeTip: qsTr("Remove the chord symbol")
            current: root.editor.caretChord
            onOpening: offered = root.editor.songChords()
            onApplied: words => root.editor.setChordSymbol(words)
            onOpened: root.keepInside(chordPopup)
            onHeightChanged: {
                if (visible)
                    root.keepInside(chordPopup);
            }
        }
    }

    Loader {
        id: textPopupLoader

        objectName: "textPopupLoader"
        active: false
        sourceComponent: WordsPopup {
            id: textPopup
            objectName: "textPopup"
            parent: root

            title: qsTr("Text")
            placeholder: qsTr("let it ring, ad lib., solo…")
            hint: qsTr("Enter writes it above the beat; an empty text takes it away.")
            removeTip: qsTr("Remove the text")
            current: root.editor.caretText
            onOpening: offered = root.editor.songTexts()
            onApplied: words => root.editor.setBeatText(words)
            onOpened: root.keepInside(textPopup)
            onHeightChanged: {
                if (visible)
                    root.keepInside(textPopup);
            }
        }
    }

    Loader {
        id: gripCardLoader

        objectName: "gripCardLoader"
        active: false
        sourceComponent: GripCard {
            id: gripCard
            objectName: "gripCard"
            parent: root

            document: root.document
        }
    }

    Loader {
        id: mixPopupLoader

        objectName: "mixPopupLoader"
        active: false
        sourceComponent: MixPopup {
            id: mixPopup
            objectName: "mixPopup"
            parent: root

            document: root.document
            onOpened: root.keepInside(mixPopup)
            onHeightChanged: {
                if (visible)
                    root.keepInside(mixPopup);
            }
        }
    }

    function editHeading(field: int) {
        const card = made(creditEditor);
        if (card)
            card.edit(field, Qt.point(width / 2, 20));
    }
    Loader {
        id: creditEditor
        active: false
        sourceComponent: Popup {
            id: credits
            parent: root
            width: Math.min(Theme.scaled(328), root.width)
            height: Math.min(Theme.scaled(211), root.height)
            focus: true
            property int key
            function edit(field: int, at: point) {
                key = field;
                value.text = root.document.credits[field] ?? "";
                x = Math.max(0, Math.min(root.width - width, at.x - width / 2));
                y = Math.max(0, Math.min(root.height - height, at.y));
                open();
                value.forceActiveFocus();
                value.selectAll();
            }
            function applyText() {
                root.document.setCredit(key, value.text);
                close();
            }
            contentItem: Item {
                Label {
                    id: caption
                    text: [qsTr("Title"), qsTr("Subtitle"), qsTr("Artist"), "", qsTr("Words by"), qsTr("Music by")][credits.key]
                }
                PlainLabel {
                    id: typeset
                    anchors.top: caption.bottom
                    width: parent.width
                    height: Theme.control * 1.5
                    verticalAlignment: Text.AlignVCenter
                    horizontalAlignment: credits.key < 2 ? Text.AlignHCenter : Text.AlignRight
                    font.pixelSize: credits.key === 0 ? Theme.fontTitle : Theme.fontBody
                    font.weight: credits.key === 0 ? Font.DemiBold : Font.Normal
                    text: value.text
                    color: Theme.ink
                    elide: Text.ElideRight
                    maximumLineCount: 2
                    wrapMode: Text.Wrap
                }
                ScrollView {
                    anchors.top: typeset.bottom
                    anchors.bottom: actions.top
                    anchors.topMargin: 6
                    anchors.bottomMargin: 6
                    width: parent.width
                    ScrollBar.vertical: Scroll {}
                    TextArea {
                        id: value
                        objectName: "scoreCreditText"
                        Accessible.name: caption.text
                        wrapMode: TextEdit.Wrap
                        textFormat: TextEdit.PlainText
                        Keys.onPressed: event => {
                            if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                if (!(event.modifiers & Qt.ShiftModifier)) {
                                    event.accepted = true;
                                    credits.applyText();
                                }
                            }
                        }
                    }
                }
                Row {
                    id: actions
                    anchors.bottom: parent.bottom
                    anchors.right: parent.right
                    spacing: 6
                    TextButton { text: qsTr("Cancel"); onClicked: credits.close() }
                    TextButton { text: qsTr("Apply"); kind: "main"; onClicked: credits.applyText() }
                }
            }
        }
    }

    // The note one clicked: its techniques in a bar under it, and handles on
    // its symbols to drag (ADR-0476).
    NoteHandles {
        id: noteHandles

        document: root.document
    }
    Loader {
        id: noteTechniquesLoader

        readonly property bool wanted: root.noteTechniques && noteHandles.held && !root.playing
                                       && !root.layoutMarks && root.editor.caretFretted
                                       && root.document.rollSelectionCount <= 1 && !root.document.hasSelection
        readonly property int page: root.document.caretPage
        readonly property real unit: root.unit * root.shownZoom

        objectName: "noteTechniquesLoader"
        parent: list.contentItem
        z: 4
        active: wanted && page >= 0
        visible: !root.activeDrag || root.activeDrag === item
        x: page >= 0 ? list.originX + root.pageX(page) : 0
        y: page >= 0 ? list.originY + root.pageY(page) : 0
        sourceComponent: NoteTechniques {
            note: noteHandles
            document: root.document
            editor: root.editor
            unit: noteTechniquesLoader.unit
            paper: root.paper
            place: root.document.caretRect
            system: root.document.selectionRevision >= 0
                    ? scoreGestures.systemInk(root.document.caretPage, root.document.caretMeasure) : Qt.rect(0, 0, 0, 0)
            shown: Qt.rect(list.contentX - noteTechniquesLoader.x, list.contentY - noteTechniquesLoader.y,
                           list.width, list.height)
            onDraggingChanged: dragging ? root.beginDrag(this) : root.endDrag(this)
            onMenuRequested: root.openSymbolMenuAtCaret()
            onClickedThrough: (at, modifiers) => {
                root.forceActiveFocus();
                root.pickNote(root.document.caretPage, at.x, at.y, modifiers);
            }
        }
    }

    // The notes that sound now, lit where they stand (ADR-0476). It follows
    // the cursor only while the song plays.
    SoundingNotes {
        id: soundingNotes

        document: root.document
        page: root.cursorShown ? root.cursor.page : -1
        seconds: root.playing && root.cursorShown ? root.cursorSeconds : -1
    }
    Item {
        parent: list.contentItem
        z: 2

        // It orders its boxes as children of its own parent: that is what goes
        // on the pages, not each of them.
        Repeater {
            model: soundingNotes.boxes.length

            delegate: NoteInk {
                required property int index
                readonly property rect box: soundingNotes.boxes[index] ?? Qt.rect(0, 0, 0, 0)
                readonly property real scale: root.unit * root.shownZoom

                objectName: "soundingNote"
                document: root.document
                page: root.cursorShown ? root.cursor.page : -1
                area: Qt.rect(box.x - 0.6, box.y - 0.4, box.width + 1.2, box.height + 0.8)
                colour: root.playbackMark.colour
                text: root.playbackMark.text
                x: root.cursorShown ? list.originX + root.pageX(root.cursor.page) + area.x * scale : 0
                y: root.cursorShown ? list.originY + root.pageY(root.cursor.page) + area.y * scale : 0
                width: box.width > 0 ? area.width * scale : 0
                height: box.width > 0 ? area.height * scale : 0
            }
        }
    }

    // A soft column with a pointer above the system.
    Rectangle {
        id: playhead

        readonly property real scale: root.unit * root.shownZoom

        objectName: "playhead"
        parent: list.contentItem
        z: 2
        visible: root.cursorShown
        width: Math.max(4, 1.45 * scale)
        radius: 2
        color: root.playbackMark.wash
        x: root.cursorShown ? root.pageX(root.cursor.page) + root.cursor.x * scale
                              - width / 2 : 0
        readonly property int pageIndex: root.cursorShown ? root.cursor.page : -1
        readonly property rect bounds: pageIndex >= 0 && root.document.selectionRevision >= 0
                                       ? scoreGestures.systemInk(pageIndex, root.shadedMeasure) : Qt.rect(0, 0, 0, 0)
        readonly property real topEdge: root.cursorShown
                                        ? Math.min(root.cursor.y - 2, bounds.height ? bounds.y - 1 : root.cursor.y) : 0
        y: root.cursorShown ? root.pageY(pageIndex) + topEdge * scale : 0
        height: root.cursorShown ? (Math.max(root.cursor.y + root.cursor.height + 2,
                                             bounds.y + bounds.height + 1) - topEdge) * scale : 0

        // Leave the music visible between the two solid ticks.
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.max(2, 0.18 * playhead.scale)
            height: playhead.scale
            color: root.playbackMark.colour
        }
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            width: Math.max(2, 0.18 * playhead.scale)
            height: playhead.scale
            color: root.playbackMark.colour
        }
        Item {
            objectName: "playheadTop"
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.top
            width: Math.max(8, Math.min(16, 1.3 * playhead.scale))
            height: width / 2
            clip: true
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: -height / 2
                width: parent.width / Math.SQRT2
                height: width
                rotation: 45
                color: root.playbackMark.colour
            }
        }
    }

    PinchHandler {
        target: null
        property real startZoom: 1.0
        onActiveChanged: {
            if (active)
                startZoom = root.zoom;
        }
        onActiveScaleChanged: {
            root.zoomAround(centroid.position, startZoom * activeScale);
        }
    }
}
