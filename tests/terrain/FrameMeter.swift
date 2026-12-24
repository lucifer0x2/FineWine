import Foundation

// Each input is a drawable's presentation timestamp in host seconds.
// A skipped drawable has time zero. Never substitute CPU or GPU completion.
struct FrameMeter {
    private(set) var times = [Double]()

    mutating func record(_ time: Double) {
        guard time.isFinite, time > (times.last ?? 0) else { return }
        times.append(time)
        // Keep one interval crossing the start of the rolling second.
        while times.count > 2 && times[1] <= time-1 { times.removeFirst() }
    }

    var fps: Double? {
        guard times.count >= 2, let start = times.first, let end = times.last else { return nil }
        return Double(times.count-1)/(end-start)
    }

    static func verify() throws {
        var meter = FrameMeter()
        meter.record(0)
        meter.record(1)
        meter.record(1)
        try check(meter.fps == nil, "Invalid or duplicate presentation counted")
        for i in 1...60 { meter.record(1+Double(i)/60) }
        try check(abs((meter.fps ?? 0)-60) < 0.001, "Expected 60 FPS")
        for i in 1...30 { meter.record(2+Double(i)/30) }
        try check(abs((meter.fps ?? 0)-30) < 0.001, "Expected 30 FPS")
    }
}
