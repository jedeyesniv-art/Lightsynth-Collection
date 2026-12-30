# Neon - the Xbox 360 "Blades" dashboard's light synth, native on the PC

neon.exe runs Jeff Minter's Neon (the music visualiser of the Xbox 360 "Blades" dashboard, 2.0.1888) as a native
PC program: the dashboard's code statically recompiled with the ReXGlue SDK (Xenia-based, BSD-3), driven by our own
main loop. It needs the user's own dash.xex (SHA-256 38f9d594...3ad1); no dashboard file is ever in git or in a
package. The collection's notes are in ..\CLAUDE.md.

## Build and run
- neon\build.bat (vcvars64 + VS clang; configures once against third_party\rexglue-sdk\win-amd64, the installed
  SDK - not in git; codegen runs as part of the build) -> out\build\win-amd64-release\neon.exe (the whole
  dashboard; needs dash.xex and generated\default from codegen) + neon_native.exe. build_trimmed.bat ->
  out\build\trimmed\neon.exe + neon_native.exe (the trimmed build, below). A full build takes ~10 min.
- Two programs on the same recompiled code: neon.exe = the emulated build (the SDK's Xenos GPU, rexgpu-xenos.dll:
  most of this file) and neon_native.exe = native Neon (NATIVE.md: our own D3D, nd3d.cpp, drawn by nrender.cpp on
  SDL's GPU API). The emulated build stays for tests (Tools\same_*.ps1 compare the two).
- The package's neon.exe IS neon_lite.exe (since 2026-12-11; before that, the same day, neon_native.exe): no SDK
  DLLs at all.
- neon_lite.exe (trimmed build only; NATIVE.md "Step 2"): native Neon on our own runtime (src\lite_runtime.cpp,
  src\lite\) instead of rexruntime.dll - the reached functions only (Tools\lite.py -> generated\lite\, after
  Tools\trim.py), the dashboard's start-up never runs. All 100 presets identical to neon_native.
- SDK: ReXGlue (github.com/rexglue/rexglue-sdk) nightly bd833a2a + patches 0001-0010 of the Galaga Legions DX port
  + patches\rexglue-sdk\0011 (the function table in the heap that holds the image: the dashboard loads at
  0x92000000, in the 4 KB-page heap). Its source is not in this repo.
- Codegen alone: third_party\rexglue-sdk\win-amd64\bin\rexglue.exe codegen neon_manifest.toml. Function starts
  without .pdata go in neon_config.toml [functions] (re-run codegen and add each "UnresolvedCall" target). Remaining
  warning: an SEH funclet at 0x92164098 branching into its parent - dashboard UI code, harmless for Neon.
- Run: neon.exe --log_file=<path> --fullscreen=false. Tests: Tools\test_run.ps1 -Name <n> -Seconds <s> -Shots
  <t,...> -Extra "<args>" (self-limiting, PrintWindow). Never run neon.exe for tests without --neon_exit_after.
  Keys: Tools\send_keys.ps1 (real scan codes; only while neon.exe is in front; -Chord for combinations).
- Tools\package_portable.ps1 [-SkipBuild] [-NoGameData] (builds: trim.py, lite.py, build_trimmed.bat) ->
  dist\Neon\: neon.exe (out\build\trimmed\neon_lite.exe renamed), msvcp140.dll + vcruntime140.dll (what it
  imports), README.txt (README-portable.txt), licenses\ (licenses\ + fmt / simde from third_party\sdk-licenses +
  the collection's SDL licence; keep in step with THIRD-PARTY-NOTICES.txt: only what neon.exe links), game\neon_core.xex made from Private\Neon\dash.xex (-NoGameData: game\ empty, the
  public way). Symbols for these binaries go to dist\symbols\. Re-running keeps game\, userdata and logs.
- Crashes: llvm-symbolizer --obj=neon.exe 0x140000000+offset (the build writes neon.pdb).

## How it works
dash.xex is recompiled whole (codegen ~2 s, 9300+ functions), but the dashboard never starts: the C runtime
start-up (0x920A8848) runs, then our hook replaces main() (sub_920A5210, src/neon_driver.cpp) with a loop that sets
up D3D the dashboard's way and drives only Neon's API - what the dashboard's visualiser glue does.
- Black screen lesson: Neon's final composite pixel shader is lerp(c31, layer, vertex alpha), and that alpha is
  Neon's master fade, advanced inside the per-frame pad update (0x9243A9F8 -> 0x9244C2A0). The dashboard calls it
  every frame even when non-interactive (with a zeroed 0x334-byte pad buffer); without it every frame is black.
  Init with to_backbuffer=1 draws straight to the backbuffer; Present shows it.

## Neon facts (from the binary; scripts in Tools\)
- dash.xex: retail, unencrypted, uncompressed. Private\Neon\dash_base.bin = xextool -b output: a flat image, file
  offset = VA - 0x92000000 (its PE section headers are stale). Image 0x92000000-0x927F5000, entry 0x920A8848.
- Neon's code: one block 0x92437000-0x92450F00 (~150 functions), names from its error strings (Neon-Init, InitVLM,
  init_tunnel, InitSlitScan, Neon_GX_InitGXLib, RunPrimitive PRIM_HELIX...). Its drawing goes through its own
  GameCube-GX-style layer (Neon_GX_*) over Xbox D3D9.
