import QtQuick
import QtMultimedia

// Loaded lazily via Loader in Main.qml so QtMultimedia's GPU decoder probing
// never slows down startup when browsing image-only themes.
Item {
    id: root
    property url source
    property bool playing: false
    property int maxLoops: 4

    readonly property int playbackState: player.playbackState
    readonly property int position: player.position
    readonly property int duration: player.duration
    readonly property real progress: duration > 0 ? Math.max(0, Math.min(1, position / duration)) : 0
    readonly property int remainingSeconds: duration > 0 ? Math.max(0, Math.ceil((duration - position) / 1000)) : 0
    readonly property int completedLoops: _completedLoops
    readonly property bool completedFirstPass: _completedFirstPass
    readonly property bool finishedAllLoops: maxLoops > 0 && _completedLoops >= maxLoops
    readonly property bool ready: player.hasVideo
        && player.source === root.source
        && player.playbackState === MediaPlayer.PlayingState
        && player.mediaStatus !== MediaPlayer.NoMedia
        && player.mediaStatus !== MediaPlayer.InvalidMedia

    signal firstPassCompleted(url finishedSource)
    signal playbackFailed(url failedSource)

    property bool _completedFirstPass: false
    property bool _reportedFailure: false
    property int _completedLoops: 0
    property int _maxPosition: 0

    function resetPassTracking() {
        _completedFirstPass = false
        _reportedFailure = false
        _completedLoops = 0
        _maxPosition = 0
    }

    function markFirstPassCompleted() {
        if (_completedFirstPass || root.source.toString() === "")
            return
        _completedFirstPass = true
        // Defer emitting so any synchronous source swap (e.g. intro -> loop
        // handoff) runs after MediaPlayer finishes unwinding EndOfMedia.
        const finishedSource = root.source
        Qt.callLater(function() { root.firstPassCompleted(finishedSource) })
    }

    function reportPlaybackFailed() {
        if (_reportedFailure || root.source.toString() === "")
            return
        _reportedFailure = true
        const failedSource = root.source
        Qt.callLater(function() { root.playbackFailed(failedSource) })
    }

    function recordLoopCompleted() {
        if (root.source.toString() === "")
            return
        _completedLoops += 1
        markFirstPassCompleted()
        if (root.maxLoops > 0 && _completedLoops >= root.maxLoops)
            player.stop()
    }

    function syncPlayback() {
        if (root.playing && root.source.toString() !== "") {
            if (player.source !== root.source) {
                resetPassTracking()
                player.stop()
                player.source = root.source
                return
            }
            if (!root.finishedAllLoops
                && player.playbackState !== MediaPlayer.PlayingState
                && (player.mediaStatus === MediaPlayer.LoadedMedia
                    || player.mediaStatus === MediaPlayer.BufferedMedia
                    || player.mediaStatus === MediaPlayer.EndOfMedia))
                player.play()
        } else {
            resetPassTracking()
            player.stop()
            if (player.source.toString() !== "")
                player.source = ""
        }
    }

    onSourceChanged: syncPlayback()
    onPlayingChanged: syncPlayback()
    Component.onCompleted: syncPlayback()

    MediaPlayer {
        id: player
        loops: root.maxLoops > 0 ? root.maxLoops : MediaPlayer.Infinite
        videoOutput: output

        onPositionChanged: {
            if (!root.playing || root.source.toString() === "" || player.source !== root.source || root.finishedAllLoops)
                return
            const pos = player.position
            const dur = player.duration
            const minBeforeWrap = dur > 0 ? dur * 0.5 : 500
            const wrapped = dur > 0
                ? (root._maxPosition >= minBeforeWrap && pos < root._maxPosition * 0.5)
                : (root._maxPosition >= minBeforeWrap && pos < root._maxPosition - 250)
            if (wrapped) {
                root._maxPosition = pos
                root.recordLoopCompleted()
                return
            }
            if (pos > root._maxPosition)
                root._maxPosition = pos
        }

        onMediaStatusChanged: {
            if (!root.playing || player.source.toString() === "" || player.source !== root.source)
                return
            if (mediaStatus === MediaPlayer.LoadedMedia && !root.finishedAllLoops
                && playbackState !== MediaPlayer.PlayingState) {
                player.play()
            } else if (mediaStatus === MediaPlayer.EndOfMedia) {
                if (root.maxLoops > 0) {
                    if (root._completedLoops < root.maxLoops)
                        root._completedLoops = root.maxLoops
                    root.markFirstPassCompleted()
                    player.stop()
                } else {
                    root.recordLoopCompleted()
                    player.position = 0
                    player.play()
                }
            } else if (mediaStatus === MediaPlayer.InvalidMedia) {
                root.reportPlaybackFailed()
            }
        }

        onErrorOccurred: function(error, errorString) {
            if (error !== MediaPlayer.NoError && root.playing
                && root.source.toString() !== "" && player.source === root.source)
                root.reportPlaybackFailed()
        }
    }

    VideoOutput {
        id: output
        anchors.fill: parent
        fillMode: VideoOutput.PreserveAspectCrop
        opacity: root.ready ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 150 } }
    }
}
