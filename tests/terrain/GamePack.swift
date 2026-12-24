import Foundation
import simd

// Mesh pack for tests/idvbench. Two levels share one format: "full" keeps every
// triangle of the clod, "game" thins it to a budget that suits one map prop.
// Layout: magic, level count, then per level the vertex, index and chunk counts,
// 48-byte vertices, 32-bit indices and (first, count) index ranges.
private let gridX = 600, gridZ = 448, gridBase = 4

private func components(_ mesh: Mesh, from first: Int) -> [[UInt32]] {
    var parent = Array(0..<mesh.vertices.count)
    func root(_ i: Int) -> Int {
        var i = i
        while parent[i] != i {
            parent[i] = parent[parent[i]]
            i = parent[i]
        }
        return i
    }
    for t in stride(from: first, to: mesh.indices.count, by: 3) {
        let a = root(Int(mesh.indices[t]))
        for k in 1...2 { parent[root(Int(mesh.indices[t+k]))] = a }
    }
    var slot = [Int: Int](), result = [[UInt32]]()
    for t in stride(from: first, to: mesh.indices.count, by: 3) {
        let r = root(Int(mesh.indices[t]))
        if slot[r] == nil {
            slot[r] = result.count
            result.append([])
        }
        result[slot[r]!] += mesh.indices[t..<t+3]
    }
    return result
}

private func soil(step: Int) -> [UInt32] {
    var out = [UInt32]()
    func at(_ i: Int, _ j: Int) -> UInt32 { UInt32(gridBase + i*(gridZ+1) + j) }
    for i in stride(from: step, through: gridX, by: step) {
        for j in stride(from: step, through: gridZ, by: step) {
            let a = at(i-step,j-step), b = at(i-step,j), c = at(i,j-step), d = at(i,j)
            out += [a, b, c, c, b, d]
        }
    }
    return out
}

// Keep one in N loose pieces per material. Small debris reads as texture at game
// distance, so it goes first. Stones and flowers carry the silhouette.
private func divisor(_ material: Float) -> Int {
    switch material {
    case ..<2: return 20
    case ..<3: return 3
    case ..<4: return 2
    case ..<5: return 7
    case ..<6: return 5
    case ..<9: return 2
    case ..<10: return 6
    default: return 3
    }
}

private func level(_ mesh: Mesh, game: Bool) -> Data {
    let gridEnd = 6 + gridX*gridZ*6
    var groups = [[UInt32]](repeating: [], count: 9)
    groups[0] = soil(step: game ? 5 : 1)
    var seen = [Int: Int]()
    for piece in components(mesh, from: gridEnd) {
        let v = mesh.vertices[Int(piece[0])]
        let kind = Int(v.point.w)
        seen[kind, default: 0] += 1
        if game && seen[kind]! % divisor(v.point.w) != 0 { continue }
        // Quadrants give the culling and draw granularity of a real prop.
        let quadrant = (v.point.x < 0 ? 0 : 1) + (v.point.z < 0 ? 0 : 2)
        groups[1 + quadrant + (kind < 4 ? 0 : 4)] += piece
    }
    var remap = [UInt32: UInt32](), vertices = [Vertex](), indices = [UInt32](), chunks = [UInt32]()
    for group in groups where !group.isEmpty {
        chunks += [UInt32(indices.count), UInt32(group.count)]
        for i in group {
            if remap[i] == nil {
                remap[i] = UInt32(vertices.count)
                vertices.append(mesh.vertices[Int(i)])
            }
            indices.append(remap[i]!)
        }
    }
    print("\(game ? "game" : "full"): \(indices.count/3) triangles, \(vertices.count) vertices, \(chunks.count/2) chunks")
    var data = Data()
    for values in [[UInt32(vertices.count), UInt32(indices.count), UInt32(chunks.count/2)]] {
        values.withUnsafeBytes { data.append(contentsOf: $0) }
    }
    vertices.withUnsafeBytes { data.append(contentsOf: $0) }
    indices.withUnsafeBytes { data.append(contentsOf: $0) }
    chunks.withUnsafeBytes { data.append(contentsOf: $0) }
    return data
}

func writeGamePack(_ mesh: Mesh) throws {
    try check(MemoryLayout<Vertex>.stride == 48, "Unexpected vertex layout")
    var data = Data("IDVB".utf8)
    withUnsafeBytes(of: UInt32(2)) { data.append(contentsOf: $0) }
    data.append(level(mesh, game: true))
    data.append(level(mesh, game: false))
    try data.write(to: root.appendingPathComponent("clod.pack"))
}
