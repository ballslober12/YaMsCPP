import AVFAudio
import AVFoundation
import Combine
import MediaPlayer
import UIKit

/// Owns the AVPlayer, the background audio session, the lock-screen metadata
/// and the periodic clock used to keep the lyrics view in sync.
@MainActor
final class PlayerController: NSObject, ObservableObject {
    @Published private(set) var currentTrack: Track? {
        didSet {
            guard oldValue?.fullId != currentTrack?.fullId else { return }
            onTrackChange?(currentTrack)
        }
    }
    @Published private(set) var isPlaying = false
    @Published private(set) var isBuffering = false
    @Published private(set) var currentTime: Double = 0
    @Published private(set) var duration: Double = 0
    @Published var queue: [Track] = []
    @Published var queueIndex: Int = -1

    /// Called with +1/-1 when the lock-screen next/previous buttons are used
    /// or when an item finishes.
    var onAdvance: ((Int) -> Void)?
    /// Called when the stream itself fails after the URL was resolved.
    var onError: ((String) -> Void)?
    /// Mirrors track changes into `AppModel` so views that only observe the
    /// model (tabs, rows, the player-bar condition) refresh immediately.
    var onTrackChange: ((Track?) -> Void)?

    private let player = AVPlayer()
    private var timeObserver: Any?
    private var endObserver: NSObjectProtocol?
    private var interruptionObserver: NSObjectProtocol?
    private var artworkTask: Task<Void, Never>?
    private var artworkTrackId: String?
    private var timeControlObservation: NSKeyValueObservation?
    private var itemStatusObservation: NSKeyValueObservation?
    private var bufferEmptyObservation: NSKeyValueObservation?
    private var keepUpObservation: NSKeyValueObservation?

    override init() {
        super.init()
        // Start as soon as the first frames are available instead of waiting
        // for AVPlayer's conservative "minimise stalling" target.
        player.automaticallyWaitsToMinimizeStalling = false
        configureAudioSession()
        observeTime()
        observeItemEnd()
        observeInterruptions()
        observePlayerState()
        configureRemoteCommands()
    }

    // MARK: Playback

    /// Shows the track immediately (and its buffering indicator) while the
    /// signed stream URL is still being resolved.
    func prepare(track: Track) {
        currentTrack = track
        currentTime = 0
        duration = Double(track.durationMs) / 1000.0
        isPlaying = false
        isBuffering = true
        player.pause()
        updateNowPlaying()
        loadArtwork(for: track)
    }

    func play(track: Track, url: URL) {
        currentTrack = track
        currentTime = 0
        duration = Double(track.durationMs) / 1000.0
        let item = AVPlayerItem(url: url)
        item.automaticallyPreservesTimeOffsetFromLive = false
        // A modest forward buffer keeps the first second of playback quick
        // while still giving AVPlayer enough headroom for a stable stream.
        item.preferredForwardBufferDuration = 5
        item.canUseNetworkResourcesForLiveStreamingWhilePaused = true
        observe(item)
        player.replaceCurrentItem(with: item)
        isBuffering = true
        player.playImmediately(atRate: 1.0)
        isPlaying = true
        updateNowPlaying()
        loadArtwork(for: track)
    }

    func toggle() {
        guard player.currentItem != nil else { return }
        if player.timeControlStatus == .playing || player.timeControlStatus == .waitingToPlayAtSpecifiedRate {
            player.pause()
            isPlaying = false
            isBuffering = false
        } else {
            player.playImmediately(atRate: 1.0)
            isPlaying = true
        }
        updateNowPlayingElapsed()
    }

    func pause() {
        player.pause()
        isPlaying = false
        isBuffering = false
        updateNowPlayingElapsed()
    }

    func resume() {
        guard player.currentItem != nil else { return }
        player.playImmediately(atRate: 1.0)
        isPlaying = true
        updateNowPlayingElapsed()
    }

    func seek(to seconds: Double) {
        let clamped = max(0, min(seconds, duration > 0 ? duration : seconds))
        player.seek(to: CMTime(seconds: clamped, preferredTimescale: 600),
                    toleranceBefore: .zero, toleranceAfter: .zero)
        currentTime = clamped
        updateNowPlayingElapsed()
    }

