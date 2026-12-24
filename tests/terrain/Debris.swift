import simd

extension Mesh {
    // Low irregular granules break up both the silhouette and the soil/ground contact.
    mutating func scatterDebris(height: (Float,Float) -> Float, seed: inout Seed) {
        let unit = [V3(0,1,0),V3(1,0,0),V3(0,0,1),V3(-1,0,0),V3(0,0,-1),V3(0,-1,0)]
        for i in 0..<24500 {
            let a = seed.next()*6.283185
            let r = i < 16500 ? sqrt(seed.next())*1.25 : 1.04 + pow(seed.next(),2)*1.48
            let x = 1.49*r*cos(a), z = 1.06*r*sin(a)
            let y = height(x,z)
            let size = 0.003 + 0.031*pow(seed.next(),5)
            let center = V3(x,max(y,0)+size*0.13,z)
            let scale = V3(0.6+seed.next(),0.56+seed.next(),0.73+seed.next())*size
            let m = seed.next() < 0.06 ? 2+seed.next() : 1+seed.next()*0.48
            let base = vertices.count
            for d in unit {
                let p = center + scale*(d + V3(seed.next()-0.5,seed.next()-0.5,seed.next()-0.5)*0.72)
                vertices.append(Vertex(point: V4(p,m)))
            }
            for k in 0..<4 {
                let b = base+1+k, c = base+1+(k+1)%4
                triangle(base,c,b)
                triangle(b,c,base+5)
            }
        }
        // Exposed woody rootlets follow the heightfield downhill.
        for _ in 0..<98 {
            let a = seed.next()*6.283185
            let thickness = 0.0014+0.006*seed.next()
            let start = 0.79+seed.next()*0.21
            var previous = V3.zero
            for j in 0...38 {
                let t = Float(j)/38, r = start+0.45*t
                let phi = a + sin(t*11+a*37)*0.016 + 0.038*sin(t*4+a*7)
                let x = 1.49*r*cos(phi), z = 1.06*r*sin(phi)
                let y = max(height(x,z),0)
                let target = V3(x,y+thickness*0.34,z)
                let center = j == 0 ? target : previous*0.36+target*0.64
                let b = vertices.count
                for k in 0..<5 {
                    let theta = Float(k)*1.256637
                    let offset = V3(-sin(a)*cos(theta),sin(theta),cos(a)*cos(theta))
                    vertices.append(Vertex(point: V4(center+offset*thickness*(1-0.88*t),3.25)))
                }
                if j > 0 {
                    for k in 0..<5 {
                        let u = b+k, v = b+(k+1)%5
                        triangle(u-5,v-5,u)
                        triangle(u,v-5,v)
                    }
                }
                previous = center
            }
        }
    }
}
