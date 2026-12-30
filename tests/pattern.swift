import AppKit
let img = NSBitmapImageRep(bitmapDataPlanes:nil,pixelsWide:1280,pixelsHigh:720,bitsPerSample:8,samplesPerPixel:3,hasAlpha:false,isPlanar:false,colorSpaceName:.deviceRGB,bytesPerRow:3840,bitsPerPixel:24)!
for y in 0..<720 {
 for x in 0..<1280 {
 let i = 3*(1280*y+x)
 let p = img.bitmapData!
 p[i] = UInt8(x/5)
 p[i+1] = UInt8(y/3)
 p[i+2] = UInt8(((x/24+y/24)%2)*128+64)
 }
}
try img.representation(using:.jpeg,properties:[.compressionFactor:0.8])!.write(to:URL(fileURLWithPath:"main/pattern.jpg"))
