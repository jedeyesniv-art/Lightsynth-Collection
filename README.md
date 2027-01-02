# Lightsynth Collection

Jeff Minter's light synthesisers, 1984 - 2010, on the PC - each one playing along to whatever music your PC plays.

I am pleased to present here the latest in a series of projects aimed to bring life back into the classic games of
Llamasoft with modern enhancements. This Lightsynth Collection brings together all of Jeff Minter's rarest and most
exotic software for the first time since release in a package that respects and enhances the originals with some
unique additions.

The Lightsynths contained here are Psychedelia (1984, C64), ColourSpace (1985, Atari 800), ColourSpace ST (1986,
Atari ST), Trip A Tron (1988, Atari ST), Atari Jaguar's VLM1 (1995), the Nuon's VLM2 (2000), XBOX360's legendary Neon
(2005) and Neon Rev (2010), the Neon hidden inside Gridrunner Revolution. As a bonus mode, we have added a Lightshow
which mixes random, autoplaying effects from all eight lightsynths, synced to any local music and with the ability
to affect the output with your controller.

**Version 2.0** is the biggest update yet. Neon and VLM1 now run natively alongside VLM2: Neon draws with its own
renderer on your graphics card, with no emulated Xbox 360 graphics left, and VLM1 has been rebuilt natively frame for
frame and now fills a widescreen. Neon Rev arrives as a new mod that unlocks a brand new lightsynth, and ColourSpace
ST, Jeff's 1986 Atari ST ColourSpace, joins the collection. With these, we believe this is the first time the
complete set of Llamasoft's lightsynths has been brought together. The music modes have been rebuilt too: the
vintage synths now follow the shape of the music - builds, peaks, breakdowns and drops - with far more variety, and
Trip A Tron composes its own scenes, now and then handing over to Jeff's own lasers and starfields.

**Version 2.1** makes VLM2 ready to play, with no firmware to find: it now comes with the effects of its newest
version known, from RCA's DRC480N player of 2002, drawn twice as fine as the Samsung player's. It also adds an effect
hold, a stick freeze, new shapes, a feedback filter switch and settings that are easier on the eyes.

The addition of VLM2 to the collection marks a major milestone in the preservation of Llamasoft's Lightsynths. While
Neon was widely available in the XBOX360, VLM2 was originally only included within select Nuon DVD players and long
thought unobtainable. A dump of this has only just been recovered by user MoparStephen here:
https://github.com/MoparStephen/VLM2-Nuon. This combined with Frogacuda's work on our Tempest 3000 port has given an
understanding of Nuon's workings to enable VLM2 to be run standalone on PC for the first time ever. Also including
high resolutions and an unlocked framerate. It has to be seen to be believed.

Neon Rev is something new altogether. Gridrunner Revolution (2010) was built on a later, PC version of the Neon
engine, and inside it sit 113 Neon scenes of its own - brand new effects in a visual style unlike the Xbox 360's,
only ever glimpsed behind the game. Neon Rev is a mod for your own copy of Gridrunner Revolution that unlocks this
never before seen version of Neon as a lightsynth in its own right: the game set aside, Neon alone, playing along to
your music, with a full controller interpretation - fly through the feedback, and turn, stretch and spin the 3D
shapes and Neon's famous tubes just as you could on the 360. It needs Gridrunner Revolution from Steam, and changes
nothing in the game itself.

All Lightsynths contain their original controls on the keyboard along with a controller interpretation. The
original controls will give greatest control, but I believe the controller adaptation is good to play with in
general and allows for a lot of expressivity. While VLM and Neon could react to music, the early Lightsynths were
not designed with this in mind. This collection includes modes where these synths too will autoplay along to music,
allowing you to affect their output in realtime or take over entirely if you wish.

Where possible we've included docs and manuals so you can learn the real intricacies of the software. If you have
any gaps in this collection, please get in touch and let me know.

To enhance the look of the vintage synths, I have included my psychedelic CRT++ on by default, with enhancements for
this collection. You can see the original look of the synths by turning this option off in any game, or tweak it to
your liking.

This project was coded by AI but curated by a human. Detailed notes from Claude follow:

## The light synths

