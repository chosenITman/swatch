import QtQuick
import QtMultimedia

// Loaded lazily via Loader in Main.qml so QtMultimedia's GPU decoder probing
// never slows down startup when browsing image-only themes.
Item {
    id: root
    property url source
    property bool playing: false

    readonly property bool ready: player.hasVideo
        && player.playbackState === MediaPlayer.PlayingState
        && player.mediaStatus !== MediaPlayer.LoadingMedia
        && player.mediaStatus !== MediaPlayer.NoMedia

    function syncPlayback() {
        if (root.playing && root.source.toString() !== "") {
            if (player.source !== root.source)
                player.source = root.source
            player.play()
        } else {
            player.stop()
            player.source = ""
        }
    }

    onSourceChanged: syncPlayback()
    onPlayingChanged: syncPlayback()
    Component.onCompleted: syncPlayback()

    MediaPlayer {
        id: player
        loops: MediaPlayer.Infinite
        videoOutput: output
    }

    VideoOutput {
        id: output
        anchors.fill: parent
        fillMode: VideoOutput.PreserveAspectCrop
        visible: root.ready
    }
}