- All Neon state is one 0x6C8D0-byte block (magic 0x0F10551E) whose pointer is the global 0x924A840C. Outside
  dependencies: CRT (malloc 0x920A3220->0x920AC2A0, memset / memcpy, maths), D3D9 (statically linked),
  XInputGetState / SetState. No audio API calls.
- Data: XEX resource "neon" (0x924E0680-0x9253CD62) is a XUIZ archive: yak1.jpg + modules.ox (365 KB of presets).
  XUIZ: header size at +0x10, entry count u16 at +0x14, entries {size, offset, name len u8, UTF-16BE name},
  offsets from the end of the entry table (Tools\xuiz.py).
- API (dashboard glue 0x9213EB10-0x9213F330):
  - 0x9243ACD8 LoadModules(state**, data, size, 2, textures[2]) - allocates the state, copies the presets (the
    dashboard loads modules.ox and yak1.jpg as texture 0; texture 1 is always null).
  - 0x9243A5C8 Init(state, device, width, height, -, backbuffer surface, to_backbuffer=1; f1 = aspect); the
    dashboard runs it on a worker thread (0x9213EFF8) under the event at 0x924766E8.
  - per frame (0x9213EEF0): 0x9243B108 pad input (XInputGetState x4) + 0x9243A9F8 apply, 0x9243AA68 SetFrame(n),
    0x9243AA20 SetAudio(float[24]), 0x9243A998 RenderFrame(surface, 0 = backbuffer). 0x9243AAB8 Resize(w, h,
    to_backbuffer).
  - presets: 0x924393F8 Select(n), 0x92439480 prev, 0x92439530 next, 0x924395C0 current, 0x92439608 count.
- Audio input: of the 24 floats only the first 20 are read (sub_92438B50): spectrum band levels 0..1, low to high,
  kept in a per-frame history. Neon's no-audio fallback (state+0x4B0 set) makes them (sin + 1) * 0.5. On the console
  they came from XAM's music player: XMsgInProcessCall(0xFA, 0x70033) (sub_9210EA20).
- Dashboard D3D: 0x920A4170 InitD3D(app 0x924739B0): present parameters from the video mode (0x920A3280), then
  0x920A3E50 -> Direct3D_CreateDevice 0x920B3FA8; device at app+0x44. Present 0x920B4930(device). Back buffer
  0x920B90C8(device, 0), surface desc 0x920B6550 (width +0x18, height +0x1C). The dashboard's frame: 0x920A47E0.
