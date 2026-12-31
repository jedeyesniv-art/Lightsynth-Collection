# Lightsynth Collection - plan and status

Goal: a historical record of Jeff Minter's light synths, each running smoothly on modern PC hardware, every one
reacting to the music the PC plays (Neon's analysis, shared), with the CRT+ / CRT++ looks. Same toolchain and
spirit as the Tempest Collection and Llamasoft on the ST. Disks, firmware and the Xbox dashboard are never in git.

## The programs
| Year | Program | Platform | Disk / file | Source reference | How it runs here |
|------|---------|----------|-------------|------------------|------------------|
| 1984 | Psychedelia | C64 | Psychedelia (1984)(Llamasoft).d64 | github.com/mwenge/psychedelia (6502, commented) | VICE x64 libretro core |
| 1985 | Colourspace | Atari 800 | Colourspace A.atr (Antic) | github.com/mwenge/psychedelia (COLORSPACE.md, src) | Atari800 libretro core |
| 1988 | Trip-A-Tron | Atari ST | TRIP1.TOS + RUN_ME.PRG | - | tripatron\: our own ST machine |
| 1995 | Virtual Light Machine | Jaguar CD | VirtualLightMachine.jag | github.com/mwenge/vlm (68K + GPU / DSP) | Virtual Jaguar (vendored, third_party\virtualjaguar) |
| 2000 | VLM-2 | Nuon DVD players | vlm2.dat (the RCA DRC480N's effect data, 2002; shipped), or the user's Samsung DVD-N501 firmware update (nuon.zip, PE 1.3.51) | github.com/MoparStephen/VLM2-Nuon (runner, notes; MIT) | native (src/vlm2_*): bit-exact at 176 x 120, remastered on the GPU |
| 2005 | Neon | Xbox 360 dashboard | the user's dash.xex (Blades 2.0.1888) | - | neon\: static recompilation (ReXGlue) |

mwenge's index of Llamasoft sources: https://mwenge.github.io/llamaSource/. Sources are cloned to reference\ for
study (not committed).

Not in the collection (yet):
- Colourspace ST (1986, Atari ST): found 2026-12-10, planned below ("Next: Colourspace ST").

## Releases
- v1.0 (2026-11-28): the five programs, the launcher, the Lightshow.
- v1.1 (2026-12-01): VLM-2 joins - native and remastered, its menu, launcher panel (firmware dropped on the
  window), the Lightshow (its stick on the viewer's right stick), icon, Steam art; programs' version info 1.1.
- v2.0 (released 2026-12-11): Neon fully native (own renderer, no SDK DLLs), the VLM native and widescreen
  (vlm.exe MIT-0), Neon Rev (the mod unlocking Gridrunner Revolution's Neon), Colourspace ST, the music
  generation rebuilt (the conductor, Trip-A-Tron's composer and Jeff's guests); eight synths; version info 2.0.
- v2.0.1 (2026-12-12): Neon Rev always puts Gridrunner Revolution's folder back (a locked d3d9.dll at the game's end
  left ours in for every later start - seen with the Gridrunner Collection's helper); its DLL repairs such a
  leftover at the game's next start. Version info 2.0.1, Neon Rev's DLL 1.2.1.
- v2.0.2 (2026-12-12): Neon Rev on the Steam Deck (reported: the plain game started, with the Gridrunner Collection
  installed - 2.0.1's leftover check couldn't see the launcher from the game's Proton prefix): the launcher's marker
  kept fresh, the game followed in Linux's process list, the panel asks for the launch option. Version info 2.0.2,
  Neon Rev's DLL 1.2.2.
- v2.1 (2026-12-31): VLM-2 comes ready to play (vlm2.dat: the RCA DRC480N's version of 2002, 352 x 240; the Samsung's
  an extra), hold / freeze, shapes, the feedback filter, easier on the eyes; the first Museum round's fixes (Colourspace
  ST's empty pictures, Neon's controllers 2 - 4, VICE's hotkeys, VLM-2's shader bounds). Version info 2.1.
- Next: the macOS port (merged 2026-12-13; below) - a Mac app beside the Windows zip, once its builds and signing
  are settled.
- Later: Spout output (requested by a user, to mix the collection in Resolume): one Spout sender in the
  launcher - the Lightshow's mix, and the captured window of a program started from it (the Lightshow's
  Windows.Graphics.Capture already has every synth on the GPU in D3D11) - off by default. Spout SDK: BSD 2-Clause
  (a notice in licenses\). Spout is same-PC only; to another machine over the network: NDI (Spout's SpoutToNDI
  bridge, or Resolume's own NDI input).

## VLM-2: how it was done
VLM-2 lives in the Nuon player's firmware (the Presentation Engine), not on any disc. First a reference: the
user's firmware run headless in a Nuance copy (vlm2rec: deterministic frames, per-record dumps, controller /
beat / feed oracles). Then native, routine by routine, each checked against the recordings: the renderer (all 152
effects bit-exact), the controller and VLMBeat, the field feed, the renderer's kernel, the frame loop. Then the
remaster: the exact renderer notes what it drew as resolution-free commands, replayed at any size, 60 pictures a
second (previews between the N501's frames) and widescreen - on the GPU (one compute dispatch a replay, half-float
canvases) with the CPU renderer as reference and fallback. CLAUDE.md "VLM-2 (Nuon)" has the details; the
firmware-specific working notes are in Private\VLM2\HANDOFF.md (not in git).
Open:
- Effect names (as vlm_fx kNames, from contact sheets of all 152).
- 120 pictures a second (Preview takes any t already: 5 previews + the frame per 1/20 s).
- An exact engine-vs-vlm2rec test from a full snapshot (start values, effect change - VLMChangeEffect $805D8370
  not read yet); auto change modes 1 / 2 untested against the N501.

## Next phase: a native VLM (planned 2026-12-01)
Goal: the Virtual Light Machine as VLM-2 is now - our own code, every frame identical to the emulated one, then
a remaster (HD / 60 / widescreen). Unlike VLM-2 there is a reconstructed, commented source (reference\vlm,
mwenge) and our own emulator to check against, so most of the reading is done; the new part is the blitter.
Rules as VLM-2's: our code from what each part computes, never a translation of the source; Jeff's effect data
read from VirtualLightMachine.jag at run time, never copied into ours (mwenge's repo has no licence file).
What it is (reference\vlm\src\vlm): vlm.s (68K, 8.5k lines: the Frame interrupt, symadj parameter animation,
bank / effect selection, bank unpacking), ians.s (the DSP's FFT -> data_array), gpu\omega.gas (the GPU main loop
RunFXObjModules: loads and runs a module per sub-effect), the modules beta (feedback), alpha (stars / rings),
gamma (polygons), delta (plasma), epsilon + theta (particles), shu (spectrum), psi / dbeast (post / pre load);
sigma and tau unused. banks.s = the data: 90 effects x 6 sub-effects (fxobj) x ~64 parameters.
Stages:
1. Oracle: hooks in our Virtual Jaguar (third_party\virtualjaguar): GPU local RAM + buffers at each module's
   start / end, every blitter command (registers), the 68K state at each Frame; vlm.exe --headless is already
   deterministic. A recorder like vlm2rec.
2. Bank loader from the .jag (unpacking as banks.s describes) + the fxobj model; checked against RAM dumps.
3. The 68K side (Frame, symadj, envelopes / beat, pad and keypad) and the DSP FFT in its fixed point, each scored
   on its own and chained (as vlm2_control / vlm2_feed).
4. The GPU modules, one at a time, per-module scoring as vlm2test --records: beta first (nearly every effect),
   then alpha, shu, gamma, delta, epsilon / theta. The blitter modelled only for the commands VLM sends (the log
   gives the set): fractional A1 steps, phrase alignment, intensity shading in CRY, saturation.
5. The engine in vlm.exe behind a setting (the emulated one kept as fallback); a sweep of all 90 effects, every
   frame identical (grep every line that isn't 100%).
6. The remaster: resolution-free commands replayed at any size, previews between frames, widescreen (as vlm2_hd /
   vlm2_gpu, in shape - not their code).
Risks: the blitter's exact stepping / rounding (the core's fast blitter smeared 22 effects; unaligned shaded
copies differ by a phrase); the GPU main loop and the 68K interrupt sharing state (timing-dependent reads);
"exact" means exact to Virtual Jaguar, not proven against a real Jaguar (bank 9).
Gains: vlm.exe without the GPL-3 core (MIT-0 like the rest), the remaster, cheaper Lightshow starts, effect
editing, an answer for bank 9, an easier path to the Deck. Not speed (2.7 ms a frame emulated already).
First spike: stage 1 + beta exact on effect 1-1. If beta goes exact, the rest is steady work.
2026-12-08, the blitter (after reading Frogacuda's native Tempest 2000: its antelope scale / rotate, checked against
BigPEmu, is beta's recipe): VLM_BLITCHECK=1 (src/vlm_blitcheck.cpp, core hook vjHostBlitDone) runs each of beta's
blits again on our own model and compares all 2 MB. All 90 effects x 100 frames: rotate / scale (41802F41: A1
fractional steps, A1 clip, source shading = saturating add of IINC's integer byte) 3302 of 3302 blits exact, 175 M
pixels; the straight shaded copy (41802E01, phrase mode) 3492 of 4625 at first. VLM_BLITCHECK=probe runs the core's
engine again on a test pattern (each source pixel = its own coordinate) and showed why: in phrase mode a line ends on
the next phrase boundary (x + n rounded up to 4 pixels), and the step is added to that - so after an unaligned line
end every later line starts that much further right (x 42, n 300: line 0 at 42..341, the rest at 44..343). With
that rule: every blit of both kinds exact - all 90 effects with two songs, 12068 blits, 889 M pixels. So beta's
blits are solved; next its register maths (the fxobj parameters -> A1 / A2 / IINC) and the edge fills.
Then beta's register maths (src/vlm_beta.cpp, from the module's real bytes - GPU RAM dumped at run time, VLM_GPUDUMP,
disassembled with tools/jrisc_dis.py; mwenge's listing agrees): every run fills the whole 384 x 384 destination in
a border colour (fxobj +$E0 / +$E4; the module's three other edge fills load the routine's address but never call
it), or - off screen / a size outside 1..383 - fills the other screen ($F03F54) 385 x 385 and stops; then one copy
of the last frame ($F03F44): straight (+$8C set; A1 = A2 moved by +$1C - 192 rows) or turned (size +$04 / +$08 x
scale +$0C / +$10, angle +$14 through the byte sine table at +$A4, interpolated, centre +$18 / +$1C, signed 16.16
products, divided by W and H), shading +$20 - $800000. Checked on every beta blit (VLM_BLITCHECK: "betacheck",
predicted from the live fxobj at r18): all 90 effects, two songs, 41956 blits, every register exact. Not seen yet:
the unshaded turned copy (01800F41). Not modelled: the module's one RAM write (+$98 >> 16 as a word at [in_buf]+4).
So beta = vlm_beta::Run + the blit model; what it needs is the fxobj values, i.e. stage 3 (the 68K side).
The fxobj values move on the GPU, not the 68K: after each sub-effect's module, omega ($F03A78, resident; $F03BB2 -
$F03DBE) steps the fxobj's 8 oscillators (+$300: phase, step, wave table, mode; mode 6 held), makes their values
(8 words at [in_buf+4]: mode >= 7 = the audio, a long from [delayf] - 8 + 4 (mode - 7); 3 = phase >> 8; else the wave
table, interpolated), then each parameter with a modulation word (+$100 + 4p) = its base (+$200 + 4p) + the picked
oscillators x depth (one of the 8 words at oscvals + 32) x amount, scaled by its pbinfo entry (40 bytes: type, the
parameter it writes, range); a result word per parameter. Two quirks from the delay slots / registers: the + $8000
always applies, and the picked oscillators multiply in turn (the running product isn't reset). src/vlm_params.cpp;
VLM_BLITCHECK "paramcheck" (core hook vjHostGpuHook: the GPU about to run listed addresses): all 90 effects, two
songs, 70314 updates exact, oscillator modes 0 1 3 4 5 6 7 8 and parameter types 1 2 129 130 all seen.
The music: psi (the module omega runs after all six sub-effects) starts with VLM's analysis (src/vlm_audio.cpp,
$F03000 - $F03096 + its band routine $F0365A): 64 bins, each the mean of 4 overlapping FFT longs from the DSP
($F1B034 in DSP RAM), held at the peak and falling $3000 a frame (cobuf $1AE57C; plus a peak flag per bin at
cobuf + $FC); then 5 bands from avbank ($19B0C8: first bin, last bin, threshold, floor - mwenge's "unused" fourth
word is the floor: no firing at or under it): the band's highest bin x 2 (sat 16) -> a level falling $200 a frame
(envvals $1E80B4 words 0-4 = the depths' first five; words 5-7 are doadsr's envelopes), a trigger when it passes
the threshold (which then follows it, else sinks $300 a frame) -> trig ($F03F3C: bits 0-4 fired, 8-12 flipped by
each firing). VLM_BLITCHECK "audiocheck": all 90 effects, two songs, 21959 frames exact (2847 with a firing). The
DSP isn't in step with the GPU and sometimes writes its next FFT while psi reads, so the check gives the model each
FFT long as the GPU loaded it ($F03046); natively one FFT array.
The other depths: envvals words 5-7 are doadsr's envelopes (68K, symadj each frame), keyed only by the pad's C / B / A
(the pad is "zero" in audio mode: they stay 0); delayf's two longs are py / px (oscillator modes 7 / 8), moved only
in VLM mode (pinertco on the d-pad), else as they were (0).
The modules each effect runs (VLM_MODULES=1 with VLM_BLITCHECK: the module at $F03000 each time one starts, per
effect; 2026-12-08, all 90): beta, dbeast and psi in all 90; alpha 57, epsilon 29, theta 27, sigma 22, delta 21,
gamma 8; tau and shu never. 24 effects need only alpha besides the three (1-5..1-9, 2-7..2-9, 4-2, 4-5, 8-5..9-9):
alpha + dbeast + the rest of psi = the first whole native effects. Then delta alone (3-3..4-1, 10-4..10-6: 11),
sigma alone (4-9, 5-1..5-9: 10), epsilon + theta (+ alpha: 20 more).
Omega's schedule per sub-effect k (0-5 = 5 - object_counter): dbeast first - VLM's echoes. Two delay lines, the
same in all 90 effects (zapdel: line 1 delayf = 2, delayp, dline, delayt = 2, delayn = 15; line 2 at $1AE000 =
3, d2elayp, its ring, 2, 15): when k is a line's f, the fxobj's first $300 bytes are blitted into its ring (64
entries $600 apart) at p & 63, then the sub-effect's module runs n times on ring entries p - t n, + t, ... (p - 30
.. p - 2; an entry whose info long is 0 skipped; each run with [dscreen] in its +0), and p += 1. Then the live run
(PostMainModuleRun: draw_screen -> fx + 0, trig -> fx + $F0 'height'), then the parameter update. So sub-effects 2
and 3 draw 15 echoes of themselves, 2 frames apart, from frozen copies of their parameters.
alpha (src/vlm_alpha.cpp; VLM_BLITCHECK "alphacheck": the model on the state at the module's start, then every byte
of the screens and of the fxobj's first $100 compared at its return to omega - $F03B40 after an echo run, $F03BB2
after the live one): all 90 effects, two songs, 181305 runs exact (mode 9 176k incl. echoes, mode 0 4159, mode 2
1222; ~16 MB of pixels). Modes by [$F03F5C]: 9 = a wave figure (count + 1 points, two interpolated wave lookups x a
16.16 radius; echo runs - [$F03F58] bit 0 - then move radius / colour / size on in their ring copy), 0 = a starfield
(three LFSRs, taps $3500, wrapped in a 512 cube moved by the camera, projected by 4 z; a zero z divides by zero:
the GPU gives $FFFFFFFF), 2 = a sheet (rows of points raised by the wave table, going back in z); 1 never used.
Each point: mirrored (fx +$A0 bits 0-7: four images, then the same transposed; bit 8 = four only) or, bit 16, a
small spiralling figure of its own; each image a 2 x 2 dot, a pixel, a blitter-filled square sized by fx +$EC, or
(kind 3, modes 0 / 2) sized by depth. Pixels = (intensity >> 8) | colour byte << 8 (CRY). Tools: VLM_MODDIFF=<module>
(main RAM changed by a module, per mode / run kind), VLM_MODDUMP=<file> (its code from GPU RAM).
Whole frames (src/vlm_frame.cpp: omega's loop - per sub-effect dbeast's delay lines (line 2's address is at
[[in_buf] + 32]), the echo runs, the live run, the update - then psi's analysis; modules by fx +$FC >> 16: 0 alpha,
1 beta, 2 gamma, 3 psi, 4 delta, 5 epsilon, 6 theta, 9 sigma, $A dbeast; beta also stores fx +$98 >> 16 as a word
at [[in_buf] + 4]; src/vlm_blit.cpp does beta's blits, fills included): VLM_BLITCHECK "framecheck" saves main + GPU
RAM at the frame's start ($F03A90, after the sync wait), runs the frame on that copy at its end ($F03DEC) with the
FFT psi loaded, and compares the screens, the six fxobjs, both rings and psi's buffers. 2026-12-08, all 90
effects, two songs: every frame of 28 effects (1-5..1-9, 2-6..2-9, 4-1, 4-2, 4-4, 4-5, 8-4..9-9) - 6811 frames -
identical; the others wait for their modules.
The other modules (same day; each from its dumped bytes, VLM_MODDUMP + jrisc_dis.py; each exact at its first run):
- delta (src/vlm_delta.cpp): mode 0 = one of four 1-bit bitmaps from [[in_buf]] (longs per row - 1, rows - 1, then
  the bits), centred; modes 2 / 4 = a filled rectangle (fx +$84 >> 8, mode 4 >> 7, by +$88 >> 8); each pixel
  coloured by a field stepping across (+$B8 / +$BC >> 2) and down (+$D8 / +$DC >> 4) through |(v & $1FFFFF) -
  $FFFFF| (mode 4: two bytes of a table at +$A4), intensity 64 + the second's >> 13; mode 0 waits for its triggers
  (+$F4), modes 2 / 4 flip the colour byte on them. Mode 3 draws nothing: it hands the 68K a position ([table + 8]
  + $C0: +$24, +$28 << 1, the word 5) and a colour word (table - 4) - the Jaguar logo object of bank 10.
- sigma (src/vlm_sigma.cpp): the spectrum - 64 points, bin k (psi's held bins, cobuf) at x0 + (63 - k) x spacing,
  raised by its level (bin << 2, sat 16, >> 10), brightened by it (<< 3, sat 16) and turning its figure (+$78 +
  level << 5 while drawn); alpha's figure, but its own mirror: each image starts from the last one drawn (a skipped
  bit leaves the next made from an earlier one), and an offset (+$18 / +$1C - 192) moves what is drawn.
- theta (src/vlm_theta.cpp): particles, drawing nothing - [[[in_buf] + 12]]: a count, 512 slots of 32 bytes (x,
  y, z, colour word, life word, vx, vy, vz); one spawned every +$80 >> 16 frames (up to 500) at the effect's
  position / velocity / colour / life, every live one moved, accelerated (+$5C.. - $8000), worn (+$58 >> 4). The
  scan stops after count + 1 live ones (or the last slot).
- epsilon (src/vlm_epsilon.cpp): a 3D point list - theta's particles or a second list (+$98 >> 16 & 1): each point
  scaled (+$84 / +$88 / +$6C), turned three times (angles +$70, +$7C, +$74 << 4 through the wave table, signed
  16.16 products), moved, divided by its depth >> 14 (behind: skipped), plotted with its own colour and its life as
  the intensity - alpha's plotter (now shared: src/vlm_plot.h). It too draws count + 1 live points, however far
  past the list that takes it; echo runs move the scale on and +$54 = the last life word read + (+$58 << 16 >> 19).
- gamma (src/vlm_gamma.cpp): filled polygons - one of eight models at [$F03F78] (faces: colour word, three vertex
  index / intensity-choice pairs; then the vertices), scaled (+$84 / +$88 - $8000), turned by a byte sine (+$70),
  each vertex optionally a figure of points (no phase step, no colour run); vertices through three buffers at
  [$F03F7C] ($3000 apart). Each triangle: sorted by y, edges by signed 16.16 divides, clipped at the top (both
  edges moved on by 16.16 products) and at line $13F, then a Gouraud span per line on the blitter (CLIP_A1 GOURD
  PATDSEL, A1 = [$F03F40], 384 x 384 clip): phrase mode from 16 pixels (the four intensities backed up to the
  phrase's start; pixel mode if that leaves the range), else pixel mode. The intensity registers live in the
  pattern / source data registers (integer byte in the pattern's pixel low byte, fraction in the source data), the
  phrase's leftmost pixel being pixel 3: vlm_blit::Gouraud, checked span by span ("gourdcheck": 17408 spans
  exact, phrase and pixel mode).
So every module VLM runs is modelled. framecheck, all 90 effects, two songs: 17287 of 17295 frames identical; the 8
others are the first frame after a change into 10-4..10-7, where the 68K is still unpacking the effect after the
frame's snapshot (not the modules: those effects' other frames are all exact).
Left for a native vlm.exe: the DSP's FFT (Ian's, on the samples), the 68K's part (the effect unpacking into the
fxobjs, the screen swap, doadsr / pinertco for VLM mode), the picture (the object list: which part of the 384 x 384
screen is shown, and how), then the loop that runs them without the core.
The FFT (2026-12-08, src/vlm_fft; core hook vjHostDspHook): the DSP's I2S interrupt keeps every 7th pair as mono
((l >> 4) + (r >> 4)) >> 1 into 256 samples, then the main loop bit-reverses them and runs 8 radix-2 stages, the
twiddle stepped per butterfly group by a cos / -sin pair per stage (8.8), each product as the DSP's 16 x 16
imult on the sample's top (>> 15) and low 15 bits; out: |re| + |im| of bins 0-127. While it computes the next
23 kept samples are dropped. "fftcheck": every run exact (3382 of 3382, two songs), its samples found in the
music where the Feed says.
The 68K side (same day, src/vlm_machine): what the GPU reads that the 68K made is a few tables, all from the core
image (the read map: every address a frame reads before writing it), the effect objects and the GPU variables;
between frames it changes only the screen pointers (swapped) and its own variables. Boot (start-up + "everything"
in audio mode, as the GPU's first frame finds them): wave tables (p_sines / p_rect from the sine table, saw, ramp,
square), six default sub-effects (ifxobj: 56 stores replayed from its own code at run time, $FFFF parameter
modulation words, the oscillator bank, the interactor block), the delay lines (zapdel), the bank + effect, theta's
list (count -1), the cube for epsilon (an 8x8x8 lattice by an 8-byte mask; each long's low word = the coordinate
before - one register swapped), the GPU variables. Select (gm + skidoo): the bank's 9 effects into the matrix, each
a list of (skip, byte) pairs applied on the one before (the first on the defaults; the pair that ends one effect
starts the next), the effect's six sub-effects into the list (those with an info long), each oscillator's wave
table by its mode (6 keeps its own), the interactor block from sub-effect 0's copy (the delay lines' ring and
position kept), the delay lines reset. "machinecheck": boot identical to the emulator's first frame (3 bytes
apart: the DSP's own flag, our line-in patch); 89 of 89 unpacks exact; chained - every frame on our own RAM from
boot, two songs, all 90 effects - 8661 of 8662 frames exact (the other: vlm_fx choosing the start effect again
inside one frame, emulator-only). So the whole machine VLM's picture depends on runs natively, given the music.
The picture (same day, src/vlm_picture): the object processor's view of VLM's RAM in audio mode. The main object =
the shown screen (GPU $F03F44) at 326 x 238 from screen (24, 69) (the last two rows black), scaled by 2^skale
($1AF06C: 3-4 is x4, banks 3 / 10 have x2) - then from screen ((x + 24) >> skale, (y + 70) >> skale); the Jaguar
logo (beastie 3, bank 10) = a 1-bit 320 x 112 bitmap at (x - 16, y / 2 - 16) of delta's mode 3 hand-off, in the
CRY colour delta leaves in clut_sha (the 68K puts it in the palette at the blank). The object list is built at the
blank for the next frame, so skale, the logo's place and its colour show one frame late; the screen pointer at
once. CRY -> RGB measured from the emulator's own picture of all 65536 values (vlm.exe --crytest=F writes each into
the screens): each channel = base[colour byte] * Y >> 8, a 256 x 3 table (ours, from that measurement).
VLM_PICCHECK=1 vlm.exe --headless ...: our picture of the RAM after each frame against the core's picture - all 90
effects, two songs: 8992 of 8996 identical (some of them the other screen: in 10-4 a frame sometimes takes two
blanks and the Jaguar shows the old screen again - timing, not the picture); the 4 others are the first frames
after a change into a scaled effect (the 68K unpacking mid-frame, as framecheck's 8). The machine also sets the
logo object's bitmap at boot and turns it off at each effect load (skidoo's end), as the 68K does.
The loop (same day, src/vlm_engine; vlm.exe setting engine = native | emulated, --engine=): per 60 Hz frame the
music's pairs (music::PullStereo, 44.1 kHz) into vlm_fft::Feed, a chosen effect loaded (Machine::Select), one
vlm_frame::Frame (fft[i][k] = the spectrum's magnitude i + 1 + k), Swap, the display's blank, the picture.
0.6 ms a frame headless (the core: 3.1 ms); all 90 effects run (contact sheet: the same effects, bank 10's logo
too). The pad (same day, src/vlm_pad): symadj at each blank (not while an effect load is pending) - three ADSR
envelopes for A / B / C (attack +rate / 4 to $FFFF, decay to the sustain level, held, release to 0; buttons count
only in VLM mode) and, in VLM mode, the d-pad's inertial pixcon / piycon (acceleration to a top speed, friction,
limits unless equal) -> px / py. VLM_PADCHECK: all but 1 of ~15000 blanks exact (the emulator reads the pad a frame
late, sometimes a blank early, and every 720 frames has a frame with two blanks then one with none - its frame
clock against the Jaguar's). With the interactor on, effect 3-5's picture changes by the same 75684 pixels natively
and emulated. engine = native is now the default (the Lightshow too); emulated stays as a fallback.
The remaster, widescreen (same day): VLM's own canvas made wider (src/vlm_geom; the screens canvases around the
same coordinates, the modules' clipping and rows from it, beta's feedback windows grown to the canvas where they
reach the 4:3 view's edges - with the same sampling), the picture as wide as the window (16:10, 16:9, 21:9, 32:9 ...).
4:3 = the Jaguar's own, still exact. 60 a second: VLM already draws a new picture every 1/60 s (the Jaguar's rate;
VLM-2's was 20). Faster than 60 (120 / 144 Hz) would need pictures between the Jaguar's frames - a resolution-free
replay as VLM-2's (which would also bring higher resolutions); not started.
The core out (same day): vlm.exe is native only (vlmnative + vlm_main / vlm_menu / vlm_fx; imports Windows DLLs only)
and MIT-0 as the rest of our code; the same source with VLM_WITH_EMULATOR builds vlmcheck.exe (the Virtual Jaguar
core, --engine=emulated, every check - after the split: chain 8624 / 8624, framecheck 8624 / 8628, piccheck
8992 / 8996, as before). Notices, package (no GPL texts in Virtual Light Machine\licenses), README and the launcher's
card updated; tools/vlm_sweep.sh runs vlmcheck.exe.
Next (if wanted): faster than 60 / higher resolution through a resolution-free replay, as VLM-2's.

## Next: Colourspace ST (planned 2026-12-10)
Jeff's first ST program and first 68000 code (1986); the 1991 shareware re-release ("make copies and spread them
about ... make sure this README goes out with it"). Between the A800 Colourspace and Trip-A-Tron (SPACE.TXT: "the
direct ancestor of TRIP-A-TRON").
- Disk: Private\ColourspaceST\colour_space_llamasoft.zip = colour_space_llamasoft.msa (Magic Shadow Archiver, 80
  tracks x 2 sides x 9 sectors -> a 720 KB .st). Root files: YAK.PRG (program, 42224 bytes; 40866 text, no data /
  bss), YAK.YAK (the 20 presets, reads A:SO.NEO etc.), BO / FO / HO / MO / NO / SO.NEO (NeoChrome fore- /
  backgrounds), SPACE.TXT (the readme: controls, shareware text, Llamasoft news 1991).
- YAK.PRG calls: GEMDOS (trap #1) x 17, XBIOS (trap #14) x 5, Line-A $A000 x 4; no AES / VDI. Low-res, mouse +
  keyboard; files only from the root of A:.
- Controls (SPACE.TXT): mouse + left button paints; symmetry Z X C V B N, W extra symmetry; shapes A S D F G H J K,
  modes L E R; palettes keypad 1-9; presets F1-F10 and 0-9 (20); starfield ; on/off, ' streaks, Delete mode, #
  symmetry, Insert gravity; Backspace pixel size; Q single strobe, T continuous strobe; [ ] background / foreground.
  UNDO, keypad ( ), - + _ start disk commands (keep away from them).
Decided (2026-12-10): a mode of tripatron.exe (the same ST machine: --program=YAK.PRG), its own launcher panel
"Colourspace ST" (1986, after the A800 Colourspace), the disk shipped in the public release with SPACE.TXT.
1. Disk: the ST machine reads .msa / .st (and the zip) - a small tripatron\src\disk.cpp (MSA RLE: $E5 value count;
   FAT12 root files) - or files unpacked once into userdata, as Trip-A-Tron's TRIP1.TOS install. Found as Trip-A-Tron's
   disk is (game\, the exe's folder, Private\ColourspaceST\ up the tree).
2. First run headless (--program=YAK.PRG --headless --frames --shot): fill in whatever traps / hardware it needs that
   Trip-A-Tron didn't (the log names them): IKBD keys / mouse, palette, strobe, any raster tricks.
3. Playable: the collection's pad layout (left stick = the mouse light, RT = the button, d-pad symmetry / shapes, LB /
   RB presets, A random, buttons for starfield / strobe), the menu page (accent: its own colour), photosensitivity -
   the T strobe and Q disarmed / limited as the A800 Colourspace's (flash_guard), tools/flash_check.py over all 20.
4. Music: the original doesn't listen; the performer plays the mouse and keys (as Psychedelia / Colourspace:
   gestures, strikes, presets on phrases) + --showcase for the Lightshow (Warmup, show pad).
5. Collection: launcher panel + background + icon (tools/make_icons.py) + history card + SPACE.TXT as its manual
   (manuals\cst.txt); package (its disk files in tripatron's game folder), README, notices, CLAUDE.md.
Done (2026-12-11): 1 and 2. tripatron.exe --program=YAK.PRG runs it from the .msa as it is (the ST machine already
read .msa / .st; games.cpp finds an image with YAK.PRG in its root, or a folder of its files; no installer; saves in
userdata\colourspace_st). It needed nothing new from the machine: mouse (IKBD relative), Fopen / Fread of YAK.YAK and
the .NEO pictures; one GEMDOS call 13 that TOS doesn't define either (logged, it carries on). The title (the
background picture, [ removes it), painting with the button held, all 20 presets (F1-F10, 0-9; 2, 11, 17, 20 load
NeoChrome pictures) and the window / CRT++ / menu checked. Runs at the ST's own CPU speed. Still Trip-A-Tron's: the
menu page and accent, the pad (Colourspace ST gets the mouse and keyboard only so far).
Done (2026-12-11): 3. Flashes: --lumalog + tools/flash_check.py - the 20 presets, 9 palettes, starfields pass as
they are; T (continuous strobe: colour 0 $000 <-> $777, 10 a second) and Q pressed 3 a second failed -> the calm
background on (both 0 flashes, a steady glow / soft pulse) + the flash guard on the shown picture (alone it holds
every strobe at 2.5 / s; its held frames now stay 0.08 from the extreme - aimed at 0.1 they drifted across it in
the checker's sums: also the collection's copy; A800 Colourspace's 80 presets re-checked: pass). The pad
(tripatron\src\cspace.cpp), its menu page (coral red; CONTROLS, KEYBOARD, PICTURE, SAVE STATES; no sound), its own
save-state id (colourspace_st).
Done (2026-12-11): 4. Music (cspace.cpp; cst_music 0 / 1 / 2, default full, Start): motion.h's gestures and strikes
steer the light with mouse movement toward the hand's point (Colourspace paints only as the mouse moves, button
held: a light written into its RAM - text + $1068 / $106A, x 0..319, y 0..199, wrapping - paints nothing; read
back to steer), the button held in full music (motion paint > 0.5) and on beats; full = preset (never 20: the
title) on phrases, palette every 16 beats, shape, symmetry on strong beats. Player first (1.5 s), their choices 15 s.
Right stick = the light's place (steered), the Lightshow's viewer too; --showcase = title away + a random preset.
Found on the way: its Initmous asks for IKBD thresholds 0 / 101, so y moved only with x (a real mouse never
still in x; a stick is) - Machine::SetMouseThreshold(1, 1) for it.
Done (2026-12-11): 5. The launcher's panel cst after csp (coral; tripatron.exe --program=YAK.PRG, greyed without the
disk or with an older tripatron.exe), its background, card, manual (manuals\cst.txt = SPACE.TXT), the Lightshow
(Warmup 4 s; --showcase), panel art (logs\art\cst_1300.bmp), Steam art (nine panels), the package
(Trip-A-Tron\game\Colourspace ST\colour_space_llamasoft.msa, in the public release too), README, notices.
No icon of its own (it is tripatron.exe).

## Music generation, second look (2026-12-11)
For the next release: more variety and dynamics in what the music does to Psychedelia, both Colourspaces and
Trip-A-Tron (it repeated itself: a preset per phrase, and Trip-A-Tron's twelve fixed scenes kept coming back to the
spinning laser star).
- Done: the shared conductor in src/motion.* (moods, sections of 8-64 beats starting on downbeats, a beat clock,
  per-section paint rhythms, intensity, Recent memories against repeats) and 13 gestures (CLAUDE.md "Music
  motion"); the 8-bit performer on it (a settings shape per section, choices at sections); Colourspace ST on it
  (picture presets one section at most); Trip-A-Tron's composer (tripatron\CLAUDE.md "The composer": recipes of
  a line layer - any-wave morphing lasers, mystify ribbons, a travelling fan -, a second trace, six starfields, the
  patterns and the plot stages, afresh or evolved per section); our KML in RAM held back under the screen (room for
  more programs); a new show each run (seeds from the clock; TRIP_SEED / PERFORMER_SEED for tests).
- Checked over logs\long.wav, drop.wav, test120.wav, contrast.wav: contact sheets and decision logs; flash checks
  pass (Trip-A-Tron 1.0 / s, Colourspace ST 0-1, Psychedelia 0.5, Colourspace 0.5-2.5 - the guard's ceiling), the
  Lightshow takes both ST programs.
- Done too: guest spots - Jeff's own DEMO2 lasers and starfields (16 + 9, read from the user's disk at start) in a
  quarter of Trip-A-Tron's fresh recipes; a frozen palette background (our program starts during a palette's
  colour-0 flash) fixed.
- Next ideas: ELLIPSE bursts; more KML line art.

## macOS port (merged 2026-12-13, PR #1 by Kevin Clough)
A contributor's port to Apple silicon (macOS 14.2+), first on 1.1, rebased onto 2.0.2 at our request; squash-merged
as 3f53b6b. All but Neon Rev (a Windows mod for a Windows game: left out of the Mac launcher's list):
- Neon = neon_lite on Metal through SDL's GPU API (neon_ps / neon_vs: HLSL -> SPIR-V -> MSL,
  tools/build_shaders_msl.py; guest memory one 4 GB mmap, steady_clock time base, ARM's FPCR).
  tools/build_neon_mac.sh runs the same codegen -> trim.py -> lite.py steps as Windows (same function counts, an
  identical neon_core.xex).
- The VLM (vlmnative), VLM-2 (its GPU replay on Metal: effect 52 at 1280 x 720 within one 8-bit step of --hd-cpu;
  the 152-effect sweep on Metal not yet run), Psychedelia / Colourspace (the cores as .dylib), Trip-A-Tron and
  Colourspace ST.
- Music: a Core Audio process tap (src/mac_audio.mm). The Lightshow: each synth's frames through shared memory
  (src/show_frames) instead of window capture; Neon 1x in the show by default there (reading its frames back).
- Our shaders through shader_code.h (LS_SHADER_*: DXIL on Windows, MSL on the Mac; the .msl.h beside the .dxil.h).
- Builds: tools/build_mac.sh, tools/build_neon_mac.sh (every download pinned to a tag / commit), tools/make_mac_app.sh,
  tools/package_mac.sh [--public] -> dist/mac/Lightsynth Collection.app (the package copied to Application Support on
  first run, as programs write next to themselves).
- Windows unchanged (checked before the merge: all builds clean, launcher / VLM / VLM-2 / Psychedelia / Colourspace
  output byte-identical to 2.0.2, a Lightshow with all seven synths).
- Open: the Mac app is built on a Mac only - Kevin asked (2026-12-13) whether he'd build each release (a separate
  download beside the Windows zip) and whether he has a Developer ID: the app is ad-hoc signed, and another Mac
  blocks it when downloaded without signing + notarisation. Not in a release yet.
- Next from him: PR #2, the Lightsynth Camera (the Lightshow as a macOS camera for video calls; asked to rebase it
  onto main after the squash).