| Year | Program | Originally on | How it runs here |
|------|---------|---------------|------------------|
| 1984 | **Psychedelia** | Commodore 64 | the original disk on an emulated C64 (VICE) |
| 1985 | **Colourspace** | Atari 800 | the original disk on an emulated Atari 800 (Atari800) |
| 1986 | **Colourspace ST** | Atari ST | the 1991 shareware disk on our own Atari ST machine (new in 2.0) |
| 1988 | **Trip-A-Tron** | Atari ST | the original on our own Atari ST machine |
| 1995 | **Virtual Light Machine** | Atari Jaguar CD | rebuilt natively, every effect frame for frame as the Jaguar drew it, widescreen (native in 2.0) |
| 2000 | **VLM-2** | Nuon DVD players | rebuilt natively, every effect as the player drew it, then remastered |
| 2005 | **Neon** | Xbox 360 dashboard | native on the PC: its own code statically recompiled, drawn by our own renderer (fully native in 2.0) - you supply one file, see below |
| 2010 | **Neon Rev** | Gridrunner Revolution (PC) | a mod: the game's own later Neon, 113 scenes never seen alone before, unlocked inside your own copy of the game (Steam), see below (new in 2.0) |

## Features

- **Every synth listens to your PC.** Spotify, YouTube, a music player: whatever is playing, each program hears it
  (WASAPI loopback) and reacts. The original programs never heard music this way (except the VLM, which listened to
  CD audio): the 8-bit and ST synths are *played* by the music like instruments. A conductor hears the music's
  shape - calm, groove, build, peak, release, breakdown, drop - in sections that start on the bar, each with its own
  rhythm for the paint, its own gesture (13 of them: orbits, Lissajous figures, epicycles, pendulums, beat hops,
  stillness...) and its own way with the program's settings (trails that grow through a build, pulses that pump with
  the bar), never repeating what it did just before; strikes on isolated beats; new presets, symmetries and shapes
  at the section changes. The VLM gets the music where its DSP read the CD; VLM-2 gets it as the Nuon player fed it;
  Neon reads it as it did on the Xbox 360.
- **Trip-A-Tron composes.** In its full music mode Trip-A-Tron's scenes are written live in its own KML language from
  layers: lasers of any two of its eight waves that morph between polygons, Lissajous figures and spirographs,
  mystify ribbons, a radar fan that travels with the light, six starfields, its patterns and plot stages - fresh at
  a drop or a new mood, evolving otherwise. Now and then a section goes to one of Jeff's own lasers or starfields,
  read from his demo disk.
- **Neon, fully native.** Neon's own code, statically recompiled, now draws with our own renderer on SDL's GPU API -
  no emulated Xbox 360 graphics and no SDK libraries; all 100 presets checked against the emulated build.
- **The Virtual Light Machine, native.** Every module of VLM's GPU and DSP code rebuilt and checked against the
  emulator frame by frame (all 90 effects), then given widescreen: its canvas made wider around the same
  coordinates, the picture as wide as your screen. 0.6 ms a frame at 4:3. The left stick steers the effect.
- **Colourspace ST.** Jeff's 1986 Atari ST Colourspace, from its 1991 shareware disk, on the same Atari ST as
  Trip-A-Tron: a pad layout, its own menu page, its stroboscopics softened to a glow and a flash guard, played by
  the music.
- **VLM-2, native and remastered.** All 152 effects rebuilt from what the players' firmware does - checked frame for
  frame against the Samsung DVD-N501's own 176 x 120 picture - and drawn from the newest version known, the RCA
  DRC480N's of 2002, at its 352 x 240; then drawn again on the GPU at your screen's resolution, 60 pictures a second
  and widescreen. One switch in its menu turns it back into the Nuon's own picture. Both sticks play VLM-2's
  joystick, which moves nearly every effect; it can be frozen, and an effect held. The menu can also turn the
  colour and brightness down for easier viewing.
- **Neon Rev, a never before seen Neon.** Gridrunner Revolution (2010) runs on Neon, grown into Llamasoft's PC game
  engine, and carries 113 Neon scenes of its own - new effects and a look of their own, until now only ever behind
  the game. Neon Rev is a mod that unlocks them: a small d3d9.dll of ours goes beside your own copy of the game only
  while it runs and shows Neon alone, following your music. The left stick turns the scenes' 3D - the shapes, the
  cards and the Xbox 360-style tubes - and keeps it where you leave it, drifting back after a while as Neon's camera
  did; the right stick flies through the feedback, rolls and zooms; the triggers stretch. The d-pad and bumpers
  change scenes (Y a random one), and its menu puts scenes on a timer.
