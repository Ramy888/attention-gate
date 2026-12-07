import CoreGraphics
import Foundation
// Prints "id owner name WxH" for on-screen windows of UTM/QEMU, so screencapture -l can grab them without focusing.
let list = CGWindowListCopyWindowInfo([.optionAll], kCGNullWindowID) as! [[String: Any]]
for w in list {
  let owner = w[kCGWindowOwnerName as String] as? String ?? ""
  guard owner.contains("UTM") || owner.contains("QEMU") else { continue }
  let b = w[kCGWindowBounds as String] as? [String: CGFloat] ?? [:]
  print(w[kCGWindowNumber as String]!, owner, w[kCGWindowName as String] as? String ?? "-", Int(b["Width"] ?? 0), Int(b["Height"] ?? 0))
}
