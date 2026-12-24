import MetalKit

@MainActor
private final class TerrainView: MTKView {
    var drag: ((V2, Bool) -> Void)?
    var zoom: ((Float) -> Void)?
    var reset: (() -> Void)?
    private var anchor: NSPoint?

    override func resetCursorRects() { addCursorRect(bounds, cursor: .openHand) }

    override func mouseDown(with event: NSEvent) {
        if event.clickCount == 2 { reset?() }
        anchor = event.locationInWindow
        NSCursor.closedHand.set()
    }

    override func mouseDragged(with event: NSEvent) {
        let point = event.locationInWindow
        guard let anchor, bounds.height > 0 else { return }
        let delta = V2(Float(point.x-anchor.x),Float(point.y-anchor.y))/Float(bounds.height)
        drag?(delta, event.type == .rightMouseDragged || event.modifierFlags.contains(.shift))
        self.anchor = point
    }

    override func mouseUp(with event: NSEvent) {
        anchor = nil
        NSCursor.openHand.set()
    }

    override func rightMouseDown(with event: NSEvent) { mouseDown(with: event) }
    override func rightMouseDragged(with event: NSEvent) { mouseDragged(with: event) }
    override func rightMouseUp(with event: NSEvent) { mouseUp(with: event) }
    override func magnify(with event: NSEvent) { zoom?(Float(event.magnification)) }
    override func scrollWheel(with event: NSEvent) {
        zoom?(Float(event.scrollingDeltaY)*(event.hasPreciseScrollingDeltas ? 0.003 : 0.055))
    }
}

@MainActor
final class Viewer: NSObject, NSWindowDelegate, MTKViewDelegate {
    private let mesh: Mesh
    private let device: MTLDevice
    private let window: NSWindow
    private let view: TerrainView
    private let enhancement = NSSegmentedControl(labels: Graphics.allCases.map(\.label),
                                                trackingMode: .selectOne, target: nil, action: nil)
    private var graphics = Graphics.on
    private let playback = NSButton()
    private let bar = NSStackView()
    private let slots = DispatchSemaphore(value: 2)
    private var renderer: Renderer?
    private var frame = 0
    private var orbit = Orbit()
    private var rotating = false
    private var paused = false
    private var holdFrame = true
    private var dirty = true
    private let smoke: Bool
    private let dragTest: Bool
    private let fpsLabel = NSTextField(labelWithString: "— FPS")
    private var meter = FrameMeter()
    private var generation = 0
    private var lastUpdate: Double = 0
    private let trials: [(Mode, Graphics)] = [
        (.native,.on), (.native,.super), (.temporal,.super), (.cinematic,.on), (.cinematic,.super)
    ]
    private var trial = 0
    private var started = 0.0
    private var dragTimes = [Double: Float]()
    private var dragEvents = 0
    private var startDisplay = 0.0
    private var finished = false
    private var submitted = 0

    init(_ device: MTLDevice, _ mesh: Mesh, smoke: Bool, dragTest: Bool) throws {
        self.mesh = mesh
        self.device = device
        self.smoke = smoke
        self.dragTest = dragTest
        renderer = try Renderer(device, mesh, .native)
        let rect = NSRect(x: 0, y: 0, width: 1088, height: 612)
        window = NSWindow(contentRect: rect, styleMask: [.titled,.closable,.resizable],
                          backing: .buffered, defer: false)
        view = TerrainView(frame: rect, device: device)
        super.init()
        window.isReleasedWhenClosed = false
        window.contentAspectRatio = rect.size
        window.contentMinSize = NSSize(width: 736,height: 414)
        window.contentView = view
        window.delegate = self
        view.autoResizeDrawable = false
        view.drawableSize = CGSize(width: 1920, height: 1080)
        view.colorPixelFormat = .bgra8Unorm_srgb
        view.framebufferOnly = true
        view.preferredFramesPerSecond = 60
        view.drag = { [weak self] delta, pan in
            self?.rotating = false
            self?.orbit.drag(delta, pan: pan)
            self?.dirty = true
        }
        view.zoom = { [weak self] amount in
            self?.orbit.zoom(amount)
            self?.dirty = true
        }
        view.reset = { [weak self] in self?.resetCamera() }
        installControls()
        fpsLabel.font = .monospacedDigitSystemFont(ofSize: 13, weight: .semibold)
        fpsLabel.alignment = .center
        fpsLabel.textColor = .white
        fpsLabel.toolTip = "Presented frames per second and average display interval over the last second"
        let hud = NSStackView(views: [fpsLabel])
        hud.edgeInsets = NSEdgeInsets(top: 7, left: 12, bottom: 7, right: 12)
        hud.wantsLayer = true
        hud.layer?.backgroundColor = NSColor(white: 0.04, alpha: 0.82).cgColor
        hud.layer?.cornerRadius = 11
        hud.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(hud)
        NSLayoutConstraint.activate([
            hud.trailingAnchor.constraint(equalTo: view.trailingAnchor, constant: -14),
            hud.bottomAnchor.constraint(equalTo: view.bottomAnchor, constant: -14),
            fpsLabel.widthAnchor.constraint(equalToConstant: 154)
        ])
        view.delegate = self
    }

