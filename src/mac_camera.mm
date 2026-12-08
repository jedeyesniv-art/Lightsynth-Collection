// mac_camera.mm - see mac_camera.h.
#ifdef __APPLE__
#include "mac_camera.h"

#import <AVFoundation/AVFoundation.h>
#import <CoreImage/CoreImage.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreMediaIO/CMIOHardware.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <Vision/Vision.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace {

constexpr int kW = 1280, kH = 720;
constexpr const char* kDeviceName = "Lightsynth Camera";
constexpr CMIOObjectPropertySelector kWatchedSelector = 'lsON';   // the extension's custom property

std::atomic<bool> g_watched{false};
std::atomic<bool> g_wanted{false};   // the show runs (Watched() called lately)
std::once_flag g_once;

// ---- the camera device, through CoreMediaIO ----
std::mutex g_sink_lock;
CMIODeviceID g_device = 0;
CMIOStreamID g_sink = 0;
CMSimpleQueueRef g_queue = nullptr;
CVPixelBufferPoolRef g_pool = nullptr;

CFStringRef CopyName(CMIOObjectID o) {
  CMIOObjectPropertyAddress a{kCMIOObjectPropertyName, kCMIOObjectPropertyScopeGlobal, kCMIOObjectPropertyElementMain};
  CFStringRef s = nullptr;
  UInt32 used = 0;
  if (CMIOObjectGetPropertyData(o, &a, 0, nullptr, sizeof(s), &used, &s) != 0) return nullptr;
  return s;
}

CMIODeviceID FindDevice() {
  CMIOObjectPropertyAddress a{kCMIOHardwarePropertyDevices, kCMIOObjectPropertyScopeGlobal,
                              kCMIOObjectPropertyElementMain};
  UInt32 size = 0, used = 0;
  if (CMIOObjectGetPropertyDataSize(kCMIOObjectSystemObject, &a, 0, nullptr, &size) != 0 || !size) return 0;
  std::vector<CMIODeviceID> ids(size / sizeof(CMIODeviceID));
  if (CMIOObjectGetPropertyData(kCMIOObjectSystemObject, &a, 0, nullptr, size, &used, ids.data()) != 0) return 0;
  for (CMIODeviceID d : ids) {
    CFStringRef n = CopyName(d);
    if (!n) continue;
    const bool ours = [(__bridge NSString*)n isEqualToString:@(kDeviceName)];
    CFRelease(n);
    if (ours) return d;
  }
  return 0;
}

CMIOStreamID FindSink(CMIODeviceID d) {
  CMIOObjectPropertyAddress a{kCMIODevicePropertyStreams, kCMIOObjectPropertyScopeGlobal,
                              kCMIOObjectPropertyElementMain};
  UInt32 size = 0, used = 0;
  if (CMIOObjectGetPropertyDataSize(d, &a, 0, nullptr, &size) != 0 || !size) return 0;
  std::vector<CMIOStreamID> ids(size / sizeof(CMIOStreamID));
  if (CMIOObjectGetPropertyData(d, &a, 0, nullptr, size, &used, ids.data()) != 0) return 0;
  for (CMIOStreamID s : ids) {
    CMIOObjectPropertyAddress da{kCMIOStreamPropertyDirection, kCMIOObjectPropertyScopeGlobal,
                                 kCMIOObjectPropertyElementMain};
    UInt32 dir = 1;
    if (CMIOObjectGetPropertyData(s, &da, 0, nullptr, sizeof(dir), &used, &dir) == 0 && dir == 0) return s;
  }
  return 0;
}

bool ReadWatched(CMIODeviceID d) {
  CMIOObjectPropertyAddress a{kWatchedSelector, kCMIOObjectPropertyScopeGlobal, kCMIOObjectPropertyElementMain};
  if (!CMIOObjectHasProperty(d, &a)) return false;
  CFTypeRef v = nullptr;
  UInt32 used = 0;
  if (CMIOObjectGetPropertyData(d, &a, 0, nullptr, sizeof(v), &used, &v) != 0 || !v) return false;
  bool on = false;
  if (CFGetTypeID(v) == CFStringGetTypeID()) on = [(__bridge NSString*)v isEqualToString:@"1"];
  CFRelease(v);
  return on;
}

void QueueAltered(CMIOStreamID, void*, void*) {}