    func stop() {
        player.pause()
        player.replaceCurrentItem(with: nil)
        invalidateItemObservations()
        currentTrack = nil
        currentTime = 0
        duration = 0
        isPlaying = false
        isBuffering = false
        MPNowPlayingInfoCenter.default().nowPlayingInfo = nil
    }

    // MARK: Session and remote commands

    private func configureAudioSession() {
        do {
            let session = AVAudioSession.sharedInstance()
            try session.setCategory(.playback, mode: .default, options: [])
            try session.setActive(true)
        } catch {
            // Playback still works in the foreground; only background and
            // lock-screen controls depend on the session.
            print("AVAudioSession setup failed: \(error)")
        }
    }

    private func configureRemoteCommands() {
        let center = MPRemoteCommandCenter.shared()
        center.playCommand.isEnabled = true
        center.pauseCommand.isEnabled = true
        center.togglePlayPauseCommand.isEnabled = true
        center.nextTrackCommand.isEnabled = true
        center.previousTrackCommand.isEnabled = true
        center.changePlaybackPositionCommand.isEnabled = true

        center.playCommand.addTarget { [weak self] _ in
            Task { @MainActor [weak self] in self?.resume() }
            return .success
        }
        center.pauseCommand.addTarget { [weak self] _ in
            Task { @MainActor [weak self] in self?.pause() }
            return .success
        }
        center.togglePlayPauseCommand.addTarget { [weak self] _ in
            Task { @MainActor [weak self] in self?.toggle() }
            return .success
        }
        center.nextTrackCommand.addTarget { [weak self] _ in
            Task { @MainActor [weak self] in self?.onAdvance?(1) }
            return .success
        }
        center.previousTrackCommand.addTarget { [weak self] _ in
            Task { @MainActor [weak self] in self?.onAdvance?(-1) }
            return .success
        }
        center.changePlaybackPositionCommand.addTarget { [weak self] event in
            guard let event = event as? MPChangePlaybackPositionCommandEvent else { return .commandFailed }
            let position = event.positionTime
            Task { @MainActor [weak self] in self?.seek(to: position) }
            return .success
        }
    }

    /// Mirrors AVPlayer's own state into `isPlaying`/`isBuffering`, so the UI
    /// shows a spinner while the first frames arrive and clears it as soon as
    /// audio is actually rolling.
    private func observePlayerState() {
        timeControlObservation = player.observe(\.timeControlStatus, options: [.new]) { [weak self] player, _ in
            let status = player.timeControlStatus
            Task { @MainActor [weak self] in
                guard let self else { return }
                switch status {
                case .playing:
                    self.isBuffering = false
                    self.isPlaying = true
                case .waitingToPlayAtSpecifiedRate:
                    if self.player.currentItem != nil { self.isBuffering = true }
                case .paused:
                    // Explicit pause()/toggle() already clear the flag; do not
                    // let the transient pause in prepare(track:) hide the
                    // buffering spinner for the track that is about to start.
                    break
                @unknown default:
                    break
                }
                self.updateNowPlayingElapsed()
            }
        }
    }

    private func observe(_ item: AVPlayerItem) {
        invalidateItemObservations()

        itemStatusObservation = item.observe(\.status, options: [.new]) { [weak self] item, _ in
            let status = item.status
            let message = item.error?.localizedDescription
            Task { @MainActor [weak self] in
                guard let self else { return }
                if status == .failed {
                    self.isBuffering = false
                    self.isPlaying = false
                    self.onError?(message ?? "The stream could not be played — it may have expired.")
                }
            }
        }

        bufferEmptyObservation = item.observe(\.isPlaybackBufferEmpty, options: [.new]) { [weak self] item, _ in
            let empty = item.isPlaybackBufferEmpty
            Task { @MainActor [weak self] in
                guard let self, self.player.currentItem != nil else { return }
                if empty, self.isPlaying { self.isBuffering = true }
            }
        }

        keepUpObservation = item.observe(\.isPlaybackLikelyToKeepUp, options: [.new]) { [weak self] item, _ in
            let keepUp = item.isPlaybackLikelyToKeepUp
            Task { @MainActor [weak self] in
                guard let self else { return }
                if keepUp { self.isBuffering = false }
            }
        }
    }

    private func invalidateItemObservations() {
        itemStatusObservation?.invalidate()
        bufferEmptyObservation?.invalidate()
        keepUpObservation?.invalidate()
        itemStatusObservation = nil
        bufferEmptyObservation = nil
        keepUpObservation = nil
    }

