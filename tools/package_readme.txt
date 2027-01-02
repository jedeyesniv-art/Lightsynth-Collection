LIGHTSYNTH COLLECTION 2.1
Jeff Minter's light synthesisers, 1984 - 2010, on the PC - each one playing along to whatever music the PC plays.
Eight light synths, from Psychedelia to Gridrunner Revolution's Neon, together in one place.

Start LightsynthCollection.exe.

New in 2.1
  VLM-2, ready to play      No firmware to find any more. VLM-2 now comes with the effects of its newest version
                            known, from RCA's DRC480N player (2002): the same 152 effects, some retuned, drawn at
                            352 x 240 - twice as fine as Samsung's - at 20 or 30 frames a second. Samsung's version
                            is still there as an extra (below).
  VLM-2, more to play with  Hold the effect (RT / E), freeze the stick (LT / S), other shapes in the ten llama
                            effects, and the feedback filter on or off (N): off, the blooms turn to bars and grain.
  Easier on the eyes        VLM-2's menu can turn down the colour and the brightness and darken the edges. It makes
                            strong flashing rarer, not gone: take care if you are sensitive to flashing light.
  Colourspace ST            moves on by itself when its picture stays nearly empty.
  Neon                      controllers 2 to 4 now reach it.
  Psychedelia               End and the right Ctrl key no longer restart the C64 or move its joystick.

New in 2.0.2
  Neon Rev on the Deck      Neon Rev now starts on the Steam Deck (there it started the plain game, the Gridrunner
                            Collection's helper put back). One-time setup: Gridrunner Revolution's launch option
                            (below); until it is set the panel says what to type.

New in 2.0.1
  Neon Rev fix              Quitting Neon Rev now always puts Gridrunner Revolution's folder back as it was (with
                            the Gridrunner Collection installed, its d3d9.dll could stay ours, so the game started
                            as Neon Rev every time). A folder left that way is put right at the game's next start.

New in 2.0
  Neon, fully native        Neon now draws with its own renderer on the PC's graphics card - no emulated Xbox
                            360 graphics, no SDK libraries - and the whole program is 5 MB.
  The VLM, native           The Virtual Light Machine rebuilt natively, every effect frame for frame as the Jaguar
                            drew it, now in widescreen (the picture as wide as your screen); no emulator inside.
                            The left stick steers the effect (VLM's Hyperdelic Interactor).
  VLM-2                     native since 1.1; its remaster on the graphics card now works on older cards too.
  Neon Rev (new)            a mod for your own copy of Gridrunner Revolution (Steam) that unlocks the game's own,
                            later Neon as a light synth of its own: 113 scenes never seen alone before.
  Colourspace ST (new)      Jeff's 1986 Atari ST Colourspace, from its shareware disk, on the same Atari ST as
                            Trip-A-Tron: its pad, its own menu page, its strobes softened, played by the music.
  Music, played anew        Psychedelia, both Colourspaces and Trip-A-Tron follow the music's shape: calm, groove,
                            build, peak, release, breakdown and drop, in sections that start on the bar, each with
                            its own rhythm, gestures (13 now) and settings, never repeating what came just before.
                            Trip-A-Tron composes its scenes from layers in its own KML language - lasers that morph
                            between shapes, ribbons, a travelling radar fan, six starfields, its patterns and plot
                            stages - and now and then hands a section to one of Jeff's own lasers or starfields
                            from his demo disk.
  The Lightshow             all eight synths now (Neon Rev and Colourspace ST joined).

The programs aren't code-signed, so the first time one starts Windows may say "Windows protected your PC" (unknown
publisher): choose More info, then Run anyway. Or unblock the zip before unpacking it (right-click it, Properties,
tick Unblock, OK) and no program will ask. The source is at https://github.com/jedeyesniv-art/Lightsynth-Collection.

