import Foundation

public extension WineRuntime {
    /// A runtime FineWine built (its id starts with "finewine-"), not another Wine.
    var isFineWineBuild: Bool { id.hasPrefix("finewine-") }

    /// When the runtime was built: `built` in runtime.json, or else when its runtime.json was
    /// written (older runtimes have no `built`; unpacking and keeping keep the file's date).
    var buildDate: Date? {
        if let date = manifest.builtDate { return date }
        let file = folder.appendingPathComponent(RuntimeStore.manifestName)
        return (try? file.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate
    }
}

public enum RuntimeUpgrade {
    /// The runtime to offer a prefix at a program's start: the built-in one, when the prefix
    /// uses an older FineWine runtime and has not asked never to be asked. A prefix whose runtime
    /// is gone already runs on the built-in one; a prefix on another Wine, or on a newer
    /// runtime than the app's, is left alone.
    public static func offer(for prefix: PrefixMetadata, among runtimes: [WineRuntime]) -> WineRuntime? {
        guard !prefix.neverAskToUpgradeRuntime,
              let builtIn = runtimes.first(where: { $0.kind == .bundled }), builtIn.isUsable,
              let id = prefix.runtimeID, id != builtIn.id,
              let current = runtimes.first(where: { $0.id == id }),
              current.isFineWineBuild, builtIn.isFineWineBuild,
              let currentDate = current.buildDate, let builtInDate = builtIn.buildDate,
              currentDate < builtInDate
        else { return nil }
        return builtIn
    }
}
