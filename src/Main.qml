import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Effects
import QtQuick.Layouts
import QtQuick.Shapes

ApplicationWindow {
    id: win
    width: 980
    height: 680
    minimumWidth: 680
    minimumHeight: 500
    visible: true
    title: "Swatch"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color surfaceColor: theme.colors.lighter_background
        || (theme.light ? Qt.darker(theme.background, 1.05) : Qt.lighter(theme.background, 1.25))
    readonly property color mutedColor: theme.colors.muted
        || (theme.light ? Qt.lighter(theme.foreground, 1.6) : Qt.darker(theme.foreground, 1.45))
    readonly property color borderColor: theme.colors.selection || mutedColor
    // Keep QtMultimedia unloaded until the user actually visits a video
    // backdrop (deferred past first frame so the window always opens instantly),
    // then keep it warm so switching between videos stays smooth.
    property bool everShownVideo: false
    readonly property var videoItem: videoLoader.status === Loader.Ready ? videoLoader.item : null
    readonly property var revealModes: ["wipe", "fade", "slide", "zoom", "instant"]
    property int revealModeIndex: 0
    readonly property string revealMode: revealModes[revealModeIndex]
    property int lastSlideIndex: -1
    property bool themeGridOpen: false

    function toggleThemeGrid() {
        if (themeGridOpen) {
            themeGridOpen = false
            return
        }
        if (backend.themeCount <= 0 || backend.navigationLocked)
            return
        backend.ensureThemeGridThumbnails()
        themeGrid.currentIndex = Math.max(0, backend.currentThemeIndex)
        themeGridOpen = true
        themeGrid.positionViewAtIndex(themeGrid.currentIndex, GridView.Contain)
    }

    function pickThemeFromGrid(themeIndex) {
        themeGridOpen = false
        backend.selectTheme(themeIndex)
    }

    function moveThemeGrid(delta) {
        if (themeGrid.count <= 0)
            return
        const next = Math.max(0, Math.min(themeGrid.count - 1, themeGrid.currentIndex + delta))
        themeGrid.currentIndex = next
        themeGrid.positionViewAtIndex(next, GridView.Contain)
    }

    function cycleRevealMode() {
        revealModeIndex = (revealModeIndex + 1) % revealModes.length
    }

    function revealModeLabel() {
        if (revealMode === "fade")
            return qsTr("Fade")
        if (revealMode === "slide")
            return qsTr("Slide")
        if (revealMode === "zoom")
            return qsTr("Zoom")
        if (revealMode === "instant")
            return qsTr("Instant")
        return qsTr("Wipe")
    }

    Timer {
        id: videoLoadTimer
        interval: 60
        repeat: false
        onTriggered: {
            if (backend.videoPlaybackEnabled && backend.currentBackdropIsVideo)
                win.everShownVideo = true
        }
    }

    function maybeActivateVideo() {
        if (!win.everShownVideo && backend.videoPlaybackEnabled && backend.currentBackdropIsVideo)
            videoLoadTimer.start()
    }

    onClosing: backend.cancelOnWindowClose()
    Component.onCompleted: {
        win.lastSlideIndex = backend.currentSlideIndex
        heroFrame.displayedBackdropUrl = backend.currentBackdropUrl
        maybeActivateVideo()
    }

    Connections {
        target: backend
        function onExitRequested() {
            win.close()
        }
        function onCurrentChanged() {
            win.maybeActivateVideo()
            const cur = backend.currentSlideIndex
            const total = backend.slideCount
            if (win.lastSlideIndex >= 0 && cur >= 0 && cur !== win.lastSlideIndex && total > 1) {
                const forwardDist = (cur - win.lastSlideIndex + total) % total
                const backwardDist = (win.lastSlideIndex - cur + total) % total
                const forward = forwardDist <= backwardDist
                heroFrame.revealDirection = (forward ? 1 : -1) * (win.rightToLeft ? -1 : 1)
            }
            win.lastSlideIndex = cur
            heroFrame.transitionTo(backend.currentBackdropUrl)
            if (backend.currentBackdropIndex >= 0 && filmstrip.count > backend.currentBackdropIndex)
                filmstrip.positionViewAtIndex(backend.currentBackdropIndex, ListView.Contain)
        }
    }

    function formatCount(n) {
        // Touch translator.language so formatted numbers update on language switch.
        void translator.language
        return Number(n).toLocaleString(Qt.locale(), 'f', 0)
    }

    function errorText() {
        if (backend.errorKind === "themeSet")
            return qsTr("Could not apply theme: %1").arg(backend.errorDetail)
        if (backend.errorKind === "bgSet")
            return qsTr("Could not set backdrop: %1").arg(backend.errorDetail)
        return ""
    }

    Shortcut { sequence: "Right"; enabled: !help.opened && !win.themeGridOpen && !backend.navigationLocked; onActivated: backend.nextSlide() }
    Shortcut { sequence: "Left"; enabled: !help.opened && !win.themeGridOpen && !backend.navigationLocked; onActivated: backend.previousSlide() }
    Shortcut { sequence: "Up"; enabled: !help.opened && !win.themeGridOpen && !backend.navigationLocked; onActivated: backend.nextTheme() }
    Shortcut { sequence: "Down"; enabled: !help.opened && !win.themeGridOpen && !backend.navigationLocked; onActivated: backend.previousTheme() }
    Shortcut { sequence: "PgUp"; enabled: !help.opened && !win.themeGridOpen && !backend.navigationLocked; onActivated: backend.nextTheme() }
    Shortcut { sequence: "PgDown"; enabled: !help.opened && !win.themeGridOpen && !backend.navigationLocked; onActivated: backend.previousTheme() }
    Shortcut { sequence: "Right"; enabled: !help.opened && win.themeGridOpen; onActivated: win.moveThemeGrid(win.rightToLeft ? -1 : 1) }
    Shortcut { sequence: "Left"; enabled: !help.opened && win.themeGridOpen; onActivated: win.moveThemeGrid(win.rightToLeft ? 1 : -1) }
    Shortcut { sequence: "Down"; enabled: !help.opened && win.themeGridOpen; onActivated: win.moveThemeGrid(themeGrid.columns) }
    Shortcut { sequence: "Up"; enabled: !help.opened && win.themeGridOpen; onActivated: win.moveThemeGrid(-themeGrid.columns) }
    Shortcut { sequence: "Return"; enabled: !help.opened && win.themeGridOpen && themeGrid.count > 0; onActivated: win.pickThemeFromGrid(themeGrid.currentIndex) }
    Shortcut { sequence: "Enter"; enabled: !help.opened && win.themeGridOpen && themeGrid.count > 0; onActivated: win.pickThemeFromGrid(themeGrid.currentIndex) }
    Shortcut { sequence: "Return"; enabled: !help.opened && !win.themeGridOpen && backend.hasSlides; onActivated: backend.keepAndExit() }
    Shortcut { sequence: "Enter"; enabled: !help.opened && !win.themeGridOpen && backend.hasSlides; onActivated: backend.keepAndExit() }
    Shortcut { sequence: "G"; enabled: !help.opened && backend.themeCount > 0 && (win.themeGridOpen || !backend.navigationLocked); onActivated: win.toggleThemeGrid() }
    Shortcut { sequence: "Space"; enabled: !help.opened; onActivated: backend.toggleLivePreview() }
    Shortcut { sequence: "T"; enabled: !help.opened && !win.themeGridOpen; onActivated: win.cycleRevealMode() }
    Shortcut { sequence: "Home"; enabled: !help.opened && !win.themeGridOpen && !backend.navigationLocked; onActivated: backend.goToInitial() }
    Shortcut { sequence: "R"; enabled: !help.opened; onActivated: backend.reload() }
    Shortcut { sequence: "?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Escape"; enabled: !help.opened && win.themeGridOpen; onActivated: win.themeGridOpen = false }
    Shortcut { sequence: "Escape"; enabled: !help.opened && !win.themeGridOpen; onActivated: backend.cancelAndExit() }
    Shortcut { sequence: "Q"; enabled: !help.opened; onActivated: backend.cancelAndExit() }

    Timer {
        id: wheelCooldown
        interval: 120
        repeat: false
    }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: function(event) {
                if (help.opened || win.themeGridOpen || wheelCooldown.running || !backend.hasSlides || backend.navigationLocked)
                    return
                const delta = Math.abs(event.angleDelta.x) > Math.abs(event.angleDelta.y)
                    ? event.angleDelta.x
                    : event.angleDelta.y
                if (delta < -10) {
                    wheelCooldown.start()
                    backend.nextSlide()
                } else if (delta > 10) {
                    wheelCooldown.start()
                    backend.previousSlide()
                }
            }
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 20
            spacing: 14

            // Header: current theme + backdrop metadata on the left, live toggle & keep on the right.
            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        Label {
                            objectName: "themeTitle"
                            text: backend.hasSlides ? backend.currentThemeName : qsTr("No themes")
                            font.pixelSize: 24
                            font.bold: true
                            elide: Text.ElideRight
                            Layout.maximumWidth: 380
                        }

                        Rectangle {
                            visible: backend.hasSlides
                            radius: Math.min(4, theme.radius)
                            color: win.surfaceColor
                            border.color: win.borderColor
                            border.width: 1
                            implicitWidth: themeCounterLabel.implicitWidth + 16
                            implicitHeight: themeCounterLabel.implicitHeight + 8

                            Label {
                                id: themeCounterLabel
                                objectName: "themeCounter"
                                anchors.centerIn: parent
                                text: qsTr("Theme %1 of %2")
                                    .arg(win.formatCount(backend.currentThemeIndex + 1))
                                    .arg(win.formatCount(backend.themeCount))
                                font.pixelSize: 12
                                color: win.mutedColor
                            }
                        }

                        Rectangle {
                            visible: backend.hasSlides && backend.currentThemeIsCustom
                            radius: Math.min(4, theme.radius)
                            color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16)
                            border.color: Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.45)
                            border.width: 1
                            implicitWidth: customBadgeLabel.implicitWidth + 14
                            implicitHeight: customBadgeLabel.implicitHeight + 8

                            Label {
                                id: customBadgeLabel
                                anchors.centerIn: parent
                                text: qsTr("Custom")
                                font.pixelSize: 11
                                font.bold: true
                                color: theme.foreground
                            }
                        }

                        Item { Layout.fillWidth: true }
                    }

                    Label {
                        objectName: "backdropSubtitle"
                        text: !backend.hasSlides
                            ? qsTr("Add themes in ~/.config/omarchy/themes")
                            : backend.backdropCount > 0
                                ? qsTr("%1 · Backdrop %2 of %3")
                                    .arg(backend.currentBackdropName)
                                    .arg(win.formatCount(backend.currentBackdropIndex + 1))
                                    .arg(win.formatCount(backend.backdropCount))
                                : qsTr("Color palette only (no backdrops)")
                        font.pixelSize: 13
                        color: win.mutedColor
                        horizontalAlignment: Text.AlignLeft
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                    }
                }

                // All-themes thumbnail overview toggle pill.
                Rectangle {
                    id: themesToggle
                    objectName: "themesToggle"
                    visible: backend.themeCount > 1
                    opacity: backend.navigationLocked && !win.themeGridOpen ? 0.35 : 1.0
                    Behavior on opacity { NumberAnimation { duration: 150 } }
                    radius: theme.radius
                    color: win.themeGridOpen
                        ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.14)
                        : (themesMouse.containsMouse && !backend.navigationLocked ? win.surfaceColor : "transparent")
                    border.color: win.themeGridOpen ? theme.accent : win.borderColor
                    border.width: 1
                    implicitWidth: Math.max(118, themesLabel.implicitWidth + 20)
                    implicitHeight: 36

                    Label {
                        id: themesLabel
                        objectName: "themesLabel"
                        anchors.centerIn: parent
                        text: qsTr("Themes")
                        font.pixelSize: 13
                        font.bold: win.themeGridOpen
                        color: win.themeGridOpen ? theme.foreground : win.mutedColor
                    }

                    MouseArea {
                        id: themesMouse
                        anchors.fill: parent
                        enabled: win.themeGridOpen || !backend.navigationLocked
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.toggleThemeGrid()
                    }
                }

                // Active video status pill (uniform header box size).
                Rectangle {
                    id: videoBadge
                    objectName: "videoBadge"
                    visible: !win.themeGridOpen && backend.hasSlides && backend.currentBackdropIsVideo
                    radius: theme.radius
                    color: backend.navigationLocked
                        ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.14)
                        : win.surfaceColor
                    border.color: backend.navigationLocked ? theme.accent : win.borderColor
                    border.width: 1
                    implicitWidth: Math.max(118, videoBadgeLabel.implicitWidth + 20)
                    implicitHeight: 36

                    Label {
                        id: videoBadgeLabel
                        objectName: "videoBadgeLabel"
                        anchors.centerIn: parent
                        text: !backend.navigationLocked
                            ? qsTr("Video")
                            : (win.videoItem && win.videoItem.ready && win.videoItem.duration > 0
                                ? qsTr("Video · %1s").arg(win.formatCount(win.videoItem.remainingSeconds))
                                : qsTr("Preparing video…"))
                        font.pixelSize: 13
                        color: backend.navigationLocked ? theme.foreground : win.mutedColor
                    }
                }

                // Backdrop reveal effect pill (Wipe, Fade, Slide, Zoom, Instant).
                Rectangle {
                    id: revealToggle
                    objectName: "revealToggle"
                    radius: theme.radius
                    color: revealMouse.containsMouse ? win.surfaceColor : "transparent"
                    border.color: win.borderColor
                    border.width: 1
                    implicitWidth: Math.max(118, revealLabel.implicitWidth + 20)
                    implicitHeight: 36

                    Label {
                        id: revealLabel
                        objectName: "revealLabel"
                        anchors.centerIn: parent
                        text: win.revealModeLabel()
                        font.pixelSize: 13
                        color: win.mutedColor
                    }

                    MouseArea {
                        id: revealMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.cycleRevealMode()
                    }
                }

                // Live desktop preview toggle pill.
                Rectangle {
                    id: liveToggle
                    objectName: "liveToggle"
                    radius: theme.radius
                    color: backend.livePreview
                        ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.14)
                        : win.surfaceColor
                    border.color: backend.livePreview ? theme.accent : win.borderColor
                    border.width: 1
                    implicitWidth: Math.max(118, liveRow.implicitWidth + 20)
                    implicitHeight: 36

                    RowLayout {
                        id: liveRow
                        anchors.centerIn: parent
                        spacing: 7

                        Rectangle {
                            Layout.preferredWidth: 8
                            Layout.preferredHeight: 8
                            radius: 4
                            color: backend.livePreview ? theme.accent : win.mutedColor
                        }

                        Label {
                            objectName: "liveLabel"
                            text: backend.livePreview ? qsTr("Live") : qsTr("Preview only")
                            font.pixelSize: 13
                            font.bold: backend.livePreview
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.toggleLivePreview()
                    }
                }

                Button {
                    id: keepButton
                    objectName: "keepButton"
                    text: qsTr("Keep")
                    highlighted: true
                    enabled: backend.hasSlides
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    topInset: 0
                    bottomInset: 0
                    leftInset: 0
                    rightInset: 0
                    implicitWidth: 118
                    implicitHeight: 36
                    onClicked: backend.keepAndExit()
                    // A highlighted button colors its caption by Material's own
                    // rule, not Material.foreground, so it can't read on every accent.
                    contentItem: Label {
                        text: keepButton.text
                        font.pixelSize: 13
                        font.bold: true
                        color: theme.accentForeground
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                Button {
                    id: helpButton
                    objectName: "helpButton"
                    text: "?"
                    flat: true
                    Material.roundedScale: theme.radius
                    focusPolicy: Qt.NoFocus
                    topInset: 0
                    bottomInset: 0
                    leftInset: 0
                    rightInset: 0
                    implicitWidth: 36
                    implicitHeight: 36
                    onClicked: help.opened ? help.close() : help.open()
                }
            }

            // Error banner shown only when applying a theme or backdrop fails.
            Rectangle {
                objectName: "errorBanner"
                visible: backend.errorKind !== ""
                Layout.fillWidth: true
                radius: Math.min(4, theme.radius)
                color: Qt.rgba(0.85, 0.22, 0.28, 0.18)
                border.color: theme.colors.red || "#f7768e"
                border.width: 1
                implicitHeight: errorLabel.implicitHeight + 16

                Label {
                    id: errorLabel
                    anchors.fill: parent
                    anchors.margins: 8
                    text: win.errorText()
                    color: theme.foreground
                    wrapMode: Text.Wrap
                    font.pixelSize: 13
                }
            }

            // Main backdrop preview stage.
            Rectangle {
                id: heroFrame
                objectName: "heroFrame"
                visible: !win.themeGridOpen
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: theme.radius
                color: backend.hasSlides ? backend.previewBackground : win.surfaceColor
                border.color: win.borderColor
                border.width: 1
                clip: true

                property url displayedBackdropUrl
                property url incomingBackdropUrl
                property real revealProgress: 1
                property int revealDirection: 1

                function startReveal() {
                    if (incomingBackdropUrl.toString() === "")
                        return
                    if (win.revealMode === "fade") {
                        revealAnimation.duration = 320
                        revealAnimation.easing.type = Easing.InOutQuad
                    } else if (win.revealMode === "slide") {
                        revealAnimation.duration = 360
                        revealAnimation.easing.type = Easing.OutCubic
                    } else if (win.revealMode === "zoom") {
                        revealAnimation.duration = 420
                        revealAnimation.easing.type = Easing.OutCubic
                    } else {
                        revealAnimation.duration = 840
                        revealAnimation.easing.type = Easing.OutCubic
                    }
                    revealAnimation.restart()
                }

                function transitionTo(nextUrl) {
                    const nextStr = nextUrl.toString()
                    const currentStr = displayedBackdropUrl.toString()
                    const incomingStr = incomingBackdropUrl.toString()
                    if (nextStr === "") {
                        revealAnimation.stop()
                        displayedBackdropUrl = ""
                        incomingBackdropUrl = ""
                        revealProgress = 1
                        return
                    }
                    if (nextStr === incomingStr && revealAnimation.running)
                        return
                    if (currentStr === "" || nextStr === currentStr || win.revealMode === "instant") {
                        revealAnimation.stop()
                        displayedBackdropUrl = nextUrl
                        incomingBackdropUrl = ""
                        revealProgress = 1
                        return
                    }
                    revealAnimation.stop()
                    if (incomingStr !== "")
                        displayedBackdropUrl = incomingBackdropUrl
                    revealProgress = 0
                    incomingBackdropUrl = nextUrl
                    if (incomingImage.status === Image.Ready)
                        startReveal()
                }

                NumberAnimation {
                    id: revealAnimation
                    target: heroFrame
                    property: "revealProgress"
                    from: 0
                    to: 1
                    duration: 840
                    easing.type: Easing.OutCubic
                    onFinished: {
                        if (heroFrame.incomingBackdropUrl.toString() !== "") {
                            heroFrame.displayedBackdropUrl = heroFrame.incomingBackdropUrl
                            heroFrame.incomingBackdropUrl = ""
                        }
                        heroFrame.revealProgress = 1
                    }
                }

                Image {
                    id: heroImage
                    objectName: "heroImage"
                    anchors.fill: parent
                    visible: backend.hasSlides && heroFrame.displayedBackdropUrl.toString() !== ""
                    source: heroFrame.displayedBackdropUrl
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    smooth: true
                    cache: true
                }

                Item {
                    id: incomingLayer
                    objectName: "incomingLayer"
                    width: parent.width
                    height: parent.height
                    visible: backend.hasSlides
                        && heroFrame.incomingBackdropUrl.toString() !== ""
                        && incomingImage.status === Image.Ready
                    x: win.revealMode === "slide"
                        ? heroFrame.revealDirection * heroFrame.width * (1 - heroFrame.revealProgress)
                        : 0
                    opacity: (win.revealMode === "fade" || win.revealMode === "zoom")
                        ? heroFrame.revealProgress
                        : 1
                    scale: win.revealMode === "zoom"
                        ? 1.0 + 0.07 * (1 - heroFrame.revealProgress)
                        : 1.0
                    layer.enabled: win.revealMode === "wipe" && incomingLayer.visible
                    layer.smooth: true
                    layer.effect: MultiEffect {
                        maskEnabled: true
                        maskSource: revealMask
                        maskThresholdMin: 0.5
                        maskSpreadAtMin: 0.02
                    }

                    Image {
                        id: incomingImage
                        anchors.fill: parent
                        source: heroFrame.incomingBackdropUrl
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        smooth: true
                        cache: true
                        onStatusChanged: {
                            if (status === Image.Ready
                                && heroFrame.incomingBackdropUrl.toString() !== ""
                                && heroFrame.revealProgress < 1
                                && !revealAnimation.running) {
                                heroFrame.startReveal()
                            } else if (status === Image.Error && heroFrame.incomingBackdropUrl.toString() !== "") {
                                heroFrame.displayedBackdropUrl = heroFrame.incomingBackdropUrl
                                heroFrame.incomingBackdropUrl = ""
                                heroFrame.revealProgress = 1
                            }
                        }
                    }
                }

                // Slanted center-outward wipe mask matching Omarchy's desktop background reveal.
                Item {
                    id: revealMask
                    anchors.fill: parent
                    visible: false
                    layer.enabled: win.revealMode === "wipe" && incomingLayer.visible

                    readonly property real slant: -0.18
                    readonly property real centerTop: width / 2 - slant * height / 2
                    readonly property real centerBottom: width / 2 + slant * height / 2
                    readonly property real reach: width / 2 + Math.abs(slant) * height / 2 + 4
                    readonly property real spread: reach * heroFrame.revealProgress

                    Shape {
                        anchors.fill: parent
                        antialiasing: true
                        preferredRendererType: Shape.CurveRenderer
                        ShapePath {
                            fillColor: "white"
                            strokeColor: "transparent"
                            startX: revealMask.centerTop - revealMask.spread
                            startY: 0
                            PathLine { x: revealMask.centerTop + revealMask.spread; y: 0 }
                            PathLine { x: revealMask.centerBottom + revealMask.spread; y: revealMask.height }
                            PathLine { x: revealMask.centerBottom - revealMask.spread; y: revealMask.height }
                            PathLine { x: revealMask.centerTop - revealMask.spread; y: 0 }
                        }
                    }
                }

                Loader {
                    id: videoLoader
                    objectName: "videoLoader"
                    anchors.fill: parent
                    active: win.everShownVideo
                    source: "qrc:/BackdropVideo.qml"
                }

                Binding {
                    target: videoLoader.item
                    property: "maxLoops"
                    value: backend.currentBackdropVideoMaxLoops
                    when: videoLoader.status === Loader.Ready
                }

                Binding {
                    target: videoLoader.item
                    property: "source"
                    value: backend.currentBackdropVideoUrl
                    when: videoLoader.status === Loader.Ready
                }

                Binding {
                    target: videoLoader.item
                    property: "playing"
                    value: backend.videoPlaybackEnabled && backend.currentBackdropIsVideo && win.visible && !win.themeGridOpen
                    when: videoLoader.status === Loader.Ready
                }

                Connections {
                    target: videoLoader.item
                    ignoreUnknownSignals: true
                    function onFirstPassCompleted(finishedSource) {
                        backend.markCurrentVideoCompleted(finishedSource)
                    }
                    function onPlaybackFailed(failedSource) {
                        backend.markCurrentVideoPlaybackFailed(failedSource)
                    }
                }

                // Loading placeholder while ffmpeg extracts a frame for a video backdrop.
                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: 10
                    visible: backend.hasSlides
                        && backend.currentBackdropIsVideo
                        && backend.currentBackdropUrl.toString() === ""

                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: backend.currentBackdropName
                        color: backend.previewForeground
                        font.pixelSize: 20
                        font.bold: true
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Loading video preview…")
                        color: backend.previewForeground
                        opacity: 0.72
                        font.pixelSize: 13
                    }
                }

                // Palette showcase card when a theme ships no backdrops.
                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: 18
                    visible: backend.hasSlides && backend.backdropCount === 0

                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: backend.currentThemeName
                        color: backend.previewForeground
                        font.pixelSize: 32
                        font.bold: true
                    }

                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 10

                        Repeater {
                            model: backend.previewSwatches
                            delegate: Rectangle {
                                required property var modelData
                                Layout.preferredWidth: 32
                                Layout.preferredHeight: 32
                                radius: Math.min(4, theme.radius)
                                color: modelData
                                border.color: Qt.rgba(backend.previewForeground.r, backend.previewForeground.g,
                                                      backend.previewForeground.b, 0.25)
                                border.width: 1
                            }
                        }
                    }

                    Rectangle {
                        Layout.alignment: Qt.AlignHCenter
                        radius: theme.radius
                        color: backend.previewAccent
                        implicitWidth: paletteAccentLabel.implicitWidth + 28
                        implicitHeight: paletteAccentLabel.implicitHeight + 14

                        Label {
                            id: paletteAccentLabel
                            anchors.centerIn: parent
                            text: qsTr("No backdrops in this theme")
                            color: backend.previewAccentForeground
                            font.pixelSize: 13
                            font.bold: true
                        }
                    }
                }

                // Empty state when no themes exist at all.
                Label {
                    objectName: "emptyState"
                    anchors.centerIn: parent
                    visible: !backend.hasSlides
                    text: qsTr("No Omarchy themes found")
                    color: win.mutedColor
                    font.pixelSize: 18
                }

                // Subtle applying pill in the top corner while omarchy-theme-set runs.
                Rectangle {
                    visible: backend.busy
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: 12
                    radius: Math.min(4, theme.radius)
                    color: Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.85)
                    border.color: win.borderColor
                    border.width: 1
                    implicitWidth: applyingLabel.implicitWidth + 18
                    implicitHeight: applyingLabel.implicitHeight + 10

                    Label {
                        id: applyingLabel
                        anchors.centerIn: parent
                        text: qsTr("Applying…")
                        font.pixelSize: 12
                        color: theme.foreground
                    }
                }

                // Clickable previous/next edge buttons for pointer users.
                Rectangle {
                    id: prevBtn
                    objectName: "prevButton"
                    visible: backend.slideCount > 1
                    opacity: backend.navigationLocked ? 0.3 : 1.0
                    Behavior on opacity { NumberAnimation { duration: 150 } }
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 12
                    width: 40
                    height: 40
                    radius: theme.radius
                    color: prevMouse.containsMouse && !backend.navigationLocked
                        ? Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.92)
                        : Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.65)
                    border.color: win.borderColor
                    border.width: 1

                    Label {
                        anchors.centerIn: parent
                        text: win.rightToLeft ? "›" : "‹"
                        font.pixelSize: 24
                        color: theme.foreground
                    }
                    MouseArea {
                        id: prevMouse
                        anchors.fill: parent
                        enabled: !backend.navigationLocked
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.previousSlide()
                    }
                }

                Rectangle {
                    id: nextBtn
                    objectName: "nextButton"
                    visible: backend.slideCount > 1
                    opacity: backend.navigationLocked ? 0.3 : 1.0
                    Behavior on opacity { NumberAnimation { duration: 150 } }
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.rightMargin: 12
                    width: 40
                    height: 40
                    radius: theme.radius
                    color: nextMouse.containsMouse && !backend.navigationLocked
                        ? Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.92)
                        : Qt.rgba(theme.background.r, theme.background.g, theme.background.b, 0.65)
                    border.color: win.borderColor
                    border.width: 1

                    Label {
                        anchors.centerIn: parent
                        text: win.rightToLeft ? "‹" : "›"
                        font.pixelSize: 24
                        color: theme.foreground
                    }
                    MouseArea {
                        id: nextMouse
                        anchors.fill: parent
                        enabled: !backend.navigationLocked
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.nextSlide()
                    }
                }

                // Progress bar across the bottom of the stage during the first required playthrough.
                Rectangle {
                    objectName: "videoProgressBar"
                    visible: backend.navigationLocked
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 3
                    color: Qt.rgba(theme.foreground.r, theme.foreground.g, theme.foreground.b, 0.18)

                    Rectangle {
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        width: parent.width * (win.videoItem && win.videoItem.ready ? win.videoItem.progress : 0)
                        color: theme.accent
                        Behavior on width { NumberAnimation { duration: 120 } }
                    }
                }
            }

            // All-themes thumbnail overview grid (toggled via G or the Themes pill).
            Rectangle {
                id: themeGridFrame
                objectName: "themeGridFrame"
                visible: win.themeGridOpen
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: theme.radius
                color: win.surfaceColor
                border.color: win.borderColor
                border.width: 1
                clip: true

                GridView {
                    id: themeGrid
                    objectName: "themeGrid"
                    anchors.fill: parent
                    anchors.margins: 10
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    readonly property int columns: Math.max(3, Math.floor(Math.max(1, width) / 240))
                    cellWidth: width / columns
                    cellHeight: Math.round((cellWidth - 12) * 0.5625) + 54
                    model: backend.themes

                    ScrollBar.vertical: ScrollBar {
                        policy: ScrollBar.AsNeeded
                    }

                    delegate: Item {
                        required property var modelData
                        required property int index
                        width: themeGrid.cellWidth
                        height: themeGrid.cellHeight

                        readonly property bool isCurrentTheme: modelData.themeIndex === backend.currentThemeIndex
                        readonly property bool isFocused: index === themeGrid.currentIndex

                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 6
                            radius: Math.min(6, theme.radius)
                            color: theme.background
                            border.color: isFocused || isCurrentTheme || cardMouse.containsMouse
                                ? theme.accent
                                : win.borderColor
                            border.width: isFocused || isCurrentTheme ? 2 : 1
                            clip: true

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: isFocused || isCurrentTheme ? 2 : 1
                                spacing: 0

                                // 16:9 thumbnail preview (or palette card for backdrop-less themes).
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true
                                    color: modelData.background
                                    clip: true

                                    Image {
                                        anchors.fill: parent
                                        visible: modelData.previewUrl.toString() !== ""
                                        source: modelData.previewUrl
                                        fillMode: Image.PreserveAspectCrop
                                        asynchronous: true
                                        sourceSize.width: 480
                                        sourceSize.height: 270
                                        cache: true
                                    }

                                    // Fallback palette showcase when a theme has no backdrops.
                                    ColumnLayout {
                                        anchors.centerIn: parent
                                        spacing: 8
                                        visible: modelData.previewUrl.toString() === ""

                                        Label {
                                            Layout.alignment: Qt.AlignHCenter
                                            text: modelData.name
                                            color: modelData.foreground
                                            font.pixelSize: 15
                                            font.bold: true
                                        }
                                        RowLayout {
                                            Layout.alignment: Qt.AlignHCenter
                                            spacing: 5
                                            Repeater {
                                                model: modelData.swatches
                                                delegate: Rectangle {
                                                    required property var modelData
                                                    Layout.preferredWidth: 14
                                                    Layout.preferredHeight: 14
                                                    radius: 3
                                                    color: modelData
                                                }
                                            }
                                        }
                                    }

                                    Rectangle {
                                        visible: modelData.isCustom
                                        anchors.top: parent.top
                                        anchors.right: parent.right
                                        anchors.margins: 6
                                        radius: Math.min(3, theme.radius)
                                        color: Qt.rgba(0, 0, 0, 0.72)
                                        implicitWidth: gridCustomLabel.implicitWidth + 10
                                        implicitHeight: gridCustomLabel.implicitHeight + 4

                                        Label {
                                            id: gridCustomLabel
                                            anchors.centerIn: parent
                                            text: qsTr("Custom")
                                            color: "white"
                                            font.pixelSize: 10
                                            font.bold: true
                                        }
                                    }

                                    Rectangle {
                                        visible: modelData.hasVideo
                                        anchors.right: parent.right
                                        anchors.bottom: parent.bottom
                                        anchors.margins: 6
                                        radius: Math.min(3, theme.radius)
                                        color: Qt.rgba(0, 0, 0, 0.72)
                                        implicitWidth: gridVideoLabel.implicitWidth + 10
                                        implicitHeight: gridVideoLabel.implicitHeight + 4

                                        Label {
                                            id: gridVideoLabel
                                            anchors.centerIn: parent
                                            text: "▶"
                                            color: "white"
                                            font.pixelSize: 10
                                        }
                                    }
                                }

                                // Theme name + mini color swatch strip.
                                Rectangle {
                                    Layout.fillWidth: true
                                    Layout.preferredHeight: 46
                                    color: isFocused
                                        ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.14)
                                        : theme.background

                                    ColumnLayout {
                                        anchors.fill: parent
                                        anchors.leftMargin: 10
                                        anchors.rightMargin: 10
                                        anchors.topMargin: 5
                                        anchors.bottomMargin: 5
                                        spacing: 4

                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 6

                                            Label {
                                                Layout.fillWidth: true
                                                text: modelData.name
                                                font.pixelSize: 14
                                                font.bold: true
                                                color: theme.foreground
                                                elide: Text.ElideRight
                                            }

                                            Label {
                                                visible: modelData.backdropCount > 0
                                                text: win.formatCount(modelData.backdropCount)
                                                font.pixelSize: 11
                                                color: win.mutedColor
                                            }
                                        }

                                        RowLayout {
                                            spacing: 4
                                            Repeater {
                                                model: [
                                                    modelData.background,
                                                    modelData.foreground,
                                                    modelData.accent
                                                ].concat(modelData.swatches)
                                                delegate: Rectangle {
                                                    required property var modelData
                                                    Layout.preferredWidth: 10
                                                    Layout.preferredHeight: 10
                                                    radius: 2
                                                    color: modelData
                                                    border.color: win.borderColor
                                                    border.width: 1
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            MouseArea {
                                id: cardMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onEntered: themeGrid.currentIndex = index
                                onClicked: win.pickThemeFromGrid(modelData.themeIndex)
                            }
                        }
                    }
                }
            }

            // Palette strip for the browsed theme + clickable prev/next theme buttons.
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: backend.hasSlides && !win.themeGridOpen

                RowLayout {
                    spacing: 6

                    Repeater {
                        model: [
                            backend.previewBackground,
                            backend.previewForeground,
                            backend.previewAccent,
                            backend.previewSelection
                        ].concat(backend.previewSwatches)

                        delegate: Rectangle {
                            required property var modelData
                            Layout.preferredWidth: 18
                            Layout.preferredHeight: 18
                            radius: Math.min(4, theme.radius)
                            color: modelData
                            border.color: win.borderColor
                            border.width: 1
                        }
                    }
                }

                Item { Layout.fillWidth: true }

                RowLayout {
                    visible: backend.themeCount > 1
                    opacity: backend.navigationLocked ? 0.35 : 1.0
                    Behavior on opacity { NumberAnimation { duration: 150 } }
                    spacing: 8

                    Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: prevThemeArea.containsMouse && !backend.navigationLocked
                            ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16)
                            : win.surfaceColor
                        border.color: prevThemeArea.containsMouse && !backend.navigationLocked
                            ? theme.accent
                            : win.borderColor
                        border.width: 1
                        implicitWidth: prevThemeLabel.implicitWidth + 18
                        implicitHeight: prevThemeLabel.implicitHeight + 10

                        Label {
                            id: prevThemeLabel
                            anchors.centerIn: parent
                            text: "↓ " + backend.previousThemeName
                            font.pixelSize: 17
                            font.weight: Font.Medium
                            color: theme.foreground
                        }
                        MouseArea {
                            id: prevThemeArea
                            anchors.fill: parent
                            enabled: !backend.navigationLocked
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.previousTheme()
                        }
                    }

                    Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: nextThemeArea.containsMouse && !backend.navigationLocked
                            ? Qt.rgba(theme.accent.r, theme.accent.g, theme.accent.b, 0.16)
                            : win.surfaceColor
                        border.color: nextThemeArea.containsMouse && !backend.navigationLocked
                            ? theme.accent
                            : win.borderColor
                        border.width: 1
                        implicitWidth: nextThemeLabel.implicitWidth + 18
                        implicitHeight: nextThemeLabel.implicitHeight + 10

                        Label {
                            id: nextThemeLabel
                            anchors.centerIn: parent
                            text: backend.nextThemeName + " ↑"
                            font.pixelSize: 17
                            font.weight: Font.Medium
                            color: theme.foreground
                        }
                        MouseArea {
                            id: nextThemeArea
                            anchors.fill: parent
                            enabled: !backend.navigationLocked
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.nextTheme()
                        }
                    }
                }
            }

            // Horizontal filmstrip of all backdrops in the currently viewed theme.
            ListView {
                id: filmstrip
                objectName: "filmstrip"
                visible: backend.backdropCount > 0 && !win.themeGridOpen
                opacity: backend.navigationLocked ? 0.45 : 1.0
                Behavior on opacity { NumberAnimation { duration: 150 } }
                Layout.fillWidth: true
                Layout.preferredHeight: 72
                orientation: ListView.Horizontal
                spacing: 8
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: backend.currentThemeBackdrops

                delegate: Rectangle {
                    required property var modelData
                    width: 112
                    height: 70
                    radius: Math.min(4, theme.radius)
                    color: backend.previewBackground
                    border.color: modelData.isCurrent ? theme.accent : win.borderColor
                    border.width: modelData.isCurrent ? 2 : 1
                    clip: true

                    Image {
                        anchors.fill: parent
                        anchors.margins: modelData.isCurrent ? 2 : 1
                        visible: modelData.previewUrl.toString() !== ""
                        source: modelData.previewUrl
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize.width: 224
                        sourceSize.height: 140
                        cache: true
                    }

                    Label {
                        anchors.centerIn: parent
                        width: parent.width - 12
                        visible: modelData.previewUrl.toString() === ""
                        text: modelData.name
                        color: backend.previewForeground
                        font.pixelSize: 10
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                    }

                    Rectangle {
                        visible: modelData.isVideo
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.margins: 4
                        radius: Math.min(3, theme.radius)
                        color: Qt.rgba(0, 0, 0, 0.72)
                        implicitWidth: thumbVideoLabel.implicitWidth + 8
                        implicitHeight: thumbVideoLabel.implicitHeight + 2

                        Label {
                            id: thumbVideoLabel
                            anchors.centerIn: parent
                            text: "▶"
                            color: "white"
                            font.pixelSize: 9
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        enabled: !backend.navigationLocked
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.selectSlide(modelData.slideIndex)
                    }
                }
            }

            // Quiet keyboard legend along the bottom.
            Label {
                Layout.fillWidth: true
                text: win.themeGridOpen
                    ? qsTr("← / → / ↑ / ↓ Select theme  ·  Enter Open theme  ·  G or Esc Back")
                    : qsTr("← / → Browse backdrops  ·  ↑ Next / ↓ Previous theme  ·  G Themes  ·  Enter Keep and exit  ·  Esc Cancel  ·  ? Shortcuts")
                font.pixelSize: 16
                color: win.mutedColor
                horizontalAlignment: Text.AlignLeft
                elide: Text.ElideRight
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 10
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Shortcuts")
                font.pixelSize: 16
                font.bold: true
                Layout.bottomMargin: 4
            }

            Repeater {
                model: [
                    { keys: "← / →", action: qsTr("Previous or next backdrop and theme") },
                    { keys: "↑ / ↓", action: qsTr("Next or previous theme") },
                    { keys: "G", action: qsTr("Show all themes grid") },
                    { keys: "Enter", action: qsTr("Keep theme and exit") },
                    { keys: "Space", action: qsTr("Toggle live desktop preview") },
                    { keys: "T", action: qsTr("Cycle backdrop reveal effect") },
                    { keys: "Home", action: qsTr("Jump back to starting theme") },
                    { keys: "R", action: qsTr("Reload themes") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Esc / Q", action: qsTr("Cancel and restore previous theme") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 80
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }
}
