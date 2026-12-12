// Lightsynth Camera: one virtual camera, two streams.
//   source - what Zoom (or any app) sees: 1280 x 720 BGRA, 30 a second;
//   sink   - where the launcher (src/mac_camera.mm) puts its finished pictures (the Lightshow with the person cut out
//            of the webcam in front). Each one is passed straight on to the source.
// No pictures from the launcher for half a second (no Lightshow running): a still card saying how to start one.
// The device's custom property 'lsON' ("1" / "0") tells the launcher whether anything is watching the source, so it
// opens the real webcam only while the camera is in use.
import AppKit
import CoreMediaIO
import CoreText
import Foundation
import IOKit.audio
import os.log

let kWidth = 1280
let kHeight = 720
let kFrameRate = 30
let log = Logger(subsystem: "io.github.lightsynth-collection.camera", category: "extension")
let kWatchedProperty = CMIOExtensionProperty(rawValue: "4cc_lsON_glob_0000")

func HostNanos() -> UInt64 { clock_gettime_nsec_np(CLOCK_UPTIME_RAW) }

// MARK: - the device

class DeviceSource: NSObject, CMIOExtensionDeviceSource {
  private(set) var device: CMIOExtensionDevice!
  private var source: StreamSource!
  private var sink: StreamSource!
  private var format: CMFormatDescription!
  private let queue = DispatchQueue(label: "lightsynth.camera", qos: .userInteractive)
  private var watchers = 0                // clients of the source stream
  private var sinkClient: CMIOExtensionClient?
  private var lastSinkNs: UInt64 = 0
  private var timer: DispatchSourceTimer?
  private var card: CVPixelBuffer?

  init(localizedName: String) {
    super.init()
    device = CMIOExtensionDevice(localizedName: localizedName,
                                 deviceID: UUID(uuidString: "6C1E5A73-9F0B-4C52-8E7A-1A5D3B4C2F10")!,
                                 legacyDeviceID: nil, source: self)
    CMVideoFormatDescriptionCreate(allocator: kCFAllocatorDefault, codecType: kCVPixelFormatType_32BGRA,
                                   width: Int32(kWidth), height: Int32(kHeight), extensions: nil,
                                   formatDescriptionOut: &format)
    let frame = CMTime(value: 1, timescale: Int32(kFrameRate))
    let f = CMIOExtensionStreamFormat(formatDescription: format, maxFrameDuration: frame, minFrameDuration: frame,
                                      validFrameDurations: nil)
    source = StreamSource(name: "Lightsynth Camera", id: UUID(uuidString: "6C1E5A73-9F0B-4C52-8E7A-1A5D3B4C2F11")!,
                          format: f, direction: .source, device: self)
    let s = SinkStreamSource(name: "Lightsynth Camera input",
                             id: UUID(uuidString: "6C1E5A73-9F0B-4C52-8E7A-1A5D3B4C2F12")!,
                             format: f, direction: .sink, device: self)
    s.owner = self
    sink = s
    do {
      try device.addStream(source.stream)
      try device.addStream(sink.stream)
    } catch {
      log.error("can't add the streams: \(error.localizedDescription, privacy: .public)")
    }
    card = MakeCard()
  }

  var availableProperties: Set<CMIOExtensionProperty> { [.deviceTransportType, .deviceModel, kWatchedProperty] }

  func deviceProperties(forProperties properties: Set<CMIOExtensionProperty>) throws -> CMIOExtensionDeviceProperties {
    let p = CMIOExtensionDeviceProperties(dictionary: [:])
    if properties.contains(.deviceTransportType) { p.transportType = kIOAudioDeviceTransportTypeVirtual }
    if properties.contains(.deviceModel) { p.model = "Lightsynth Camera" }
    if properties.contains(kWatchedProperty) {
      let on = queue.sync { watchers > 0 }
      p.setPropertyState(CMIOExtensionPropertyState(value: (on ? "1" : "0") as NSString), forProperty: kWatchedProperty)
    }
    return p
  }

  func setDeviceProperties(_ deviceProperties: CMIOExtensionDeviceProperties) throws {}

  // ---- the source: someone is watching ----
  func sourceStarted() {
    queue.async {
      self.watchers += 1
      log.info("source started (\(self.watchers))")
      if self.timer == nil {
        let t = DispatchSource.makeTimerSource(flags: .strict, queue: self.queue)
        t.schedule(deadline: .now(), repeating: 1.0 / Double(kFrameRate), leeway: .milliseconds(2))
        t.setEventHandler { [weak self] in self?.Tick() }
        t.resume()
        self.timer = t
      }
    }
  }

