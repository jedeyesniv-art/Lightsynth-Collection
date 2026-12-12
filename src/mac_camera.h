// mac_camera.h - the Lightshow as a video call's camera (macOS): feeds "Lightsynth Camera", the CoreMediaIO camera
// extension of camera/ (Lightsynth Camera.app installs it). While the Lightshow runs and something (Zoom, FaceTime,
// ...) is watching that camera, the launcher hands each frame's mix here; this opens the real webcam, cuts the person
// out of it (Vision's person segmentation), puts them over the mix and sends the result to the camera's sink stream.
// Nothing watching: the webcam stays off and Background() costs nothing (Watched() is false).
#pragma once
#ifdef __APPLE__

namespace mac_camera {

// Cheap, once a frame while the show runs: true while an app is showing Lightsynth Camera (checked twice a second on
// a thread of its own; the first call starts it).
bool Watched();
// The mix for the camera: BGRA rows (SDL_PIXELFORMAT_ARGB8888), any size (filled into 1280 x 720).
void Background(const void* bgra, int w, int h, int pitch);
// The show ended: the webcam and the camera's input closed (the camera shows its "start the Lightshow" card).
void Stop();

}  // namespace mac_camera

#endif
