# Lightsynth Collection - Jeff Minter's light synths on the PC

Eight of Jeff Minter's light synths (1984-2010), each running on modern PCs and reacting to whatever music the PC
plays, behind one launcher with a live Lightshow that mixes them. Plan, status and ideas: PLAN.md. Repository:
https://github.com/jedeyesniv-art/Lightsynth-Collection. Same toolchain and spirit as the Tempest Collection and
Llamasoft on the ST.

Disks, firmware and the Xbox dashboard are never in git (.gitignore: *.zip, *.jag, *.xex, *.bin, Private/,
reference/, third_party/ except our Virtual Jaguar fork, build/, logs/, dist/). Edit C++ with an editor or the
Edit / Write tools: Python edit scripts in shell heredocs have turned "\n" in C++ strings into real newlines.

## Layout
- src/ shared (from the Tempest Collection, keep them alike): menu, pixfont, controls, settings, volume, runlog,
  crt + crt_menu + shaders/ (CRT+ / CRT++), host (the static Virtual Jaguar libretro host; + LoadBytes); music.cpp
  (Neon's analysis: WASAPI loopback, 20 bands, bass / mid / treble, beats; + PullStereo: the raw music, resampled,
  for programs that listen for themselves) + miniaudio_impl.cpp, log.h.
- src/vlm_*: the Virtual Light Machine. src/synth8_*: Psychedelia / Colourspace. src/ls_*: the launcher.
  CMake: lscommon (shared) + one target per program.
- third_party/: SDL 3.4.16, miniaudio, the libretro cores - not in git; virtualjaguar IS in git (vendored with
  tools/vendor_core.py; LLAMASOFT-NOTES.txt lists our changes: the line-in hook, the VLM speed work) - edit it as
  plain files.
