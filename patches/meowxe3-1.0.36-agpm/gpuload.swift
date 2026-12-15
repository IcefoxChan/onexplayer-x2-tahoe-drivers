
import Metal
import Foundation
let d = MTLCreateSystemDefaultDevice()!
print("dev", d.name)
let n = 128*1024*1024
let a = d.makeBuffer(length: n, options: .storageModePrivate)!
let b = d.makeBuffer(length: n, options: .storageModePrivate)!
let q = d.makeCommandQueue()!
let t0 = Date(); var k = 0
while Date().timeIntervalSince(t0) < 6 {
  let cb = q.makeCommandBuffer()!; let e = cb.makeBlitCommandEncoder()!
  for _ in 0..<8 { e.copy(from: a, sourceOffset: 0, to: b, destinationOffset: 0, size: n); e.copy(from: b, sourceOffset: 0, to: a, destinationOffset: 0, size: n) }
  e.endEncoding(); cb.commit(); cb.waitUntilCompleted(); k += 1
}
print("cbs", k, "GB/s", Double(k*16*n)/1e9/6)