## Shared pieces
1. Music: Neon's analysis as one library (src/music.cpp: miniaudio WASAPI loopback, 2048 FFT, 20 log bands,
   bass / mid / treble, onsets, sections) with an adapter per program: Psychedelia / Colourspace / Trip-A-Tron
   are played like instruments (src/performer.cpp, src/motion.cpp); the VLM gets samples where its DSP read CD
   audio and reacts natively; VLM-2 gets the music as the N501's runner fed it (src/vlm2_feed); Neon reads the
   bands itself.
2. Looks: CRT+ / CRT++ (src/crt.cpp + shaders), played by the synths' own state in CRT++ (not VLM-2: its effects
   are trails already).
3. Host: the libretro host (src/host.cpp, lr_host.cpp), menu.cpp (one settings menu in all six), settings,
   controls, volume, the launcher's look.
4. Launcher: lightsynth.exe, the programs in date order with a history card and manual each, Add to Steam, ALSO BY
   LLAMASOFT, and the Lightshow.

## Status (2026-12-01)
Done: all six programs, the launcher, the Lightshow (director, transitions, the viewer's effects, each synth's own
touch on the right stick), one pad layout for the three 8-bit / ST synths, CRT++ played by the synths, the
photosensitivity work on Colourspace, the VLM's speed work and effect names, the trimmed Neon with a user-supplied
dash.xex, VLM-2 native and remastered with a user-supplied firmware update, Steam shortcut + art, icons, licences,
the public package (tools/package_collection.ps1 -Public).

