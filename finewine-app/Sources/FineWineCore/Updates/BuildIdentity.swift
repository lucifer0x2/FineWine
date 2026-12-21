import Foundation

public struct BuildIdentity: Equatable, Sendable {
    /// "0.1.0"
    public var version: String
    /// The commit it was built from, empty when not recorded (a build made by hand long ago).
    public var commit: String
    /// When it was built.
    public var builtAt: Date
    /// "release", "beta", "nightly", or "dev" for a build made on someone's own Mac.
    public var channel: String

    public init(version: String, commit: String, builtAt: Date, channel: String) {
        self.version = version
        self.commit = commit
        self.builtAt = builtAt
        self.channel = channel
    }

    public static func of(bundle: Bundle = .main) -> BuildIdentity {
        let info = bundle.infoDictionary ?? [:]
        let version = info["CFBundleShortVersionString"] as? String ?? "0"
        let commit = (info["FineWineCommit"] as? String ?? "").lowercased()
        let channel = info["FineWineChannel"] as? String ?? "dev"
        var builtAt: Date?
        if let text = info["FineWineBuildDate"] as? String { builtAt = ISO8601DateFormatter().date(from: text) }
        if builtAt == nil, let executable = bundle.executableURL {
            builtAt = (try? executable.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate
        }
        return BuildIdentity(version: version, commit: commit, builtAt: builtAt ?? .distantPast, channel: channel)
    }

    /// "0.1.0 (453b18c3, beta)"
    public var summary: String {
        var parts: [String] = []
        if !commit.isEmpty { parts.append(String(commit.prefix(8))) }
        if !channel.isEmpty { parts.append(channel) }
        return parts.isEmpty ? version : "\(version) (\(parts.joined(separator: ", ")))"
    }
}