bool OpenSink() {   // (g_sink_lock held)
  if (g_queue) return true;
  g_device = FindDevice();
  if (!g_device) return false;
  g_sink = FindSink(g_device);
  if (!g_sink) {
    std::fprintf(stderr, "camera: Lightsynth Camera has no input stream\n");
    return false;
  }
  if (CMIOStreamCopyBufferQueue(g_sink, QueueAltered, nullptr, &g_queue) != 0 || !g_queue) {
    std::fprintf(stderr, "camera: can't reach the camera's input\n");
    g_queue = nullptr;
    return false;
  }
  if (CMIODeviceStartStream(g_device, g_sink) != 0) {
    std::fprintf(stderr, "camera: can't start the camera's input\n");
    CFRelease(g_queue);
    g_queue = nullptr;
    return false;
  }
  if (!g_pool) {
    NSDictionary* attrs = @{
      (id)kCVPixelBufferWidthKey : @(kW),
      (id)kCVPixelBufferHeightKey : @(kH),
      (id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
      (id)kCVPixelBufferIOSurfacePropertiesKey : @{},
    };
    CVPixelBufferPoolCreate(kCFAllocatorDefault, nullptr, (__bridge CFDictionaryRef)attrs, &g_pool);
  }
  std::fprintf(stderr, "camera: sending to Lightsynth Camera\n");
  return true;
}

void CloseSink() {   // (g_sink_lock held)
  if (!g_queue) return;
  CMIODeviceStopStream(g_device, g_sink);
  CFRelease(g_queue);
  g_queue = nullptr;
  std::fprintf(stderr, "camera: stopped sending\n");
}

void Send(CVPixelBufferRef pb) {
  std::lock_guard<std::mutex> lock(g_sink_lock);
  if (!g_queue || CMSimpleQueueGetCount(g_queue) >= CMSimpleQueueGetCapacity(g_queue)) return;
  CMVideoFormatDescriptionRef fd = nullptr;
  if (CMVideoFormatDescriptionCreateForImageBuffer(kCFAllocatorDefault, pb, &fd) != 0) return;
  CMSampleTimingInfo t{CMTimeMake(1, 30), CMClockGetTime(CMClockGetHostTimeClock()), kCMTimeInvalid};
  CMSampleBufferRef sb = nullptr;
  if (CMSampleBufferCreateReadyWithImageBuffer(kCFAllocatorDefault, pb, fd, &t, &sb) == 0 && sb)
    CMSimpleQueueEnqueue(g_queue, sb);   // (the queue owns it now)
  CFRelease(fd);
}

// ---- the mix, kept for the webcam's frames ----
std::mutex g_bg_lock;
CVPixelBufferRef g_bg = nullptr;   // the newest mix, 1280 x 720 or as it came

}  // namespace

// ---- the webcam: each frame, the person over the mix ----
@interface LSCameraFeed : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
@property(nonatomic, strong) AVCaptureSession* session;
@property(nonatomic, strong) dispatch_queue_t queue;
@property(nonatomic, strong) CIContext* ci;
@property(nonatomic, strong) VNGeneratePersonSegmentationRequest* segment;
@property(nonatomic, strong) VNSequenceRequestHandler* handler;
@property(nonatomic, strong) id<NSObject> activity;
@end

@implementation LSCameraFeed

- (BOOL)start {
  if (self.session) return YES;
  if ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo] == AVAuthorizationStatusNotDetermined) {
    [AVCaptureDevice requestAccessForMediaType:AVMediaTypeVideo completionHandler:^(BOOL) {}];
    return NO;   // (tried again on the next check)
  }
  if ([AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeVideo] != AVAuthorizationStatusAuthorized) return NO;
  // the real webcam: the built-in one first; never ourselves (or another virtual camera)
  NSArray* types = @[ AVCaptureDeviceTypeBuiltInWideAngleCamera, AVCaptureDeviceTypeExternal,
                      AVCaptureDeviceTypeContinuityCamera ];
  AVCaptureDeviceDiscoverySession* ds =
      [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:types mediaType:AVMediaTypeVideo
                                                              position:AVCaptureDevicePositionUnspecified];
  AVCaptureDevice* cam = nil;
  for (AVCaptureDevice* d in ds.devices) {
    if ([d.localizedName isEqualToString:@(kDeviceName)]) continue;
    if (!cam || d.deviceType == AVCaptureDeviceTypeBuiltInWideAngleCamera) cam = d;
    if (d.deviceType == AVCaptureDeviceTypeBuiltInWideAngleCamera) break;
  }
  if (!cam) return NO;
  NSError* err = nil;
  AVCaptureDeviceInput* in = [AVCaptureDeviceInput deviceInputWithDevice:cam error:&err];
  if (!in) return NO;
  AVCaptureSession* s = [[AVCaptureSession alloc] init];
  if ([s canSetSessionPreset:AVCaptureSessionPreset1280x720]) s.sessionPreset = AVCaptureSessionPreset1280x720;
  if (![s canAddInput:in]) return NO;
  [s addInput:in];
  AVCaptureVideoDataOutput* out = [[AVCaptureVideoDataOutput alloc] init];
  out.videoSettings = @{(id)kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA)};
  out.alwaysDiscardsLateVideoFrames = YES;
  if (!self.queue) self.queue = dispatch_queue_create("lightsynth.webcam", DISPATCH_QUEUE_SERIAL);
  [out setSampleBufferDelegate:self queue:self.queue];
  if (![s canAddOutput:out]) return NO;
  [s addOutput:out];
  if (!self.ci) self.ci = [CIContext contextWithOptions:@{kCIContextWorkingColorSpace : [NSNull null]}];
  self.segment = [[VNGeneratePersonSegmentationRequest alloc] init];
  self.segment.qualityLevel = VNGeneratePersonSegmentationRequestQualityLevelBalanced;
  self.segment.outputPixelFormat = kCVPixelFormatType_OneComponent8;
  self.handler = [[VNSequenceRequestHandler alloc] init];
  [s startRunning];
  self.session = s;
  std::fprintf(stderr, "camera: webcam on (%s)\n", cam.localizedName.UTF8String);
  return YES;
}