    private func observeTime() {
        timeObserver = player.addPeriodicTimeObserver(
            forInterval: CMTime(seconds: 0.2, preferredTimescale: 600),
            queue: .main
        ) { [weak self] time in
            let seconds = time.seconds
            Task { @MainActor [weak self] in
                guard let self else { return }
                if seconds.isFinite, seconds >= 0 { self.currentTime = seconds }
                if self.player.timeControlStatus == .playing { self.isBuffering = false }
                if self.duration <= 0,
                   let itemDuration = self.player.currentItem?.duration.seconds,
                   itemDuration.isFinite, itemDuration > 0 {
                    self.duration = itemDuration
                }
                self.updateNowPlayingElapsed()
            }
        }
    }

    private func observeItemEnd() {
        endObserver = NotificationCenter.default.addObserver(
            forName: .AVPlayerItemDidPlayToEndTime,
            object: nil,
            queue: .main
        ) { [weak self] _ in
            Task { @MainActor [weak self] in
                self?.isPlaying = false
                self?.isBuffering = false
                self?.onAdvance?(1)
            }
        }
    }

    /// Phone calls and other audio apps interrupt the session; pause for the
    /// interruption and resume only when iOS says it is appropriate.
    private func observeInterruptions() {
        interruptionObserver = NotificationCenter.default.addObserver(
            forName: AVAudioSession.interruptionNotification,
            object: AVAudioSession.sharedInstance(),
            queue: .main
        ) { [weak self] notification in
            guard let raw = notification.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt,
                  let type = AVAudioSession.InterruptionType(rawValue: raw) else { return }
            let rawOptions = notification.userInfo?[AVAudioSessionInterruptionOptionKey] as? UInt ?? 0
            Task { @MainActor [weak self] in
                guard let self else { return }
                switch type {
                case .began:
                    if self.isPlaying { self.pause() }
                case .ended:
                    let options = AVAudioSession.InterruptionOptions(rawValue: rawOptions)
                    guard options.contains(.shouldResume) else { return }
                    try? AVAudioSession.sharedInstance().setActive(true)
                    self.resume()
                @unknown default:
                    break
                }
            }
        }
    }

    // MARK: Now Playing

    private func updateNowPlayingElapsed() {
        guard var info = MPNowPlayingInfoCenter.default().nowPlayingInfo else { return }
        info[MPNowPlayingInfoPropertyElapsedPlaybackTime] = currentTime
        info[MPNowPlayingInfoPropertyPlaybackRate] = isPlaying ? 1.0 : 0.0
        if duration > 0 { info[MPMediaItemPropertyPlaybackDuration] = duration }
        MPNowPlayingInfoCenter.default().nowPlayingInfo = info
    }

    private func updateNowPlaying() {
        guard let track = currentTrack else { return }
        var info: [String: Any] = [
            MPMediaItemPropertyTitle: track.displayTitle,
            MPMediaItemPropertyArtist: track.artistLine,
            MPMediaItemPropertyAlbumTitle: track.albums.first?.title ?? "",
            MPNowPlayingInfoPropertyElapsedPlaybackTime: currentTime,
            MPNowPlayingInfoPropertyPlaybackRate: isPlaying ? 1.0 : 0.0,
        ]
        if duration > 0 { info[MPMediaItemPropertyPlaybackDuration] = duration }
        MPNowPlayingInfoCenter.default().nowPlayingInfo = info
        MPNowPlayingInfoCenter.default().playbackState = isPlaying ? .playing : .paused
    }

    private func loadArtwork(for track: Track) {
        artworkTask?.cancel()
        artworkTrackId = track.fullId
        guard let url = track.coverURL else { return }
        artworkTask = Task { [weak self] in
            guard let self else { return }
            guard let (data, _) = try? await URLSession.shared.data(from: url),
                  let image = UIImage(data: data),
                  self.artworkTrackId == track.fullId else { return }
            guard var info = MPNowPlayingInfoCenter.default().nowPlayingInfo else { return }
            info[MPMediaItemPropertyArtwork] = MPMediaItemArtwork(boundsSize: image.size) { _ in image }
            MPNowPlayingInfoCenter.default().nowPlayingInfo = info
            self.artworkTask = nil
        }
    }
}