- **The Lightshow.** All eight run at once, off-screen, captured live on the GPU and mixed like a TV vision mixer:
  cuts, crossfades, bursts, wipes, duets, chosen by the music's sections. Play with it any time without breaking it:
  kaleidoscope tiles, glow, echo trails, light pulses, jitter, freeze, hold - and each synth's own touch on the
  right stick (Neon's camera, Neon Rev's 3D, VLM-2's joystick, the VLM's Hyperdelic Interactor, Trip-A-Tron's spirograph and
  starfields).
- **Instruments on a pad.** Psychedelia, Colourspace, Colourspace ST and Trip-A-Tron share one pad layout: the left stick moves the
  light, RT paints (half pressed: pulses), A surprises you, B adds an accent, the right stick pushes each program's
  live settings out from the preset (pulse, slow-mo, rush, shrink). Readouts beside the picture show what is on.
- **One launcher** with cover panels, each program's history, its manual (Colourspace, Colourspace ST, Trip-A-Tron,
  Neon) and a
  background light synth of its own that plays your music too. Add to Steam (with library art) from its settings.
- **One settings menu** in all eight programs: controls, picture, sound, return to the launcher.
- **CRT+ and CRT++ looks**: a CRT shader with halation and an aperture grille, and CRT++'s feedback trails, which
  stream from the light, take the synth's own colours and follow the right stick.
- **Safer to watch**: Colourspace's full-screen stroboscopics are replaced by a beat pulse, Colourspace ST's
  strobes and Trip-A-Tron's background flashes are calmed to a glow, and a flash guard keeps the 8-bit synths and
  Colourspace ST under the WCAG general flash threshold. Light synths still flash and pulse: take care if
  you are sensitive to flashing light.

## Playing

Download the release zip, unpack it anywhere and start `LightsynthCollection.exe`. Play some music first. The
package includes the disks for Psychedelia, Colourspace, Colourspace ST, Trip-A-Tron and the Virtual Light Machine. Its README.txt
lists every control.

**Neon** needs one file you supply: `dash.xex` of the Xbox 360 "Blades" dashboard, version 2.0.1888. The Internet
Archive has it: https://archive.org/details/xbox360dashboardxexformat - download "Xbox 360 Dashboard.zip" and drop
it (or just its `Dashboards\Blades\dash.xex`) on the launcher's window. The launcher keeps only the part Neon needs
(1.3 MB); until then Neon's panel is greyed out and the Lightshow plays without it.

**VLM-2** comes ready to play. Samsung's version of 2000 is an extra: download the DVD-N501's firmware update,
`nuon.zip`, from http://www.nuon-dome.com/n501firmware.html, drop it on the launcher's window - no need to unzip it -
and choose it in VLM-2's menu (Effects > VLM-2 from).

**Neon Rev** needs Gridrunner Revolution, which you own: it is on sale on Steam
(https://store.steampowered.com/app/27810/Gridrunner_Revolution/). The launcher finds it in your Steam libraries,
puts Neon Rev's `d3d9.dll` beside the game (keeping the file already there), asks Steam to start it, and puts the
game's folder back as it was when it closes - Gridrunner Revolution started from Steam is the game as usual. Nothing
of the game is changed or included in the package. In the Lightshow Steam starts the game once, as the show begins;
it runs behind the show for the whole show and is closed (the folder put back) when the show ends. If it's running
already, Neon Rev sits that show out. Steam's overlay (and Discord's) draw into the game's picture: to keep their
pop-ups out of the show, turn the overlay off for Gridrunner Revolution (Steam: Properties > General).

Requirements: 64-bit Windows 10 or 11; for Neon a Direct3D 12 GPU; for VLM-2's high-resolution picture a
Direct3D 12 GPU (without one it draws on the processor, at up to 1080 rows); for the Lightshow Direct3D 11; for Neon
Rev Gridrunner Revolution from Steam.

**Windows SmartScreen**: the programs aren't code-signed, so the first time you start one Windows may say "Windows
protected your PC" (unknown publisher). Choose **More info**, then **Run anyway**. You can also unblock the zip
before unpacking it: right-click it, Properties, tick **Unblock**, OK. The source of every program is in this
repository if you'd rather build it yourself.

