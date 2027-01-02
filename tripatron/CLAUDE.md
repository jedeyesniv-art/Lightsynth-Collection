# Trip-A-Tron - the Lightsynth Collection's Atari ST machine

tripatron.exe runs Jeff Minter's Trip-A-Tron (Atari ST, 1988) on a small high-level ST machine (Musashi 68000 + our
own TOS / GEM / Line-A stand-ins). It began 2026-11-23 as a fork of Llamasoft on the ST (branch lightsynth-menu,
d299abc), stripped to Trip-A-Tron only: the other ST games, the carousel launcher, the remaster, run-ahead,
remapping, rumble, Steam, previews, Defender 2000 and the Falcon are gone. It is independent: nothing is built from
or sent back to the original project. The collection's notes are in ..\CLAUDE.md.

## Build and run
- cmd /c "tripatron\build.bat" -> tripatron\build\tripatron.exe (clang + Ninja in the VS 18 environment). SDL is the
  collection's (..\third_party\SDL); Musashi goes in tripatron\third_party (not in git; github.com/kstenerud/Musashi).
- main.cpp finds Trip-A-Tron's folder (games.cpp Find: the folder with TRIP1.TOS under game\, the exe's folder, or
  Private\ up the tree - in the repo, Private\Trip-A-Tron), installs it into userdata\tripatron the first time
  (TRIP1.TOS is an installer: run unseen at 8x CPU until TRIP.PRG exists), then runs TRIP.PRG.
  Log: userdata\tripatron.log. Saves go to userdata\ next to the exe; files there replace the disk's.
- Colourspace ST (1986): --program=YAK.PRG (games.cpp IsColourspace) runs YAK.PRG from its disk image (.msa / .st,
  or a folder of its files; Private\colour_space_llamasoft.msa in the repo) - no installer, saves in
  userdata\colourspace_st, window title / menu title "Colourspace ST". Trip-A-Tron's own code (tripatron.cpp: pad,
  music, overlay, the showcase's clicks, the faster CPU while performing) runs only for Trip-A-Tron (Context::trip);
  Colourspace ST runs at the ST's speed. PLAN.md "Next: Colourspace ST".