    private func installControls() {
        let label = NSTextField(labelWithString: "Graphics")
        label.font = .systemFont(ofSize: 13,weight: .semibold)
        enhancement.selectedSegment = graphics.rawValue
        enhancement.segmentStyle = .rounded
        enhancement.target = self
        enhancement.action = #selector(changeLighting)
        enhancement.setAccessibilityLabel("Graphics Enhancement")
        enhancement.toolTip = "G toggles OFF and ON. S compares ON and SUPER."
        changeLighting()
        playback.title = "Pause"
        playback.bezelStyle = .rounded
        playback.target = self
        playback.action = #selector(togglePause)
        playback.widthAnchor.constraint(equalToConstant: 82).isActive = true
        playback.toolTip = "Freeze wind and camera for comparison (Space)"
        let reset = NSButton(title: "Reset view", target: self, action: #selector(resetCamera))
        reset.toolTip = "Return to the starting angle (R)"
        let hint = NSTextField(labelWithString: "Drag rotate   ·   ⇧ Drag pan   ·   Scroll zoom")
        hint.font = .systemFont(ofSize: 12)
        hint.textColor = .secondaryLabelColor
        for control in [label,enhancement,hint,playback,reset] as [NSView] {
            bar.addArrangedSubview(control)
        }
        bar.orientation = .horizontal
        bar.spacing = 10
        bar.alignment = .centerY
        bar.edgeInsets = NSEdgeInsets(top: 9,left: 16,bottom: 9,right: 12)
        bar.wantsLayer = true
        bar.appearance = NSAppearance(named: .darkAqua)
        bar.layer?.backgroundColor = NSColor(white: 0.065,alpha: 0.87).cgColor
        bar.layer?.cornerRadius = 16
        bar.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(bar)
        NSLayoutConstraint.activate([
            bar.centerXAnchor.constraint(equalTo: view.centerXAnchor),
            bar.topAnchor.constraint(equalTo: view.topAnchor,constant: 14),
            bar.widthAnchor.constraint(lessThanOrEqualTo: view.widthAnchor,constant: -20)
        ])
    }

    @objc private func changeLighting() {
        guard let selection = Graphics(rawValue: enhancement.selectedSegment) else { return }
        resetMeter()
        graphics = selection
        holdFrame = true
        dirty = true
    }

    private func choose(_ level: Graphics) {
        enhancement.selectedSegment = level.rawValue
        enhancement.sendAction(enhancement.action, to: enhancement.target)
    }

    @objc private func resetCamera() {
        rotating = false
        orbit = Orbit()
        renderer?.invalidate()
        dirty = true
    }

    @objc private func togglePause() {
        paused.toggle()
        resetMeter()
        playback.title = paused ? "Resume" : "Pause"
    }

    func run() {
        let handler = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] event in
            guard let self, event.window == window else { return event }
            if event.isARepeat { return nil }
            switch event.charactersIgnoringModifiers?.lowercased() {
            case "q", "\u{1b}": window.close()
            case "w" where !smoke: rotating.toggle()
            case "g" where !smoke: choose(graphics == .off ? .on : .off)
            case "s" where !smoke: choose(graphics == .super ? .on : .super)
            case "r" where !smoke: resetCamera()
            case " " where !smoke: togglePause()
            case "1","2","3","4","5":
                if !smoke { select(Mode.allCases[Int(event.charactersIgnoringModifiers!)!-1]) }
            default: return event
            }
            return nil
        }
        defer { if let handler { NSEvent.removeMonitor(handler) } }
        window.center()
        window.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps: true)
        if smoke || dragTest {
            Timer.scheduledTimer(withTimeInterval: dragTest ? 45 : 20, repeats: false) { _ in
                fputs("Viewer test timed out\n", stderr)
                exit(1)
            }
        }
        if dragTest { beginDrag() }
        NSApp.run()
    }

    func windowWillClose(_ notification: Notification) { NSApp.terminate(nil) }

    private func select(_ mode: Mode) {
        resetMeter()
        do {
            renderer = try Renderer(device, mesh, mode)
            dirty = true
        } catch is Unavailable {
            if smoke || dragTest { fail(Unavailable(mode: mode)) }
            renderer = nil
            window.title = "Unavailable • \(mode.label) • choose 1–5"
            print(window.title)
        } catch { fail(error) }
    }

    private func fail(_ error: Error) -> Never {
        fputs("Display failed: \(error)\n", stderr)
        exit(1)
    }

    func windowDidResize(_ notification: Notification) {
        renderer?.invalidate()
        dirty = true
    }

    func mtkView(_ view: MTKView, drawableSizeWillChange size: CGSize) {
        renderer?.invalidate()
        dirty = true
    }

    func draw(in view: MTKView) {
        guard let renderer, !paused || dirty, slots.wait(timeout: .now()) == .success else { return }
        guard let drawable = view.currentDrawable else { slots.signal(); return }
        do {
            // Keep the last presented instant on edits, including live A/B switches.
            if !paused && !holdFrame {
                frame = (frame + 1) % Scene.count
                if rotating { orbit.yaw += 0.009 }
            }
            let epoch = generation, angle = orbit.yaw
            drawable.addPresentedHandler { [weak self] shown in
                let timestamp = shown.presentedTime
                DispatchQueue.main.async { self?.recordPresentation(timestamp, epoch: epoch, angle: angle) }
            }
            renderer.present(frame, orbit: orbit, graphics: graphics, drawable: drawable, slots: slots)
            let title = "Terrain   •   \(renderer.mode.label)   |   1–5 Mode   W Orbit   G On/Off   S Super   Space Pause   Q Quit"
            if window.title != title { window.title = title }
            holdFrame = false
            dirty = false
            submitted += 1
            if smoke { try exerciseControls(renderer.mode) }
        } catch { fail(error) }
    }

    private func exerciseControls(_ mode: Mode) throws {
        switch submitted % 30 {
        case 5:
            try check(bar.visibleRect == bar.bounds && bar.arrangedSubviews.count == 5 &&
                      bar.arrangedSubviews.allSatisfy { !$0.visibleRect.isEmpty }, "Clipped controls")
            try check(view.hitTest(enhancement.convert(NSPoint(x: 8,y: 8),to: view.superview)) is NSSegmentedControl,
                      "Switch is not clickable")
            playback.performClick(nil)
            choose(.off)
            try check(paused && graphics == .off && fpsLabel.stringValue == "Paused", "Pause or switch failed")
        case 6:
            for pan in [false,true] {
                for type in [NSEvent.EventType.leftMouseDown,.leftMouseDragged,.leftMouseUp] {
                    let point = type == .leftMouseDown ? NSPoint(x: 400,y: 240) : NSPoint(x: 505,y: 303)
                    guard let event = NSEvent.mouseEvent(with: type,location: point,
                        modifierFlags: pan ? .shift : [],timestamp: 0,windowNumber: window.windowNumber,
                        context: nil,eventNumber: 1,clickCount: 1,pressure: 1) else { throw Failure("Missing drag event") }
                    window.sendEvent(event)
                }
            }
            view.zoom?(0.4)
            try check(orbit.yaw != Orbit().yaw && orbit.target != Orbit().target &&
                      orbit.distance < Orbit().distance, "Camera controls failed")
        case 7:
            choose(.super)
            try check(graphics == .super && holdFrame, "Super selection failed")
        case 8:
            choose(.on)
            try check(graphics == .on && holdFrame, "ON selection failed")
        case 9:
            view.reset?()
            playback.performClick(nil)
            try check(!paused && orbit.target == Orbit().target, "Reset or resume failed")
        case 0:
            try check(lastUpdate > 0 && fpsLabel.stringValue.contains("FPS") &&
                      !fpsLabel.visibleRect.isEmpty, "Missing FPS overlay")
            print("Displayed \(mode.label), controls and FPS OK")
            if submitted == 30*Mode.allCases.count { view.isPaused = true; window.close(); return }
            select(Mode.allCases[submitted/30])
        default: break
        }
    }
}

