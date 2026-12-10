import AppKit
import MediaPlayer

private let app = NSApplication.shared
let delegate = AppDelegate()
app.delegate = delegate
app.setActivationPolicy(.accessory)
app.run()

final class AppDelegate: NSObject, NSApplicationDelegate {
    private var islands: [IslandPanel] = []
    private var statusItem: NSStatusItem!
    private var settings = IslandSettings()
    private var media = MediaController()
    private var displayObserver: NSObjectProtocol?

    func applicationDidFinishLaunching(_ notification: Notification) {
        NSApp.setActivationPolicy(.accessory)
        media.onChange = { [weak self] in self?.updateAll() }
        media.start()

        let menu = NSMenu()
        menu.addItem(withTitle: "Open Settings…", action: #selector(openSettings), keyEquivalent: ",")
        menu.addItem(.separator())
        menu.addItem(withTitle: "Hide Island", action: #selector(toggleHidden), keyEquivalent: "h")
        menu.addItem(withTitle: "Quit Dynamic Island", action: #selector(quit), keyEquivalent: "q")
        statusItem = NSStatusBar.system.statusItem(withLength: NSStatusItem.squareLength)
        statusItem.button?.title = "◉"
        statusItem.menu = menu

        displayObserver = NotificationCenter.default.addObserver(
            forName: NSApplication.didChangeScreenParametersNotification, object: nil, queue: .main
        ) { [weak self] _ in self?.rebuild() }
        rebuild()
    }

    func applicationWillTerminate(_ notification: Notification) {
        if let observer = displayObserver { NotificationCenter.default.removeObserver(observer) }
        media.stop()
    }

    private func rebuild() {
        islands.forEach { $0.orderOut(nil) }
        islands = NSScreen.screens.enumerated().map { index, screen in
            let panel = IslandPanel(screen: screen, index: index, settings: settings, media: media)
            panel.onSettings = { [weak self] in self?.openSettings() }
            panel.onCommand = { [weak self] command in self?.media.send(command) }
            panel.orderFrontRegardless()
            return panel
        }
        updateAll()
    }

    private func updateAll() { islands.forEach { $0.update(media: media.snapshot) } }

    @objc private func openSettings() {
        let alert = NSAlert()
        alert.messageText = "Dynamic Island"
        alert.informativeText = "The island follows the top-center safe area on every display. Use the menu-bar item to hide or show it."
        alert.addButton(withTitle: "OK")
        alert.runModal()
    }

    @objc private func toggleHidden() {
        settings.hidden.toggle()
        islands.forEach { $0.setHidden(settings.hidden) }
    }

    @objc private func quit() { NSApp.terminate(nil) }
}

final class IslandSettings {
    private let defaults = UserDefaults.standard
    var hidden: Bool {
        get { defaults.bool(forKey: "island.hidden") }
        set { defaults.set(newValue, forKey: "island.hidden") }
    }
}

enum MediaCommand { case previous, rewind, playPause, forward, next }

struct MediaSnapshot {
    var title = "Nothing playing"
    var artist = ""
    var playing = false
    var elapsed: TimeInterval = 0
    var duration: TimeInterval = 0
}

final class MediaController {
    var onChange: (() -> Void)?
    private(set) var snapshot = MediaSnapshot()
    private var timer: Timer?

    func start() {
        let center = MPRemoteCommandCenter.shared()
        center.playCommand.addTarget { [weak self] _ in self?.send(.playPause); return .success }
        center.pauseCommand.addTarget { [weak self] _ in self?.send(.playPause); return .success }
        center.nextTrackCommand.addTarget { [weak self] _ in self?.send(.next); return .success }
        center.previousTrackCommand.addTarget { [weak self] _ in self?.send(.previous); return .success }
        center.skipForwardCommand.preferredIntervals = [10]
        center.skipForwardCommand.addTarget { [weak self] _ in self?.send(.forward); return .success }
        center.skipBackwardCommand.preferredIntervals = [10]
        center.skipBackwardCommand.addTarget { [weak self] _ in self?.send(.rewind); return .success }
        timer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in self?.refresh() }
        refresh()
    }

    func stop() { timer?.invalidate(); timer = nil }

    func send(_ command: MediaCommand) {
        switch command {
        case .playPause: snapshot.playing.toggle()
        case .forward: snapshot.elapsed = min(snapshot.duration, snapshot.elapsed + 10)
        case .rewind: snapshot.elapsed = max(0, snapshot.elapsed - 10)
        case .next, .previous: break
        }
        publish()
    }

    private func refresh() {
        guard let info = MPNowPlayingInfoCenter.default().nowPlayingInfo else { return }
        snapshot.title = info[MPMediaItemPropertyTitle] as? String ?? "Nothing playing"
        snapshot.artist = info[MPMediaItemPropertyArtist] as? String ?? ""
        snapshot.duration = info[MPMediaItemPropertyPlaybackDuration] as? TimeInterval ?? 0
        snapshot.elapsed = info[MPNowPlayingInfoPropertyElapsedPlaybackTime] as? TimeInterval ?? 0
        snapshot.playing = (info[MPNowPlayingInfoPropertyPlaybackRate] as? Double ?? 0) > 0
        publish()
    }

    private func publish() { onChange?() }
}

final class IslandPanel: NSPanel {
    private let content = IslandView()
    private let screenRef: NSScreen
    private let index: Int
    private let settings: IslandSettings
    private var expanded = false
    var onSettings: (() -> Void)?
    var onCommand: ((MediaCommand) -> Void)?

    init(screen: NSScreen, index: Int, settings: IslandSettings, media: MediaController) {
        self.screenRef = screen; self.index = index; self.settings = settings
        let frame = NSRect(x: 0, y: 0, width: 330, height: 44)
        super.init(contentRect: frame, styleMask: [.borderless], backing: .buffered, defer: false, screen: screen)
        isOpaque = false; backgroundColor = .clear; hasShadow = true
        level = .floating; collectionBehavior = [.canJoinAllSpaces, .fullScreenAuxiliary, .stationary]
        ignoresMouseEvents = false; contentView = content
        content.onCommand = { [weak self] command in self?.onCommand?(command) }
        content.onSettings = { [weak self] in self?.onSettings?() }
        content.onExpand = { [weak self] in self?.toggleExpanded() }
        setFrameOrigin(origin(for: screen.visibleFrame))
    }

    private func origin(for visible: NSRect) -> NSPoint {
        NSPoint(x: visible.midX - frame.width / 2, y: visible.maxY - frame.height - 10)
    }

    func update(media: MediaSnapshot) { content.update(media: media); setHidden(settings.hidden) }
    func setHidden(_ hidden: Bool) { hidden ? orderOut(nil) : orderFrontRegardless() }

    private func toggleExpanded() {
        expanded.toggle()
        content.expanded = expanded
        let height: CGFloat = expanded ? 140 : 44
        let newFrame = NSRect(x: frame.minX, y: screenRef.visibleFrame.maxY - height - 10,
                              width: expanded ? 360 : 330, height: height)
        animator().setFrame(newFrame, display: true)
    }
}

final class IslandView: NSView {
    var onCommand: ((MediaCommand) -> Void)?
    var onSettings: (() -> Void)?
    var onExpand: (() -> Void)?
    var expanded = false { didSet { needsLayout = true } }
    private var media = MediaSnapshot()
    private let background = NSVisualEffectView()
    private let title = NSTextField(labelWithString: "Nothing playing")
    private let artist = NSTextField(labelWithString: "")
    private let play = NSButton(title: "▶", target: nil, action: nil)
    private var extraButtons: [NSButton] = []

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        background.material = .hudWindow; background.state = .active; background.blendingMode = .behindWindow
        background.wantsLayer = true; background.layer?.cornerRadius = 22; background.layer?.masksToBounds = true
        addSubview(background); addSubview(title); addSubview(artist); addSubview(play)
        title.font = .systemFont(ofSize: 12, weight: .semibold); title.textColor = .white
        artist.font = .systemFont(ofSize: 10); artist.textColor = .secondaryLabelColor
        play.isBordered = false; play.font = .systemFont(ofSize: 16); play.target = self; play.action = #selector(toggle)
        let commands: [(String, MediaCommand)] = [("◀◀", .previous), ("−10", .rewind), ("+10", .forward), ("▶▶", .next)]
        for (label, command) in commands {
            let button = NSButton(title: label, target: self, action: #selector(extraAction(_:)))
            button.isBordered = false; button.font = .systemFont(ofSize: 11); button.tag = extraButtons.count
            button.identifier = NSUserInterfaceItemIdentifier(command.identifier)
            extraButtons.append(button); addSubview(button)
        }
        let click = NSClickGestureRecognizer(target: self, action: #selector(expand))
        addGestureRecognizer(click)
    }
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override func layout() {
        background.frame = bounds
        play.frame = NSRect(x: bounds.maxX - 40, y: expanded ? bounds.maxY - 43 : 8, width: 30, height: 28)
        title.frame = NSRect(x: 48, y: expanded ? bounds.maxY - 43 : 22, width: bounds.width - 95, height: 16)
        artist.frame = NSRect(x: 48, y: expanded ? bounds.maxY - 60 : 7, width: bounds.width - 95, height: 14)
        let y: CGFloat = 28
        for (i, button) in extraButtons.enumerated() {
            button.isHidden = !expanded
            button.frame = NSRect(x: 20 + CGFloat(i) * 78, y: y, width: 68, height: 25)
        }
    }

    func update(media: MediaSnapshot) { self.media = media; title.stringValue = media.title; artist.stringValue = media.artist; play.title = media.playing ? "Ⅱ" : "▶"; needsLayout = true }
    @objc private func toggle() { onCommand?(.playPause) }
    @objc private func expand() { onExpand?() }
    @objc private func extraAction(_ sender: NSButton) {
        let commands: [MediaCommand] = [.previous, .rewind, .forward, .next]
        onCommand?(commands[sender.tag])
    }
}

private extension MediaCommand {
    var identifier: String {
        switch self { case .previous: return "previous"; case .rewind: return "rewind"; case .playPause: return "playPause"; case .forward: return "forward"; case .next: return "next" }
    }
}