  func sourceStopped() {
    queue.async {
      self.watchers = max(0, self.watchers - 1)
      log.info("source stopped (\(self.watchers))")
      if self.watchers == 0 {
        self.timer?.cancel()
        self.timer = nil
      }
    }
  }

  // ---- the sink: the launcher sends pictures ----
  func sinkStarted(_ client: CMIOExtensionClient) {
    queue.async {
      log.info("sink started by pid \(client.pid)")
      self.sinkClient = client
      self.Consume(client)
    }
  }

  func sinkStopped() {
    queue.async {
      log.info("sink stopped")
      self.sinkClient = nil
    }
  }

  private func Consume(_ client: CMIOExtensionClient) {
    sink.stream.consumeSampleBuffer(from: client) { [weak self] sbuf, seq, _, more, _ in
      guard let self else { return }
      self.queue.async {
        guard self.sinkClient === client else { return }
        if let sbuf {
          self.lastSinkNs = HostNanos()
          if self.watchers > 0 { self.Send(CMSampleBufferGetImageBuffer(sbuf)) }
          self.sink.stream.notifyScheduledOutputChanged(
            CMIOExtensionScheduledOutput(sequenceNumber: seq, hostTimeInNanoseconds: HostNanos()))
          self.Consume(client)
        } else {
          self.queue.asyncAfter(deadline: .now() + .milliseconds(more ? 0 : 4)) {
            if self.sinkClient === client { self.Consume(client) }
          }
        }
      }
    }
  }

  // 30 a second while watched: the card when the launcher is quiet
  private func Tick() {
    if HostNanos() - lastSinkNs > 500_000_000 { Send(card) }
  }

  private func Send(_ pixels: CVPixelBuffer?) {
    guard let pixels else { return }
    let now = HostNanos()
    var timing = CMSampleTimingInfo(duration: CMTime(value: 1, timescale: Int32(kFrameRate)),
                                    presentationTimeStamp: CMClockGetTime(CMClockGetHostTimeClock()),
                                    decodeTimeStamp: .invalid)
    var fd: CMFormatDescription?
    CMVideoFormatDescriptionCreateForImageBuffer(allocator: kCFAllocatorDefault, imageBuffer: pixels,
                                                 formatDescriptionOut: &fd)
    guard let fd else { return }
    var out: CMSampleBuffer?
    let err = CMSampleBufferCreateReadyWithImageBuffer(allocator: kCFAllocatorDefault, imageBuffer: pixels,
                                                       formatDescription: fd, sampleTiming: &timing,
                                                       sampleBufferOut: &out)
    if err == noErr, let out {
      source.stream.send(out, discontinuity: [], hostTimeInNanoseconds: now)
    }
  }

  // The still card: dark violet, the name and how to start the show.
  private func MakeCard() -> CVPixelBuffer? {
    var pb: CVPixelBuffer?
    let attrs = [kCVPixelBufferIOSurfacePropertiesKey: [:]] as CFDictionary
    CVPixelBufferCreate(kCFAllocatorDefault, kWidth, kHeight, kCVPixelFormatType_32BGRA, attrs, &pb)
    guard let pb else { return nil }
    CVPixelBufferLockBaseAddress(pb, [])
    defer { CVPixelBufferUnlockBaseAddress(pb, []) }
    guard let ctx = CGContext(data: CVPixelBufferGetBaseAddress(pb), width: kWidth, height: kHeight,
                              bitsPerComponent: 8, bytesPerRow: CVPixelBufferGetBytesPerRow(pb),
                              space: CGColorSpaceCreateDeviceRGB(),
                              bitmapInfo: CGImageAlphaInfo.premultipliedFirst.rawValue |
                                CGBitmapInfo.byteOrder32Little.rawValue) else { return pb }
    let colors = [CGColor(red: 0.10, green: 0.04, blue: 0.18, alpha: 1), CGColor(red: 0.02, green: 0.02, blue: 0.06, alpha: 1)]
    if let g = CGGradient(colorsSpace: nil, colors: colors as CFArray, locations: [0, 1]) {
      ctx.drawRadialGradient(g, startCenter: CGPoint(x: kWidth / 2, y: kHeight / 2), startRadius: 0,
                             endCenter: CGPoint(x: kWidth / 2, y: kHeight / 2), endRadius: CGFloat(kWidth) * 0.6,
                             options: .drawsAfterEndLocation)
    }
    func line(_ s: String, size: CGFloat, y: CGFloat, color: NSColor) {
      let a: [NSAttributedString.Key: Any] = [.font: NSFont.systemFont(ofSize: size, weight: .semibold),
                                              .foregroundColor: color]
      let l = CTLineCreateWithAttributedString(NSAttributedString(string: s, attributes: a))
      let w = CTLineGetTypographicBounds(l, nil, nil, nil)
      ctx.textPosition = CGPoint(x: (CGFloat(kWidth) - CGFloat(w)) / 2, y: y)
      CTLineDraw(l, ctx)
    }
    line("LIGHTSYNTH CAMERA", size: 56, y: CGFloat(kHeight) / 2 + 10,
         color: NSColor(red: 0.85, green: 0.7, blue: 1, alpha: 1))
    line("Start the Lightshow in Lightsynth Collection", size: 28, y: CGFloat(kHeight) / 2 - 50,
         color: NSColor(white: 0.75, alpha: 1))
    return pb
  }
}