- yak1.jpg is texture slot 0 of LoadModules = Neon's texture number 17 (GX texture objects at state+8, 0x1C each),
  decoded with stb_image into a linear A8R8G8B8 texture (fetch constant at texture+0x10: pitch in 32-texel units
  bits 22-30, address bits 12-31 - the texels are 0x1000 further on in physical memory, where the GPU reads them;
  texels big-endian 0xAARRGGBB). Neon binds texture 17 as the fallback for a missing texture (sub_92449160).
  Presets 9, 11, 29 and 96 show it (until 2026-12-11 written 4 KB early: wrapped, with black bars).

## Audio (src/audio.cpp, miniaudio 0.11.21)
- --neon_audio=<file|folder> plays WAV / MP3 / FLAC / OGG (folder: sorted, recursive, loops) through the default
  output; empty = WASAPI loopback of whatever the PC plays; "fake" = a test signal. 2048-sample Hann FFT -> 20 log
  bands 50 Hz-16 kHz, each normalised to its own peak (falls 6 dB/s, floor 24 dB under the loudest band, 30 dB
  range), instant attack, 0.12 s release. --neon_audio_volume (analysis is before volume: tests use 0),
  --neon_log_bands.
- Decoders are heap-allocated and never copied (a ma_decoder points into itself: a copy crashed on files not at
  48 kHz in the linear resampler).
- Choosing music while running: drag files / folders onto the window (main.cpp OnFileDrop; one SDL event per item,
  gathered for 250 ms into one playlist; paths converted back from the SDK's ANSI reading of SDL's UTF-8) or O = the
  Windows file picker (several files), Shift+O = a folder (music_picker.cpp, IFileOpenDialog on its own thread).
  Both call neon_audio::PlayFiles, which keeps what was playing if nothing can be played. File names logged as
  UTF-8. Unverified: dropping non-ASCII names.

## Performance and picture
- All 100 presets run 60 fps at 3x (3840x2160); Neon's work <= 5 ms a frame. Three fixes, measured with per-part
  frame timing (the watchdog log line) and --neon_profile:
  1. shared_memory_streaming_blocks on by default (main.cpp ApplyGpuDefaults): Neon rewrites its vertex buffers
     every frame; access faults on write-protected pages cost 35 -> 60 fps.
  2. D3D command buffer 8 MB / 512 KB segments (CommandBufferSizeHook at 0x920BC40C, neon_config.toml): presets
     with up to ~600 draws a frame filled 64 KB segments mid-frame and waited for the GPU until the next vblank.
  3. gpu_wait_reg_mem_sleep_us=200.
- Render resolution (draw_resolution_scale): auto = the largest whole multiple of 1280x720 the display holds,
  rounded DOWN (1080p -> 1x, 1440p -> 2x, 4K -> 3x); it also scales Neon's 512x512 feedback layers, so detail is
  real. --resolution_scale=N overrides.
- Fill the screen (--neon_fill_screen, default on): Neon's final composite quad (corners +-320, +-246; c0.x 0.303,
  c1.y -0.385) keeps a TV-safe border; the draw filter scales c0.x / c1.y for that draw only by 1 / min(coverage):
  height fills exactly, ~1.2% trimmed per side horizontally, no stretching.
- No mouse cursor over the picture (OnCreateDialogs: SetCursorVisibility(kHidden)). F11 / Alt+Enter fullscreen.
- Upscaling filters (CAS / FSR) would need the SDK rebuilt with REXGLUE_ENABLE_FIDELITYFX; the installed SDK has
  only bilinear.

## Controls
- Neon's own pad handling: sub_92438608 (controller 1): d-pad left / right = slot -/+ (state+0x6A96C, 0-15, empty
  slots skipped), up / down = bank -/+ (state+0x6A970, 0-7, wraps). Preset list entry n = bytes (slot, bank) at
  state+0x6A984+2n, count at +0x6AB84. sub_9244C2A0 maps pads: sticks smoothed; A / B held = ramps; LB on
  controller 1 hands the d-pad and sticks to layers bound to controller 2. sub_924447F0 (layers bound to
  controllers 2-4): d-pad edits parameter pair 0-1, holding X / Y / both selects pairs 2-3 / 4-5 / 6-7; A, B, Back
  = per-layer actions. sub_92444E30: Start = reset layer parameters. sub_924376F0: RB held changes layer set-up.
  Pad record (sub_9243B108): 0xA4 bytes per pad, held buttons +0x3C, newly pressed +0x60.