Microsoft Defender may flag the zip or a program with a name ending in "!ml" (for example
Trojan:Script/Wacatac.H!ml). "!ml" means a machine-learning guess in the cloud, not a match with known malware. It
often falls on new, unsigned programs such as emulators. It's a false positive: everything here is built from the
source above, and the zip contains no scripts. To allow it: Windows Security > Virus & threat protection >
Protection history, pick the item, Actions > Restore (or Allow). A false-positive report to Microsoft
(https://www.microsoft.com/wdsi/filesubmission) helps clear it for everyone.

  Left / Right (d-pad, stick, LB / RB)   choose
  A / Enter                              start
  X / H                                  the program's history card (Up / Down scroll)
  Y / M                                  the program's manual (Colourspace, Colourspace ST, Trip-A-Tron, Neon): Up / Down or the left
                                         stick scroll, Left / Right a page, LB / RB ten pages, Home / End
  Back / Esc                             settings (fullscreen, background motion, backgrounds play the music,
                                         Add to Steam)
  S (keyboard)                           Add to Steam: the collection as a non-Steam game with its library art
                                         (Steam closes for a moment and starts again; already in Steam - on the
                                         Steam Deck always - it sets the art: Steam shows it after a restart)
  B                                      quit
  F11                                    fullscreen on / off

The programs
  Psychedelia (1984, Commodore 64)    psychedelia.exe - the original disk on an emulated C64 (VICE)
  Colourspace (1985, Atari 800)       colourspace.exe - the original disk on an emulated Atari 800 (Atari800)
  Colourspace ST (1986, Atari ST)     Trip-A-Tron\tripatron.exe --program=YAK.PRG - the 1991 shareware disk on the
                                      same emulated Atari ST
  Trip-A-Tron (1988, Atari ST)        Trip-A-Tron\tripatron.exe - the original on an emulated Atari ST
  Virtual Light Machine (1995, Jaguar CD)   vlm.exe - the VLM rebuilt natively, the Jaguar's own pictures, widescreen
  VLM-2 (2000, Nuon DVD players)      VLM-2\vlm2.exe - VLM-2 rebuilt natively, remastered (high resolution, 60 a
                                      second, widescreen; its settings turn that off for the Nuon's own picture)
  Neon (2005, Xbox 360)               Neon\neon.exe - Neon, native on the PC: its own code recompiled, drawn by our
                                      own renderer (needs Direct3D 12)
  Neon Rev (2010, Gridrunner Revolution)   Neon Rev\d3d9.dll - a mod for your own copy of Gridrunner Revolution
                                      (Steam) that unlocks the game's own later Neon: 113 scenes, never before
                                      seen alone, their 3D turned and stretched with the pad
  Lightshow                           all of them mixed live like a TV vision mixer, the changes chosen by the music

Neon needs one file you supply: dash.xex of the Xbox 360 "Blades" dashboard, version 2.0.1888. The Internet
Archive has it: https://archive.org/details/xbox360dashboardxexformat - download "Xbox 360 Dashboard.zip" (607
MB) and drop it on the launcher's window (or just its Dashboards\Blades\dash.xex). The launcher takes out only
the part Neon needs (Neon\game\neon_core.xex, 1.3 MB); nothing else from the zip is kept, and the zip can go.
Until then Neon's panel is greyed out and the Lightshow plays without it.

VLM-2 comes ready to play, with the effects of its newest version known: the RCA DRC480N's, 2002. If you'd like
Samsung's version of 2000 as well, download the DVD-N501's firmware update, nuon.zip, from
http://www.nuon-dome.com/n501firmware.html and drop it on the launcher's window (no need to unzip it), then choose
it in VLM-2's menu: Effects > VLM-2 from. A copy goes in VLM-2\game\.

Neon Rev needs Gridrunner Revolution (Llamasoft, 2010), which you own: it is on sale on Steam (app 27810). The
launcher finds it in your Steam libraries (elsewhere: set grrev_dir in userdata\launcher_settings.txt). Starting
Neon Rev puts Neon Rev\d3d9.dll beside the game (the file already there is kept aside), asks Steam to start the game,
and puts the game's folder back as it was when it closes - starting Gridrunner Revolution from Steam is the game as
usual. Nothing of the game is changed or included here. Until it is installed the panel is greyed out.
On the Steam Deck (once): in Steam, Gridrunner Revolution > Properties > General > Launch Options:
    WINEDLLOVERRIDES="d3d9=n,b" %command%
(the Gridrunner Collection asks for the same line; without it Proton ignores the d3d9.dll beside the game).
In the Lightshow Steam starts the game once, as the show begins; it runs behind the show for the whole show and is
closed (the folder put back) when the show ends. If the game is running already, Neon Rev sits that show out.
Steam's overlay (and Discord's) draw into the game's picture: to keep their pop-ups out of the show, turn the
overlay off for Gridrunner Revolution (in Steam: right-click it, Properties, General).

In the Lightshow (play with it any time; let go and it springs back)
  Left stick left / right    smaller (mirrored tiles, a kaleidoscope) / bigger
  Left stick up / down       glow / echo trails
  RT                         pulses of light on the beat (by how far it is pressed)
  LT                         jitter on the beat
  A / Space                  hold this synth on screen; again: move on
  X / F                      freeze the effects as they are; again: let them go
  B / Back / Esc / a click   end the show (keys: arrows = the left stick, E = RT, Q = LT)
  Right stick                each synth's own touch:
                               Psychedelia / Colourspace: right pulse, left slow-mo, up rush, down shrink
                               Colourspace ST / Trip-A-Tron: places the light (spirograph); in a starfield
                               (Trip-A-Tron), flies it
                               Virtual Light Machine: its Hyperdelic Interactor (about half the effects follow it)
                               VLM-2: its joystick (nearly every effect follows it)
  While Neon is on air both sticks are its own camera: left = zoom (up / down) and roll (left / right), right =
  tumble the scene; let go and Neon's automatic camera squares it up again.