// MARK: - a stream

class StreamSource: NSObject, CMIOExtensionStreamSource {
  private(set) var stream: CMIOExtensionStream!
  private let format: CMIOExtensionStreamFormat
  private weak var device: DeviceSource?
  private let direction: CMIOExtensionStream.Direction

  init(name: String, id: UUID, format: CMIOExtensionStreamFormat, direction: CMIOExtensionStream.Direction,
       device: DeviceSource) {
    self.format = format
    self.device = device
    self.direction = direction
    super.init()
    stream = CMIOExtensionStream(localizedName: name, streamID: id, direction: direction, clockType: .hostTime,
                                 source: self)
  }

  var formats: [CMIOExtensionStreamFormat] { [format] }
  var activeFormatIndex: Int = 0

  var availableProperties: Set<CMIOExtensionProperty> {
    var p: Set<CMIOExtensionProperty> = [.streamActiveFormatIndex, .streamFrameDuration]
    if direction == .sink { p.formUnion([.streamSinkBufferQueueSize, .streamSinkBuffersRequiredForStartup,
                                         .streamSinkBufferUnderrunCount, .streamSinkEndOfData]) }
    return p
  }

  func streamProperties(forProperties properties: Set<CMIOExtensionProperty>) throws -> CMIOExtensionStreamProperties {
    let p = CMIOExtensionStreamProperties(dictionary: [:])
    if properties.contains(.streamActiveFormatIndex) { p.activeFormatIndex = 0 }
    if properties.contains(.streamFrameDuration) {
      p.frameDuration = CMTime(value: 1, timescale: Int32(kFrameRate))
    }
    if properties.contains(.streamSinkBufferQueueSize) { p.sinkBufferQueueSize = 2 }
    if properties.contains(.streamSinkBuffersRequiredForStartup) { p.sinkBuffersRequiredForStartup = 1 }
    return p
  }

  func setStreamProperties(_ streamProperties: CMIOExtensionStreamProperties) throws {
    if let i = streamProperties.activeFormatIndex { activeFormatIndex = i }
  }

  func authorizedToStartStream(for client: CMIOExtensionClient) -> Bool { true }

  func startStream() throws {
    if direction == .source { device?.sourceStarted() }
  }

  func stopStream() throws {
    if direction == .source { device?.sourceStopped() } else { device?.sinkStopped() }
  }
}

// The sink needs the client that started it: CMIOExtensionStreamSource's startStream() doesn't say, but
// authorizedToStartStream(for:) is asked first, by the same client.
class SinkStreamSource: StreamSource {
  override func authorizedToStartStream(for client: CMIOExtensionClient) -> Bool {
    pending = client
    return true
  }
  private var pending: CMIOExtensionClient?
  override func startStream() throws {
    if let c = pending { owner?.sinkStarted(c) }
  }
  weak var owner: DeviceSource?
}

// MARK: - the provider

class ProviderSource: NSObject, CMIOExtensionProviderSource {
  private(set) var provider: CMIOExtensionProvider!
  private var deviceSource: DeviceSource!

  init(clientQueue: DispatchQueue?) {
    super.init()
    provider = CMIOExtensionProvider(source: self, clientQueue: clientQueue)
    deviceSource = DeviceSource(localizedName: "Lightsynth Camera")
    do {
      try provider.addDevice(deviceSource.device)
    } catch {
      log.error("can't add the device: \(error.localizedDescription, privacy: .public)")
    }
  }

  func connect(to client: CMIOExtensionClient) throws {}
  func disconnect(from client: CMIOExtensionClient) {}

  var availableProperties: Set<CMIOExtensionProperty> { [.providerManufacturer] }

  func providerProperties(forProperties properties: Set<CMIOExtensionProperty>) throws -> CMIOExtensionProviderProperties {
    let p = CMIOExtensionProviderProperties(dictionary: [:])
    if properties.contains(.providerManufacturer) { p.manufacturer = "Lightsynth Collection" }
    return p
  }

  func setProviderProperties(_ providerProperties: CMIOExtensionProviderProperties) throws {}
}