- Colourspace ST's pad: src/cspace.cpp (left stick = the mouse as Trip-A-Tron's stick, RT / R3 lock = left button,
  LB / RB preset F1-F10 / 1-0, d-pad up / down symmetry Z-N, left / right shape A-K, A surprise (preset, then its
  symmetry / shape 25 / 30 frames later; never preset 20, the title), B Q, X W, Y keypad palettes, LT [, Start
  music mode, L3 ;, right stick the light's place) - our own counters, not read from its RAM. Music (cst_music,
  default full): motion.h steers the light with mouse movement (it paints only as the mouse moves; its position,
  read back: text + $1068 / $106A), PLAN.md step 4; on the conductor since 2026-12-11: the button on the section's
  rhythm (lifted during hops), at sections one or two of preset / palette / shape / symmetry / extra W / pattern
  mode L E R / pixel size Backspace (never the last kinds), a drop or new mood a surprise, the starfield through a
  breakdown. Presets 2, 11, 17 put a picture in front (tiles, dome, cockpit): picked half as often, and the next
  section always moves on from one. Its Initmous asks for mouse thresholds 0 / 101: y moved only
  along with x - SetMouseThreshold(1, 1) each frame. --showcase: the title away and a random preset at frame 40. Hint line at the top (cspace::Hint), log "colourspace: ...". Menu page (settings_menu.cpp, title
  "Colourspace ST"): coral red 255 85 95, CONTROLS (cspkeys) + KEYBOARD (cspboard, SPACE.TXT), no SOUND. Savestates
  under its own id (Context::state_id = the game's id).
- Colourspace ST's empty pictures (2026-12-30): dim presets with a small shape or few reflections (symmetry B) left
  next to nothing on screen, up to 13 s, in 12 of 32 runs. In full music mode cspace.cpp counts lit pixels (NearlyEmpty:
  under 300 of 64000); 2 s of it -> Rescue: preset 3 / 5 / 7 / 10 / 18, symmetry X / V / N, shape F / H / J (log "music:
  nearly nothing on the screen ..."). Not in silence, nor within 15 s of the player's choice or while held. After: 1 of
  32 (3 s). Test: --headless --lumalog= over TRIP_SEED=1..16, with and without --showcase, logs\test120.wav (40 s).
- Colourspace ST's quarter pictures (2027-01-02): a bug of YAK.PRG's own. Pixel size = the range +$1364 (319 / 159, in
  each preset) + the sizes +$1C0..$1C6 (not in them); its loader ($9AF6) skips converting the sizes for presets with a
  picture in front (+$134E: 1, 2, 11, 17, 20), so from big pixels to one of those everything was painted in the top left
  quarter until the next pixel size key. cspace.cpp FixPixelSize does the conversion ($697C) when the two disagree for
  two frames (log "pixel size put right"). 60 shows of 46 s: 10 needed it; the others unchanged, pixel for pixel. Test:
  TRIP_SEED=55 --showcase, or --press=100:Backspace --press=150:F1 --watch=1364,1c0.
- Colourspace ST's big pixels have a field of 160 x 100 (+$1C0 = 160): Steer and the gestures' anchor go by it (Scale)
  since 2027-01-02. Steered as 320 x 200 the light crossed the edge in 73% of the frames there (1.5% with small pixels;
  now 1.6%) - scattered dots instead of the gestures.
- Colourspace ST's flashes: its strobes turn colour 0 white (T 10 a second, Q once) -> the calm background is always
  on for it, and the picture shown goes through src/flash_guard.cpp (a copy of the collection's; keep alike).
  CST_RAW_STROBE=1 = the guard alone (tests). --lumalog=<file> (any program) for ..\tools\flash_check.py.
- Options: --window --window-size=WxH --userdata= --aspect=pal|square (default pal: PAL pixel aspect 0.92, picture
  320x217 in square units) --refresh=desktop --showcase (the Lightshow: no input, clicks through the title, music
  full) --from-launcher=lightsynth --program=TRIP.PRG --music=<wav> --trip-music=N --show-pad=<name>.
- Tests (always pass --userdata=<a test folder>, or scripted runs save into the real userdata): --headless
  --frames=N --shot=N:<bmp> / --rshot (the screen read back, CRT included) --wav=<file> --press=N:<what>[:frames]
  (an SDL key name, j0 / j1 + fire|up|down|left|right, pad<button>, the test pad g..., mleft / mright / mx / my)
  --poke --watch --dump --profile --palette-log=N:M --state-save / --state-load --menu-at --menushot (MENU_ALL=1,
  MENU_SELECT=N). The exe is a GUI app: from PowerShell use Start-Process -Wait. Screenshots -> PNG with pillow.
- Crash: the log gets "CRASH: ... tripatron.exe+0x..." frames; llvm-symbolizer --obj=build\tripatron.exe
  0x140000000+offset.

## The collection's menu
- The launcher starts `tripatron.exe --program=TRIP.PRG --from-launcher=lightsynth`. The settings panel is the
  collection's menu (the one its other programs show): src/lsmenu.cpp/.h = ..\src\menu.cpp renamed (keep alike;
  settings through a numeric adapter, no Binds), drawn with src/d2k/pixfont.cpp. settings_menu.cpp builds the page:
  TRIP-A-TRON, CONTROLS (tripkeys, Info rows: a reference, no remapping), PICTURE, SOUND, SAVE STATES, Return to
  launcher. Back opens it; F9 CRT look, F11 fullscreen; every other key is the ST's.

## Trip-A-Tron facts (RAM, from TRIP.PRG)
- Uses GEM (AES / VDI at startup), Line-A ($A000 / 3 / 6 / C / D, drawn into the logical screen) and TOS's VBL queue.
- The menu from the keyboard (2027-01-01): Esc in both, as in the whole collection; Trip-A-Tron's own Esc is Shift + Esc; before, only a pad's Back opened it. A hint at the start says so.
- State $108B0: 0 performing, 1 title, 2 Control Panel, 3 closing it (8 "press left button"). Light source x / y
  $10692 / $10694 (mouse handler $10752: clamps on the panel, wraps while performing); buttons $10696.
- Symmetries: the cursor cluster Up Down Left Right Insert Home Help Undo, all 8 distinct ($102D4). Palettes: keypad
  digits. Effects: letters A-Z (all 26 live with the default KML).
- The loaded KML is in RAM: programs from $3C4DC (event n = the n-th, $FFFF-ended), key -> event words at $3E632 (by
  scancode, >= 128 none), command names / argument counts at $3EE74 (TRIP.PRG text $2ED74). KML system variables:
  names at text $2F2C3 ($FF-separated), addresses at $2F3BA (CX $1146C, CY $1146E, BUTTONS $10696, SVX / SVY / SVZ
  $23AEE / F0 / F2, ANG_VELOCITY $23AF4 (reset every frame), ABS_ANGLE $23B04, PATTERN $20C8C, GA..GZ $3F58E..);
  $23AEC = starfield running. Plot stages on / off: the FX mask byte $15B30 (bit 0 pre-sym .. 5 post-sym; KML
  FXENABLE / FXSTATE).
- Text on its tool screens is VDI v_gtext ($396f6 builds the block, trap #2 at $33808): machine.cpp does v_gtext,
  vst_height (4 = the small 6 x 6 font: our own 5 x 5 glyphs, kSmallFont), vst_color, vswr_mode, vst_alignment,
  vst_effects (logged, not drawn). The KML key screen and the panel's icons are its own graphics.

## The pad (src/tripatron.cpp, input::Mode::kTripATron)
- Performing: left stick moves the light (relative: trip_stick_speed 5, _curve 2, _deadzone 0.15); right stick =
  spirograph (centre + stick x trip_spiro_size 0.9 of the half screen); RT analog = paint density (pulses: 0.12 +
  0.88 p^2 starts a frame; trip_pressure); R3 latch; LB / RB tap = palette, held (11 frames or the right stick
  pushed) = effect wheel (keyboard rows Q / A / Z, d-pad row) / symmetry wheel (+ Y = pre-symmetry: Delete, then the
  key 5 frames later); d-pad left / right = effect letters, up = next symmetry; A = random of the three; B = the
  number row 1..0 - = (demo 1 random palettes, demo 2 lasers); X Space; Y tap = Control Panel, held = plot layer (LB
  A X B Start RB = F1-F6, d-pad up / down = pre-symmetry); Start = music mode; LT = the other demo (F10); L3 held =
  the right mouse button. Overlays: trip::DrawOverlay (after the hint line, HintAtTop).
- The collection's shared layout with Psychedelia / Colourspace: A surprise, B accent, Start music, LT bank / other
  demo, half-pressed RT pulses, d-pad up next symmetry.
- Other states: sticks = mouse, A / RT left button, X / LT right, Y Esc. Panel: d-pad grid (9 x 3 incl. presets,
  kIcons names + A / X meanings); tool screens: d-pad nudge, LB slow pointer. trip_flow (inertia), trip_gyro /
  _speed (SDL sensor, yaw / pitch). Gyro: SDL's HIDAPI Steam Controller driver reports it; under Steam Input only
  Steam's virtual pad (no gyro) is seen - a hint says so once.
- Describe() names each key from its KML program (DECAY / LINE / EXPANDOR SHAPE n or ANIMATED, STARFIELD: WARP /
  DRIFT / SPIN / WAVES / RANDOM + LIGHT STEERS, LASER n, PALETTE, STROBE, 2ND CURSOR, SWITCH <stage>, LOAD THE OTHER
  DEMO); the wheel greys keys with none, d-pad / surprise / music skip them. The right stick flies a running
  starfield (SVZ offset eased back on release, spin by adding to ABS_ANGLE, RT boost).
- B outside performing = back to the Control Panel (Back): per screen ($108B0) its exit button is clicked (kExits: 5
  resize tick, 7 waveform quit-llama, 9 osc FX QUIT, 11 event assign QUIT, 12 disk BAA sheep, 13 VSEQ QUIT, 14 IES
  quit figure, 16 FINITO, 17 QUIT EDIT, 18 NAFF OFF, 19 VAMOS, 20 EXIT) or Esc (10 KML editor, 15 starfield); state 2
  + $10A78 = an alert (click 136,47: the button row; a two-button one's "no"), $1036E = a side panel (state 4 while
  it slides in; $16AFE 1 = Sym: OK 308,131, 0 = Cube: GROOVY 299,194), else Esc. Clicks repeat every 30 frames
  until the state changes (screens ignore clicks while they slide in / load: Disk ~2 s, sub-state $1BB34, buttons
  table $242BC). All 36 icon / button screens verified.
- Manual notes: icons differ by left / right button; F1-F6 plot switches, Delete = next symmetry is pre-symmetry,
  ; / ' secondary cursor on / off, ? starfield off, the right button steers some starfields.
- The Lightshow's viewer (--show-pad=<name>, src/show_pad.*, the collection's copy): with no pad (showcase) the
  block's right stick is the pad's right stick: spirograph / starfield flight. Its held flag keeps g_manual_until
  ahead (no scene / palette / effect changes).
- Test pad: --press=N:g... (gr<deg>@<mag> right stick, ga gb gx gy gstart gback gup gdown gleft gright glt grt gl3
  gr3); "trip key $xx" is logged when the test pad is used.

## Calm background (palette flashes)
Choosing a palette plays a background (colour 0 only) flash list: 4 red / green alternating 0.7 s, 5 white flashes
fading, 6 a magenta / blue strobe at ~8 Hz that never stops, 1 a short one. Machine::SetCalmBackground (on while
performing; trip_calm_background=1): colour 0 through a 16-frame peak hold, capped at 40% per channel, smoothed (up
0.12, down 0.05 a frame) - flashes become ~1 s pulses, the strobe a steady dim glow; max change 5% a frame. Other
colours (the cycling) untouched.

## Music
- src/music.cpp: the collection's analysis (Neon's: miniaudio WASAPI loopback, 2048 FFT, 20 log bands against
  their own falling peaks, 0.12 s release) + bass / mid / treble, level / bass_level, onsets (low-band rise vs its
  recent mean + 1.6 sd, >= 0.25 s apart). trip_music 0 off / 1 pulse / 2 full (Start / F12 cycle; saved).
- src/motion.cpp/.h = a copy of the collection's src\motion.* (keep identical; ..\CLAUDE.md "Music motion"): the
  conductor (moods, sections, a beat clock, the section's paint rhythm), 13 gestures around the player's centre,
  strikes. Not in savestates (they start afresh after a load). A new show each run: the seeds come from the clock
  (TRIP_SEED=n: the same one, for tests; also Colourspace ST's). Log: "music: <mood> (<why>) at t s: N beats,
  rhythm R ...", "music: gesture X", "music: strike".
- Pulse mode: the button follows the section's rhythm (held: beats hold it 12-22 frames); a hop lifts it while the
  light jumps; the right stick still overrides. Full mode: our own KML composer (below), and at each section one
  or two of palette / pattern effect / symmetry (never what was used lately; palettes wait until our programs have
  started - a palette key during PARALLEL starts froze its colour-0 flash list as a yellow background, below; palettes 4 / 5
  (background flashes) only in peaks and drops, 6 never); a peak flicks the symmetry on its bars. Nothing for 15 s
  after the player chooses something.

## Our own KML (music full mode)
A composer of layers (lasers, line art, starfields, the patterns, plot stages) in Trip-A-Tron's KML:
- tools\kml.py <ram dump> names | dis <bank.KML|ram>: the 114 commands (+ argc) and 53 system variables (GA..GZ =
  24..49; also undocumented ROZ, AN1, AN2, SFX_SIZE, SFY_SIZE, SECONDARY, FULL_WHAMMY), and a disassembler. Variable
  addresses: a long each at $3F4BA (GA $3F58E ... GZ $3F5C0; CX / CY $1146C / E follow the pointer a frame behind).
- Bank ($3C4DC, = a .KML file, 8916 bytes): programs ($FFFF-ended words) from +0; +$1F40 129 longs = each program's
  start (RAM: absolute; file: offsets) + the end of the last; +$2156 the keys (word per scancode). The interpreter
  goes through the pointer table, so ours can live anywhere: in 12 KB the machine holds back under the screen
  (Machine::Reserve(trip::kKmlReserve) before Load: _memtop, Malloc and program placement stop below it; $F5000
  .. $F7FFF), slots 101.. pointing there; the demos' programs are untouched. (Until 2026-12-11 ours went into the
  bank's free space - ~1100 words with DEMO2 loaded; now ~1800 words.)
- src/kml.cpp/.h: the compiler (command names read from TRIP.PRG in RAM: "COMMAND arg, arg" lines, #name programs,
  @name = a program's number, ]binary); src/music_kml.h: our programs (boot, conductor, nop, scope / stars off,
  laser_sym, plot_fx (CUBE 1,1,1 + FXENABLE GV + CLS), stars_reset (Jeff's #6), stars_warp / vortex / rings /
  horizon / drift / burst, laser_lissa / poly / bloom, laser_any, laser_echo, qix + qix_draw, fan + fan_draw,
  clear, colour_flow (ROTATE_PALETTE 1..15)). A-Z are per channel and shared with ROUTINEs (qix / fan use that).
- Started by borrowing Q: its key entry points at boot for 8 frames while Q is tapped (Trip ignores $5F, a scancode
  no key sends). boot = PARALLEL 8, conductor; the conductor (channel 8) starts GZ on channel GY and counts GX each
  frame; tripatron.cpp KeepKml writes one queued request a frame and reboots when GX stops (a bank loaded by F10 /
  MACRO_LOAD stops every channel and wipes ours: put back, booted, the scene restarted).
- Every frame: GB bass, GD mids, GE treble, GF fullness, GL level (0..100), GK kick (beat strength x 100, x0.85 a
  frame), GJ beat count, GI striking; the composer's: GM / GN sweeps (laser_any: morphed every frame; qix: its
  speeds), GO the Y phase offset, GP / GQ the laser's X / Y system waves, GR lines 1 / dots 0, GT trail, GU size,
  GH spin (phase steps a frame), GC colour speed, GW laser symmetry, GV FXENABLE. Avoided: GA, GS (the demos').
  Channels 2 line layer, 3 stars, 4 colour, 5 2nd trace, 6 laser symmetry, 7 plot stages / clear, 8 conductor.
- The composer (tripatron.cpp Compose / Animate, 2026-12-11; was 12 fixed scenes): a recipe per conductor section
  = a line layer (LASER: any two of the eight system waves, lines or dots, its figure from a family - polygons,
  Lissajous ratios, spirograph - moving to a new shape every 1-4 bars, eased, spinning with the mids and flipping on
  strong downbeats; MYSTIFY: a ribbon between two Lissajous points, 8 lines kept, four-way, ALINE; FAN: a radar
  fan from the light, four-way, moving with it every 8 steps), a second trace (DOTS = laser_bloom, ECHO = the
  laser turned on its side), a starfield (WARP, VORTEX, BEAT RINGS, HORIZON, BURSTS from the light on each beat,
  DRIFT), the patterns on / off and the plot stages (pre-symmetry, cube, shear, resize, cube + pre-symmetry).
  Weights by mood (motion::Recent memories: never what was used lately); patterns only with no starfield or DRIFT
  (they overrun the ST together); energetic moods get a figure (line layer or patterns) and two layers at least;
  calm / breakdown at most two. A drop, a new mood, a breakdown, the start (and every 4th recipe) compose afresh,
  other sections evolve the last (one or two layers changed, always something). Size / colour speed follow the
  intensity. Without our KML (can't compile, no memory held back) the plain full mode runs. Layers off in silence.
- Guest spots (2026-12-11): Jeff's own lasers and starfields from DEMO2.KML (the user's disk: main.cpp hands the
  file to trip::SetGuestBank before the machine starts). BuildGuests keeps programs that start a starfield or set
  up a SillyScope laser, call at most #6 (his starfield reset), and have none of MACRO_LOAD / PARALLEL / STROBE /
  KILLALL / JUMP_TO / PICTURE / PALETTE / sequencer commands: 16 starfields, 9 lasers + #6, copied after ours into
  bank slots 72..100 (0-based 71..99; free in DEMO1 (1..70) and DEMO2 (1..66), checked at each inject: an empty
  program there, else no guests), ROUTINE 6 renumbered. 25% of the recipes composed afresh (not drops or
  breakdowns) are a guest spot: his laser (with our patterns in lively music), his starfield, or both, never one
  used lately; the next section composes afresh. Log "JEFF'S LASER #n" / "JEFF'S STARFIELD #n" (DEMO2's numbers).
- Palette flashes: a keypad palette's colour-0 flash list (up to ~3 s; 6 never ends) freezes where it is if one of
  our PARALLEL starts comes meanwhile (a coloured background that stays) - a key's own program doesn't do it. Our
  starts wait 3 s (music time) after any keypad palette key (TapKey notes it; KeepKml holds the queue).
- Tests: TRIP_RECIPE=line,second,stars,paint,fx,xw,yw,dots,family (always that recipe; enums in tripatron.cpp),
  TRIP_GUESTS=<0..1> (the guest chance), TRIP_KML_LOG=1 ("music kml: channel c <- PROGRAM"), log "music:
  recipe|evolved <mood> (<why>) at t s: <layers>". --palette-log=a:b shows a frozen colour 0.
- Ideas: ELLIPSE bursts; SPIN; the resize windows; KMLDEMO / FOR1024K's programs (they PARALLEL a lot).

## Savestates (src/savestate.h/.cpp)
- userdata\states\<id>\slot1..4.state: header LLST, format 2, game id + program, time; then PackBits of the picture,
  Machine::SaveState, cpu::SaveCpu, the modules' blobs. Refused whole if another version / game / damaged.
- Machine::Hook(addr, fn) replaces the instruction with ILLEGAL and keeps its first 8 bytes: SaveState writes RAM
  with each hooked word put back; LoadState keeps the live hook table and re-patches where the bytes match.
- src/machine_state.inc: one field list for writer and reader; Tools/state_fields.py checks every member of
  machine.h is in or left out on purpose - run it after adding one. CPU: src/musashi_state.c copies m68ki_cpu_core
  up to cyc_instruction; a load keeps the live pointers, so a new process can load it.
- Module state: savestate::RegisterFields (held keys, pointers, light motion, wheels, clicks, ...).
- UI: menu section SAVE STATES (slot, save / load, the slot's picture and time). Tests: --state-save=N:<file> /
  --state-load=N:<file>. Verified: saved at frame 500 and loaded in a new process, the identical picture 100
  frames on.

## Emulation notes (src\machine.cpp)
- Memory: 1 MB RAM, our TOS stubs at $FC0000 (traps = ILLEGAL opcodes handled in C, an ACIA interrupt stub in
  hand-assembled 68000 that calls Kbdvbase()->ikbdsys while GPIP bit 4 is low, one ILLEGAL per vector for
  unhandled exceptions -> logged, program stops). The ST only (no Falcon / VIDEL / blitter / DSP).
- Timing: 8.021247 MHz, 160256 cycles per 50 Hz frame; the CPU runs in slices up to the next timer A underflow /
  ACIA byte / VBL. Timer A delay mode only. IKBD bytes 10240 cycles apart.
- Frame: rendered at VBL from the screen address latched at the previous VBL and the current palette.
- YM2149 run up to the CPU time before every register write, box-filtered to 48 kHz, DC blocked; levels from ayumi
  (MIT).
- Musashi gotcha: m68k_set_reg(SR) doesn't swap USP / SSP on a mode change - cpu::Set(SR) does it.
- Pacing: the program moves a fixed amount per frame, so 50 Hz is shown evenly. Fullscreen is borderless at the
  desktop mode (clock pacing unless the desktop rate is a multiple of 50; VRR makes it even);
  fullscreen_exclusive=1 picks the fastest refresh that is a whole multiple of 50 Hz instead. Clock pacing
  presents only new frames and sleeps (SDL_DelayPrecise) until the next is due. Fixed 60 Hz without VRR or a
  50 Hz mode: 5 frames in 6 refreshes (a hitch 10x a second, unavoidable). Audio: ~50 ms queued, SDL stream
  frequency ratio +-0.5% to follow. Log: "pacing: ..." and every 10 s "timing: ...".

## CRT look (src/crt.cpp, src/shaders/crt.frag.hlsl)
- A one-pass shader tuned to a ShaderGlass crt-yah profile, then adjusted (crt_defaults: no curvature - the picture
  keeps its size, no vignette, true blacks + S-curve contrast, halation 90% less): soft horizontal beam, scanlines
  thickening with brightness, halation, aperture grille + bleed, warm colour. settings crt and crt_* (reread live).
  Needs SDL's GPU renderer (D3D12, DXIL shaders; else the default renderer without CRT). Tools/build_shaders.py ->
  crt.dxil.h (committed; the Windows SDK's dxc has no SPIR-V).
- SDL_shadercross names every vertex output TEXCOORDn, so a custom pixel shader's inputs must be TEXCOORD0 (colour)
  / TEXCOORD1 (uv), else D3D12 "Could not create graphics pipeline state" (logged only via SDL_GetError).
- Halation: BuildGlow makes the picture as linear light (glow.frag.hlsl) at 320 x 200, then blurred levels 160 x 100
  ... 10 x 7 (float textures); the shader adds their weighted sum after the contrast curve (before it, the S-curve
  drew a rim). crt_halation = amount, crt_halation_size 0..1 = tight halo .. long tail (defaults version 4).
- CRT++ (crt = 2; F9 cycles off / CRT+ / CRT++): RunPsy copies the picture to 1280 x 800, a feedback trail
  (psy_trail.frag: the last trail zoomed / turned about the centre, faded, tinted, hue-turned, bright parts fed in;
  two float textures in turn), then psy_mix.frag (colour bleed, trails screened on where the picture is dark, so
  yellow stays yellow), then the CRT with glow x crt_psy_glow and saturation x crt_psy_saturation. Per-second rates
  (any refresh). The tint measures the trail with per-colour weights (psy_trail weigh) so every colour fades and
  flashes like the default blue. Settings crt_psy_* (own reset, crt_psy_defaults); per game once changed
  (<id>_crt_psy_*). Measured on the Steam Deck: 90 fps, GPU ~35%. Tests: a windowed run with --rshot.
