import XCTest
@testable import FineWineCore

/// A switch between two runtimes already present on this Mac.
final class RuntimeReleasesTests: XCTestCase {
    private func manifest(_ id: String, built: String? = nil) -> RuntimeManifest {
        RuntimeManifest(id: id, name: id, version: "1", wineVersion: "12.0", built: built)
    }

    func testAPrefixOnAnOlderRuntimeIsOfferedTheBuiltInOne() {
        let sandbox = Sandbox()
        func runtime(_ id: String, built: String?, _ kind: WineRuntime.Kind) -> WineRuntime {
            let root = sandbox.makeRuntime(manifest: manifest(id, built: built))
            return WineRuntime(manifest: manifest(id, built: built), root: root, kind: kind)
        }
        let builtIn = runtime("finewine-12.0-rc1-3.4.0", built: "2026-12-07T10:00:00Z", .bundled)
        let older = runtime("finewine-11.21-3.3.0", built: "2026-11-30T10:00:00Z", .managed)
        let newer = runtime("finewine-12.0-support-3.4.x-1", built: "2026-12-20T10:00:00Z", .managed)
        let other = runtime("crossover-wine", built: "2020-01-01T00:00:00Z", .managed)
        let runtimes = [builtIn, older, newer, other]
        func metadata(_ id: String?, neverAsk: Bool = false) -> PrefixMetadata {
            var m = PrefixMetadata(name: "Game", runtimeID: id)
            m.neverAskToUpgradeRuntime = neverAsk
            return m
        }

        XCTAssertEqual(RuntimeUpgrade.offer(for: metadata(older.id), among: runtimes)?.id, builtIn.id)
        XCTAssertNil(RuntimeUpgrade.offer(for: metadata(older.id, neverAsk: true), among: runtimes), "don't ask again")
        XCTAssertNil(RuntimeUpgrade.offer(for: metadata(builtIn.id), among: runtimes), "already on it")
        XCTAssertNil(RuntimeUpgrade.offer(for: metadata(newer.id), among: runtimes), "a newer runtime than the app's")
        XCTAssertNil(RuntimeUpgrade.offer(for: metadata(other.id), among: runtimes), "not a FineWine runtime")
        XCTAssertNil(RuntimeUpgrade.offer(for: metadata("finewine-gone-1"), among: runtimes), "gone: it runs on the built-in one already")
        XCTAssertNil(RuntimeUpgrade.offer(for: metadata(nil), among: runtimes))
        XCTAssertNil(RuntimeUpgrade.offer(for: metadata(older.id), among: [older]), "no built-in runtime")

        // A runtime from before "built" was written is dated by its runtime.json.
        let undated = runtime("finewine-11.21-1", built: nil, .managed)
        let file = undated.folder.appendingPathComponent(RuntimeStore.manifestName)
        try! FileManager.default.setAttributes([.modificationDate: Date(timeIntervalSince1970: 1_700_000_000)], ofItemAtPath: file.path)
        XCTAssertEqual(RuntimeUpgrade.offer(for: metadata(undated.id), among: [builtIn, undated])?.id, builtIn.id)
    }

    func testDontAskAgainIsKeptWithThePrefix() throws {
        var m = PrefixMetadata(name: "Game", runtimeID: "finewine-11.21-1")
        XCTAssertFalse(m.neverAskToUpgradeRuntime)
        m.neverAskToUpgradeRuntime = true
        let encoder = JSONEncoder()
        encoder.dateEncodingStrategy = .iso8601
        let decoder = JSONDecoder()
        decoder.dateDecodingStrategy = .iso8601
        let back = try decoder.decode(PrefixMetadata.self, from: encoder.encode(m))
        XCTAssertTrue(back.neverAskToUpgradeRuntime)

        // A file written before the setting existed asks.
        var json = try JSONSerialization.jsonObject(with: encoder.encode(m)) as! [String: Any]
        json.removeValue(forKey: "neverAskToUpgradeRuntime")
        let older = try decoder.decode(PrefixMetadata.self, from: JSONSerialization.data(withJSONObject: json))
        XCTAssertFalse(older.neverAskToUpgradeRuntime)
    }

    func testBuiltIsReadFromRuntimeJSON() throws {
        let json = #"{"id":"finewine-12.0-rc1-3.4.0","name":"FineWine 12.0-rc1 (3.4.0)","version":"3.4.0","wineVersion":"12.0-rc1","built":"2026-12-07T18:00:00Z"}"#
        let m = try JSONDecoder().decode(RuntimeManifest.self, from: Data(json.utf8))
        XCTAssertEqual(m.builtDate, ISO8601DateFormatter().date(from: "2026-12-07T18:00:00Z"))
        let bad = try JSONDecoder().decode(RuntimeManifest.self, from: Data(#"{"id":"x","built":5}"#.utf8))
        XCTAssertNil(bad.built, "a damaged value does not make the runtime unreadable")
    }
}
