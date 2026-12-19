import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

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
    Component.onCompleted: maybeActivateVideo()

    Connections {
        target: backend
        function onExitRequested() {
            win.close()
        }
        function onCurrentChanged() {
            win.maybeActivateVideo()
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

    Shortcut { sequence: "Right"; enabled: !help.opened; onActivated: backend.nextSlide() }
    Shortcut { sequence: "Left"; enabled: !help.opened; onActivated: backend.previousSlide() }
    Shortcut { sequence: "Down"; enabled: !help.opened; onActivated: backend.nextTheme() }
    Shortcut { sequence: "Up"; enabled: !help.opened; onActivated: backend.previousTheme() }
    Shortcut { sequence: "PgDown"; enabled: !help.opened; onActivated: backend.nextTheme() }
    Shortcut { sequence: "PgUp"; enabled: !help.opened; onActivated: backend.previousTheme() }
    Shortcut { sequence: "Return"; enabled: !help.opened && backend.hasSlides; onActivated: backend.keepAndExit() }
    Shortcut { sequence: "Enter"; enabled: !help.opened && backend.hasSlides; onActivated: backend.keepAndExit() }
    Shortcut { sequence: "Space"; enabled: !help.opened; onActivated: backend.toggleLivePreview() }
    Shortcut { sequence: "Home"; enabled: !help.opened; onActivated: backend.goToInitial() }
    Shortcut { sequence: "R"; enabled: !help.opened; onActivated: backend.reload() }
    Shortcut { sequence: "?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Escape"; enabled: !help.opened; onActivated: backend.cancelAndExit() }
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
                if (help.opened || wheelCooldown.running || !backend.hasSlides)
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

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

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

                        Rectangle {
                            visible: backend.hasSlides && backend.currentBackdropIsVideo
                            radius: Math.min(4, theme.radius)
                            color: win.surfaceColor
                            border.color: win.borderColor
                            border.width: 1
                            implicitWidth: videoBadgeLabel.implicitWidth + 12
                            implicitHeight: videoBadgeLabel.implicitHeight + 6

                            Label {
                                id: videoBadgeLabel
                                anchors.centerIn: parent
                                text: qsTr("Video")
                                font.pixelSize: 11
                                color: win.mutedColor
                            }
                        }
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
                    implicitWidth: liveRow.implicitWidth + 22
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
                    onClicked: backend.keepAndExit()
                    // A highlighted button colors its caption by Material's own
                    // rule, not Material.foreground, so it can't read on every accent.
                    contentItem: Label {
                        text: keepButton.text
                        font: keepButton.font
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
                    implicitWidth: 36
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
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: theme.radius
                color: backend.hasSlides ? backend.previewBackground : win.surfaceColor
                border.color: win.borderColor
                border.width: 1
                clip: true

                Image {
                    id: heroImage
                    objectName: "heroImage"
                    anchors.fill: parent
                    visible: backend.hasSlides && backend.currentBackdropUrl.toString() !== ""
                    source: backend.currentBackdropUrl
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                    smooth: true
                    cache: true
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
                    property: "source"
                    value: backend.currentBackdropVideoUrl
                    when: videoLoader.status === Loader.Ready
                }

                Binding {
                    target: videoLoader.item
                    property: "playing"
                    value: backend.videoPlaybackEnabled && backend.currentBackdropIsVideo && win.visible
                    when: videoLoader.status === Loader.Ready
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
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 12
                    width: 40
                    height: 40
                    radius: theme.radius
                    color: prevMouse.containsMouse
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
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.previousSlide()
                    }
                }

                Rectangle {
                    id: nextBtn
                    objectName: "nextButton"
                    visible: backend.slideCount > 1
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.rightMargin: 12
                    width: 40
                    height: 40
                    radius: theme.radius
                    color: nextMouse.containsMouse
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
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.nextSlide()
                    }
                }
            }

            // Palette strip for the browsed theme + quick prev/next theme jumps.
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: backend.hasSlides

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
                    spacing: 10

                    Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: prevThemeArea.containsMouse ? win.surfaceColor : "transparent"
                        implicitWidth: prevThemeLabel.implicitWidth + 14
                        implicitHeight: prevThemeLabel.implicitHeight + 8

                        Label {
                            id: prevThemeLabel
                            anchors.centerIn: parent
                            text: (win.rightToLeft ? "→ " : "← ") + backend.previousThemeName
                            font.pixelSize: 12
                            color: win.mutedColor
                        }
                        MouseArea {
                            id: prevThemeArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.previousTheme()
                        }
                    }

                    Label {
                        text: "·"
                        color: win.mutedColor
                    }

                    Rectangle {
                        radius: Math.min(4, theme.radius)
                        color: nextThemeArea.containsMouse ? win.surfaceColor : "transparent"
                        implicitWidth: nextThemeLabel.implicitWidth + 14
                        implicitHeight: nextThemeLabel.implicitHeight + 8

                        Label {
                            id: nextThemeLabel
                            anchors.centerIn: parent
                            text: backend.nextThemeName + (win.rightToLeft ? " ←" : " →")
                            font.pixelSize: 12
                            color: win.mutedColor
                        }
                        MouseArea {
                            id: nextThemeArea
                            anchors.fill: parent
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
                visible: backend.backdropCount > 0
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
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.selectSlide(modelData.slideIndex)
                    }
                }
            }

            // Quiet keyboard legend along the bottom.
            Label {
                Layout.fillWidth: true
                text: qsTr("← / → Browse backdrops and themes  ·  ↑ / ↓ Jump themes  ·  Enter Keep and exit  ·  Esc Cancel  ·  ? Shortcuts")
                font.pixelSize: 12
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
                    { keys: "↑ / ↓", action: qsTr("Previous or next theme") },
                    { keys: "Enter", action: qsTr("Keep theme and exit") },
                    { keys: "Space", action: qsTr("Toggle live desktop preview") },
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