- (void)stop {
  if (!self.session) return;
  [self.session stopRunning];
  self.session = nil;
  std::fprintf(stderr, "camera: webcam off\n");
}

// An image scaled and cropped to fill kW x kH.
static CIImage* Fill(CIImage* im) {
  const CGRect e = im.extent;
  const CGFloat s = std::max(kW / e.size.width, kH / e.size.height);
  im = [im imageByApplyingTransform:CGAffineTransformMakeScale(s, s)];
  const CGRect f = im.extent;
  im = [im imageByApplyingTransform:CGAffineTransformMakeTranslation(-f.origin.x - (f.size.width - kW) / 2,
                                                                      -f.origin.y - (f.size.height - kH) / 2)];
  return [im imageByCroppingToRect:CGRectMake(0, 0, kW, kH)];
}

- (void)captureOutput:(AVCaptureOutput*)output didOutputSampleBuffer:(CMSampleBufferRef)sb
       fromConnection:(AVCaptureConnection*)connection {
  CVPixelBufferRef cam = CMSampleBufferGetImageBuffer(sb);
  if (!cam || !g_pool) return;
  NSError* err = nil;
  [self.handler performRequests:@[ self.segment ] onCVPixelBuffer:cam error:&err];
  CVPixelBufferRef mask = self.segment.results.firstObject.pixelBuffer;
  CVPixelBufferRef bg = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_bg_lock);
    if (g_bg) bg = CVPixelBufferRetain(g_bg);
  }
  CIImage* person = Fill([CIImage imageWithCVPixelBuffer:cam]);
  CIImage* back = bg ? Fill([CIImage imageWithCVPixelBuffer:bg]) : [[CIImage imageWithColor:CIColor.blackColor]
                                                                       imageByCroppingToRect:CGRectMake(0, 0, kW, kH)];
  CIImage* result = back;
  if (mask) {
    // the mask to the picture's size, its edge softened a little
    // The mask covers the whole webcam picture at its own size and shape (not the picture's aspect): stretch it over
    // the webcam frame first, then fill as the picture is. (Filled on its own, a 4:3 mask over a 16:9 camera came out
    // a third taller about the middle: background showing above the head.)
    const size_t cw = CVPixelBufferGetWidth(cam), ch = CVPixelBufferGetHeight(cam);
    const size_t mw = CVPixelBufferGetWidth(mask), mh = CVPixelBufferGetHeight(mask);
    static bool said = false;
    if (!said) said = true, std::fprintf(stderr, "camera: webcam %zux%zu, mask %zux%zu\n", cw, ch, mw, mh);
    CIImage* m = [[CIImage imageWithCVPixelBuffer:mask]
        imageByApplyingTransform:CGAffineTransformMakeScale(CGFloat(cw) / mw, CGFloat(ch) / mh)];
    m = Fill(m);
    // edge: softened a touch, then the faint fringe (< ~0.3) dropped and the rest firmed up
    m = [[[m imageByClampingToExtent] imageByApplyingGaussianBlurWithSigma:1.2]
        imageByCroppingToRect:CGRectMake(0, 0, kW, kH)];
    m = [m imageByApplyingFilter:@"CIColorMatrix" withInputParameters:@{
      @"inputRVector" : [CIVector vectorWithX:1.6 Y:0 Z:0 W:0],
      @"inputGVector" : [CIVector vectorWithX:0 Y:1.6 Z:0 W:0],
      @"inputBVector" : [CIVector vectorWithX:0 Y:0 Z:1.6 W:0],
      @"inputBiasVector" : [CIVector vectorWithX:-0.45 Y:-0.45 Z:-0.45 W:0],
    }];
    m = [m imageByApplyingFilter:@"CIColorClamp" withInputParameters:@{}];
    CIFilter* blend = [CIFilter filterWithName:@"CIBlendWithMask"];
    [blend setValue:person forKey:kCIInputImageKey];
    [blend setValue:back forKey:kCIInputBackgroundImageKey];
    [blend setValue:m forKey:kCIInputMaskImageKey];
    result = blend.outputImage;
  }
  CVPixelBufferRef out = nullptr;
  if (CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, g_pool, &out) == 0 && out) {
    [self.ci render:result toCVPixelBuffer:out bounds:CGRectMake(0, 0, kW, kH) colorSpace:nil];
    Send(out);
    CVPixelBufferRelease(out);
  }
  if (bg) CVPixelBufferRelease(bg);
}
@end

