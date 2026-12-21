import Foundation
import simd

typealias V2 = SIMD2<Float>
typealias V3 = SIMD3<Float>
typealias V4 = SIMD4<Float>
typealias Matrix = simd_float4x4

struct Failure: Error, CustomStringConvertible {
    let description: String
    init(_ message: String) { description = message }
}

func check(_ condition: Bool, _ message: String) throws {
    if !condition { throw Failure(message) }
}

struct Vertex: Equatable {
    var point: V4 // xyz, material (0 floor, 1 soil, 2...3 stone, 4...12 vegetation)
    var normal = V4.zero
    var flex = V4.zero // phase-weighted bend, zero at the roots
    var xyz: V3 { V3(point.x, point.y, point.z) }
}

struct Seed {
    var value: UInt32 = 0x5eed
    mutating func next() -> Float {
        value = value &* 1664525 &+ 1013904223
        return Float(value >> 8) / 16777216
    }
}

struct Mesh {
    var vertices = [Vertex]()
    var indices = [UInt32]()

    mutating func triangle(_ a: Int, _ b: Int, _ c: Int) {
        let p = vertices[a].xyz
        let n = V4(cross(vertices[b].xyz - p, vertices[c].xyz - p), 0)
        for i in [a, b, c] {
            vertices[i].normal += n
            indices.append(UInt32(i))
        }
    }

    init() {
        for x: Float in [-50, 50] {
            for z: Float in [-50, 50] {
                vertices.append(Vertex(point: V4(x, 0, z, 0)))
            }
        }
        triangle(0, 1, 2)
        triangle(2, 1, 3)

        var seed = Seed()
        let field = (0..<65536).map { _ in seed.next() - 0.5 }
        func mix(_ a: Float, _ b: Float, _ t: Float) -> Float { a + (b-a)*t }
        func noise(_ x: Float, _ z: Float) -> Float {
            let i = Int(floor(x)), j = Int(floor(z))
            func row(_ k: Int) -> Float {
                let base = (k & 255) * 256
                return mix(field[base + (i & 255)], field[base + ((i+1) & 255)], x - floor(x))
            }
            return mix(row(j), row(j+1), z - floor(z))
        }
        func height(_ x: Float, _ z: Float) -> Float {
            let r = length(V2(x / 1.49, z / 1.06)) + 0.32 * noise(x*3, z*3) + 0.115 * noise(x*12, z*12) + 0.035 * noise(x*40,z*40)
            let fold = x*14 + z*6 + 1.8*sin(z*5 + x*2)
            let ridges = 0.055 * sin(fold) + 0.018 * sin(2.5*fold)
            let grit = 0.19*noise(x*5, z*5) + 0.09*noise(x*19, z*19) + 0.051*noise(x*58, z*58) + 0.019*noise(x*126,z*126)
            let top = 0.66 - 0.32*r*r + ridges + grit
            return min(top, (1.12-r)*1.55 + grit)
        }
        let nx = 600, nz = 448
        for i in 0...nx {
            for j in 0...nz {
                let x = Float(i - nx/2)*0.0065, z = Float(j - nz/2)*0.0065
                let a = vertices.count
                vertices.append(Vertex(point: V4(x, max(-0.05, height(x, z)), z, 1)))
                if i > 0 && j > 0 {
                    triangle(a-nz-2, a-nz-1, a-1)
                    triangle(a-1, a-nz-1, a)
                }
            }
        }

        // Uneven ellipsoids with shared poles and a closed longitude seam.
        for i in 0..<195 {
            let angle = seed.next() * 2 * Float.pi
            let r = i < 90 ? sqrt(seed.next())*0.88 : 1.06 + 0.43*seed.next()
            let x = 1.49*r*cos(angle), z = 1.06*r*sin(angle)
            let size = 0.012 + 0.093*pow(seed.next(), 4)
            let scale = size * V3(1.15, 0.55 + 0.46*seed.next(), 0.83)
            let center = V3(x, max(0, height(x,z)) + scale.y*0.36, z)
            let material = 2 + seed.next()
            let base = vertices.count
            let sides = 11, rings = 6
            vertices.append(Vertex(point: V4(center + V3(0, scale.y, 0), material)))
            for j in 1...rings {
                let t = Float.pi * Float(j) / Float(rings+1)
                for k in 0..<sides {
                    let a = Float(k) * 2 * Float.pi / Float(sides)
                    let unit = V3(sin(t)*cos(a), cos(t), sin(t)*sin(a))
                    let p = center + unit * scale * (0.79 + seed.next()*0.42)
                    vertices.append(Vertex(point: V4(p, material)))
                }
            }
            let end = vertices.count
            vertices.append(Vertex(point: V4(center - V3(0, scale.y, 0), material)))
            for j in 0..<rings {
                let start = base + 1 + sides*j
                for k in 0..<sides {
                    let a = start + k, b = start + (k+1)%sides
                    if j == 0 { triangle(base, b, a) }
                    if j == rings-1 { triangle(a, b, end) }
                    else {
                        triangle(a, b, a+sides)
                        triangle(b, b+sides, a+sides)
                    }
                }
            }
        }
        scatterDebris(height: height, seed: &seed)
        plantMeadow(height: height, seed: &seed)
        for i in vertices.indices {
            let n = vertices[i].normal
            vertices[i].normal = V4(normalize(V3(n.x,n.y,n.z)),n.w)
        }
    }