## From the Llamasoft Museum (2026-12-30; branch museum-ports, for the next release)
Its copy was taken at f5ea498. Brought back: VICE's hotkeys off, Neon's controllers 2 - 4, VLM-2's shader never past its
buffers, folders not read as files (macOS), two launcher card corrections; and Colourspace ST's empty pictures fixed
here (it needs syncing there). Left there: the music player, the museum's link and depth views, Android, its menu look.
Second round (2026-12-31, branch vlm2-rca): its VLM-2 work - the RCA DRC480N's version of 2002 and vlm2.dat, shipped (the
owner's decision: happy with its origin, only the effect data in it), hold / freeze, the shapes, the feedback filter,
easier on the eyes; + Neon's speed in its log. All 152 effects identical to the Museum's build and, for the Samsung's,
to the build before. The Metal shaders not yet run on a Mac.
Next if wanted: its src/wine_prefix (Neon Rev on the Deck without the launch option), once tried on a real Deck.

## Ideas and open questions
- Load on low-powered PCs in the Lightshow (two synths + the mixer): smaller captures; a few slow presents when
  Neon's graphics start.
- Two unexplained 0.8-1.4 s stalls in SDL_PollEvent in early test shows (the launcher logs slow / pad / focus
  events: "launcher: S: event 0x...").
- The VLM: why bank 9 is dark here (real VLM or emulation), the edit mode (Pause), file playback / drag and drop.
- Trip-A-Tron: more KML scenes, CRT++ played by its state as in the others.
- Manuals for Psychedelia, the VLM and VLM-2 in the launcher's reader.
- The VIC-20 / C16 Psychedelia; Colourspace's preset banks (Caps); a picture without the C64 border.
- The Steam Deck: the launcher links C++/WinRT (windowsapp.lib), whose fine-grained api-ms-win-* imports may be
  missing under Proton - run it there (VLM-2's GPU picture there goes through vkd3d).
- The launcher's pinwheel icon has five blades (one per program of v1.0).
