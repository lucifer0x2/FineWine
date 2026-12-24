import MetalKit

setbuf(stdout, nil)
do {
    let args = Array(CommandLine.arguments.dropFirst())
    let action = args.first ?? "view"
    let selected = args.count == 2 ? Int(args[1]) : nil
    if action == "guest-png" {
        let raw = URL(fileURLWithPath: "guest.rgba")
        try png(Data(contentsOf: raw), raw.deletingPathExtension().appendingPathExtension("png"), rgba: true)
        exit(0)
    }
    let mesh = Mesh()
    try mesh.verify()
    try FrameMeter.verify()
    if action == "guest-data" { try writeGuest(mesh); exit(0) }
    if action == "game-pack" { try writeGamePack(mesh); exit(0) }
    if action == "compare" { try compare([.bilinear,.spatial,.temporal,.cinematic]); exit(0) }
    if action == "cpu" { exit(0) }
    guard let device = MTLCreateSystemDefaultDevice() else { throw Failure("Metal unavailable") }
    print(device.name)
    switch action {
    case "bench-paused": try Renderer(device, mesh, .native).benchmarkPaused()
    case "pair":
        try Renderer(device, mesh, .cinematic).checkInteraction(save: true)
        let page = try Data(contentsOf: URL(fileURLWithPath: "tests/terrain/Compare.html"))
        try page.write(to: root.appendingPathComponent("Compare.html"))
    case "breeze": try writeBreeze(Renderer(device, mesh, .cinematic))
    case "view", "smoke", "drag":
        let app = NSApplication.shared
        app.setActivationPolicy(.regular)
        try MainActor.assumeIsolated { try Viewer(device, mesh, smoke: action == "smoke", dragTest: action == "drag").run() }
    case "test", "export", "bench", "bench-super", "frame":
        if action == "frame" {
            guard let selected, (0..<Scene.count).contains(selected) else { throw Failure("Expected frame 0...239") }
        } else { try check(args.count == 1, "Unexpected arguments") }
        var exported = [Mode]()
        for mode in Mode.allCases {
            do {
                try autoreleasepool {
                    let r = try Renderer(device, mesh, mode)
                    print(mode.label)
                    if action == "bench-super" { try r.benchmark(graphics: .super) }
                    else if action == "bench" {
                        if mode == .native { try r.benchmark(graphics: .off) }
                        try r.benchmark()
                    }
                    else if let selected { try r.save(selected, r.seek(selected), buffers: mode == .native) }
                    else { try r.test(export: action == "export") }
                }
                if mode != .native { exported.append(mode) }
            } catch is Unavailable { print("UNAVAILABLE: \(mode.label)") }
        }
        if action == "export" { try compare(exported) }
    default: throw Failure("Expected view, smoke, drag, cpu, test, export, frame N, pair, bench, bench-super, bench-paused, breeze, guest-data or game-pack")
    }
} catch {
    fputs("Terrain: \(error)\n", stderr)
    exit(1)
}