- Private/ (not in git): the disks (Psychedelia (1984)(Llamasoft).d64, Antic Colourspace\Colourspace A.atr,
  Trip-A-Tron\), Neon\dash.xex (+ dash_base.bin), manuals\, seed\ (settings a local package starts from).
  VirtualLightMachine.jag sits at the repo root (mwenge's build: github.com/mwenge/vlm releases).
- reference/ (not in git): mwenge/psychedelia and mwenge/vlm (sources + vlm-syms.txt). mwenge's index of
  Llamasoft sources: https://mwenge.github.io/llamaSource/.
- Licences: our code MIT-0 (LICENSE); vlm.exe too since 2026-12-08 (native; the Virtual Jaguar core only in the
  test build vlmcheck.exe, never shipped - GPL-3 as a whole). licenses/
  THIRD-PARTY-NOTICES.txt = every part, its licence, which exe, where the source is; licenses/ also has
  mingw-w64-winpthreads (static in the core DLLs) and C++/WinRT. The package puts LICENSE.txt + the notices in every
  folder's licenses\, each program's own third-party texts beside them. tripatron/licenses and neon/licenses have
  the forks' notices. Shipped texts describe Neon only as a program of the collection: its third-party notices and
  how to supply dash.xex.
- Tools: tools/jrisc_dis.py (Jaguar GPU / DSP disassembler: file offset, load address, count); tools/kml.py
  (Trip-A-Tron's KML as text); tools/build_prof.bat [--target x] -> build_prof\ (Release + PDBs) + sampler.exe
  (tools/sampler.cpp: samples the main thread ~2 kHz, self / inclusive / hottest lines):
  build_prof\sampler.exe 15 out.txt <full path>\build_prof\vlm.exe --headless ...
- Build: build.bat (clang + Ninja in the VS 18 environment; from PowerShell: cmd /c build.bat) -> build\: vlm.exe,
  psychedelia.exe, colourspace.exe, lightsynth.exe, mixtest.exe.
- Three independent programs with their own builds (nothing is built from the projects they came from):
  - tripatron\: Trip-A-Tron on our own Atari ST machine (from Llamasoft on the ST, stripped to Trip-A-Tron) ->
    tripatron\build\tripatron.exe (tripatron\build.bat; SDL = ours, Musashi in tripatron\third_party). Disk:
    Private\Trip-A-Tron\. Notes: tripatron\CLAUDE.md.
  - neon\: Neon, the Xbox 360 dashboard's light synth, statically recompiled; shipped as native Neon (its own D3D
    and drawing on SDL's GPU API, on our own runtime - no SDK DLLs; neon\NATIVE.md; the package's neon.exe =
    neon_lite.exe) (neon\build.bat; the
    installed ReXGlue SDK in neon\third_party\rexglue-sdk\win-amd64, not in git). Generated C++ (neon\generated\
    default / trimmed, made from dash.xex) and neon\out are git-ignored. Full build ~10 min. Notes: neon\CLAUDE.md.
  - neonrev\: Neon Rev - Neon's later PC engine inside the user's own Gridrunner Revolution (Steam, bring your own),
    shown alone: a 32-bit d3d9.dll (neonrev\build.bat -> neonrev\build\d3d9.dll), started by
    neonrev\start_neonrev.bat. Handed over from the Gridrunner Collection 2026-12-05. Notes: neonrev\CLAUDE.md,
    neonrev\NOTES.md. In the launcher since 2026-12-06 (id nrev; below).

## macOS port (branch mac-port; phases 1-6 of 6, rebased onto 2.0.2 on 2026-12-12)
- tools/build_mac.sh: fetches third_party (SDL 3.4.16, miniaudio, sse2neon, the two cores, Musashi - each pinned to
  a tag or commit), patches the cores' old zlib (fdopen vs the current SDK), builds the cores as .dylib, then build/
  and tripatron/build/.
- On 2.0 (2026-12-12): the native VLM (vlmnative, no Virtual Jaguar) builds and runs as it is (600 frames headless
  in 0.4 s); Colourspace ST is tripatron's (disk + manuals/cst.txt in Private/ from the v2.0.2 release zip;
  package_mac.sh takes them when there, as package_collection.ps1; FindUp turns its "Colourspace ST\\..." names into
  folders with NativeName); VLM-2 with the N501 update (Private/VLM2/nuon.zip from nuon-dome.com): the Metal replay
  against --hd-cpu on effect 52 at 1280x720, never more than one 8-bit step off (the Windows check's standard).
  Verified 2026-12-12 from the app: Neon, the VLM, VLM-2 and Colourspace ST on air in Lightshows, all closed after.
  Neon Rev (a Windows d3d9.dll
  mod) is Windows-only: left out of Progs() on macOS, its resident-synth code in ls_show.cpp behind _WIN32.
- Runs: the launcher (build/lightsynth), Psychedelia, Colourspace, the VLM, Trip-A-Tron (headless + windowed checked
  2026-12-07); VLM-2 builds (vlm2_hd.cpp's SSE2 through sse2neon on ARM), untested without firmware.
- Music (phase 2, 2026-12-07): src/mac_audio.mm = a Core Audio process tap (macOS 14.2+; everything playing except
  this process) through a private aggregate device; music.cpp (both copies) StartLoopback uses it on __APPLE__, else
  a capture device - BlackHole / Loopback / Soundflower if there, or LIGHTSYNTH_AUDIO_INPUT=<part of a name>
  (=tap: the tap only). macOS hands silence to a program without "System Audio Recording" permission, and asks
  only for an app bundle with NSAudioCaptureUsageDescription: tools/make_mac_app.sh -> build/Lightsynth
  Collection.app (a wrapper that execs build/lightsynth); programs the launcher starts inherit it. Bare binaries
  from a shell hear nothing. MAC_AUDIO_DEBUG=1 logs the peak level about once a second. Test from a shell:
  open -n --env MAC_AUDIO_DEBUG=1 --stderr <file> "build/Lightsynth Collection.app" --args --autostart=3
  (the child's log: build/userdata/logs/<id>.log). Verified: launcher and vlm (autostarted) hear music, peaks ~0.5.
- Shaders (phase 3, 2026-12-07): tools/build_shaders_msl.py (brew install glslang spirv-cross; SDL_shadercross's
  route: HLSL -> SPIR-V -> MSL) writes shaders/<name>.msl.h beside each .dxil.h, committed; rerun it after changing
  any .hlsl (src/shaders and tripatron/src/shaders). Bindings as SDL_gpu.h's MSL rules: fragment t/s/b[n] = texture /
  sampler / buffer(n); compute storage buffers shifted per HLSL space (glslang --shift-ssbo-binding per set) so
  they follow the uniform buffer. Entry point main0. Every shader starts with "#pragma METAL fp math_mode(safe)" +
  "contract(off)": SDL compiles MSL source with fast math on, and VLM-2's replay must round as the CPU's (Windows
  builds them -Gis). (A .metallib would need Xcode's Metal Toolchain: xcodebuild -downloadComponent MetalToolchain.)
  src/shader_code.h (+ tripatron copy): LS_SHADER_BYTES(name) / LS_SHADER_FORMAT / LS_SHADER_ENTRY / LS_SHADER_PROP
  pick DXIL or MSL. Verified: CRT++ in Psychedelia, the VLM and Trip-A-Tron (renderer gpu, "crt shader ready");
  VLM-2's two compute pipelines create on Metal (a standalone test) - its pictures untested without firmware, and
  the CPU / GPU match (vlm2test --gpu, Windows-only) not checked on Metal.
- Neon (on 2.0, 2026-12-12): neon_lite, as the Windows package ships it - tools/build_neon_mac.sh = the ReXGlue SDK at
  bd833a2a + patches 0001-0010 (Galaga repo, fixed commit c1522259) + 0011, mac-arm64 preset, installed to
  neon/third_party/rexglue-sdk/mac-arm64 (only its codegen and headers are used now); codegen from
  Private/Neon/dash.xex (neon_manifest.toml / generated/rexglue.cmake put back after: codegen rewrites their
  sdk_version), Tools/trim.py + Tools/lite.py (same results as Windows: 1914 kept, neon_core.xex 48415beb..., 330
  lite functions), then neon/CMakeLists.txt with NEON_TRIMMED + NEON_LITE_ONLY (no emulated / SDK-runtime targets)
  -> neon/out/build/mac-lite/neon_lite (4.9 MB, system frameworks only; the collection's static SDL). macOS parts:
  lite_runtime.cpp (one 4 GB mmap, MAP_NORESERVE - Commit is a no-op; steady_clock time base; SDL message box +
  _exit; ARM: InitHost's FPCR, not the x86 MXCSR value), neon_native.cpp (borderless off-screen window for the
  show, show_frames::Publish before present - --neon_show_frames), native_ui.cpp (Restart = execv), nrender.cpp
  (MSL from src/shaders/neon_*.hlsl via tools/build_shaders_msl.py, entry main0). Verified: 60 fps at 1x, presets
  2 / 9 / 46 drawn (preset 2 beside the v1 emulated Mac build: the same white sky and floor), the Lightshow from the
  app (first frame 0.7 s, on air, crossfades), package's neon --neon_install -> game/neon_core.xex (48415beb...).
  The v1 emulated build (out/build/mac-arm64-release, Vulkan through MoltenVK) is no longer built or packaged.
- App (phase 5, 2026-12-08): tools/package_mac.sh [--public] -> dist/mac/Lightsynth Collection.app (bundle id
  io.github.lightsynth-collection, icon from res/icons/lightsynth.png, ad-hoc signed; ~100 MB). Contents/Resources/
  package/ = the Windows package's layout (launcher, art, manuals, licenses, README, Psychedelia/ Colourspace/
  Virtual Light Machine/ VLM-2/ Trip-A-Tron/ Neon/ with game/ each; local: + Private's dash.xex / nuon.zip,
  --public: neither). The programs write next to themselves, which a signed bundle can't take, so
  Contents/MacOS/lightsynth-start (a script) ditto's the package to ~/Library/Application Support/Lightsynth
  Collection/ when .package-stamp differs (merged: userdata/ and dropped files stay) and execs the launcher there -
  the same process, so the app's System Audio Recording permission covers all the synths. A new bundle id / each
  rebuild's new ad-hoc signature may ask for that permission again; while its prompt is open, creating the tap's
  IOProc blocks (coreaudiod), so mac_audio.mm does that on its own thread. Verified 2026-12-08: all five
  (psy csp trip vlm neon) start from the packaged app, hear the tap, CRT++ on GPU; Trip-A-Tron's first-run install
  lands in Application Support. (Trip-A-Tron's music reaction is off until Start / F12, as on Windows.) Another
  Mac would need a Developer ID + notarisation for a download to open.
- Lightshow (phase 6, 2026-12-08): no window capture (ScreenCaptureKit would need Screen Recording permission and
  shows the recording indicator). Instead src/show_frames.* (POSIX shared memory, two slots of up to 2560 x 1600
  BGRA/RGBA, a seq counter): ls_show.cpp's Launch makes /lsf.<launcher pid>.<n> (and the stick block /lsp...)
  before posix_spawn'ing the synth with --show-frames=<name> (Neon --neon_show_frames) and
  SDL_MAC_BACKGROUND_APP=1 (never takes the front); each synth calls show_frames::Publish(ren) right before its
  SDL_RenderPresent (SDL_RenderReadPixels, logical presentation off around it - Trip-A-Tron), Neon its presenter's
  CaptureGuestOutput after each D3D Present (neon_app::ShowFrame; RGBX forced opaque). The reader updates a
  streaming texture in Poll; the director, mixing and viewer are unchanged. Showcase windows are borderless on
  macOS (platform.h LS_SHOWCASE_WINDOW_EXTRA): macOS pulls a titled window back on-screen (x 20000 -> 232,33), a
  borderless one stays at 20000 and still draws ~56-60 fps there. Neon's window: made borderless + moved in
  OnCreateDialogs (SDL_GetWindows: its only window). A synth that leaves gets SIGTERM and is reaped on its own
  thread (waiting on the main thread froze the mix up to 200 ms). Neon in the show renders at 1x on macOS
  (show_neon_res default "1": reading 2560 x 1440 back every frame cost 60 -> 42 fps). Show pad: show_pad.cpp
  (all three copies) opens the POSIX block. No priorities on macOS (a raised nice can't be lowered back). Verified
  2026-12-08 from build/ with --music: all five on air in turn, transitions, captions ("ON THE MAC"), no late
  frames, every synth gone at the end. Not yet seen: a long show from the app on live music.
- Lightsynth Camera (2026-12-08): the Lightshow as a video call's camera. camera/ (project.yml for XcodeGen; built by
  LIGHTSYNTH_TEAM=<team id> tools/build_camera_mac.sh -> dist/mac/Lightsynth Camera.app, signed by that Apple developer
  team - system extensions can't be ad-hoc signed; xcodebuild -allowProvisioningUpdates
  -allowProvisioningDeviceRegistration):
  the app (Install / Remove Camera; --install) must be in /Applications, the user approves the extension in System
  Settings > General > Login Items & Extensions. Both Info.plists need NSSystemExtensionUsageDescription (sysextd
  rejects a cmio extension without it in ITS plist). The extension (camera/Extension/Camera.swift): one device "Lightsynth
  Camera", a source stream (1280 x 720 BGRA, 30) and a sink stream; sink buffers go straight to the source; no input for
  0.5 s = a "start the Lightshow" card; custom device property 'lsON' ("1" while something watches the source).
  src/mac_camera.mm (launcher): a thread polls 'lsON' twice a second while the show runs; watched -> CMIO sink opened
  (CMIOStreamCopyBufferQueue + CMIODeviceStartStream, stream direction 0), the built-in webcam opened (AVCapture,
  1920x1080 here), Vision person segmentation (balanced: a 512 x 384 mask, 4:3 whatever the camera - stretch it over the
  webcam frame BEFORE filling, else background shows above the head; edge: blur 1.2, x1.6 - 0.45, clamped),
  CIBlendWithMask over the newest mix, sent; no
  App Nap while watched. ls_show.cpp CameraFrame: the mix (no viewer effects / captions) drawn again into a 1280 x 720
  target and read back, 30 a second, only while watched. The collection's Info.plists have NSCameraUsageDescription
  (TCC kills a process without it). While the camera is watched every program's tap (mac_audio.mm) leaves out the call
  apps (Zoom, FaceTime, Teams, Webex, Discord, Slack): the launcher says so through a Darwin notification
  (LeaveOutCalls; its state = the launcher's pid), each program looks the running call processes up by the start of
  their bundle id - the sound comes from helpers (com.hnc.Discord.helper, com.tinyspeck.slackmacgap.helper,
  com.apple.avconferenced) - and changes its running tap (kAudioTapPropertyDescription), again whenever a process that
  makes sound comes or goes. The webcam unplugged or failed: the mix alone, tried again every 2 s. Never a virtual
  camera as the webcam (transport 'virt'; an iPhone says 'othr'). Reinstalling the camera (tried 2026-12-31, macOS 26.6.2):
  a running program sees the old device go but never the new one (CMIO and AVFoundation, run loop or not), so the
  launcher and the call app must be reopened - the camera app says so; replaced while in use, the camera sometimes
  stayed away from everyone until installed again (a higher CURRENT_PROJECT_VERSION).
  'lsON' must be announced (TellWatched -> notifyPropertiesChanged): a running program otherwise keeps the value it read
  first, and a show started before the call stayed on the card. Another developer team builds with its own app id:
  LIGHTSYNTH_CAMERA_ID. My own process can't read cameras (no camera TCC): ffmpeg -f avfoundation hangs;
  the user checks in Photo Booth. Verified 2026-12-08: the user in front of the live show in Photo Booth, cut-out fits; works
  well in a real Zoom call. Not yet: a camera choice (built-in first), the readback is synchronous (occasional 27 ms draw).
- Not yet: Add to Steam, Neon's restart-follow (NewestProcess), all 152 VLM-2 effects GPU against CPU on Metal.
- Windows code stays as it was, behind #ifdef _WIN32. src/platform.h (LS_CORE_EXT / LS_EXE_EXT); src/mac_proc.h =
  the launcher's few Win32 process calls (CreateProcess / WaitForSingleObject / exit codes) as posix_spawn /
  waitpid under the same names; ls_launcher NativeName() turns Progs()' "..\\x\\y.exe" into "../x/y".
- Trip-A-Tron's --wav=<file> WRITES its audio there (use --music= to play a file in).

## Linux port (branch linux-port, 2027-01-01; x86-64)
- tools/build_linux.sh: fetches third_party (each pinned), builds the two cores as .so, then build/ and
  tripatron/build/. linux/Containerfile = the build environment (Fedora 45): podman build -t lightsynth-build -f
  linux/Containerfile linux, then run the script in it. tools/package_linux.sh -> dist/linux/lightsynth-collection/
  (the Windows package's layout; runs from there; refuses .xex / nuon.* / .bin / userdata), linux/build_rpm.sh -> an
  RPM of that tree in dist/rpm/.
- Runs: the launcher, Psychedelia, Colourspace, Colourspace ST, Trip-A-Tron, the VLM, VLM-2, the Lightshow. Neon isn't
  ported yet (its panel is greyed); Neon Rev is Windows-only.
- Music: src/linux_audio.h = miniaudio's PulseAudio backend on "@DEFAULT_MONITOR@" (PipeWire's Pulse server too),
  the default output's monitor; LIGHTSYNTH_AUDIO_INPUT=<source> (pactl list short sources) = another source.
- Shaders: tools/build_shaders_spv.py (glslang + spirv-tools) writes shaders/<name>.spv.h beside each .dxil.h,
  committed; rerun it after changing any .hlsl. The HLSL register spaces are SDL_gpu's SPIR-V descriptor sets as they
  are. Every float result gets NoContraction (the DXIL's -Gis). Entry point main.
- The Lightshow: the macOS port's show_frames; the synths run on SDL's offscreen video driver (SDL_VIDEO_DRIVER=offscreen,
  Vulkan's headless surface), as Wayland lets no program place its window. Containers: --shm-size=1g.
- src/user_data.h: userdata next to the program, or $XDG_DATA_HOME/lightsynth-collection when the program's folder can't
  be written (installed in /usr).
- tools/record_synth.py: a synth's finished picture + a music file -> an mp4, without a window (show_frames, ffmpeg).
- Checked: VLM-2 effect 40 GPU (Vulkan) against CPU: never more than one 8-bit step, 0.23 % of values. Not yet: the other
  effects, Add to Steam, distributions other than Fedora.

## Launcher (lightsynth.exe -> LightsynthCollection.exe)
- src/ls_launcher.cpp (process / focus handling from the Tempest Collection's launcher) + src/ls_view.cpp (3:4 cover
  panels, pixel font, warp). Entries in date order: psy, csp (next to the launcher, --from-launcher), cst
  (Colourspace ST: tripatron.exe --program=YAK.PRG; greyed if that exe lacks "colourspace_st" or the disk
  colour_space_llamasoft.msa isn't found - FindUp: Private\ in the repo, Trip-A-Tron\game\Colourspace ST\ in a
  package), trip (tripatron.exe --program=TRIP.PRG), vlm, vlm2 (VLM-2\vlm2.exe), neon (neon.exe), nrev (Neon Rev), the Lightshow,
  ALSO BY LLAMASOFT. The forks' exes:
  settings trip_exe / neon_exe, else Trip-A-Tron\ / Neon\ next to the launcher, else ..\tripatron\build\tripatron.exe
  and ..\neon\dist\Neon\neon.exe. Programs start in their own folder; missing exes / cores / disks grey the panel
  with what's missing.
- Backgrounds: one small light synth per program played by music.cpp (setting react), calm drift in silence: psy =
  blocky four-way mirrored star trails in C64 colours, csp = mirrored lightform rings, cst = ST-pixel dashes at a wandering light's
  four- / six-way images (the symmetry flips on strong beats) in a turning feedback, coral, trip = spinning polygon /
  star feedback, vlm = spectrum ring in a zooming feedback, vlm2 = a four-way mirrored Lissajous figure of dots in
  a turning feedback (teal into violet), neon = inward tunnel, beat rings, nrev = a lime grid rippling by band in
  an outward, turning feedback, a magenta ribbon brighter on the beats.
- Neon Rev (nrev; the same as neonrev\start_neonrev.bat): our d3d9.dll (setting neonrev_dll, else Neon Rev\ next to
  the launcher, else ..\neonrev\build) + the user's Gridrunner Revolution (setting grrev_dir, else FindRevolution:
  every Steam library in libraryfolders.vdf with appmanifest_27810.acf -> steamapps\common\<installdir>); greyed
  "Gridrunner Revolution needed" without it. A: NeonRevInstall (the folder's d3d9.dll kept as
  d3d9.dll.before-neonrev / -none, ours in, neonrev_launcher.txt = our pid: its menu then says "Return to
  launcher"), steam://rungameid/27810, then waits (up to 2 min, "STARTING NEON REV THROUGH STEAM...") for
  GridRunnerRev_PC.exe and follows it as any program; when it ends NeonRevRestore (retried every 250 ms: the DLL can
  stay locked a moment; still failing -> tried every 2 s from the main loop; returns false and logs "NOT put back").
  Refused while the game runs. At start a leftover (a cut-short run, the game not running) is put back. Bug fixed
  2026-12-11 (reported with the Gridrunner Collection's helper in the folder): one failed copy, its error overwritten,
  left our DLL in for every later start. Our DLL also repairs a leftover itself (neonrev\CLAUDE.md RepairLeftover):
  side files d3d9.dll.neonrev-old / -chain, removed by NeonRevInstall / NeonRevRestore. Tested 2026-12-06 (--autostart=6; 7 since Colourspace ST's panel): game
  running 1.5 s after Steam was asked, folder put back after. In the Lightshow since 2026-12-06 (below: resident).
  The Deck (2026-12-12, reported: with the Gridrunner Collection installed too, Neon Rev started the plain game): the
  game runs in Steam's Proton prefix for it, so our pid in neonrev_launcher.txt means nothing there and the DLL's
  RepairLeftover took every run for a leftover. Now the launcher writes that file again every 2 s while the run is its
  own (NeonRevHeartbeat) and the DLL takes a file written in the last 20 s for a live owner (FileFresh); the launcher
  follows the game in Linux's process list (LinuxProcessRunning, Z:\proc - from the Gridrunner Collection; RevRunning
  for every "already running" check), and greys the panel "setup needed" until Revolution's Steam launch options name
  d3d9 (WINEDLLOVERRIDES="d3d9=n,b" %command% - SteamLaunchOptions). Tested on Windows only: the DLL in a scratch
  folder (fresh file + dead pid = Neon Rev; 2 min old = repaired), the panel with LAUNCHER_FAKE_WINE=1 +
  LAUNCHER_NO_REGISTRY=1 + a fake STEAM_COMPAT_CLIENT_INSTALL_PATH (LAUNCHER_PROC_DIR replaces Z:\proc).
- X (keyboard H) = the history card (Prog::card). Y (keyboard M) = the manual reader (lsview::DrawManual; >= 82
  columns, long lines wrapped with their indent; up / down + held repeat, left stick smooth, left / right page,
  LB / RB ten pages, Home / End; position kept per manual). manuals\<id>.txt next to the launcher, else
  Private\manuals\: cst.txt = SPACE.TXT from Colourspace ST's disk, csp.txt = Colourspace's manual from Antic's disk B (Colourspace B.atr is a DOS 2 disk with a doc
  reader + DOC.000 / DOC.001, extracted by following the DOS 2 sector chains), trip.txt = MANUAL.TXT from
  Trip-A-Tron's folder (Piku's 2003 transcription), neon.txt = minotaurproject.co.uk/x360manual.php + 360m1-4.php
  (fetch with plain http), paragraphs rejoined, cp1252 quotes fixed, pictures left out. Psychedelia and the VLM have
  none yet. Test: --manual=i --scroll=k.
- Add to Steam (from the Tempest Collection): src/steam_shortcut (keep alike: binary shortcuts.vdf of the most
  recent account, grid art <appid>p / .png / _hero / _logo) + SteamRoots (registry or Proton's
  STEAM_COMPAT_CLIENT_INSTALL_PATH), HostPath, SteamExePath, FindProcess, RunDetached. The settings menu's LAUNCHER
  entry ("Add to Steam", or "Steam library art" once it is in Steam; not shown without Steam, nor on the Deck before
  it is in Steam) and the key S. Not in Steam yet: Steam running -> "choose it again" within 6 s, then steam.exe
  -shutdown, the entry "Lightsynth Collection" + art written, Steam started again. In Steam already (always on the
  Deck): the art only. Art: tools/steam_art.py -> Art\steam\ (capsule 600x900: the nine panels in rows of 3; wide
  920x430: in a row; hero 1920x620: the carousel, the middle one largest; logo, icon_256); the package copies
  it to steam_art\. Tests: --steam-button, LAUNCHER_NO_REGISTRY=1 +
  STEAM_COMPAT_CLIENT_INSTALL_PATH=<fake root with userdata\<id>\config\localconfig.vdf> +
  LAUNCHER_STEAM_NOT_RUNNING=1 (never closes a real Steam), LAUNCHER_FAKE_WINE=1.
- ALSO BY LLAMASOFT: the last panel (id "more"; no card / manual; IsSynth() keeps it and "show" out of the synth
  counts and the Lightshow). A opens the list (lsview::SetMore / DrawMore): Jeff's Steam games, then FREE ON GITHUB
  (the Tempest Collection, Minotaur Project Remastered, OpenMinotaur, Llamasoft on the Atari). A on a row:
  steam://store/<id> when Steam is registered or under Wine, else the https page; GitHub pages in the browser
  (Wine: steam://openurl/). Art: tools/more_art.py -> Art\panels\more*.png (inputs in Art\more_src). Tests:
  --more=N, LAUNCHER_DRY_URL=1 (A logs the link).
- Neon's dashboard file: the panel is greyed ("dashboard file needed", what to drop and where to get it) until
  neon.exe's file is found (NeonDataFound: neon_core.xex for the trimmed neon.exe, or dash.xex, in game\ / its
  folder / Private\[Neon\] up the tree - so inside the repo a package always finds Private\Neon\dash.xex: test the
  greyed panel unpacked elsewhere); a missing one also keeps Neon out of the Lightshow. Dropping dash.xex or the
  Internet Archive's zip on the window (SDL_EVENT_DROP_FILE; test: --drop=<file>) runs neon.exe
  --neon_install=<file> on a thread: it writes only Neon\game\neon_core.xex (1.3 MB), then the list reloads on Neon
  ("NEON IS READY" or the error).
- VLM-2's data: vlm2.dat comes with it (next to vlm2.exe, in its game\, or Private\[VLM2\] up the tree); the panel is
  greyed ("firmware needed") only when neither that nor nuon.zip / NUON.CD / nuon.bin is found. nuon.zip, the
  Samsung's (www.nuon-dome.com/n501firmware.html), is an extra dropped here, then chosen in VLM-2's menu
  tree (FindUp). Drops go through DropInstall (the old NeonInstall, generalised): tries in turn until one exits 0 -
  .zip: vlm2.exe --install= (exit 2 = not the firmware) then neon.exe --neon_install=; .cd / .bin: VLM-2; .xex:
  Neon. vlm2.exe --install copies the file as it is to game\nuon.zip / NUON.CD / nuon.bin after LoadFirmware accepts
  it. The list reloads on the one that took it ("VLM-2 IS READY"). Logs: userdata\<id>_install.txt.
- Icons: tools/make_icons.py -> res\icons\*.ico, in each program's accent colour (launcher a five-colour pinwheel,
  Psychedelia mirrored trails, Colourspace lightform rings, Trip-A-Tron a turning star, VLM a spectrum ring, VLM-2 a
  Lissajous figure (teal into violet), Neon a tunnel, Neon Rev a bent lime grid with a magenta ribbon); res\<name>.rc
  (icon + version info; Colourspace ST has none of its own: it is tripatron.exe); copies in tripatron\res, neon\res and neonrev\res (neonrev.rc: built into its d3d9.dll).
- Panel art: tools/launcher_art.py -> Art\panels\ (git-ignored): psy / csp covers, cst from a CRT++ window shot of
  tripatron.exe (logs\art\cst_1300.bmp), trip cut from a scan, vlm from a
  vlm.exe shot, neon from a neon.exe window capture, nrev from a full-screen shot of Neon Rev (logs\art\nrev_44.png)
  (how they were taken is in the script).
- Tests: build\lightsynth.exe --shot=x.bmp --frames=N --select=i --card=i --scroll=k --music=logs\test120.wav
  --menu; --autostart=i logs the start / focus / exit on stderr. From PowerShell use Start-Process -Wait (WIN32).

## Packages (tools/package_collection.ps1)
- Default -> dist\LightsynthCollection\ (a local copy, never published: Neon's neon_core.xex made from
  Private\Neon\dash.xex, settings seeded from Private\seed): LightsynthCollection.exe, README.txt
  (tools/package_readme.txt), art\, steam_art\, manuals\, licenses\, userdata\ (the launcher's); each program in its
  own folder - Psychedelia\, Colourspace\, Virtual Light Machine\ (exe, core DLL, game\ with its disk, system\,
  licenses\, userdata\), VLM-2\ (vlm2.exe, game\ with vlm2.dat, + Private\VLM2\nuon.zip in the local copy only, licenses\ + 
  VLM2-Nuon-MIT.txt + miniz-LICENSE.txt), Trip-A-Tron\ (+ game\Colourspace ST\colour_space_llamasoft.msa, public too),
  Neon\, Neon Rev\ (d3d9.dll + licenses\; nothing of the
  game). Without -SkipBuild it builds all four (ours, tripatron, neonrev, Neon's packager). userdata folders survive repackaging.
- -Public [-Version 2.0] = the release: dist\public\LightsynthCollection\ made fresh (empty userdata, no seeds;
  Trip-A-Tron installs itself from TRIP1.TOS on first run), the four disks in, Neon\game\ and VLM-2\game\ empty,
  README without the "Don't share it" line, a scan (fails on .xex / .bin / .pdb / .log / .zip or userdata files;
  warns on local paths - the exes carry only source / PDB paths of the build machine), then
  LightsynthCollection-<v>.zip (2.0: 38.8 MB). Verified from the unpacked zip outside the repo (2.0, 2026-12-11,
  Windows-only PATH): Neon and VLM-2 greyed with the instructions, --drop of dash.xex / nuon.zip makes each ready,
  all seven exes run (version info 2.0) and the Lightshow puts them on air.
- Every DLL we ship must import only Windows DLLs: objdump -p <dll> | grep "DLL Name"; test launches with MinGW /
  Git\usr / Strawberry off PATH (a core once imported libwinpthread-1.dll, found only through Git Bash's PATH).

## One settings menu in all six
- Every program shows src/menu.cpp's menu (+ Kind::Info rows = Page::Info(label, text), never selected): Resume /
  the program's sections / CONTROLS (Info rows: the fixed controls, then the Buttons fold) / PICTURE / Return to
  launcher. Accent = the program's colour (psy green, csp orange, trip gold, vlm pink, vlm2 teal, neon blue). Tests:
  --menu=F opens it (every section) at frame F (psychedelia / colourspace / vlm / vlm2, with --winsize +
  --frameshot).
- Trip-A-Tron: tripatron\src\lsmenu.cpp/.h (this menu.cpp renamed), with --from-launcher=lightsynth. Neon: neon\src\
  lsmenu.cpp/.h with ImGui drawing (neon\CLAUDE.md). Neon's render resolution auto rounds down (1080p -> 720p);
  resolution / API changes restart Neon with exit code 75 - the launcher (kRestartedCode) then follows the newest
  process of that exe.

## The Lightshow (src/ls_show.cpp, the director)
- A panel (id "show": lilac; background = the seven backgrounds in turn; cover = the seven panels as slanting bands).
  mix_capture.cpp: Windows.Graphics.Capture (C++/WinRT, Windows SDK 10.0.26100) captures each synth's window on the
  GPU into an SDL texture, cropped to the client area (DWM extended frame bounds). The renderer must be "direct3d11"
  with SDL_HINT_RENDER_DIRECT3D_THREADSAFE (else the free-threaded frame pool fails with E_NOINTERFACE; any other
  renderer and the panel says "can't run on this PC"); COM is MTA (CoInitializeEx before SDL). Captures stay live
  while covered or off-screen (past the virtual screen's right edge, WS_EX_TOOLWINDOW, bottom of the z-order).
- One synth on air, the next started its warm-up + 3 s before it is due (Warmup(): VLM / VLM-2 3, Neon / cst 4, csp 7,
  psy 8, trip 10 s), off-screen 1280x720, own userdata (userdata\lightshow\), all in a job object (killed with the show or
  the launcher). Order: a shuffled bag (all come round before any repeats, never the one on air). After
  show_seconds (default 40) it waits for a moment (sections as performer.cpp): drop = burst (new one added at full,
  old fades 2 s) or a 0.8 s iris, breakdown = a duet, phrase (16 beats) = one of cut / burst 1.5 s / crossfade 3 s /
  lighten 4 s / wipe 1.2-2.4 s, > 16 s waiting = crossfade or wipe on a beat, > 24 s or silence = 5 s crossfade.
- Neon Rev is resident (Synth::resident, 2026-12-06): Steam starts the game, one copy, so the show asks for it once
  as it begins (ShowPool's start(): refused if the game runs already - it sits that show out; NeonRevInstall +
  neonrev_show.txt "launcher / pos / size / pad" + steam://rungameid/27810), finds GridRunnerRev_PC.exe on the
  starter thread (up to 2 min), and keeps it between its turns (Retire -> g_resident, below normal; Pick takes it only
  from there, ready - one failure and it is out). End: WM_CLOSE / terminate + NeonRevRestore on a thread; the
  launcher's exit waits for it (lsshow::Finish). Its window is ON the primary screen (0, 0), bottom of the z-order,
  behind the show - not off-screen as the others: Direct3D 9 presents only what lies on a screen, and off every
  screen the capture was the window's blank white (the game's own frames fine: DLL setting show_probe = N saves the
  back buffer every N s). Its DLL in showcase (neonrev\CLAUDE.md): windows in that place and never activated
  (CreateWindowExA / ShowWindow / SetWindowPos hooked - the first test's game took the front for its 9 s load, and
  ForceForeground's AttachThreadInput to it froze the show 9 s; ForceForeground now only attaches to a window that
  answers WM_NULL within 20 ms). Tested 2026-12-06 (--show-only=nrev,vlm2): on air, its picture right, no late
  frames, the front kept, the folder put back at the start (a leftover) and at the end. The Steam overlay / Discord
  would draw into its picture (README: turn the overlay off for the game).
- Every layer is DrawLayer: a texture added (ONE/ONE) or MAX-blended (lighten), whole or as a 64x36 mesh whose
  vertex colours carry a weight (WipeWeight: soft edge 0.15; left / right / down / up / diagonal / iris / doors /
  shutters). Duet = both on (added 0.7 each, or lightened) after a 2.5 s way in, until a drop (0.4 s out), a phrase
  after 8 s, or 20 s (2.5 s out). A bright Neon tends to dominate a lightened duet.
- Captions (lower third, show_captions) 1-7 s after a change; "PLAY SOME MUSIC" after 4 s of silence. A synth that
  dies or has no window in 30 s is replaced (two failures: out of the show). B / Back / Esc / Backspace / a click
  end it (not in its first 0.5 s); while a new synth window may have taken the front (3 s) the launcher takes it
  back.
- Showcase mode (each program's --showcase): no pad, no keys, no menu, no text (Psychedelia / Colourspace draw only
  Title::show_crop of the core's frame: Psychedelia 320x192 at (32, 35) - without its message row; Colourspace
  320x184 at (10, 25) - without the status line), the music in charge, a random preset / effect once running.
  --showcase-fit=fill (default: 4:3 covers 16:9, top and bottom cut) | whole (bars); launcher setting show_fit.
  Trip-A-Tron's --showcase clicks through its title (performing at ~frame 153); Neon --neon_pad=0 +
  --neon_preset=<a new one each start, none of the last 12>.
- No blip at a new synth: nothing on the drawing thread waits on another process. Each synth puts itself off-screen
  (--showcase-pos=X,Y; Neon --neon_showcase_pos): the SDL programs create their window hidden +
  SDL_WINDOW_NOT_FOCUSABLE, set WS_EX_TOOLWINDOW themselves (not SDL_WINDOW_UTILITY: an owned window, which the
  launcher's search skips), place, then show; Neon moves itself at frame 30 (moved before its D3D12 graphics start,
  its capture stays black) and is cloaked (DWMWA_CLOAK) until then. The launcher only reads the window's place,
  captures once it is off-screen and >= 2 s old, moves a window that stays on a screen > 3 s with
  SWP_ASYNCWINDOWPOS; CreateProcess and the capture's setup (mixcap::Source::StartAsync) run on worker threads.
  Priorities: synths BELOW_NORMAL, NORMAL once on air; the launcher ABOVE_NORMAL during the show; the mixer's D3D11
  GPU thread priority +7 (IDXGIDevice::SetGPUThreadPriority). Diagnostics: stderr "launcher: late frame ... the
  frame before: events / viewer / front / update / draw (notes ...)", "the front is now ...", events that took
  > 30 ms and every pad / joystick / focus event ("launcher: S: event 0x..."). The launcher keeps its pad from the
  pad events (SDL_GetGamepads every frame stalled 100-250 ms while synths started).
- Neon's render resolution in the show: setting show_neon_res: neon (default: Neon's own render_scale) or 1 / 2 / 3.
- The viewer (lsshow::Viewer / Play; the first pad + keys; sliders spring back): left stick X = size (pow(2, x):
  smaller = mirrored tiles, a kaleidoscope), Y up = glow (copies 1.04 / 1.12 / 1.25 as a halo), Y down = echo
  trails (two render targets in turn: the last trail x0.78-0.95, 0.4% bigger, 0.12 deg turned, MAX-blended under
  the mix), RT = light pulses (beats flash + punch in 6%, a press fires one), LT = jitter (a beat kick 3% of the
  width + a small wobble, R / G / B parted). Eased: rise 0.05-0.12 s, back 0.5 s. X = freeze (per effect the
  stronger of frozen / stick); A = hold (the director stops changing; the next one still warms up), again = move on
  at the next beat or 1.5 s. Marks top right (lsview::DrawShowMark), the controls hint under the first caption.
  Nothing touched = drawn straight to the screen; else the mix goes into a render target and Compose() draws it.
  Tests: --show-play=S:hold|freeze|lx=v|ly=v|lt=v|rt=v.
- Each synth's own touch: a shared block per synth (src/show_pad.h, neon\src\show_pad.h: keep alike;
  "Local\LightsynthShowPad_<launcher pid>_<n>", made before the process starts; --show-pad=<name>, Neon
  --neon_show_pad) written every frame (on_air, sticks, held). The launcher gives it only to an exe whose text has
  "show pad: %s" in it (Neon: the option's help text). Right stick: Psychedelia / Colourspace = the four pushes;
  VLM = the Jaguar d-pad with vlm_mode ($1AE02A) = 1 (symadj moves the interactor pixcon / piycon only in VLM mode;
  about 40 of 72 effects follow it); VLM-2 = its stick (parameters 1 / 2), added to the pad's (vlm2_menu StickSum;
  149 of 152 effects change with it: VLM2_STICK=x,y in vlm2test --engine); Trip-A-Tron = the spirograph or a
  starfield's flight; Neon = both sticks are its
  camera (the mixer's size / glow ease to none while it is on air). Held (A): VLM / VLM-2 no auto change, Psychedelia /
  Colourspace full music -> pulse, Trip-A-Tron no scene / palette / effect changes.
- Tests: build\lightsynth.exe --lightshow --music=logs\drop.wav --show-len=12 --show-quit=90 --show-shot=S:x.bmp
  --show-tr=cut|crossfade|burst|lighten|duet|wipe[:shape] --show-only=trip[,psy] --show-full; LS_SHOW_NO_POS=1;
  stderr "show: ..." lines. With --music each synth plays the file from its own start (out of step; real use is
  all of them on the live loopback). build\mixtest.exe (src/mix_test.cpp): the two-synth experiment it grew from
  (--a= --b= psy|csp|vlm|trip|neon, --auto, --seconds, --shot=S:<bmp>, --fade=0|1, --visible).

## CRT++ played by the synths (Psychedelia, Colourspace, the VLM)
- crt.h Live / SetLive / FeedColours (not in the Tempest Collection's crt.cpp), on top of the crt_psy_* settings;
  crt_psy_live = 0 turns it off, crt_psy_follow = 0 keeps the set tint (crt_psy_follow_shift turns the followed hue).
  Only in CRT++ (crt 2). Trip-A-Tron's CRT is its own copy.
- The player's right stick only (play::View source 1; the music never moves the trails): right Pulse = trail colours
  turn (+0.45 rev/s) and tint stronger; left Slow-mo = long trails (x8, lower threshold); up Rush = trails surge
  outward (zoom +2.6); down Shrink = pulled inward, spiralling (zoom -1.8, twist 2.2 rad/s). Eased: up 0.15 s,
  back 0.5 s. VLM: its right stick does the same.
- Centre: psy_trail.frag.hlsl zooms / turns about Params.centre - the real cursor (play::ReadCursor, mapped through
  Title::show_crop), eased 0.08 s, a wrap taken at once; the VLM stays centred. A new preset / effect = a burst
  (feed x2.5, zoom kick, ~0.25 s); a new symmetry flips the twist. Colour: FeedColours, every 4th pixel: the bright
  (> 0.25), saturated (> 0.3) pixels' mean hue vector, eased ~1 s; a rainbow moves it slowly; little colour = keep.
- tools/build_shaders.py (dxc from the Windows SDK; *.frag.hlsl pixel shaders, *.comp.hlsl compute shaders built
  IEEE-strict, -Gis): rebuilding changes the bytes of untouched shaders with another dxc - --only=<name>[,<name>]
  rebuilds just those; only commit the ones changed.

## Virtual Light Machine (vlm.exe)
- Two builds of one source (vlm_main.cpp, vlm_fx.cpp): vlm.exe = native only (library vlmnative: the engine, no
  emulator, imports only Windows DLLs; shipped, MIT-0) and vlmcheck.exe = + VLM_WITH_EMULATOR: the Virtual Jaguar
  core (host.cpp, vj_core), --engine=emulated, vlm_blitcheck and every check below (VLM_BLITCHECK / MACHINECHECK /
  PICCHECK / PADCHECK, --plain-blit, --core, --key, --wav, --ramdump, --crytest). Every check runs as
  build\vlmcheck.exe --engine=emulated ... (the history below says vlm.exe: read vlmcheck.exe).
- VirtualLightMachine.jag (mwenge's build, MD5 0c29604b...) = the Jaguar CD boot ROM: CD BIOS + CD player front end
  (cdfront) + the VLM core. We don't emulate the CD player: vlm_cart.cpp takes the core out (cdboot1.s's copy loop:
  lea vlm,a0 / lea $192000,a1 / lea vlmx,a2; 110508 bytes) and builds a cartridge in memory: the original header, a
  stub at $802000 that copies the core to $192000 and jumps to vlm.s "audio" ($19203E, the audio-reactive mode
  cdfront starts). VLM_ENTRY=192000 (tests) starts "free" instead (the Jaguar logo demo).
- Audio in: VLM's DSP (Ian's FFT, ians.s data_array -> $F1B97C) takes samples from the I2S port in slave mode (SMODE
  $14), where the CD drive delivered CD audio. Core hook vjHostLineIn (jerry.c, the slave branch of
  JERRYI2SCallback: 44.1 kHz) hands it pairs from a queue the host fills each frame from music::PullStereo (~735 a
  frame, never more than 3 frames queued). The core's own audio output is dropped (the PC already plays the music).
- DSP patch (vlm_cart.cpp): the I2S handler discards every sample while a "data track" flag (alternate r13 bit 30)
  is set; only the CD subcode reader (BUTCH $DFFF1A) clears it, never without a CD. $F1BC5A "jr eq" D4A2 -> "jr
  always" D4A0. Without it: a black picture (CRY pixels with intensity 0) though everything ran.
- Effects (vlm_fx.cpp): bank / effect written as VLM's keypad code does (setbth): imatrix $1AF068 (bank, 0-based),
  skid $1AF05E (1-9), action $1AE524 = gm $196814; only while action is 0. Banks 1-9 + the hidden bank 10 (the
  splash screen's; mwenge SECRET_EFFECTS.md), setting hidden_bank. The keypad still works the Jaguar way (hold *,
  bank digit, effect digit, let go) via the number row / - (*).
- Names: VLM never had any (the Jaguar CD manual: the readout is "bank-effect"), so ours, from frame sheets of all
  90 (vlm_fx.cpp kNames; Name() = "3-8  Psychedelic Vortex"). Chance (auto change, random, the Lightshow) picks from
  banks 1-8 only (vlm_fx kChanceBanks): bank 10 shows the Jaguar logo over every effect, bank 9 is near black here
  (effects 1-4, 7, 8 have feedback window dvf_ws_x 0 in banks.s, but 5, 6 and 9 have one and 5 / 6 are fully black
  - real VLM or our emulation: not known). Six more mostly-black effects are left out of chance (vlm_fx::Dark: 3-1,
  6-1, 2-3, 1-9, 6-6, 7-8). The d-pad still reaches all.
- Controls (vlm_menu.cpp): d-pad left-right = effect, up-down = bank (repeat when held); left stick = the Jaguar
  d-pad (VLM's interactor: "Steer the effect"); right stick = CRT++'s trails; Y random; LB / RB
  effect; Start auto change on / off; A B X = Jaguar A B C (VLM's envelope triggers); Back / Esc menu; F11. The
  first touch of the left stick or A / B / X turns VLM mode on (toast; off again at a restart) - not from the start:
  VLM mode centres the interactor, which changes the resting picture; scripted --press of a direction / a / b / y
  counts as a touch. Keys:
  arrows, R, Space, Z X C, number row. Auto change (auto_fx): off / 15 / 30 / 60 (default) / 120 s / 32 beats, random
  or next (auto_order); not while silent. The last effect is saved. Toast with the name.
- Look: CRT++ by default, native 326 x 240, 4:3 as big as fits. Frames keep running while the menu is open.
- Speed: 2.7 ms a frame headless (was 6.0), the picture bit-identical on all 90 effects. (1) The core's
  risc_idle_skip on: the DSP's waits; the GPU polls a flag ($F03A88: load / cmpq / jr, ~58% of its instructions),
  and the core's GPU skip had failed its gate (VLM starts the GPU with G_CTRL = $11; gpu.c now stores bit 3 only
  when GPU_SINGLE_STEPPING is off). (2) vjHostPlainBlitFast (blitter_mmio.c): plain 16bpp blits (no Z / compare /
  clip / gouraud) that stay phrase-aligned run on a tight loop; all others on the accurate Midsummer blitter. VLM's
  clears (cmd 00010200, 384x384) and intensity-shaded feedback copies (41802E01, ~328x269) are ~95% of its blitter
  pixels. The core's whole fast blitter smears 22 of the 90 effects (scaled / rotated feedback), and unaligned
  shaded copies differ by a phrase - hence the alignment rule. VJ_PLAIN16_VERIFY=1 runs each routed blit on both
  engines and logs any difference to plain16_verify.txt. Tests: --plain-blit=0,
  --core=virtualjaguar_risc_idle_skip=disabled, --core=key=value. Not yet measured on a Steam Deck.
- Tests: build\vlm.exe --headless --frames=N --music=logs\test120.wav --userdata=logs\ud --shot=F:x.bmp
  --cmd=F:next|prev|bank+|bank-|random|auto --press=F:a|b|y|start|select --key=F:0-9|*|# --set=fx_bank=<0-9>
  --set=fx_effect=<1-9> --set=auto_fx=0; VLM_DEBUG=1 logs the 68K / GPU / DSP PCs, the effect, pixcon / piycon /
  pad / mode every 60 frames. Window: --winsize=WxH --frameshot=F:x.bmp (quits after). Silence = black picture.
- Not done: file playback / drag and drop, the edit mode (Pause; mwenge's hack), why bank 9 is dark.
- Native VLM (PLAN.md "Next phase"): VLM_BLITCHECK=1 vlm.exe --headless --plain-blit=0 ... checks our model of beta's
  feedback blits (src/vlm_blitcheck.cpp) against the core's accurate blitter, blit by blit (core hook
  vjHostBlitDone); "blitcheck: bad ..." lines and a tally at the end. All of beta's blits are exact (both kinds, all
  90 effects): rotate / scale 41802F41 and the straight phrase-mode copy 41802E01, whose lines end on the next phrase
  boundary (x + n rounded up to 4) before the step is added. VLM_BLITCHECK=probe also re-runs the core's engine on a
  test pattern (BlitterStateSave / Load, BlitterMidsummer2) and prints each kind of straight copy's per-line spans.
  "betacheck": while beta's code is in GPU RAM, each of its blits (00010200 / 41802F41 / 01800F41 / 41802E01) is
  predicted by src/vlm_beta.cpp (Run: the fxobj at GPU r18 + $F03F44 / $F03F54 -> the blits, register by register)
  and compared: all exact (PLAN.md). VLM_GPUDUMP=<file> saves GPU RAM at the first turned copy (jrisc_dis.py;
  note it prints shlq's raw field, 32 - n). beta's code sits at $F03000 (absolute jump targets; the listing's
  comment offsets are 8 more). "paramcheck": omega's per-fxobj parameter update (src/vlm_params.cpp; omega resident
  at $F03A78, update $F03BB2..$F03DBE) run by our model at its start and compared at its end - all exact.
  "audiocheck": psi's music analysis (src/vlm_audio.cpp: the DSP's FFT -> 64 held bins -> avbank's 5 bands -> the
  levels at envvals $1E80B4 and trig $F03F3C), predicted from psi's state at $F03000 + each FFT long as the GPU
  loaded it ($F03046), compared at $F03096 - all exact. VLM_PSIDUMP=<prefix> saves GPU + DSP RAM at psi's start.
  "alphacheck": alpha (src/vlm_alpha.cpp: modes 0 starfield / 2 sheet / 9 wave figure, mirrors, dot kinds) run at
  the module's start, the screens + fxobj compared at its return to omega ($F03B40 echo, $F03BB2 live) - all exact.
  VLM_MODULES=1 lists the modules each effect runs; VLM_MODDIFF=<module> what a module writes; VLM_MODDUMP=<file>
  its code.
  "framecheck": whole frames by src/vlm_frame.cpp (omega's loop: echoes, live runs, updates, psi; vlm_blit.cpp
  does the blits) on a copy of RAM saved at the frame's start ($F03A90), compared at its end ($F03DEC). Every module
  is modelled: alpha, beta, delta, sigma, theta, epsilon (alpha's plotter: src/vlm_plot.h), gamma (Gouraud
  triangles: vlm_blit::Gouraud, "gourdcheck" checks each span against the core). tools/vlm_sweep.sh [song] [frames]
  = framecheck over all 90 effects: 17287 of 17295 frames identical with two songs (the 8 others: the first frame
  after a change into 10-4..10-7, the 68K still unpacking the effect after the snapshot). Core hook
  vjHostGpuHook / vjHostGpuHookPc[8] (gpu.c: called before the GPU runs a listed address; the idle skip is off
  while set - no change to the picture).
  "fftcheck" (always on with VLM_BLITCHECK): the DSP's FFT (src/vlm_fft: every 7th line-in pair, mono (l >> 4 +
  r >> 4) >> 1, 256 samples, a 256-point FFT in 8.8 twiddles with the DSP's 32 x 16 split products, |re| + |im| of
  128 bins at $F1B030) - each run's samples ($F1BA60) through our Transform, compared at its end ($F1BC30): all
  exact; where the samples came from in the music: every 7th pair, 23 kept samples dropped while it computes
  (vlm_fft::Feed). Core hook vjHostDspHook / vjHostDspHookPc[2] (dsp.c / dsp_exec_untimed.h, as the GPU's).
  The 68K side (src/vlm_machine: Machine = RAM + GPU RAM, a Bus): Boot(core, bank, effect) - the core at $192000
  (vlm_cart::Info::core; size + FNV-1a checked), screens $7700, the wave tables from the sine table, six default
  sub-effects (ifxobj's stores replayed from its own code at $193036), the delay lines, the bank, theta's empty list,
  the cube, the GPU's variables; Select = gm (the bank's 9 effects, each (skip, byte) pairs on the one before, the
  first on the defaults; av1 $19B0F8) + skidoo (the list, each oscillator's wave table by mode, the interactor block
  from sub-effect 0 +$380, delay lines reset); Swap after each frame. Nothing else the GPU reads changes between
  frames (VLM_68KDIFF=1 lists what the 68K changes; VLM_READMAP=1 every address a frame reads before writing it).
  "machinecheck": VLM_MACHINECHECK=1 boots ours on the emulator's first frame and compares area by area (identical
  but 3 image bytes: the DSP's "initialised" flag, our line-in patch), and checks each unpack (89 of 89 exact);
  =chain also runs every frame on our own RAM from boot, compared at its end (the 68K's own areas left out): all
  90 effects, two songs, 8661 of 8662 frames exact (the other: vlm_fx choosing the same effect again at start,
  inside one frame); an effect change the emulator makes mid-frame is taken over. VLM_RAMDUMP=F:<file> (relative
  path) saves RAM + GPU RAM at the F-th frame's start; VLM_WHERE=1 prints the frame's pointers.
  The picture (src/vlm_picture: the shown screen from (24, 69), 326 x 238 + 2 black rows, scaled by 2^skale
  $1AF06C; the Jaguar logo = beastie 3 from delta's mode 3; skale / logo one frame late; CRY -> RGB a 256 x 3 table
  measured with vlm.exe --crytest=F): VLM_PICCHECK=1 vlm.exe --headless ... compares it with the core's picture
  each frame - 8992 of 8996 (the 4: first frames after a change into a scaled effect). --ramdump=F:<file> = 2 MB
  of RAM after frame F.
  The native loop (src/vlm_engine): setting engine = native (default) | emulated, --engine=. Music ->
  vlm_fft::Feed -> at the blank Machine::Select or vlm_pad::Blank -> vlm_frame::Frame -> Swap -> the picture; 0.6 ms
  a frame (the core 3.1). The pad (src/vlm_pad: symadj - the A / B / C envelopes into envvals +14 / +12 / +10, and
  in VLM mode the d-pad's inertial pixcon / piycon -> px / py): VLM_PADCHECK=1 vlm.exe --headless (with
  VLM_VLMMODE=1 = VLM mode from frame 30, --press=...) runs it on the RAM before each emulated frame with the pad
  the core read (the frame before's) and compares - all but 1 of ~15000 blanks exact, allowing the emulator's own
  timing (a pad read a blank early; every 720 frames a frame with two blanks, then one with none).
  Widescreen (native only; setting widescreen = 1 default, the PICTURE menu; --aspect=W:H headless, --cmd=F:wide=N):
  src/vlm_geom - the screens become canvases ex columns / ey rows wider around the same coordinates (logical (0, 0)
  unchanged: mirrors, centres, effect data as they were), $400000 up (Machine::SetGeometry, pictures carried over).
  The plotters (vlm_plot, sigma, delta), the blitter model (a 384-wide window = the canvas, logical clipping) use
  it; beta grows a feedback window to the canvas's edges on each side that reaches the 4:3 view's (scaled by skale,
  16 view pixels' tolerance: the enlarged effects stop 2-6 pixels short) with the same per-pixel sampling (start
  moved back by whole steps, each line's true advance kept). Engine::SetWide(side): side columns more each side of
  the picture (SideFor: the window's aspect; pixel aspect (4/3) 240 / 326; up to 320 = ~4:1), a square canvas of
  the view + 58. ex = ey = 0 at 4:3: the checks unchanged (framecheck / chain / piccheck as before). Cost: 1.4 ms a
  frame at 16:10, 1.6 at 16:9, 2.5 at 21:9, 5 at 32:9 (4:3 0.6). VLM_WIDEDEBUG=1 prints beta's windows.

## VLM-2 (Nuon, 2000)
- Goal: a native VLM-2 (as the Tempest Collection's native T3K). VLM-2 lives in the Samsung DVD-N501's firmware
  (the Presentation Engine, PE); MoparStephen's github.com/MoparStephen/VLM2-Nuon (MIT) runs it in Nuance from a
  BIOS v1.2 dump (PE 1.3.45) and documents it (docs/technical-notes.md: control API, effect bank, records,
  parameter programs, beat detection). Never in git or a release: a firmware, anything made from it - but
  vlm2.dat (the effect data alone, below) ships in the release since 2026-12-31, still not in git.
- Ours: the N501 firmware UPDATE (Private\VLM2\nuon.zip: NUON.CD, BIOS ROM 1.3.52, PE 1.3.51) - a 2 MB flash image
  inside its updater. Private\VLM2\README.txt: where it is, the 1.3.45 -> 1.3.51 address map (VLM code +0x20,
  its data +0x490, bss +0x480, bank +0x484), VLM2-151\ (his release with vlm2run.cof ported by tools\port151.py
  there: the 58 PE addresses in his prebuilt runner remapped; no NUON SDK needed) and the full PE disassembly.
- Nuance for this: third_party\NuanceResurrection (not in git) = a copy of the Tempest Collection's vendored Nuance
  (its commit 179bc1d) + three changes: the pixel-store Y fix (ExecuteMEM.cpp: a negative Y stores $00, upstream
  PR by MoparStephen, checked on real hardware: effects 92 / 99 / 147 / 148), the lookup tables also built without
  GL (libretro.cpp InitTablesOnce), and a writable zero cell for addresses below $20000000
  (NuonEnvironment.cpp: clang put the const one in read-only data; the runner stores through a null pointer at
  start). tools\build_nuance.bat -> build_nuance\nuance_libretro.dll.
- build\vlm2rec.exe (tools/vlm2rec.cpp): reference frames, headless and deterministic (two runs byte-identical).
  Emulated timing, 400000 rounds a field (= a frame every 3 fields, 20 fps as the N501; the core's 200000 gave
  4); it plays the host side of the runner's live-audio mailbox ($80700000) from --music (48 kHz, 800 frames a
  field) and reads each finished frame from VLM's own framebuffer (env at [$806302CC], index [$80630230] - no OSD);
  frames.csv has the PE's frame number ([$80630238]: +1 each frame = none missed). Effects by the runner's A / B
  taps, hold by NUON (checked through _autoHold in vlm2app.cof's symbols). PE 1.3.51 only (checks the version).
  build\vlm2rec.exe --cof=Private\VLM2\VLM2-151\vlm2run.cof --out=logs\vlm2rec\x --music=logs\test120.wav
  [--effect=E --seconds=S --every=N | --survey[=A-B] --warm=2.5] [--raw (176x120 YCrCb .ycc)] [--width=180]
  [--press=F:a|b|nuon|start|l|r|up|down|left|right|cup|cdown|cleft|cright[:len]] [--rounds=N] [--verbose].
  Full survey (152 effects, sheet_*.bmp contact sheets): ~3 min. Matches MoparStephen's survey effect for effect.
  --state (record mode): a .vst per frame (src/vlm2_state.h: the job MPE2 got - descriptor as the controller left
  it, comm packet, bank header, audio buffer, MPE2 DTRAM, the framebuffers).
- Native, in progress (vlm2core: src/vlm2_firmware / vlm2_bank / vlm2_state; miniz from libchdr's deps):
  LoadFirmware takes nuon.zip / NUON.CD / a flash dump (finds the packed PE by its COFF header, entry $805A0000;
  version from "verinfo"; PE 1.3.51 and 1.3.45 known: bank address per version), ParseBank = effects, records,
  programs, routine load table. build\vlm2test.exe --firmware=Private\VLM2\nuon.zip --list matches vlmdump.py's
  headers line for line; --pairs=<state dir> = the renderer tests: state N's job + its source -> state N+1's
  finished frame. The renderer starts a job as soon as VLMTick sends it, so a state's own copy of its target may
  be part drawn: the target's contents before the job = state N-2's finished frame (three buffers in turn).
  Baseline ("previous frame" as the renderer), effect 52: 1.4% exact pixels.
- Renderer (MPE2) as read so far (Private\VLM2\extract151\ov*.dis: each routine image disassembled at $20300000;
  the 0x4DC-byte kernel is the same in all, the routine's handler at $203004DC): the kernel takes the job from
  MPE3, DMAs the bank header to $20100000, walks the records (tag low byte = routine, $FE skip, $FF end); tag bit 16
  set = handler called once, clear = once per band of header +0x20 rows ($20100034 = last row << 16 | first),
  bands shared between MPEs by header +0x24; replies $BABE + frame. Feedback (5): affine from zoom / rotation /
  shift through its own sine / cosine ($20300E4C) and reciprocal ($20300E06), bilinear per pixel, then the fade.
  Effect recipes by routine: 7 5 0 6 (rays, feedback, marker, object) = 52 effects, + a second object 9 more - the
  first target (routines 7, 5, 6).
- Per-record oracle: our Nuance copy has nuance_set_pc_hook(mpe, addr, fn) + nuance_get_regs (mpe.cpp
  FetchDecodeExecute, libretro.cpp). vlm2rec --records (implies --state) hooks MPE2 $2030014E (the kernel's record
  loop, DMA idle): r<frame>_<k>.rec = the target after k records of that job (k 0 = before any) + MPE2 DTRAM (the
  record just run still at $20100080). vlm2rec --reghook=ADDR prints MPE2's r0-r31 each time ADDR starts a block
  (what a routine really gets). build\vlm2test.exe --records=<dir> [--routine=N] [--firmware=<nuon.zip>: the bank
  for textures] runs our routine on dump k-1 (+ the previous frame's last dump as the source) and scores it
  against dump k per routine.variant. logs\fbsweep.sh <effects>: records each 0.6 s, scores, deletes the dumps.
- src/vlm2_render.* (our code, from what the overlays compute - never anything made from the firmware's code):
  Ctx = Local (the DTRAM model, big-endian) + the bank. Bit-exact so far: Feedback (5) on all 127 feedback effects,
  Layer variant 2 (1.2) on all 20, Object (6) on all 113 (soft round-ended lines along the shape stream: bands,
  rows, 32-pixel runs; the colour runs from word 2 to word 3 along each line), Rays (7, all four variants) on all 83
  (no pixels: the shape stream it writes into the bank for 6 - vlm2test compares the bank words; variants 1 burst,
  2 zigzag star rings, 4 branching trees with an LFSR, 5 / ring = the audio spectrum ring), Shade variant 3 (2.3)
  on all 18 (paints the bank texture 1.2 maps), Oscillators (9) on all 52 (palette entries at $20100048 from four
  cosines, RGB -> YCrCb by dotp; mode 1 = one scalar; vlm2test scores it on local memory $20100000-$2010007F).
  ov3 / ov8-10 now disassembled too (Private\VLM2\extract151). Figure (8) on all 28 (variants 5 - modes 0-3 - and 4;
  a shape stream like 7's, scored on the bank). Ctx.chnorm = the pixel mode's chroma offset as the last routine left
  it (9's RGB mode clears it, 1-6 and 10 set it; 7 and 8 inherit it, and 8's stored colour ramps saturate by it).
  vlm2test --records takes each record from the descriptor in the dump's bank ($20100198 + 64 k), as it came.
  FigureDots (10) on all 24: 8's figure logic with a soft round dot at each stroke's end, drawn into the frame
  (clipped to area + band; four row buffers - each row shaded with the next row's distances, as the N501 does). Whole frames: vlm2test --chain=<records dir> [--out=<dir>] runs
  frames by our renderer alone (three buffers in turn, our own bank; only each record's inputs recorded) -
  effect 52: 150 of 150 frames identical to the N501's. Feedback = the block / tile scheme as the N501 (N x N blocks, N <= 32 from a
  14-pixel footprint; 16 x 16 source tiles, edge colour outside the 180 x 120 buffer), the view's centre 0x7FEF /
  0x10000 of the record's while the map's is (90, 60), strips advanced by N * step in 8.24, and the last column and
  row left alone (175 x 119). Layer 1.2 = a 16 x 16 bank texture (record word 9), quadratic u / v steps, keyed by
  its own Y: dst + (tex - dst) * texY; u (not v) skips one step at each 64-pixel chunk - the bug in warp5 of Jeff's
  LLAMA warp tutorial (VM Labs SDK; MoparStephen's WarpTest repo, docs/warp_deep_dive.md: the pipelined loop keeps x
  one xi ahead and never takes it back at a chunk's end; warp6 fixed it with sub xi,x - VLM-2 kept warp5's). The
  SDK's Object List tutorial (his ObjList repo: ol_warps.s, the OLR's per-MPE slices) looks like the ancestor of
  VLM-2's records and bands. Neither repo has a licence (VM Labs' copyright): read, never copy. Routine 2.3 paints texel
  clusters into that texture and DMAs it back into the bank (the bank is state). Rays (7) change no pixels by
  themselves. Layer 1.1 (all 13 effects) = the previous frame moved by word 2 (DMA coordinates, 11 bits) and
  pulled toward colour word 3 by word 4: c + (src - c) * k; rows past 119 read as black 10808000 (never drawn).
  Layer 1.3 (all 22) = word 2 DMA-filled in 8 x 4 blocks (area rounded up); word 14 = a b: four clipped bars
  instead (a border), written into the local record. vlm2test --chain runs every routine done (Run(): one
  dispatch for --records and --chain), carrying the palette ($20100048..) and the pixel mode from record to
  record: effects 0, 2, 6, 13, 24, 30, 37, 44 all frames identical over 4 s. Warp (3) on all 12: 4 x 4 blocks,
  each from an 8 x 8 tile of the previous frame (2 up / left; black at the top / left edge) sampled bilinearly at
  +2 + (T[P >> 16], T[(P + Q) >> 16]) - T = ov3's 64-entry sine (amplitude 1.0), P / Q = phases words 6 / 7 + steps
  words 4 / 5 from the tile's origin - then toward colour word 3 (palette entry word 8 - 1) by word 2. Discs (4) on
  all 15: soft discs, colour + (pixel - colour) * (1 - k (r^2 - d^2) / r^2), each through the band loop ($D42: up to
  10 bands) and a row pipeline that shades each row with the next row's distance (as 10). 4.0 = rings (scaled by
  1 / (0x4000000 - ring * word 10), colour along words 2 / 3 through a 2-pixel uv strip, bit 16 of word 13
  mirrors); 4.1 = 64 audio-sized discs on a spiral, four mirror images by word 11's bits. The first colour is
  stored in the pixel mode the previous routine left (2.2 leaves no chroma offset). Shade 2.2 (effect 112): 8
  palette entries (record words 4-11: RGB nibbles through the matrix at $20100E00), then dispatch $20100DF0 entry 2:
  8 nested square rings into a new 16 x 16 bank texture (word 1) from the source texture (word 0), each from black
  by an audio level (entries 0 / 1 unused, not modelled). All 152 effects now use only exact routines.
- The controller (MPE3 side; src/vlm2_control.*): VLMTick ($805D8B3C) runs it once per frame BEFORE it copies the
  new window in (so the analysis works on the last tick's samples): ControllerTick = stick dead zone (|v| <= 0x13),
  Analyse (slew copy +0x400; 7 bands from Firmware::bands - bins [lo, hi) weighted by bin number, mean, gain, then
  attack / decay envelopes and levels; the overall envelope: up by rate, down by 4 x rate, > 0x1FFF -> 0x3FFF; two
  beat channels $805D8E6E fed by parameter 3's bits), clear parameter 3 and the beat flag, then the program's 13
  ops on the descriptor in the bank (modes 0 / 1 / 3 per dest; ops 1, 5, 6 add to the whole word whatever the mode,
  op 9 / op 10 without bit 17 add to the half). Quirks kept: a channel's first edge does flags |= ~6; op 10's >> 6
  applies to both forms; op 4 = mean * (0x7FFFFF / (peak >> 16 + 1)) [* (peak >> 19) when peak >> 16 <= 7] >> 23.
  The PE's divide: signed, truncating, x / 0 = 0. VlmBeat ($805D84DC) = both beat detectors + tempo lock + the AGC
  + the auto change (mode 1 power random, 2 time random; picker $805D8442) + the post into parameter 3.
- Controller oracle: vlm2rec --mpe3 (m<frame>.m3: PE data $80630220 0xB0 + audio 0x800 + bss $80665560 0x1A0 +
  the descriptor, at the controller's entry and return, + the clock the beat channels read) and --vbeat
  (vbeat.bin: every VLMBeat call, its args, the clocks it read, data + bss before / after); tests --stick=X,Y
  (parameters 1 / 2 held), --post=N (parameter 3 |= 3 every N fields, as VLMBeat posts). Our Nuance copy now has
  nuance_add_pc_hook (up to 32 hooks). vlm2test --mpe3=<dir> --firmware= and --vbeat=<file> score each call on its
  own and chained (our state carried). Private\VLM2\tools\m3.py prints a dump's in -> out. logs\m3sweep.sh: every
  effect 1.5 s with stick + posts.
- The field feed (src/vlm2_feed.*, ported from MoparStephen's runner shim, MIT; its FFT is his port of VLM_PC's
  ianfft.c): Feed::Push the music, Feed::Step(rate / 60) per field = the 2 x 128 window (Jaguar-style FFT
  magnitudes of every 7th frame + mono waveform << 10) and VlmBeat's levels (bass band >> 6 twice, sum |L|+|R| >>
  16, each >= 4). vlm2rec --vbeat also writes window.bin (per call: the runner's _histW, _lp1, _lp2, _bassPlay -
  addresses from vlm2app.cof's symbols - and the window); vlm2test --feed=<dir> --music=<file>: 1168 of 1168
  fields exact (the runner's play position, not the recorder's mailbox count: the runner sometimes runs a field
  late).
- The renderer's kernel (src/vlm2_kernel.*, RunJob): local memory as MPE2's kernel leaves it around each routine -
  job variables ($20100184..$201001AC), the bank header copied on the first job only, the effect's table entry
  ($20100198), each record DMA'd to $20100080; before a routine the blocks its tag asks for (bits 20-22: from the
  BANK at header +0x2C = +0x90 - the reciprocal table etc., not the audio buffer as MoparStephen's notes say), each
  until a routine clears its flag in $20100190, then its load-table entry + data block (size / 4 + 1 words) when
  the routine changes; then each routine's own prologue (flags it clears; its DMAs of the audio buffer and of the
  window's second half, header +0x44). 7.1 draws the spectrum ring first (word 2 bit 18) on the audio words, then
  DMAs the window over them (Ctx::window_hi). vlm2test --native=<records dir>: frames on our own local memory and
  bank, only each frame's audio + window (.vst version 2 now carries the window) and the descriptor as MPE3 left it
  from the recording; per record it reports the first record whose pixels or bank differ. All 152 effects: every frame
  identical (logs\nativesweep.sh; about 2600 frames). Fixed on the way (the older sweep logs had hidden them): 7.1's
  ring (effect 70) and 10.5 mode 3 = mode 2 (effects 8-11, 17, 23; $203008FE is never called). Check sweep logs
  for every line that isn't 100%, not the tail.
- The frame loop (src/vlm2_engine.*, vlm2::Engine): music in, pixels out - per field Feed::Step + VlmBeat (gain
  floor 4), every 3rd field ControllerTick, the copy (+0x200 raw window, +0x000 raw * gain / 8), three buffers in
  turn, RunJob. vlm2test --engine --firmware=<nuon.zip> --music=<file> --effect=E --seconds=S --every=N --out=<dir>
  (0.5 ms a frame). The header geometry VLMTick writes at run time is set at Load (+0x20 rows per band 0x77, +0x30 /
  +0x34 area 175 x 119, +0x3C centre 7FEF7FEF, +0x44 window address; same in every recording) - without it the
  shape routines drew nothing (effects 0-3 black). vlm2test --diff=<.vst> --firmware= = a recorded header and
  descriptor against the stored bank. Not yet verified exactly against vlm2rec (other start values, effect change).
- build\vlm2.exe (src/vlm2_main.cpp + vlm2_menu.cpp): music.cpp loopback -> PullStereo 800 frames at 48 kHz per
  60 Hz field. Settings userdata\vlm2_settings.txt (--userdata=, --set=k=v, --from-launcher: runlog + "Return to
  launcher"); fullscreen by default. The menu (accent teal 60 220 200; Esc / Back): EFFECTS - auto change off /
  music (VLM-2's own, engine mode 1) / timer (ours: every auto_seconds, 10-600 in 10 s steps, counting only while
  music plays; auto_order random - never the one on - / next), beat detection (RAQ, default 2), show the effect
  number; PICTURE - fullscreen, remaster (1; 0 = as the Nuon: the N501's own 176 x 120 picture, 20 a second, 4:3;
  the switch is instant: that picture goes on from the remaster's), and remastered only: resolution (auto = the window's
  rows, or 2160 / 1440 / 1080 / 900 / 720 / 540 / 360; never past the window or the cap: 2160 GPU, 1080 CPU),
  widescreen (the window's aspect, up to 4:1), pictures a second (60 / 20), trails (soft as the N501 / sharp);
  picture scaling smooth / sharp; "Drawn on" the graphics card / the processor; CONTROLS (Info + Binds). Keys and
  the menu write the same settings; the loop applies whatever changed (ReadLook / apply_look). The last effect is
  saved (effect), --effect= overrides; stderr logs each change. Firmware: --firmware=, else nuon.zip / NUON.CD /
  any zip or .cd holding it (read straight from the zip, as downloaded from www.nuon-dome.com/n501firmware.html)
  next to the exe or in game\, or Private\VLM2\ up the tree; without one the window says what to get and where to
  put it. Icon / version: res\vlm2.rc (its own icon; without them Defender's ML flagged the bare exe,
  DefenseEvasion.A!ml).
  Controls (vlm2_menu.h): d-pad left / right effect, up / down +-10 (repeat when held), both sticks = VLM-2's one
  stick (parameters 1 / 2, -128..127, up +; added and clamped - StickSum - so they reach further together and cancel
  against each other; the Lightshow's right stick adds the same way); bindable (defaults) LB / RB effect, Y random, A / Start auto change cycle, X
  beat detection cycle, B remaster on / off. Keys: arrows, R / Space random, A / Enter auto, B beat, H remaster,
  F 60 / 20, W widescreen, D trails, F11, Esc menu.
  Tests: --headless --frames=N --music= --effect=E --shot=F:x.bmp [--hd=WxH --fps=20 --hd-cpu] (no settings);
  window: --winsize=WxH --menu=F (open, every section, at shown frame F) --frameshot=F:x.bmp (then quits).
  The Lightshow: --showcase (no pad / keys / menu / text; remastered, widescreen, 60; a random effect, a new one
  every 30 s, random; the last effect not saved), --showcase-pos=X,Y (made hidden + not focusable, WS_EX_TOOLWINDOW,
  placed, shown - as vlm.exe), --showcase-fit (ignored: the remaster fills the window), --show-pad=<name> (right
  stick -> VLM-2's stick, held -> no auto change). --install=<file>: see the launcher's DropInstall.
  Launcher panel: Art\panels\vlm2.png (tools/launcher_art.py: effect 76 at 1600 x 1200, the middle 3:4), accent teal.
  Not yet: effect names. No CRT++ (the effects are trails already).
- High resolution / 60 a second / widescreen (src/vlm2_hd.*, our code): the exact renderer keeps running at 176 x 120
  (all the state: bank, local memory, the quirks; 0.5 ms, its pixels only while they are shown: below) and, with
  Ctx::hd set, each pixel routine also notes what it drew as a resolution-free command (HdCmd: feedback map, warp, layer
  copy / texture / fill, soft line, soft disc; textures and warp tables out of line in HdList). HdRenderer replays them on its own canvas in floats, SSE2, on a
  thread pool (row bands; ~6 ms a frame at 1440 x 1080 on 16 threads). What makes it look like the N501:
  (1) stores round down to 8 bits as the N501's (Put: floor(v / 64) * 64) - without it trails come out lighter and
  more purple (the round-down darkens and greens every frame); (2) the N501's bilinear sample at 176 x 120 blurs a
  little every frame (variance f (1 - f) a step, f = frac(source - output)): Diffused() spreads four taps by that
  much in view units, less our own bilinear's - without it trails stay sharp and blobby (104, 107, 129); (3) the
  feedback's "inside" test is on the source before the record's shift and the buffer is 180 wide (4 columns past
  the view: border bars drawn there are what a zoom out pulls in - 7, 49), a read past the canvas continues its
  edge; (4) areas that reach (within a pixel) both view edges stretch to the canvas, one edge: move out with it
  (border bars in widescreen); (5) lines in the stream's order (end a, end b, each with its colour; top / bottom and
  the colour's span position derived when drawn) - top-first order swaps between frames.
  60 a second (Engine::SetHd(r, 3)): the N501's frames are rendered as at 20 (Render; two fields after the N501
  would show them - checked pixel-identical to 20 a second); the two fields between show HdRenderer::Preview(prev,
  cur, t = 1/3, 2/3): from the newest frame, what moves the picture moves a fraction t (feedback map A^t about its
  fixed point - MatPow through the eigenvalues, decay^t, softening by t; warp amplitude t; copy shift t) and what
  paints (lines, discs, fills, textures) paints whole at shapes / colours t of the way from the last frame's
  (interpolated in pairs: k pen and pen, kk rr and r - not k and pen apart; line ends paired by distance). Previews
  never feed back. Feedbacks that step rather than move are held (the newest frame as it is, only the paint moves):
  a negative decay (colours flipped about the fade each frame: 8, 48, 92-101, 125, 147, 148 - decay -1.859) and big
  turns (94-99: -60 deg + zoom 1.66, a six-way kaleidoscope that stands still at 20 a second; 123-131 sweep their
  turn up to 160 deg). The share of the move a preview shows fades from all at a 20 deg turn a frame to none at 45
  (kSmoothTurn / kStepTurn) so a sweeping turn doesn't switch mode. Part of such a step twisted the picture back and
  forth and flashed inverted colours (seen in 94-100: the T3K level 3 "kaleidoscope" was the same kind
  of bug - a step's angle split across presents). The N501 frames themselves were right all along (bit-exact). Tried first and dropped: three chained sub-steps with roots (zoom^(1/3), every keep^(1/3)) - the
  draws interleaved with the decay settle at other levels (dimmer lines, other colours) and overshoots (keep < 0) have
  no real root. Widescreen: Configure(w, h, aspect) - the canvas reaches past the view left and right
  (176 * aspect / (4/3) view pixels). In 4:3 a feedback source outside the buffer takes the edge colour, as on the
  N501; on a wider canvas there's no such test (Canvas::Inside) - its far corners are 159 view pixels from the
  centre (4:3: 106), so a zoom with a turn pulled them from far past the 120 rows: big edge-colour wedges, fed back
  and turned each frame, dark blades sweeping out of the edges (effect 52: x 1.32, 17 deg a
  frame); now they continue the picture's edge. Layer 1.2's quadratic texture coordinates run straight on (the
  slope at the edge) past the N501's own pixels (TexPoly): carried on, the quadratic repeated the texture faster and
  faster toward the sides.
  Tests: vlm2test --engine ... --hd=WxH[:aspect] (BMPs e<fx>_<frame>_hd.bmp beside the native ones; timing line),
  VLM2_HD_STEPS=3 (60 a second), VLM2_CLIP=a:b (every HD picture of fields a..b-1 -> clip_<field>.bmp),
  VLM2_HDLIST=1 (the last frame's commands), VLM2_HD_PROFILE=1 (ms per command kind, one thread), VLM2_HD_THREADS=n,
  VLM2_SHARP=1 (no softening), VLM2_NO_LERP=1.
- The player's own small picture is left out while only the HD one is shown (Engine::SetSmallPicture(false), Ctx::pixels:
  the pixel routines note their command and skip their pixel loops; on unless told otherwise - vlm2test, vlm2_flash).
  The commands never depend on those pixels. An M4 Pro, per frame: the RCA's 352 x 240 0.80 -> 0.02 ms, the N501's
  0.28 -> 0.02; the thread's time per picture at 1280 x 720, 60 a second, on the GPU: 0.30 -> 0.03 and 0.12 -> 0.03.
  Shown again (the remaster off, or no HD texture), it goes on from the newest HD frame (HdRenderer::Small: the canvas
  averaged down; one read back, 25-40 ms at 1920 x 1080), so nothing builds up from an old picture: 152 effects against
  the picture drawn all along differ by 4-6 of 255 on average at the switch and 0.6-0.7 a second later (65-71 and 9-10
  from the old picture).
  Checked on a Mac (2026-12-31) against the build before, both firmwares: the commands and the HD pictures of all 152
  effects byte for byte the same (60 a second on the GPU, 20 with the filter off, 60 on the CPU). The bank too, but for
  the fourth byte, never read, of a few texels in 112 (what the feedback's tile left in local memory).
- The HD replay on the GPU (src/vlm2_gpu.*, src/shaders/vlm2_replay.comp.hlsl + vlm2_rgba.comp.hlsl): SDL's GPU API,
  DXIL compute (D3D12; vkd3d under Proton). vlm2.exe makes SDL's "gpu" renderer and shares its device
  (HdRenderer::UseGpu); the picture goes to an RGBA8 texture the renderer shows as an SDL_Texture (wrapped with
  SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER - no read back). No device / shaders: the CPU renderer, as before
  (--hd-cpu forces it). Everything above the per-pixel work stays on the CPU (commands, previews, Between); per
  replay the CPU encodes each command as the shader takes it (Canvas::Encode: Draw's pixel ranges and numbers; keep
  Draw, Encode and the shader alike) and bins them per 16 x 16 tile (up to ~770 commands a frame, mostly small
  lines; a line or disc only into the tiles along it, not its whole box: an M4 Pro at 1920 x 1080, 2026-12-31, a replay
  2-3% faster on average, 10-35% in about ten effects with long slanting lines - 65, 74, 76, 150 -, for about 0.01 ms
  more on the CPU). One dispatch: a thread per canvas pixel starts from the target's value, runs its tile's commands in order
  and stores once - commands read the previous frame anywhere but the target only at their own pixel, so no hazards
  and each command still rounds as the CPU's. Canvases = storage buffers of four half floats a pixel (uint2,
  f16tof32 / f32tof16; RGBA storage textures aren't read-write everywhere): 0-2 frames, 3 the preview. The maths
  runs in floats, only the stores are half: the N501 frames (multiples of 64 within +-16320) are exact in half, the
  previews (not rounded, never fed back) lose up to an eighth of a step. 4K: 4 x 66 MB. Storage buffers are
  (RW)ByteAddressBuffers in the shaders: SDL's D3D12 backend makes every storage-buffer view RAW (stride 0), and a
  StructuredBuffer through it is undefined - fine on an RTX 5070 Ti, a black remaster on a GTX 1060 (Pascal; 1.1, reported). vlm2.exe logs
  SDL's messages and a crash's module + offsets (llvm-symbolizer --obj=build_prof\vlm2.exe --relative-address). Shaders IEEE-strict (-Gis):
  with dxc's fused multiply-adds effect 2 (layer copy) drifted from the CPU's by 1% of pixels a frame; without,
  identical.
  Never past a buffer's end (2026-12-30, from the Llamasoft Museum: "?:" works out both sides; D3D reads 0 there, Vulkan
  hung the GPU on Android): At and the target index are clamped; the 152 effects' figures unchanged at 1280 x 720 wide.
  Its .msl.h can be built on Windows: glslang (ENABLE_OPT=ON) + SPIRV-Cross from source - the same text as brew's.
  On Metal (Kevin Clough, 2026-12-30: M4 Pro, macOS 26.6.2, API + shader validation on): no errors; of 33 effects at
  1280 x 720, 24 within 1/255 of the CPU, nine (15, 25, 30, 60, 90, 95, 100, 105, 125) up to 2-4 in <= 0.03% of values,
  the same as with the shader before.
  Checked (vlm2test --engine --gpu --hd=WxH[:aspect]: the CPU and GPU renderers on the same commands, every picture
  compared; logs\gpusweep.sh <steps> <size> <out>): all 152 effects at 20, 60 and widescreen. At 20 a second 136 of
  152 never a pixel more than one 8-bit step off (mean |diff| <= 0.003 register units; a step = 64) - the same with
  float4 and half canvases, sweep for sweep; the rest are the effects that amplify any difference (negative decay /
  kaleidoscopes: 8, 48, 92-101, 125, 147, 148; mean <= 0.15, < 0.5% of pixels) and lone pixels (16, 74, 130 - the
  feedback's inside edge). At 60 the half previews add up to an eighth of a step (worst 65-72, means < 1).
  VLM2_GPU_LOG=1 (per picture), VLM2_GPU_DIFF=F:<bmp> (where field F differs), VLM2_GPU_TIME=1 (GPU alone, waits
  each picture). 1440 x 1080 at 60: 0.9-1.3 ms per N501 frame (three pictures) against 7-19 ms on 16 CPU threads;
  3840 x 2160: 2 ms. Not yet on a Steam Deck. Later: 120 a second (Preview takes any t).

### The RCA's VLM-2 (2002; in since 2026-12-31, from the Llamasoft Museum)
- The RCA DRC480N's flash dump (2 MB, BIOS 3.1.43.89, (c) 1998-2002; found by the Nuon Nerds): PE 3.1.43.89 at 0x50000,
  entry 0x805A93E0, bank 0x8062644C, bands 0x806614AC (the same bytes). Its data ships as vlm2.dat (below); used
  before the N501's nuon.zip, which still works and draws byte for byte as before (152 effects checked).
- The same 152 effects in the same order; textures, the llama all the same. What changed:
  - IT DRAWS 352 x 240, the N501 176 x 120 (its VLMInit is given zoom 1: $805DDDC0; read from the code, not seen
    running). Engine::Load works the header's geometry out from the zoom (the N501's comes out as recorded);
    HdRenderer::SetView: the remaster's commands are in the player's own pixels. Pens are whole pixels, so its lines
    are half as thick, trails blur half as far, the sharp-edged effects (92-101) keep more detail. 0.7 - 1.5 ms a
    frame at 20 a second here (0.2 - 0.5 at half). Test: --half.
  - Effects 0-9: a new record (routine 9 variant 1, Wave()) makes a sliding wave from four cosines, one sample a frame,
    in the window's second half. The sound chip is pointed at that same buffer ($805DA030: 0x400 bytes at 0x80621C88)
    and writes the music over it while a disc plays: the wave shows when there is no audio (the Nuon Nerds say the
    same of the real thing; our first reading, that it replaced the music, was wrong). Engine::SetSilent.
  - A hidden speed ($805DCCE2: L + R held and the stick to one side: parameter 10 = 2 or 3 fields a frame): 30 a second
    or 20; it starts at 3. The N501's buttons don't have it. Setting `speed`, Engine::SetFrameFields. Effects step
    once a frame, so 30 is half as fast again.
  - 6 and 7: six program ops missed the renumbering for that record (the figure's phases): put right in Engine::Load.
  - 94-99 (order of ops), 117, 139: retuned. The object's thinnest line extent 0x100 -> 0x1000 (Segment): near-level and
    near-upright lines divide by less - the N501's one-sided smears in 80, 134-137 go. Its palette = the shared one.
  - Hold and freeze: its parameters 8 and 9. Ours: E / RT, S / LT (vlm2_menu).
  - Quiet music picks quiet effects ($805DB220): at a beat with the slow level <= 10, only effects marked ambient and
    not fast (70 of them); louder, all again. Setting quiet_picks (1), with auto change on the music. The level's scale
    is our own feed's: how soon it turns quiet on a real player is not known.
  - 20 shapes (header +0xC, +0x1C: three are the llama, two "VLM"); no built-in effect draws the others. Setting `shape`
    (our extra; 0 = one at random each effect, the default since 2026-12-30) puts one in the ten effects that draw the llama (67, 94-99, 147, 148, 151): lines only, the llama's
    size (Engine::AddShapes). The other records naming the llama's place (0x19e50) draw what the rays / figures put there.
  - Not used by any built-in effect: the feedback's image source and colour key.
- Checks: vlm2 --headless --firmware=F --effect=N --music=F --shot=F:f.bmp [--speed=30] [--half] [--shape=N] [--auto-music: prints its changes].

WHAT WE SHIP (owner 2026-12-30; the Nuon Nerds say go; the credit: Kitrinx, cubanismo and MoparStephen of TheHelper Discord): Private\VLM2\vlm2.dat (not in git; in the release), 12.7 KB, made by
tools/vlm2_data.py from the RCA's dump: the effect bank, the routines' number tables, the band presets. Left
out: everything else in the firmware and the eleven routines' Nuon code (blanked; ours never reads it). All 152 effects,
the shapes and the remaster are byte-identical to the whole dump's. Searched for before any firmware. The whole dump
(vlm2.bin) still loads but is never shipped. nuon.zip stays bring-your-own: with it there, Menu > VLM-2 from
(setting player = rca | n501, read before the bank is loaded, so from the next start).

EASIER ON THE EYES (ours, 2026-12-30): Menu > Colour, Brightness, Dark edges (settings colour,
brightness, vignette; all plain by default). vlm2_tone.h, and the same sums in shaders/vlm2_rgba.comp.hlsl: the last
step, each picture by itself - the feedback never sees it. TRIED FIRST AND DROPPED: a guard that held the picture back
from flashing (blended toward each new one): no strobe left, but it froze and blurred the effects.
MEASURED (tools/vlm2_flash.py: a loud beat, the stick in 8 directions at 12 depths): more
than three flashes a second (WCAG) in 94 of 152 effects, 25 with the stick centred - half pushes bring it out; the
share of pictures: plain 10.6 %, colour 50 8.1, grey 6.0, brightness 70 4.3, 55 2.1, 40 0.8, edges light 6.5, strong
4.5, colour 50 + brightness 70 + edges medium 0.6 (16 effects). It lowers a risk; never call it safe.

THE FEEDBACK FILTER (ours, 2026-12-30): Menu > Feedback filter, key N, setting
feedback_filter = smooth | nearest; both firmwares. Off, whatever is resampled takes the nearest pixel: the feedback,
the warp, layer 1.2's textures (Ctx::nearest, Fraction() in vlm2_render.cpp). The remaster keeps its fine picture but
moves it by whole pixels of the PLAYER'S (rounding source - output), so the same shapes grow: blooms become bars and
crosses, colour fields break into torn grain. Most changed: 110, 105, 104, 148, 91, 111, 62, 102; 18 effects not at
all. Smooth is byte-identical to before (152 effects, both firmwares, + 10 remastered). Trails soft / sharp does
nothing while it is off (greyed out). Picture scaling is another thing: the finished picture's enlargement only.
Test: --nearest (headless).

## The 8-bit light synths (psychedelia.exe / colourspace.exe)
- src/synth8_main.cpp: one program, the title from its file name (one object library synth8, two targets with
  their own icons; --title= overrides). kTitles: core DLL, disk names, core options, preset keys, symmetry / pattern
  keys, cursor speed, defaults. Disks next to the exe, in game\ or Private\.
- Cores (GPL-2, DLLs next to the exe; not in git): tools/build_cores.sh [vice|atari800] (Git Bash + a MinGW-w64 gcc
  / make: set MINGW) -> third_party/vice-libretro/vice_x64_libretro.dll (libretro/vice-libretro 76cde0b, linked
  with LDFLAGS=-static) and third_party/libretro-atari800/atari800_libretro.dll (4e7fbc7; built-in Altirra OS, no
  BIOS files). CMake target synth8_cores copies them into build\.
- lr_host.cpp + keyboard (SetKeys: polled RETRO_DEVICE_KEYBOARD and SET_KEYBOARD_CALLBACK events), RGB565 /
  0RGB1555 pictures, and retro_set_controller_port_device(0-1, JOYPAD) after load (without it VICE reads no
  joystick: its ports default to "none").
- VICE's own hotkeys are off (kTitles' options: vice_mapper_reset / joyport_switch / statusbar / vkbd "---",
  2026-12-30): End restarted the C64, right Ctrl moved the joystick to the other port. Test: --key=700:279 (End) /
  305 (right Ctrl): --key takes RETROK numbers besides its few names.
- Psychedelia (C64, VICE x64, PAL, joyport 2, autostart PSYCHEDE.PRG, no true drive, RetroPad mappers off): fire =
  RetroPad B. Presets: the top row ` 1-0 - = Insert Home Backspace (vice-libretro's positional map); S symmetry,
  Space pattern. Cursor 80 px/s across, 48 down (8-px cells), wraps at the edges. The play module waits for the
  program running (Instrument::ready_addr: $9D = 0 out of BASIC direct mode, $C6 = 0 keyboard buffer empty) as well
  as frame 150 (play::Ready).
- Colourspace (Atari 800, OS B Altirra, PAL, no BASIC, SIO accel; Colourspace A.atr): starts in its own auto demo;
  with music, A is pressed at frame 150 ("TERMINATED"). Presets Esc 1-0 < > Backspace; S symmetry, E explosion mode.
  F2 / F3 / F4 = Option / Select / Start.
- performer.cpp: the music plays the stick and the live settings (below); full mode: choices at the conductor's
  sections. The player's stick / fire takes over at once (1.5 s quiet after), their choices keep the automatic
  ones away for 15 s. music_mode 2 full / 1 pulse / 0 off (Start cycles). A new show each run (PERFORMER_SEED=n:
  the same one, for tests).
- Controls: the PC keyboard is the machine's, except Esc / F10 menu and F11 fullscreen (2027-01-01: Esc in every
  program); the Atari's Esc, a preset key, is the key left of 1 (SDL_SCANCODE_GRAVE).
- Tests: build\psychedelia.exe --headless --frames=N --music=logs\test120.wav --userdata=logs\ud --shot=F:x.bmp
  --joy=F:udlrf[:len] --key=F:<name>[:len] --set=music_mode=0 --lumalog=<file>. VICE runs ~3000 frames a second
  headless.
- Photosensitivity: tools/flash_check.py (WCAG 2.3.1 general flash rule: opposing luminance changes >= 0.1, darker
  < 0.8, > 3 flashes in any second fails; whole picture and each quarter) over --lumalog. Of 80 Colourspace presets
  (5 banks x 16), 4 failed raw - 1-6, 2-11, 5-2 (the stroboscopics: UpdateStrobo zeroes the 8 colour registers for
  `rate` frames, restores them for 2: 5.6-16.7 Hz) and 5-15 (a colour flow stepping PCOLR0 by $0F wraps white ->
  black for one frame at each peak). Psychedelia: none. Now:
  - synth8_play PatchStrobe (Instrument::safe_strobe): finds the strobe code in RAM by bytes, NOPs the JMP to
    UpdateStrobo and makes RestoreStrobo an RTS (checked each frame, re-patched if reloaded; a blackout caught
    mid-way gets its colours back); log "play: stroboscopics disarmed (...)". Its flag is still the wish: our pulse
    (Frame::light, synth8_main Pulsed) dims the picture to 45% and flashes it back on the beat or every 0.5 s,
    >= 0.45 s apart (<= 2.2/s), eased; B held and the music's drops ask for it directly. Runs on emulated frames.
  - src/flash_guard (both, after the pulse): counts the shown picture's transitions per area over the last second;
    one that would pass 2.5 flashes is held back (blended toward the new picture only within 0.08 of the last
    extreme - a margin inside the 0.1 step, since 2026-12-11; tripatron has a copy for Colourspace ST).
  - Until 2027-01-01 the checker and the guard missed slow changes (fades, smooth pulses) until the first jump of 0.1
    between two frames; fixed in both, the presets re-checked. Raw, 4-11 can pass the limit too (3.5 in one take).
  - After: 80 / 80 presets pass. SYNTH8_RAW_STROBE=1 = the program's own strobe (tests only).
- Ideas: Colourspace B.atr's other contents, the VIC-20 / C16 Psychedelia, preset banks in Colourspace (Caps), a
  picture without the C64 border.

## The 8-bit instruments (src/synth8_play.cpp)
- Pad: left stick = joystick; RT fire (half pressed: pulsed - squeeze_fire: 3 Hz a quarter on .. 10 Hz three
  quarters, > 92% held), R3 fire lock; right stick = four pushes (below), L3 keeps the current mix as neutral; LB /
  RB preset, LT next bank (Colourspace: Caps); d-pad up / down symmetry, left / right shape; A random preset +
  symmetry + shape; B one-shot (Psychedelia: bursts F1 F3 F5 F7 in turn; Colourspace: the strobe wish while held);
  X style (line mode / explosion); Y look (pixel shape / screen mode); Start music mode; Back menu. All bindable
  except sticks / d-pad / Back (saved bindings equal to the pre-2026-11-24 defaults are swapped once: binds_layout).
- Stepped values: write the wanted value - 1, then tap the program's key (its handler steps, redraws, prints). A key
  that sets a value is held until the value is there, then let go; otherwise Colourspace waits until CH ($02FC) is
  $FF again, Psychedelia 6 frames; then the value is checked and put right ("play: a key was lost"); 8 frames after
  a preset key; the key-set trail never passes through 0; queued steps add up (Current() looks at the queue);
  nothing is written or pressed before ready_frame 150; a safety net puts pulse / trail back in range. Tests:
  tools/stress_keys.sh <exe> <dir>; SYNTH8_TAPLOG=<hex addr> logs the byte and the queue.
- RAM (lr::Memory = RETRO_MEMORY_SYSTEM_RAM, 64 KB). Psychedelia (PRG == mwenge orig/psychedelia.prg):
  presetValueArray $0E3E: pulseSpeed $0E42 (1 solid .. 16), pulseWidth $0E46, baseLevel $0E47 (size 1-7),
  smoothingDelay $0E3F, cursorSpeed $0E40, lineModeActivated $0E51; zero page symmetry $15 (0-4, S), pattern $0F
  (0-15, Space); pixelShapeIndex $1D48 (C64 up arrow = RETROK_DELETE); cursorX / Y $0E39 / $0E3A (40 x 24 cells).
  Colourspace (assembled at $1F00 as in the source): symmetry $ED (0-4, S), lightform $EA (0-23, Space), screenMode
  $4B08 (0-6, M; 0 = Variable Resolution), explosionMode $2CAF bit 7 (E), pulseSpeed $F3 (0 solid, 1-15) + counter
  $F4, smoothingDelay $F5, bufferLength $F7 (1-64, set through B: PropagateNewBufferLength), speedBoostAdjust $E8,
  numberOfLinesToDraw $C2 (2-17, pixel height in mode 0), pixelX / Y $DB / $DC (80 x [$D1] rows), strobe = "/"
  (toggle), presets Esc 1-0 < > Backspace - =, status texts from $4F4C (Jeff's "BUGGER OFF, NOSEY!!" for symmetry 1
  swapped for Y-AXIS). Tests: --pad=F:sym+|sym-|shape+|shape-|preset+|preset-|bank|random|style|look|shot|shotup|
  lock|keep|rx=v|ry=v|rt=v, --ramdump=F:file; tools/peek_core.py <pid> <core dll> <prefix> MEMORY_mem=<off>:65536
  reads a live process (offsets from nm - ImageBase).
- Right stick = four pushes: neutral = the preset's own values; each direction pulls its settings toward a target
  (only outward), strength = how far pushed, diagonals add; let go = back to neutral, L3 = the current mix is the
  new neutral, a preset loaded = new neutral (Instrument::lives + push[4], RunPushes). Psychedelia: right Pulse
  (pulseSpeed -> 16), left Slow-mo (smoothing -> 48), up Rush (cursorSpeed -> 1, smoothing -> 1), down Shrink
  (baseLevel -> 1). Colourspace: right Pulse ($F3 -> 15), left Slow-mo ($F5 -> 48), up Rush ($E8 -> 15, smoothing
  -> 1), down Shrink (trail -> 8, pixel height $C2 -> 2 in screen mode 0). Smoothing never 0 (a down-counter: 0 =
  256); stick floor for the trail 8. The music uses right and down, and waits 8 s after the player last used the
  stick, fading in over 2 s.
- Readouts beside the picture (src/synth8_hud.cpp in the pillarbox, when it has room for ~19 characters; setting
  readouts): left = the right stick (diagram, the four pushes in %, who drives it: YOU / MUSIC / NEUTRAL), every live
  setting with value, bar and neutral tick; right = preset, symmetry, shape / lightform, look / screen mode, style,
  fire, music mode, beat lamp, level / bass / treble, the last moment (play::GetView).
- Music script (performer.cpp, on motion::Conductor since 2026-12-11): each section gets a settings shape for the
  four pushes (neutral, rising - trails grow, pulsing at the top -, falling, pumping with the bar, slow trails,
  small and slow, sparse, waves), by mood, never the last ones; full mode makes its choices at section starts: a
  drop = one-shot + preset + symmetry, a new mood / breakdown = a preset + one more, otherwise one or two of preset
  / symmetry / shape / look / style by mood (calm sections sometimes just go on); a peak flicks the symmetry on its
  bars. The fire follows the section's rhythm (held: the beats hold it); the pulse push gives way under a rhythm.
  Rush (cursor speed) full only in peaks / drops (0.3 in builds, 0.2 else) - a fast cursor spreads patterns thin.
  Log: "music: <Mood> at frame N: <mood> (<why>), N beats, rhythm R, settings S, intensity, tempo"; "music: Screen
  mode -> X". Colourspace's grey screens are its own presets (screen mode 6 with a grey colour set), steady.
  logs\drop.wav (breakdown 16-26 s) exercises it.
- Music motion (src/motion.cpp/.h; tripatron\src has an identical copy): ears - fullness 0..1 (loudness vs its own
  slowly falling peak, share of busy bands, beats per 4 s), isolation per beat (the whole-signal level's dip since
  the last beat: 6 dB = 0 .. 24 dB = 1), punch = strength x (0.3 + 0.7 isolation), accent = strength well above the
  recent beats'. Conductor (2026-12-11) - a beat clock (median onset interval folded into 0.4-0.85 s, phase pulled
  to onsets, ticks between them; tempo 0 after 8 s without onsets), moods calm / groove / build / peak / release /
  breakdown (+ drop) from the slow energy, its trend and the breakdown detector (moved here from performer.cpp;
  changes held 3-6 s, breakdown / drop at once), sections of 8-64 beats by mood starting on downbeats (why: start,
  length, mood, breakdown, drop, time), intensity, and a paint rhythm per section (held, quarters, eighths,
  off-beats, tresillo, gallop, breaths: 16-step masks over the bar -> Cue::gate). Recent / Pick: weighted choices
  that avoid what was used lately. Hand - 13 gestures (orbit, figure eight, spiral, star, zigzag, roam, Lissajous,
  epicycles, pendulum, bounce, hops - a jump on each beat, Pose::hop -, scribble, stillness) chosen per section by
  mood, speed locked to the tempo, size 0.07-0.33 screen widths from the fullness. Strikes: isolated (isolation > 0.4, punch > ~0.45, >= 0.18 s
  apart) or an accent in full music (1.2-2 s apart): a straight line from the cursor, 0.1-0.5 widths by punch +
  fullness. performer.cpp steers the digital stick toward the Hand's point using the real cursor from RAM
  (play::ReadCursor); a strike holds its direction until the cursor has gone its length. Vigour (Out::rush) =
  Psychedelia cursorSpeed -> 1 (Colourspace has none: its Boost repeats the whole paint step and filled the trail
  with one spot). Logs: "music: gesture X at frame N"; PERFORMER_LOG=1 traces twice a second. logs\contrast.wav
  (isolated kick / snare in near-silence, then a loud full mix) exercises strikes and gestures.
