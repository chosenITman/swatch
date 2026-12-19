import QtQuick
import QtMultimedia

// Loaded lazily via Loader in Main.qml so QtMultimedia's GPU decoder probing
// never slows down startup when browsing image-only themes.
Item {
    id: root
    property url source
    property bool playing: false

    readonly property int playbackState: player.playbackState
    readonly property int position: player.position
    readonly property bool ready: player.hasVideo
        && player.playbackState === MediaPlayer.PlayingState
        && player.mediaStatus !== MediaPlayer.NoMedia
        && player.mediaStatus !== MediaPlayer.InvalidMedia

    function syncPlayback() {
        if (root.playing && root.source.toString() !== "") {
            if (player.source !== root.source) {
                player.stop()
                player.source = root.source
            }
            if (player.playbackState !== MediaPlayer.PlayingState)
                player.play()
        } else {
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
        loops: MediaPlayer.Infinite
        videoOutput: output
        onMediaStatusChanged: {
            if (!root.playing || player.source.toString() === "")
                return
            if (mediaStatus === MediaPlayer.LoadedMedia && playbackState !== MediaPlayer.PlayingState) {
                player.play()
            } else if (mediaStatus === MediaPlayer.EndOfMedia) {
                player.position = 0
                player.play()
            }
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