extension Viewer {
    private func resetMeter() {
        generation += 1
        meter = FrameMeter()
        lastUpdate = 0
        fpsLabel.stringValue = paused ? "Paused" : "— FPS"
    }

    private func recordPresentation(_ time: Double, epoch: Int, angle: Float) {
        guard epoch == generation, time > 0 else { return }
        if dragTest {
            if started == 0 {
                started = CACurrentMediaTime()
                startDisplay = time
                sendMouse(.leftMouseDown,0)
            }
            if time >= startDisplay+1 && time < startDisplay+4 { dragTimes[time] = angle }
            if time >= startDisplay+4 { finished = true }
        }
        guard !paused else { return }
        meter.record(time)
        guard time-lastUpdate >= 0.25, let rate = meter.fps, meter.times.count >= 2 else { return }
        fpsLabel.stringValue = String(format: "%.1f FPS   ·   %.1f ms", rate, 1000/rate)
        lastUpdate = time
    }

    // Dispatch local AppKit events only to this window. Drive the motion by host
    // time, independently of the number of frames the renderer can deliver.
    private func sendMouse(_ type: NSEvent.EventType, _ t: Double) {
        let point = NSPoint(x: 500+180*sin(t*2.4),y: 240+48*(1-cos(t*2.4)))
        guard let event = NSEvent.mouseEvent(with: type,location: point,modifierFlags: [],
            timestamp: CACurrentMediaTime(),windowNumber: window.windowNumber,context: nil,
            eventNumber: 1,clickCount: 1,pressure: 1) else { fail(Failure("Mouse event failed")) }
        switch type {
        case .leftMouseDown: view.mouseDown(with: event)
        case .leftMouseDragged: view.mouseDragged(with: event)
        default: view.mouseUp(with: event)
        }
    }