- Keyboard (main.cpp ApplyKeyboardControls, as controller 1): arrows = d-pad, WASD / IJKL = sticks, Space B X Y =
  A B X Y, Q E = LB RB, Enter = Start, Tab = Back. Start + Back (Enter + Tab) quits.
- Readout (readout.cpp, ImGui, exists only while shown): bank, slot, preset, music, fps, held buttons, key help.

## The collection's settings menu
- Esc / Back (Tab) open it (Quit / Return to launcher is its last item). src/lsmenu.cpp/.h = ..\src\menu.cpp (keep
  alike) drawn with ImGui: src/neon_pixfont.cpp (the 5x7 glyph table; draw lists split under 48000 vertices - the
  SDK's ImGui renderer has 16-bit indices and no vertex offsets); src/neon_menu.cpp = the page, input from the
  host's XInput + GetAsyncKeyState; Neon's own pads are zeroed while it is open and 0.5 s after (neon_driver.cpp
  BlockPads).
- Page: NEON (readout, listen to the PC, music files / folder), CONTROLS (Info rows), PICTURE (fullscreen, render
  resolution auto / 1x-4x, VSync - live, graphics API d3d12 / vulkan), Return to launcher (--neon_from_launcher=true)
  / Quit. Choices in userdata\neon_settings.txt (src/neon_settings.cpp), applied at start unless the command line /
  neon.toml sets them. Resolution / API changes restart Neon: CreateProcess(same command line), exit code 75 (the
  launcher follows the new process). Tests: --neon_menu_at=S, NEON_MENU_ALL=1, MENU_SELECT=N.

## The Lightshow
- --neon_showcase_pos: Neon moves itself off-screen at frame 30 (neon_app::ShowcaseDrawing, SWP_ASYNCWINDOWPOS);
  moved before its D3D12 graphics start, its capture stays black. Until then it is cloaked (DWMWA_CLOAK): a
  WH_CALLWNDPROC hook installed in NeonApp::Create catches its WM_SHOWWINDOW; ShowcaseUncloak once off-screen.
- --neon_show_pad=<name> (src/show_pad.cpp): a shared block the launcher writes every frame (the viewer's sticks).
  With --neon_pad=0 (zeroed, non-interactive pads) neon_driver writes the sticks into pad 1's record before
  sub_9243A9F8 applies the pads: raw s16 at +4..+10 and the floats ReadPads (sub_9243B108) would make at +12..+24
  (sub_9243B098: dead zone 7864, then x 1/24903 - the constant at 0x9207DF98). Buttons never. (An SDK InputDriver
  through RuntimeConfig::input_factory was tried first: the factory ran, the driver was never called.)

## The trimmed build (the released one)
- Tools\trim.py <dash.xex> Tools\trim_traces\*.txt: generated\default -> generated\trimmed (git-ignored): only the
  functions Neon needs. Kept = the entry (xstart) + every recompiled name in src\ + all of Neon's block
  (0x92437000-0x92450F00) + functions called through a pointer (the traces) + functions whose address kept code
  builds (lis + addi / ori: callbacks, thread starts), closed over direct calls. 1914 of 13090 functions (440 KB of
  3.9 MB of code); neon.exe 4.3 MB (23 MB whole). Re-run after any codegen.
- Traces: --neon_trace_calls=<file> (src/trim_trace.cpp, any build): at xstart every filled dispatch slot gets an
  18-byte trampoline that logs the address once and puts the real function back. All 100 presets on D3D12, Vulkan
  + --neon_pad=0 + 2x, and the menu gave the same 174 (5 in Neon, the rest the dashboard's D3D).
- Safety net (NEON_TRIMMED): the left-out functions' slots point at NeonDroppedHit - log + message box ("reached a
  part of the dashboard this build leaves out (0x...)"), exit 3; add that address to a trace and trim again.
- neon_core.xex (Tools\neon_core.py = reference, src/neon_core.cpp = the same in neon.exe; the result must match
  kNeonCoreSha256, written by trim.py): dash.xex (one uncompressed "basic" run) with the left-out code and the
  dashboard's 24 other resources zeroed, re-stored as {data, zeros} runs (gaps >= 64 bytes); the file format header
  moves to the end of the header area, the body to the next page. 1,336,613 bytes, sha256 48415beb... The trimmed
  neon.exe loads only it; finding a dash.xex (game\, exe folder, Private\, Private\Neon\) it makes
  game\neon_core.xex itself. --neon_install=<dash.xex or zip> writes it and quits (0 / 2); a zip is read with
  Windows' tar.exe, trying every member named dash.xex (not $flash_dash.xex) until one has the Blades hash (the
  Internet Archive's "Xbox 360 Dashboard.zip": Dashboards/Blades/dash.xex).
- Verified: the C++ core = the Python one byte for byte; installs from dash.xex and from a zip; a wrong file -> exit
  2; all 100 presets on the core alone, D3D12 and Vulkan, 58-60 fps; full and trimmed frame sheets alike.

## Driver options (src/neon_driver.cpp)
--neon_exit_after=<s> (quits itself), --neon_preset=<n>, --neon_preset_seconds=<s>, --neon_pad=1|0|-1 (1 = live
pads; 0 = zeroed, Neon plays by itself), --neon_test=1|2 (magenta clear checks), --neon_dump_frame=<n> (logs every
GPU draw of a frame; with --readback_resolve=full --d3d12_readback_resolve=true it also writes the six 512x512
layers raw to layer_*.bin -> Tools\untile.py, second row alpha), --neon_suppress, --neon_edram_base, --neon_fix_clear_mask,
--neon_gpu_backend=any|d3d12|vulkan, --dump_shaders=<dir> (SDK: shader microcode), --neon_profile,
--neon_fixed_step (time = frame / 60: fake audio and preset timing the same frame by frame in neon_native too),
--neon_shot=F:<bmp>[,..] (the guest output after frame F; quits after the last), --neon_survey=<file> (per preset from 1 s after it starts: draws / clears / resolves a frame, shader pairs, GPU
states; written at --neon_exit_after - use with --neon_preset=0 --neon_preset_seconds=4 --neon_exit_after=412).

## Tools\
pe.py (PE / .pdata + flat-image helpers), ppcdis.py (capstone; no VMX128), cg.py (call graph), gaps.py (code not
covered by .pdata), xuiz.py, untile.py, capture_window.ps1 (PrintWindow capture), send_keys.ps1, test_run.ps1,
trim.py + trim_traces\, neon_core.py, package_portable.ps1, survey.py (native Neon survey, Ideas), same_frame.ps1 /
same_sweep.ps1 / same_layers.ps1 + same_sheet.py / same_layers.py (native against emulated, NATIVE.md)), reach.py + reach\ / lite.py / startup_diff.py (neon_lite, NATIVE.md step 2).

## Ideas
- Anaglyph 3D: true stereo with two Neon instances (separate states behind the 0x924A840C pointer, same inputs),
  the per-eye camera offset on 3D geometry draws only (never the feedback passes), each final composite masked to
  R / GB; or fake depth (luminance) as a presenter post-pass. Red / cyan + Dubois keeps Neon's greens and yellows.
- Native Neon (no ReXGlue; the Vulkan option is only the SDK's other backend for the emulated Xenos GPU). It would
  still need dash.xex: the presets (modules.ox) and the shader microcode are in it. Survey 2026-12-10
  (Tools\survey.py <generated\default> <dash_base.bin> <out>: functions, sizes, calls out, strings):
  - Neon's block: 222 functions, 26442 instructions, 5283 float, only 390 VMX (matrix maths). Largest: RunPrimitive
    0x9244DA28 (2010), 0x9243CCF0 (1498), "texture p-system init" 0x92447CB8 (1153), "GRAB REGION" 0x92444E30 (801).
    Calls out: CRT (malloc / free / memcpy, register save / restore helpers 0x920AC420.., 0x923F74xx), XInput
    (0x920A7F90 / 98), XG maths (0x920FD690, 0x920FE2E0 / 3B0), D3D.
  - The GX layer = 0x92448E00-0x9244C300: 69 functions, 3778 instructions; 53 entry points used by the rest of Neon
    at 564 call sites. Immediate mode: 0x92449BC8 GX_Begin(type) (35 sites), 0x9244A9B8 per-vertex colour / emit
    (103 sites), 0x92449388 SetPixelShader(n) + its constants (33), 0x92449808 matrices -> vertex shader constants,
    0x9244BAD0 vector x matrix (55). D3D's render states go through the device's setter table (bctrl).
  - Outside the GX layer only set-up touches D3D: 0x9243A5C8 Init, 0x9243AAB8 Resize, 0x9243AE40 shutdown,
    0x9243A018 / 0x9243A1E8 (frame-start states, resolve 0x920C1878), 0x92439620 (2 vertex shaders 0x920C8658, 2
    vertex declarations 0x920C8330, 1 pixel shader), 0x92443580 PrepRegion / 0x92443A08 (region textures),
    0x92447C60. 35 functions in all touch D3D directly (2656 instructions).
  - Shaders: 2 vertex + 28 pixel (27 from the table at 0x924730B0 -> microcode 0x92080A30-0x92082A00, ~8 KB; created
    by 0x92449320 via 0x920C8548). The dashboard's other 23 shader blobs (0x92005xxx-0x92036xxx) are not Neon's.
  - At run time (--neon_survey=<file>: all 100 presets, 4 s each, fake audio; logs\survey\survey.txt + --dump_shaders
    in logs\survey\shaders): 26 shader pairs used = 2 vertex shaders x 24 pixel shaders (of the 28 created; 4 never
    drawn), each tiny - 72-432 bytes of microcode, a handful of ALU ops + one texture fetch (the composite =
    lerp(c31, tex, alpha)). Only 8 GPU states in all: every draw is additive (RB_BLENDCONTROL ONE + ONE), one
    render-target format (8888), one depth / cull state; textures all 8888 - 64 x 64 (90% of draws: particles /
    sprites), 512 x 512 (the feedback layers) and 146 x 125. Two surfaces: Neon's off-screen 512 x 512 (pitch 560
    in EDRAM) and the 1280 x 720 backbuffer; per frame 5-8 clear + resolve pairs (a layer drawn, copied out to a
    texture), 2 draws onto the backbuffer. Draws a frame: 6 to 486, mean 171 (65 presets over 100). So the GPU
    side is: one additive textured-triangle pipeline, 24 small pixel shaders, render-to-texture.
  - The GX layer mapped and the step-1 plan: NATIVE.md.
  - Way in: (1) hook the GX entry points + those set-up functions in the recompiled build and draw them ourselves
    (D3D11 / SDL GPU, shaders rewritten as HLSL) - drops rexgpu-xenos.dll; --neon_dump_frame compares draw by draw.
    (2) then port the rest function by function against the state block (0x6C8D0 bytes, one pointer) - drops
    rexruntime.dll. Floats won't be bit-exact (PowerPC vs x86): pictures close, integer state exact.
- Controllers 2 - 4 (2026-12-30, neon_native.cpp; from the Llamasoft Museum): each joins once it is used by itself for 3
  frames (JoinedAlone: Steam can show one controller twice). Not in the Lightshow.