**Microsoft Defender / antivirus warnings**: Defender sometimes flags the zip or one of the programs with a name
ending in **!ml**, such as `Trojan:Script/Wacatac.H!ml`. The `!ml` means the verdict came from a machine-learning
guess in the cloud, not from a match with any known malware. These guesses often fall on new, unsigned programs
that few people have downloaded yet, especially emulators and recompiled code, which look unusual to a heuristic.
It's a false positive: every program is built from the source in this repository, and the release zip contains no
scripts. If you'd rather check for yourself, upload the zip to https://www.virustotal.com, or build it from source.
To get past the warning, restore the file from Windows Security > Virus & threat protection > Protection history
(Actions > Restore or Allow), or add the collection's folder as an exclusion. Each false-positive report sent to
Microsoft (https://www.microsoft.com/wdsi/filesubmission) helps clear it for everyone.

## Sources and thanks

- The light synths are Jeff Minter's / Llamasoft's, included with permission.
- mwenge's Llamasoft Source Code Project, https://mwenge.github.io/llamaSource/, made much of this possible:
  - Psychedelia and Colourspace: https://github.com/mwenge/psychedelia (commented disassembly; Colourspace in its
    COLORSPACE.md and src)
  - Virtual Light Machine: https://github.com/mwenge/vlm (reconstructed source; the VirtualLightMachine.jag in the
    package is its build)
- VLM-2: MoparStephen's VLM2-Nuon, https://github.com/MoparStephen/VLM2-Nuon - its firmware research and runner
  (our field feed is ported from it, MIT) made the native VLM-2 possible. The 2002 version came to light thanks to
  Kitrinx, cubanismo and MoparStephen of TheHelper Discord.
- Trip-A-Tron's manual was typed up by James "Piku" Grimwood in 2003; Colourspace's is Jeff's own, from Antic's
  disk; Colourspace ST's is Jeff's readme from its shareware disk (SPACE.TXT); Neon's is Jeff's guide from
  minotaurproject.co.uk.
- Emulation and libraries: VICE, Atari800, Musashi, SDL 3, miniaudio, miniz, stb_image, fmt, the ReXGlue SDK (its
  PowerPC headers, in Neon). Virtual Jaguar (our fork is in `third_party/virtualjaguar`) checked the native VLM
  against the real thing; it is only in the test build vlmcheck.exe, not in the package. `licenses/THIRD-PARTY-NOTICES.txt` lists every part, its licence and its source.
- Neon Rev: Gridrunner Revolution is Llamasoft's (on Steam); Neon Rev runs inside your own copy and ships none of it.

## Building

Windows, Visual Studio 2026 (18) with its clang and CMake, Ninja, Git Bash, Python 3 with Pillow (for the art
scripts). The repository has no disks, firmware or dashboard files: put them in `Private\` (see CLAUDE.md "Layout").

1. `third_party\SDL` (SDL 3.4.16 source) and `third_party\miniaudio` (0.11.21); `tripatron\third_party\musashi`
   (https://github.com/kstenerud/Musashi) and `tripatron\third_party\miniaudio`.
2. The libretro cores: `tools/build_cores.sh` in Git Bash with a MinGW-w64 gcc / make (`MINGW=<its folder>`).
3. `build.bat` -> `build\` (the launcher, Psychedelia, Colourspace, the VLM, VLM-2); `tripatron\build.bat`.
4. Neon: the ReXGlue SDK (https://github.com/rexglue/rexglue-sdk, with the patches named in
   `neon/patches/rexglue-sdk`) installed to `neon\third_party\rexglue-sdk\win-amd64`, `dash.xex` in
   `Private\Neon\`, then `neon\build_trimmed.bat` / `neon\Tools\package_portable.ps1`.
5. Neon Rev: `neonrev\build.bat` (Visual Studio's 32-bit cl) -> `neonrev\build\d3d9.dll`.
6. `tools\package_collection.ps1 -Public` -> `dist\public\LightsynthCollection-<version>.zip`.

Linux (x86-64): `tools/build_linux.sh` fetches the libraries and builds the launcher, Psychedelia, both Colourspaces,
Trip-A-Tron, the VLM and VLM-2 (`linux/Containerfile` lists the packages); `tools/package_linux.sh` and
`linux/build_rpm.sh` package them. It needs PipeWire or PulseAudio to hear the music, and Vulkan for the CRT looks and
VLM-2's high resolution. Neon and Neon Rev are not in the Linux port.

CLAUDE.md (and `tripatron/CLAUDE.md`, `neon/CLAUDE.md`, `neonrev/CLAUDE.md`) are the working notes: how each part works, the addresses
and patches, test options. PLAN.md has the status and ideas.

## Licence

Our code is under the MIT No Attribution licence (LICENSE), `vlm.exe` included since 2.0 (native, no emulator
inside; the test build vlmcheck.exe, with Virtual Jaguar, is GPL-3 as a whole and isn't shipped). The emulator
cores (VICE, Atari800) are GPL-2 programs of their own. See `licenses/THIRD-PARTY-NOTICES.txt`.
