// Requests from the Neon driver (guest thread) to the app (UI thread); implemented in main.cpp.

#pragma once

namespace neon_app {

void ToggleReadout();  // show or hide the on-screen readout
void OpenMenu();       // Back / Tab: the settings menu (neon_menu.h)
void Quit();           // Start + Back: close the window, as its close button does
void ShowcaseDrawing();  // Neon has drawn its first frames: the Lightshow's window goes off-screen (--neon_showcase_pos)
void ShowcaseUncloak();  // each frame after: once off-screen, the window is uncloaked (shown to the capture)
void ShowFrame();        // after each present: the macOS Lightshow's frame (--neon_show_frames; nothing elsewhere)

}  // namespace neon_app