    private func beginDrag() {
        let (mode,level) = trials[trial]
        if renderer?.mode != mode { select(mode) }
        choose(level)
        resetCamera()
        dragTimes.removeAll()
        dragEvents = 0
        started = 0
        finished = false
        let timer = Timer(timeInterval: 1.0/120, target: self, selector: #selector(stepDrag(_:)),
                          userInfo: nil, repeats: true)
        RunLoop.main.add(timer,forMode: .common)
    }

    @objc private func stepDrag(_ timer: Timer) {
        guard started > 0 else { return }
        let t = CACurrentMediaTime()-started
        if !finished {
            sendMouse(.leftMouseDragged,t)
            if t >= 1 && t < 4 { dragEvents += 1 }
            return
        }
        timer.invalidate()
        sendMouse(.leftMouseUp,t)
        let times = dragTimes.keys.sorted()
        guard times.count > 3, orbit.yaw != Orbit().yaw, lastUpdate > 0,
              let first = times.first, let last = times.last, last-first > 2.8 else {
            print("samples",times.count,"yaw",orbit.yaw, "last",lastUpdate,"events",dragEvents)
            fail(Failure("Missing drag, FPS label or presentation timestamps"))
        }
        let intervals = zip(times.dropFirst(),times).map { ($0-$1)*1000 }.sorted()
        let fps = Double(intervals.count)/(last-first)
        let poses = 1+zip(times.dropFirst(),times).filter { dragTimes[$0] != dragTimes[$1] }.count
        let p99 = intervals[Int(ceil(Double(intervals.count)*0.99))-1]
        let (mode,level) = trials[trial]
        print("Drag \(mode.rawValue) \(level.label) n=\(times.count) events=\(dragEvents) poses=\(poses) " +
              String(format: "%.2f FPS p99 %.2f ms gaps>25ms %d",fps,p99,intervals.filter { $0>25 }.count))
        trial += 1
        if trial < trials.count { beginDrag() }
        else { view.isPaused = true; window.close() }
    }
}