Each listens to the PC's sound output (whatever is playing: Spotify, YouTube, a music player...). Play some music,
then start one. Psychedelia, Colourspace, the VLM, VLM-2 and Neon return to the launcher from their menus (Back / Esc:
Return to launcher); Colourspace ST and Trip-A-Tron through their menus' Quit; Neon Rev from its menu (Back / Esc: Return to
launcher).

In a program
  Psychedelia, Colourspace and Trip-A-Tron share one pad layout: left stick moves the light, RT paints (half
  pressed: pulses), R3 locks it on, LB / RB presets (Trip: palettes), d-pad up / down symmetry, left / right shape
  (Trip: effect), A surprise me, B an accent (burst / strobe; Trip: the number row), LT preset bank (Trip: the
  other demo), Start the music mode (full / pulse / off), Back the menu. Right stick: Psychedelia / Colourspace
  push the live settings out from the preset (pulse, slow-mo, rush, shrink); Trip-A-Tron's places the light
  (spirograph). The PC keyboard is the machine's keyboard, except Esc: the menu (also
  F10 in the first two). Colourspace's own Esc is the key left of 1, Trip-A-Tron's is Shift + Esc.
  VLM: d-pad effect and bank, left stick steers the effect (VLM mode; A B X = the Jaguar's A B C), Y random, Start
  automatic changes, Back the menu.
  VLM-2: d-pad effect (up / down ten at a time), both sticks its joystick (added together: further when they agree,
  cancelling when they don't), Y random, A / Start automatic changes, X beat detection, B remaster on / off, RT
  holds the effect, LT freezes the stick, Back the menu (resolution for slower PCs, widescreen, change timer in
  10 s steps, the shapes the llama effects draw, the feedback filter; Easier on the eyes: less colour, less
  brightness, dark edges - less flashing, not none).
  Colourspace ST: left stick moves the light, RT paints, R3 locks it on, right stick places the light, LB / RB
  presets, d-pad up / down symmetry, left / right shape, A surprise me, B a (soft) strobe, X extra symmetry, Y the
  next palette, LT the picture on / off, L3 the starfield, Start the music mode, Back the menu. The keyboard is
  the ST's (SPACE.TXT's keys; its menu lists them). Its strobes are softened to a glow.
  Trip-A-Tron also: hold LB / RB for the effect / symmetry wheels, Y the Control Panel (held: the plot stages),
  X stops the patterns, L3 held the right mouse button. Its menu lists every control.
  Neon: d-pad preset and bank, F1 the readout, drop music files on its window to play them.
  Neon Rev: RB / LB or the d-pad scene (up / down ten at a time), Y (or R) a random scene, left stick turns the 3D
  shapes and tubes, right stick fly in / out (up / down) and turn, the triggers stretch, Back / Esc the menu
  (scenes on a timer, the scene's number, how strongly the music plays it, stick speed).

Folders
  Psychedelia\, Colourspace\, Virtual Light Machine\, VLM-2\, Trip-A-Tron\, Neon\
               one folder per program: its exe, game\ (its disk: Psychedelia's .d64, Colourspace A.atr,
               VirtualLightMachine.jag, VLM-2's vlm2.dat, Trip-A-Tron's and Colourspace ST's; Neon's neon_core.xex
               once you supply it),
               licenses\, userdata\
  Neon Rev\    d3d9.dll, copied beside the game only while Neon Rev runs (its settings, neonrev.txt, stay in the
               game's folder), + licenses\
  art\         the launcher's panels
  steam_art\   Steam library art for Add to Steam (capsule, wide, hero, logo; by hand: right-click the
               collection in Steam > Manage > Set custom artwork)
  manuals\     the manuals as text: Colourspace (Jeff's, from Antic's disk B), Colourspace ST (Jeff's readme from
               its shareware disk, SPACE.TXT), Trip-A-Tron (typed up by James "Piku"
               Grimwood in 2003), Neon (the Xbox 360 manual from Llamasoft's minotaurproject.co.uk)
  system\      (in Psychedelia\ and Colourspace\) the emulators' own files, written by them
  userdata\    the launcher's settings (launcher_settings.txt) and the Lightshow's; each program keeps its own
  licenses\    our licence and THIRD-PARTY-NOTICES.txt (every part, its licence, where its source is); each
               program's folder has its own licenses\ for what it contains

Licences
  Our code is under the MIT No Attribution licence (vlm.exe too since 2.0: native, with no emulator inside); the
  emulator cores (VICE, Atari800) are GPL-2 programs of their own. Their source - and ours - is in
  the Lightsynth Collection's repository, https://github.com/jedeyesniv-art/Lightsynth-Collection
  (licenses\THIRD-PARTY-NOTICES.txt has the details). The light synths are Jeff Minter's / Llamasoft's, included
  with the blessing of Jeff Minter and Giles. Each program's folder has its own licenses\ (Neon's third-party
  notices are in Neon\licenses\).

This is a local copy: Neon's file and Samsung's VLM-2 firmware in it come from your own copies. Don't share it.