namespace {

LSCameraFeed* g_feed = nil;
std::atomic<bool> g_webcam{false};
std::chrono::steady_clock::time_point g_last_call;
std::mutex g_call_lock;

void Poll() {
  id<NSObject> activity = nil;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    bool wanted;
    {
      std::lock_guard<std::mutex> lock(g_call_lock);
      wanted = g_wanted && std::chrono::steady_clock::now() - g_last_call < std::chrono::seconds(2);
    }
    @autoreleasepool {
      CMIODeviceID d = g_device ? g_device : FindDevice();
      const bool watched = wanted && d && ReadWatched(d);
      if (watched != g_watched.load())
        std::fprintf(stderr, "camera: Lightsynth Camera %s\n", watched ? "is being watched" : "is not watched");
      if (watched) {
        {
          std::lock_guard<std::mutex> lock(g_sink_lock);
          if (!OpenSink()) {
            g_device = 0;
            continue;
          }
        }
        if (!activity)   // (no App Nap while a call shows the show)
          activity = [[NSProcessInfo processInfo]
              beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical
                                reason:@"Lightsynth Camera"];
        if (!g_webcam) {
          if (!g_feed) g_feed = [[LSCameraFeed alloc] init];
          g_webcam = [g_feed start];
        }
        g_watched = true;
      } else {
        g_watched = false;
        if (g_webcam) {
          [g_feed stop];
          g_webcam = false;
        }
        {
          std::lock_guard<std::mutex> lock(g_sink_lock);
          CloseSink();
        }
        if (activity) [[NSProcessInfo processInfo] endActivity:activity];
        activity = nil;
      }
    }
  }
}

}  // namespace

namespace mac_camera {

bool Watched() {
  {
    std::lock_guard<std::mutex> lock(g_call_lock);
    g_wanted = true;
    g_last_call = std::chrono::steady_clock::now();
  }
  std::call_once(g_once, [] { std::thread(Poll).detach(); });
  return g_watched;
}

void Background(const void* bgra, int w, int h, int pitch) {
  if (!g_watched || w <= 0 || h <= 0) return;
  CVPixelBufferRef pb = nullptr;
  if (CVPixelBufferCreate(kCFAllocatorDefault, w, h, kCVPixelFormatType_32BGRA,
                          (__bridge CFDictionaryRef) @{(id)kCVPixelBufferIOSurfacePropertiesKey : @{}}, &pb) != 0)
    return;
  CVPixelBufferLockBaseAddress(pb, 0);
  uint8_t* dst = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(pb));
  const size_t dp = CVPixelBufferGetBytesPerRow(pb);
  for (int y = 0; y < h; ++y) {
    uint8_t* d = dst + y * dp;
    std::memcpy(d, static_cast<const uint8_t*>(bgra) + size_t(y) * pitch, size_t(w) * 4);
    for (int x = 3; x < w * 4; x += 4) d[x] = 0xFF;
  }
  CVPixelBufferUnlockBaseAddress(pb, 0);
  {
    std::lock_guard<std::mutex> lock(g_bg_lock);
    if (g_bg) CVPixelBufferRelease(g_bg);
    g_bg = pb;
  }
  if (!g_webcam && w == kW && h == kH) Send(pb);   // no webcam (none, or not allowed): the mix alone
}

void Stop() {
  std::lock_guard<std::mutex> lock(g_call_lock);
  g_wanted = false;   // (the poll thread closes everything within half a second)
}

}  // namespace mac_camera

#endif