    func verify() throws {
        let copy = Mesh()
        try check(vertices == copy.vertices && indices == copy.indices, "Unstable mesh")
        try check(!indices.isEmpty && indices.count % 3 == 0 &&
                  indices.allSatisfy { $0 < vertices.count }, "Invalid triangles")
        for v in vertices {
            try check(length(v.point).isFinite && length(v.flex).isFinite && abs(length(V3(v.normal.x,v.normal.y,v.normal.z)) - 1) < 0.0001, "Bad vertex")
        }
        print("Mesh OK: \(vertices.count) vertices, \(indices.count/3) triangles")
    }
}

private func view(_ eye: V3, _ target: V3) -> Matrix {
    let z = normalize(eye - target), x = normalize(cross(V3(0,1,0), z)), y = cross(z,x)
    return Matrix(rows: [V4(x,-dot(x,eye)), V4(y,-dot(y,eye)), V4(z,-dot(z,eye)), V4(0,0,0,1)])
}

struct Orbit {
    var yaw: Float = 0.26
    var pitch: Float = 0.41
    var distance: Float = 3.66
    var target = V3(0,0.59,0)

    mutating func drag(_ delta: V2, pan: Bool) {
        if pan {
            let right = V3(cos(yaw),0,-sin(yaw))
            let vertical = V3(-sin(yaw)*sin(pitch),cos(pitch),-cos(yaw)*sin(pitch))
            target -= (right*delta.x + vertical*delta.y)*(distance*2*tan(0.308))
            target = clamp(target, min: V3(-1.25,0.24,-0.95), max: V3(1.25,1.16,0.95))
        } else {
            yaw -= delta.x*3.6
            // Keep the far edge of the ground in range at maximum zoom-out.
            pitch = min(1.52,max(0.41,pitch + delta.y*2.4))
        }
    }

    mutating func zoom(_ amount: Float) {
        distance = min(6.2,max(1.45,distance*exp(-amount)))
    }

    var camera: (V4, Matrix) {
        let offset = V3(sin(yaw)*cos(pitch),sin(pitch),cos(yaw)*cos(pitch))
        return Scene.perspective(target + offset*distance, target)
    }
}

struct Scene {
    static let cut = 120, count = 240, breezePeriod = 120
    static let near: Float = 0.2, far: Float = 40
    var current, previous, shadow: Matrix
    var eye, light: V4
    var wind, previousWind: V4
    var raster: V4 // input extent, subpixel sampling offset

    static func camera(_ frame: Int) -> (V4, Matrix) {
        let angle = 0.26 + Float(max(frame-23, 0))*0.012 + (frame >= cut ? 1.9 : 0)
        let eye = V3(3.76*sin(angle), frame < cut ? 1.98 : 1.91, 3.76*cos(angle))
        return perspective(eye, V3(0,0.51,0))
    }

    static func perspective(_ eye: V3, _ target: V3) -> (V4, Matrix) {
        let f: Float = 1/tan(0.308), q = far/(near-far)
        let projection = Matrix(rows: [V4(f*9/16,0,0,0), V4(0,f,0,0), V4(0,0,q,q*near), V4(0,0,-1,0)])
        return (V4(eye,1), projection * view(eye, target))
    }

    init(frame: Int, width: Int, height: Int, temporal: Bool, breeze: Bool = false) {
        let cameraFrame = breeze ? 0 : frame
        (eye, current) = Self.camera(cameraFrame)
        previous = breeze || frame == Self.cut ? current : Self.camera(max(0, frame-1)).1
        func gust(_ i: Int) -> V4 {
            let phase = breeze ? Float(i)*2*Float.pi/Float(Self.breezePeriod) : Float(max(0,i-23))*3.8/60
            return V4(sin(phase), cos(phase), sin(phase*2), cos(phase*2))
        }
        wind = gust(frame)
        previousWind = !breeze && frame == Self.cut ? wind : gust(frame-1)
        let a = Float(max(0, cameraFrame-23))*0.018 - 2.3
        let sun = normalize(V3(cos(a), 0.70, sin(a)))
        light = V4(sun, 0)
        let ortho = Matrix(diagonal: V4(0.32,0.32,-0.1,1))
        shadow = ortho * view(sun*5, .zero)
        func halton(_ base: Int) -> Float {
            var i = frame%16 + 1, weight: Float = 1, result: Float = -0.5
            while i > 0 {
                weight /= Float(base)
                result += Float(i%base)*weight
                i /= base
            }
            return result
        }
        raster = V4(Float(width), Float(height), temporal ? halton(2) : 0, temporal ? halton(3) : 0)
    }
}
