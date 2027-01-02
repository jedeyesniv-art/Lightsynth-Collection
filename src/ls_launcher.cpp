// ls_launcher.cpp - the Lightsynth Collection: the light synth picker (lightsynth.exe).
//
// Jeff Minter's light synths in date order, each its own program started as a separate process (as the Tempest
// Collection's launcher, its src/launcher.cpp, whose process / focus handling this is): ours next to the
// launcher (psychedelia.exe, colourspace.exe, vlm.exe, started with --from-launcher: their menus then say "Return to
// launcher"), and our two forks (independent of the projects they came from): Trip-A-Tron
// (tripatron\, from Llamasoft on the ST: tripatron.exe --program=TRIP.PRG) and
// Neon (neon.exe, the Xbox 360 dashboard's light synth). While one runs the launcher stays underneath it ("Starting
// ..."), hands its window the front, and takes the front back when it quits.
//
// The look (src/ls_view.cpp): cover panels scrolled left / right, each with a small light synth behind it that plays
// the music the PC is playing (music.cpp loopback); X opens the program's history card.
// Art: art\ next to the program (a package) or the repo's Art\panels\ (tools/launcher_art.py; never in git).
// userdata\launcher_settings.txt (the settings menu: Back / Esc).
//
// Tests: --shot=<file.bmp> saves frame --frames=N (default 90) and exits; --select=N starts on entry N; --card=N opens
// N's history card (--scroll=K lines down; --manual=N opens its manual); --music=<wav> plays a file into the backgrounds (not heard) instead of
// the loopback; --autostart=N starts entry N at once and logs the focus hand-over on stderr; --menu opens the
// settings menu; --more=N opens ALSO BY LLAMASOFT's list on row N (LAUNCHER_DRY_URL=1: A logs the link, opens nothing).
// LAUNCHER_FB_DEBUG=1 shows the raw feedback buffers.
// Keys: Left / Right choose, Enter / Space / A start, X (keyboard H) history card, Y (keyboard M) the manual (scroll
// with up / down or the left stick, page with left / right, LB / RB ten pages), F11 fullscreen, Esc / Back settings,
// B quit.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <shellapi.h>
#else
#include "mac_proc.h"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "ls_show.h"
#include "ls_view.h"
#include "menu.h"
#include "music.h"
#include "platform.h"
#include "settings.h"
#include "user_data.h"
#include "steam_shortcut.h"

namespace fs = std::filesystem;

namespace {

const char kDefaults[] =
    "# Lightsynth Collection launcher settings (key = value; '#' starts a comment).\n"
    "\n"
    "# 1 = start fullscreen (F11 toggles and remembers).\n"
    "fullscreen = 1\n"
    "\n"
    "# How much the backgrounds move: full, reduced or still; 1 = they play the music the PC is playing.\n"
    "motion = full\n"
    "react = 1\n"
    "\n"
    "# 1 = leave out the programs that can't be started here (program or files missing).\n"
    "hide_missing = 0\n"
    "\n"
    "# Trip-A-Tron and Neon come from our other projects. Empty = looked for in Trip-A-Tron\\ and Neon\\ next to the\n"
    "# launcher, then in our forks' folders (tripatron\\build, neon\\dist\\Neon); or the full path of tripatron.exe /\n"
    "# neon.exe here.\n"
    "trip_exe =\n"
    "neon_exe =\n"
    "\n"
    "# Neon Rev: our d3d9.dll (empty = Neon Rev\\ next to the launcher, then neonrev\\build) and Gridrunner\n"
    "# Revolution's folder (empty = found in Steam's libraries).\n"
    "neonrev_dll =\n"
    "grrev_dir =\n"
    "\n"
    "# The Lightshow: seconds each light synth stays on air (then the music chooses the moment to change); 1 = its\n"
    "# name shown when it comes on.\n"
    "show_seconds = 40\n"
    "show_captions = 1\n"
    "# The older synths' 4:3 pictures: fill = cover the screen (top and bottom cut), whole = all of it, with bars.\n"
    "show_fit = fill\n";

// The history cards (X): a few paragraphs each. Ours: what the program was, then what this version adds.
struct Prog {
  const char* id;        // art, look (ls_view)
  const char* title;
  const char* detail;    // year, machine
  const char* by;
  const char* blurb;     // one line on the panel
  std::vector<std::string> card;
  // how to start it
  const char* exe;               // the program's file name
  const char* setting;           // the launcher setting with its path (external programs), or nullptr (ours)
  std::vector<std::string> dev;  // external: where our forks build it (relative to the launcher's folder)
  const char* args;              // after the program's path
  const char* in_folder;         // its folder next to the launcher (a package; ours fall back to beside it: build\)
};

const std::vector<Prog>& Progs() {
  static std::vector<Prog> p = {
      {"psy", "PSYCHEDELIA", "1984 - COMMODORE 64", "JEFF MINTER - LLAMASOFT",
       "THE FIRST LIGHT SYNTH: PAINT SYMMETRICAL LIGHT WITH THE JOYSTICK",
       {"Jeff Minter's first light synthesiser. Instead of a game, a joystick-driven instrument for light: move the "
        "cursor, hold fire, and a pattern of coloured pixels blooms out of it, mirrored by the symmetry you choose, "
        "pulsing and fading in trails. The keys load presets (patterns, speeds, pulse widths), switch the symmetry "
        "and the shape, and record and play back sequences.",
        "It came out on the Commodore 64 in 1984 (with versions for the VIC-20 and C16) as 'a light synthesiser' - "
        "meant to be played along to music on the stereo. Everything Jeff made in this line since grew from it.",
        "Here: the original disk on an emulated C64 (VICE). The music the PC plays can play it for you - moving "
        "the cursor, holding fire on the beats, choosing presets at breakdowns and drops - and the pad makes it an "
        "instrument: the right stick pushes pulse, slow-motion, rush and shrink out from the preset, the d-pad "
        "steps symmetry and shape, LB / RB the presets. Readouts beside the picture show what is on.",
        "Source: mwenge's commented disassembly (github.com/mwenge/psychedelia)."},
       "psychedelia.exe", nullptr, {}, "--from-launcher", "Psychedelia"},
      {"csp", "COLOURSPACE", "1985 - ATARI 800", "JEFF MINTER - LLAMASOFT",
       "PSYCHEDELIA GROWN UP: LIGHTFORMS, EXPLOSIONS AND SCREEN MODES",
       {"The Atari 8-bit follow-up to Psychedelia. The same idea - a cursor that leaves mirrored, pulsing light - "
        "with much more to play: two dozen lightforms, explosion mode, trails up to 64 steps long, a choice of "
        "screen modes from chunky to fine, a strobe, and presets on the keys. It starts in its own demo until you "
        "touch the stick.",
        "Colourspace ST followed on the Atari ST in 1986, and Trip-A-Tron after that.",
        "Here: the original disk on an emulated Atari 800 (Atari800, Altirra's OS). As with Psychedelia, the music "
        "can play it or you can: the right stick pushes pulse, slow-motion, rush and shrink, the d-pad steps "
        "symmetry and lightform, B strobes while held, Y changes the screen mode.",
        "Source: mwenge's commented disassembly (github.com/mwenge/psychedelia)."},
       "colourspace.exe", nullptr, {}, "--from-launcher", "Colourspace"},
      {"cst", "COLOURSPACE ST", "1986 - ATARI ST", "JEFF MINTER - LLAMASOFT",
       "JEFF'S FIRST ST PROGRAM: THE DIRECT ANCESTOR OF TRIP-A-TRON",
       {"Colourspace on the Atari ST, and Jeff's first program for it - his first 68000 code, 'in those days there "
        "were no guru-books to help you figure it all out'. The mouse moves the light and the left button paints; "
        "six symmetries, eight pattern shapes, nine palettes, a starfield, strobes, and twenty presets, some with "
        "NeoChrome pictures as foregrounds and backdrops.",
        "It was one of the first ST products in 1986, and in 1991 Llamasoft released it as shareware as 'an "
        "excellent advertisement for Trip-A-Tron' - a lightsynth being hard to describe to anyone who has never "
        "seen one. Its readme is the manual here (Y).",
        "Here: the shareware disk on our own ST machine, Trip-A-Tron's. The music the PC plays can move the light "
        "and choose presets, palettes and symmetries; the left stick moves it yourself, RT paints, LB / RB the "
        "presets, the d-pad symmetry and shape, A a surprise. Its strobes are softened to a glow."},
       "tripatron.exe", "trip_exe", {"..\\tripatron\\build\\tripatron.exe"},
       "--program=YAK.PRG --from-launcher=lightsynth", "Trip-A-Tron"},
      {"trip", "TRIP-A-TRON", "1988 - ATARI ST", "JEFF MINTER - LLAMASOFT",
       "A LIGHT SYNTH WITH ITS OWN LANGUAGE: KML",
       {"Jeff's big light synth for the Atari ST: two disks and a thick manual in a ring binder. Presets and demos "
        "on the keys, pop-up menus 'lightened by Jeff Minter's sense of humour', DEGAS and NEOchrome pictures that "
        "can be loaded and animated, and KML - a language of 120 commands for writing your own light shows.",
        "Its advert said it was 'not a sound to light program': it gave its users an interactive link between the "
        "ST and their imaginations, to enjoy along with music of all kinds. It became shareware in 1992.",
        "Here: the original disks on our own ST machine (from our Llamasoft on the ST project), with REACT TO "
        "MUSIC - the music the PC plays drives it, as the advert never promised - and its manual (Y)."},
       "tripatron.exe", "trip_exe", {"..\\tripatron\\build\\tripatron.exe"},
       "--program=TRIP.PRG --from-launcher=lightsynth", "Trip-A-Tron"},
      {"vlm", "VIRTUAL LIGHT MACHINE", "1995 - ATARI JAGUAR CD", "JEFF MINTER - ATARI",
       "THE JAGUAR CD'S MUSIC VISUALISER: 81 EFFECTS ON THE KEYPAD",
       {"Built into the Atari Jaguar CD: put in a music CD and the Virtual Light Machine turned it into light. The "
        "Jaguar's DSP listened to the CD (a fast Fourier transform of the audio) and its GPU drew one of 81 effects "
        "- nine banks of nine on the pad's keypad - reacting to the bass, the beats and the spectrum. A hidden "
        "tenth bank and an edit mode for making your own effects were left in for those who found them.",
        "It was the first light synth that listened by itself. A VLM-2 followed in 2000, inside Nuon DVD players.",
        "Here: the VLM rebuilt natively - every frame the same as the Jaguar's, checked against an emulated "
        "Jaguar - listening to the music the PC is playing in place of the CD drive, and as wide as your screen. "
        "D-pad: effect and bank, left stick steers the effect, Y random, Start automatic changes.",
        "Source: mwenge's reconstructed source (github.com/mwenge/vlm)."},
       "vlm.exe", nullptr, {}, "--from-launcher", "Virtual Light Machine"},
      {"vlm2", "VLM-2", "2000 - NUON DVD PLAYERS", "JEFF MINTER - VM LABS",
       "THE NUON'S LIGHT SYNTH: 152 EFFECTS INSIDE A DVD PLAYER",
       {"The Virtual Light Machine's successor, written by Jeff Minter for VM Labs' Nuon - a media processor built "
        "into DVD players such as Samsung's DVD-N501. Put a music CD in the player and VLM-2 turned it into light: "
        "152 effects of feedback, flowing lines, discs and warps, steered by the music's spectrum and beats, the "
        "remote choosing effects and the controller's stick playing them.",
        "Here: VLM-2 rebuilt natively from what the players' firmware does, with the effects of the newest one known "
        "(the RCA DRC480N's, 2002), listening to the music the PC plays - then remastered: drawn again at the screen's "
        "resolution, 60 pictures a second and widescreen. The settings turn all that off for the Nuon's own 352 x "
        "240 picture. Samsung's version of 2000 is there for those who have the N501's firmware (nuon.zip).",
        "D-pad: effect (up / down ten at a time); both sticks: VLM-2's joystick, added together; Y random; A auto "
        "change; X beat detection; B remaster on / off; RT holds the effect, LT freezes the stick.",
        "Thanks to Kitrinx, cubanismo and MoparStephen of TheHelper Discord, and to "
        "MoparStephen's VLM2-Nuon research (github.com/MoparStephen/VLM2-Nuon)."},
       "vlm2.exe", nullptr, {}, "--from-launcher", "VLM-2"},
      {"neon", "NEON", "2005 - XBOX 360", "JEFF MINTER - LLAMASOFT FOR MICROSOFT",
       "THE XBOX 360 DASHBOARD'S LIGHT SYNTH: 100 PRESETS",
       {"The music visualiser of the original Xbox 360 dashboard: play music on the console and Neon filled the "
        "screen with layered, feedback-driven light reacting to it - a hundred presets, with the pads able to "
        "steer layers live. For many people it was the first Jeff Minter light synth they ever saw.",
        "Here: Neon itself, running natively on the PC, "
        "listening to whatever the PC plays (or files dropped on its window), at full resolution and 60 frames a "
        "second. D-pad: preset and bank; Back: the readout; Esc twice quits."},
       "neon.exe", "neon_exe",
       {"..\\neon\\dist\\Neon\\neon.exe"
#ifdef __APPLE__
        , "..\\neon\\out\\build\\mac-lite\\neon_lite"   // (the macOS port's build: tools/build_neon_mac.sh)
#endif
       }, "--neon_from_launcher=true",
       "Neon"},
      {"nrev", "NEON REV", "2010 - GRIDRUNNER REVOLUTION", "JEFF MINTER - LLAMASOFT",
       "NEON'S PC ENGINE: GRIDRUNNER REVOLUTION'S 113 SCENES, ALONE",
       {"Gridrunner Revolution, Llamasoft's 2010 shooter for the PC, runs on Neon - the Xbox 360 dashboard's light "
        "synth, grown into a game engine - and carries 113 Neon scenes of its own: layered feedback, ribbons, "
        "tunnels and plasma, made for the PC five years after the dashboard.",
        "Here: those scenes alone, without the game, following whatever the PC plays. Neon Rev runs inside your "
        "own copy of Gridrunner Revolution (Steam): the launcher puts one small file of ours (d3d9.dll) beside the "
        "game while it runs and takes it away again afterwards. Nothing of the game is changed or shipped.",
        "RB / LB or the d-pad: scene (up / down: ten at a time); Y: a random one; left stick: turn the 3D shapes and tubes; right stick: fly in / out and turn; the triggers: stretch; Back: the settings "
        "(scenes on a timer, how strongly the music plays it)."},
       "d3d9.dll", "neonrev_dll", {"..\\neonrev\\build\\d3d9.dll"}, "", "Neon Rev"},
      {"show", "LIGHTSHOW", "ALL OF THEM - MIXED LIVE", "DIRECTED BY THE MUSIC",
       "THE LIGHT SYNTHS MIXED LIKE LIVE TELEVISION, THE MUSIC CHOOSING THE CUTS",
       {"Forty years of Jeff Minter's light synths on one screen. The Lightshow runs them behind the scenes, each "
        "playing itself to the music the PC is playing, and cuts between them like a vision mixer: a new synth "
        "with a new look every so often, the next one always warming up out of sight.",
        "The music chooses the moment: a drop brings the next one in with a burst, a breakdown dissolves slowly "
        "into it, the end of a phrase crossfades or cuts on the beat.",
        "Any button or key brings you back here. How long each one stays on air and the captions are in the "
        "settings (Back)."},
       "", nullptr, {}, "", nullptr},
      {"more", "ALSO BY LLAMASOFT", "JEFF MINTER'S GAMES ON STEAM", "AND OUR OTHER REMASTERED COLLECTIONS",
       "", {}, "", nullptr, {}, "", nullptr},
  };
#ifndef _WIN32
  // Neon Rev is a Windows mod for a Windows game (Gridrunner Revolution's d3d9.dll): not in the macOS port's list
  static const bool trimmed = [] {
    std::erase_if(p, [](const Prog& g) { return std::string(g.id) == "nrev"; });
    return true;
  }();
  (void)trimmed;
#endif
  return p;
}

// Not a program: LIGHTSHOW mixes the others, ALSO BY LLAMASOFT is a list of links.
bool IsSynth(const std::string& id) { return id != "show" && id != "more"; }
// In the Lightshow: all of them (Neon Rev since 2026-12-06: Steam starts it once, as the show begins - lsshow
// Synth::resident).
bool InShow(const std::string& id) { return IsSynth(id); }

// ALSO BY LLAMASOFT (the Tempest Collection's MORE LLAMASOFT list): Jeff's games on Steam (by year), then the free
// ones on GitHub - our other collections and Frogacuda's OpenMinotaur. Pictures: Art\panels\more_<key>.png
// (tools/more_art.py).
struct MoreGame {
  const char* key;
  const char* title;
  const char* line;
  const char* app;   // Steam app ID, or nullptr (GitHub)
  const char* url;   // the store / project page
};
const MoreGame kMore[] = {
    {"gridrunner_revolution", "GRIDRUNNER REVOLUTION", "2010 - STEAM", "27810",
     "https://store.steampowered.com/app/27810/Gridrunner_Revolution/"},
    {"minotaur_arcade", "MINOTAUR ARCADE VOLUME 1", "2018 - STEAM - GRIDRUNNER AND GOATUP", "906110",
     "https://store.steampowered.com/app/906110/Minotaur_Arcade_Volume_1/"},
    {"polybius", "POLYBIUS", "2018 - STEAM", "906120", "https://store.steampowered.com/app/906120/POLYBIUS/"},
    {"moose_life", "MOOSE LIFE", "2020 - STEAM", "1342740", "https://store.steampowered.com/app/1342740/Moose_Life/"},
    {"akka_arrh", "AKKA ARRH", "2023 - STEAM", "2005680", "https://store.steampowered.com/app/2005680/Akka_Arrh/"},
    {"jeff_minter_story", "LLAMASOFT: THE JEFF MINTER STORY", "2024 - STEAM", "2236680",
     "https://store.steampowered.com/app/2236680/Llamasoft_The_Jeff_Minter_Story/"},
    {"i_robot", "I, ROBOT", "2025 - STEAM", "2932910", "https://store.steampowered.com/app/2932910/I_Robot/"},
    {"tempest", "THE TEMPEST COLLECTION", "TEMPEST 1981 TO TEMPEST 4000, REMASTERED FOR PC", nullptr,
     "https://github.com/jedeyesniv-art/Tempest-Collection"},
    {"minotaur_project", "MINOTAUR PROJECT REMASTERED", "JEFF MINTER'S MINOTAUR PROJECT iOS GAMES ON PC", nullptr,
     "https://github.com/jedeyesniv-art/MinotaurProjectRemastered"},
    {"openminotaur", "OPENMINOTAUR - BY FROGACUDA", "MINOTAUR PROJECT iOS GAMES: WINDOWS, ANDROID, ARM", nullptr,
     "https://github.com/Frogacuda/OpenMinotaur"},
    {"llamasoft_st", "LLAMASOFT ON THE ST REMASTERED", "JEFF MINTER'S ATARI ST GAMES, REMASTERED", nullptr,
     "https://github.com/jedeyesniv-art/Llamasoft-on-the-Atari"},
};
constexpr int kMoreFirstOurs = 7;

// Running under Wine / Proton (the Steam Deck): ntdll exports wine_get_version. LAUNCHER_FAKE_WINE=1: act so on
// Windows (tests).
bool UnderWine() {
#ifdef _WIN32
  HMODULE nt = GetModuleHandleW(L"ntdll.dll");
  return (nt && GetProcAddress(nt, "wine_get_version") != nullptr) || std::getenv("LAUNCHER_FAKE_WINE") != nullptr;
#else
  return false;
#endif
}

// A program's file / folder as Progs() names it (Windows style: "..\\x\\y.exe"), as this system names it: macOS
// builds have no .exe and use '/'.
fs::path NativeName(std::string s) {
#ifndef _WIN32
  for (auto& c : s) if (c == '\\') c = '/';
  if (s.size() > 4 && s.compare(s.size() - 4, 4, ".exe") == 0) s.resize(s.size() - 4);
#endif
  return fs::path(s);
}

// ---- Steam (add to Steam / its library art: steam_shortcut.h; the Tempest Collection's launcher.cpp helpers) ----
// A path as Steam wrote it, for this process: Linux paths ("/home/deck/...") are on Wine's Z: drive
// (LAUNCHER_LINUX_DRIVE overrides it, for tests on Windows); Windows paths stay.
fs::path HostPath(std::string p) {
  if (p.empty() || p[0] != '/') return fs::path(p);
  const char* drive = std::getenv("LAUNCHER_LINUX_DRIVE");
  for (auto& c : p) if (c == '/') c = '\\';
  return fs::path(std::string(drive ? drive : "Z:") + p);
}
// Steam's own folders: Windows Steam's (registry), and under Proton the real Steam client's, which Steam passes to
// every Proton game (a non-Steam shortcut too) as STEAM_COMPAT_CLIENT_INSTALL_PATH (a Linux path).
// LAUNCHER_NO_REGISTRY=1 skips the registry (tests of the Deck path on Windows).
#ifdef _WIN32
std::vector<fs::path> SteamRoots() {
  std::vector<fs::path> roots;
  if (const char* p = std::getenv("STEAM_COMPAT_CLIENT_INSTALL_PATH"); p && *p) roots.push_back(HostPath(p));
  char steam[MAX_PATH] = {};
  DWORD size = sizeof(steam);
  if (!std::getenv("LAUNCHER_NO_REGISTRY") &&
      RegGetValueA(HKEY_CURRENT_USER, "Software\\Valve\\Steam", "SteamPath", RRF_RT_REG_SZ, nullptr, steam, &size) ==
          ERROR_SUCCESS)
    roots.push_back(fs::path(steam));
  return roots;
}
// Windows Steam's program (registry SteamPath), or empty.
fs::path SteamExePath() {
  char steam[MAX_PATH] = {};
  DWORD size = sizeof(steam);
  if (RegGetValueA(HKEY_CURRENT_USER, "Software\\Valve\\Steam", "SteamPath", RRF_RT_REG_SZ, nullptr, steam, &size) !=
      ERROR_SUCCESS)
    return {};
  const fs::path exe = fs::path(steam) / "steam.exe";
  return fs::exists(exe) ? exe : fs::path{};
}
// A running process by file name (a handle to wait on, or nullptr).
HANDLE FindProcess(const wchar_t* exe) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return nullptr;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  HANDLE found = nullptr;
  for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe))
    if (_wcsicmp(pe.szExeFile, exe) == 0)
      found = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
  CloseHandle(snap);
  return found;
}
// Runs a program with arguments and does not wait; false on failure.
bool RunDetached(const fs::path& exe, const std::wstring& args) {
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring cmd = L"\"" + exe.wstring() + L"\" " + args;
  if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, exe.parent_path().c_str(), &si, &pi))
    return false;
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}
// Steam installed here: it registers the steam:// links.
bool SteamThere() {
  HKEY k = nullptr;
  if (RegOpenKeyExW(HKEY_CLASSES_ROOT, L"steam\\Shell\\Open\\Command", 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
  RegCloseKey(k);
  return true;
}
// Under Proton a Steam game runs in its own Wine prefix, out of our process list - but Linux's own list is on Wine's
// Z: drive: true while some process's command line (Z:\proc\<pid>\cmdline) names `exe`. LAUNCHER_PROC_DIR replaces
// Z:\proc (tests). False also when the list can't be read. (The Gridrunner Collection's launcher_win.cpp.)
bool LinuxProcessRunning(const wchar_t* exe) {
  const char* dir_env = std::getenv("LAUNCHER_PROC_DIR");
  const std::wstring dir = dir_env ? fs::path(dir_env).wstring() : L"Z:\\proc";
  std::string want;
  for (const wchar_t* c = exe; *c; ++c) want += char(std::tolower(char(*c)));
  WIN32_FIND_DATAW fd;
  HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return false;
  bool found = false;
  do {
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] < L'0' || fd.cFileName[0] > L'9') continue;
    if (FILE* f = _wfopen((dir + L"\\" + fd.cFileName + L"\\cmdline").c_str(), L"rb")) {
      char buf[4096];
      const size_t n = std::fread(buf, 1, sizeof buf, f);
      std::fclose(f);
      std::string s(buf, n);
      for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
      found = s.find(want) != std::string::npos;
    }
  } while (!found && FindNextFileW(h, &fd));
  FindClose(h);
  return found;
}
// The Steam launch options the player set for `app` (userdata/<id>/config/localconfig.vdf, apps/<app>/LaunchOptions),
// or "?" when Steam's settings can't be read. Read only: Steam keeps that file in memory while it runs and writes it
// back, so we can't set them - the panel tells the player. (The Gridrunner Collection's launcher_win.cpp.)
std::string SteamLaunchOptions(const char* app) {
  auto read = [](const fs::path& p) {
    std::string s;
    if (FILE* f = _wfopen(p.c_str(), L"rb")) {
      char buf[4096];
      for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
      std::fclose(f);
    }
    return s;
  };
  auto value = [](const std::string& s, const std::string& key) {   // \" and \\ escaped
    const size_t k = s.find("\"" + key + "\"");
    const size_t a = k == std::string::npos ? k : s.find('"', k + key.size() + 2);
    std::string v;
    if (a == std::string::npos) return v;
    for (size_t i = a + 1; i < s.size(); ++i) {
      if (s[i] == '"') return v;
      if (s[i] == '\\' && i + 1 < s.size()) ++i;
      v += s[i];
    }
    return std::string();
  };
  bool any_config = false;
  for (const fs::path& root : SteamRoots()) {
    std::error_code ec;
    for (fs::directory_iterator it(root / "userdata", ec), end; !ec && it != end; it.increment(ec)) {
      const std::string s = read(it->path() / "config" / "localconfig.vdf");
      if (s.empty()) continue;
      any_config = true;
      const std::string key = std::string("\"") + app + "\"";
      for (size_t at = s.find(key); at != std::string::npos; at = s.find(key, at + 1)) {
        const size_t open = s.find_first_not_of(" \t\r\n", at + key.size());
        if (open == std::string::npos || s[open] != '{') continue;
        int depth = 0;
        size_t close = open;
        for (; close < s.size(); ++close) {
          if (s[close] == '{') ++depth;
          else if (s[close] == '}' && --depth == 0) break;
        }
        const std::string block = s.substr(open, close - open);
        if (block.find("\"LaunchOptions\"") != std::string::npos) return value(block, "LaunchOptions");
      }
    }
  }
  return any_config ? "" : "?";
}
#else
// macOS: no Add to Steam yet (the menu entry stays hidden: no Steam roots); store pages open in the browser.
bool LinuxProcessRunning(const wchar_t*) { return false; }
std::string SteamLaunchOptions(const char*) { return "?"; }
std::vector<fs::path> SteamRoots() { return {}; }
fs::path SteamExePath() { return {}; }
HANDLE FindProcess(const wchar_t*) { return nullptr; }
bool RunDetached(const fs::path&, const std::wstring&) { return false; }
bool SteamThere() { return false; }
#endif

struct Game {
  const Prog* prog;
  fs::path exe;                    // the program found (empty: not found); Neon Rev: the game's exe
  std::string status;              // why it can't start (empty = ready)
  std::vector<std::string> help;   // what to do
  fs::path dll;                    // Neon Rev: our d3d9.dll
};

// ---- Neon Rev: Gridrunner Revolution (Steam 27810), the user's own; neonrev\ (its d3d9.dll) and its
// start_neonrev.bat do the same as here ----
constexpr const char* kRevApp = "27810";
constexpr const wchar_t* kRevExe = L"GridRunnerRev_PC.exe";

// The game running: in our process list, or on the Deck (Proton: the game in its own prefix, out of our list) in
// Linux's.
bool RevRunning() {
  if (HANDLE h = FindProcess(kRevExe)) {
    CloseHandle(h);
    return true;
  }
  return UnderWine() && LinuxProcessRunning(kRevExe);
}

// The game's folder: the setting grrev_dir, else every Steam library (libraryfolders.vdf's "path"s) that has its
// appmanifest - steamapps\common\<installdir>. Empty if not installed.
fs::path FindRevolution() {
  std::error_code ec;
  const std::string set = settings::Str("grrev_dir", "");
  if (!set.empty()) return fs::exists(fs::path(set) / kRevExe, ec) ? fs::path(set) : fs::path();
  auto quoted = [](const std::string& line, size_t from) {   // the next "..." on the line, \\ unescaped
    const size_t a = line.find('"', from);
    const size_t b = a == std::string::npos ? a : line.find('"', a + 1);
    if (b == std::string::npos) return std::string();
    std::string v = line.substr(a + 1, b - a - 1), out;
    for (size_t k = 0; k < v.size(); ++k) {
      if (v[k] == '\\' && k + 1 < v.size() && v[k + 1] == '\\') ++k;
      out += v[k];
    }
    return out;
  };
  for (const fs::path& root : SteamRoots()) {
    std::vector<fs::path> libs = {root};
    std::ifstream vdf(root / "steamapps" / "libraryfolders.vdf");
    for (std::string line; std::getline(vdf, line);) {
      const size_t k = line.find("\"path\"");
      if (k != std::string::npos) libs.push_back(HostPath(quoted(line, k + 6)));
    }
    for (const fs::path& lib : libs) {
      std::ifstream acf(lib / "steamapps" / (std::string("appmanifest_") + kRevApp + ".acf"));
      if (!acf) continue;
      std::string installdir = "GridRunner Revolution";
      for (std::string line; std::getline(acf, line);) {
        const size_t k = line.find("\"installdir\"");
        if (k != std::string::npos) installdir = quoted(line, k + 12);
      }
      const fs::path dir = lib / "steamapps" / "common" / installdir;
      if (fs::exists(dir / kRevExe, ec)) return dir;
    }
  }
  return {};
}

// The swap (as start_neonrev.bat): the game folder's own d3d9.dll (the Gridrunner Collection's helper, or none) kept
// as d3d9.dll.before-neonrev (none: d3d9.dll.before-neonrev-none), ours put there; neonrev_launcher.txt = our pid
// (Neon Rev's menu then says "Return to launcher"). NeonRevRestore puts it all back - after the game, and at the
// launcher's start if a run was cut short (the game not running).
// Our DLL puts a leftover back itself when the game starts without us (d3d9_proxy.cpp RepairLeftover); the two files
// it leaves in use until the game ends are removed here, at the next install or put-back.
void NeonRevSideFiles(const fs::path& dir) {
  std::error_code ec;
  fs::remove(dir / "d3d9.dll.neonrev-old", ec);
  fs::remove(dir / "d3d9.dll.neonrev-chain", ec);
}
std::string NeonRevInstall(const fs::path& dir, const fs::path& dll) {
  std::error_code ec;
  const fs::path live = dir / "d3d9.dll", kept = dir / "d3d9.dll.before-neonrev", none = dir / "d3d9.dll.before-neonrev-none";
  NeonRevSideFiles(dir);
  if (!fs::exists(kept, ec) && !fs::exists(none, ec)) {   // (an earlier run that didn't finish kept it already)
    if (fs::exists(live, ec)) fs::copy_file(live, kept, fs::copy_options::overwrite_existing, ec);
    else std::ofstream(none).put('\n');
    if (ec) return "could not write to the game's folder (" + ec.message() + ")";
  }
  fs::copy_file(dll, live, fs::copy_options::overwrite_existing, ec);
  if (ec) return "could not put d3d9.dll in the game's folder (" + ec.message() + ")";
  std::ofstream(dir / "neonrev_launcher.txt") << GetCurrentProcessId() << "\n";
  return {};
}
// neonrev_launcher.txt written again (every 2 s while the run is ours): our DLL takes a fresh file for a live owner.
// On the Deck it must - the game runs in Steam's prefix for it, where our process id means nothing (2026-12-12: the
// DLL took every Deck run for a leftover, put the Gridrunner Collection's helper back and ran the plain game).
void NeonRevHeartbeat(const fs::path& dir) {
  std::ofstream(dir / "neonrev_launcher.txt") << GetCurrentProcessId() << "\n";
}
// True once the folder is as it was. The game's d3d9.dll can stay locked a moment after its process has ended (a
// virus scanner, the game's last handles): tried again every 250 ms for up to wait_ms (2026-12-11: one failed try,
// its error then overwritten by the next remove, logged "put back" and left our DLL in for every later start).
bool NeonRevRestore(const fs::path& dir, int wait_ms = 15000) {
  const fs::path live = dir / "d3d9.dll", kept = dir / "d3d9.dll.before-neonrev", none = dir / "d3d9.dll.before-neonrev-none";
  std::error_code ec;
  for (int waited = 0;; waited += 250) {
    ec.clear();
    if (fs::exists(kept, ec)) {
      fs::copy_file(kept, live, fs::copy_options::overwrite_existing, ec);
      if (!ec) fs::remove(kept, ec);
    } else if (fs::exists(none, ec)) {
      if (fs::exists(live, ec)) fs::remove(live, ec);
      if (!ec) fs::remove(none, ec);
    }
    if (!ec || waited >= wait_ms) break;
    Sleep(250);
  }
  if (ec) {   // (the markers stay: tried again later, and our DLL puts it back itself at the game's next start)
    std::fprintf(stderr, "launcher: Neon Rev: %s NOT put back yet (%s)\n", dir.string().c_str(), ec.message().c_str());
    return false;
  }
  std::error_code ignore;
  fs::remove(dir / "neonrev_launcher.txt", ignore);
  fs::remove(dir / "neonrev_show.txt", ignore);
  NeonRevSideFiles(dir);
  std::fprintf(stderr, "launcher: Neon Rev: %s put back as it was\n", dir.string().c_str());
  return true;
}
bool NeonRevLeftOver(const fs::path& dir) {
  std::error_code ec;
  return fs::exists(dir / "d3d9.dll.before-neonrev", ec) || fs::exists(dir / "d3d9.dll.before-neonrev-none", ec) ||
         fs::exists(dir / "neonrev_launcher.txt", ec) || fs::exists(dir / "neonrev_show.txt", ec) ||
         fs::exists(dir / "d3d9.dll.neonrev-old", ec) || fs::exists(dir / "d3d9.dll.neonrev-chain", ec);
}

// A file our programs look for: next to the program, in game\ or Private\, up to three folders up (as they do).
bool FindUp(const fs::path& base, const std::vector<std::string>& names) {
  fs::path d = base;
  std::error_code ec;
  for (int up = 0; up < 4; ++up, d = d.parent_path()) {
    for (const std::string& name : names)
      for (const fs::path n = NativeName(name);   // ("Colourspace ST\\x.msa": a folder on macOS too)
           const fs::path& p : {d / n, d / "game" / n, d / "Private" / n, d / "Private" / "Antic Colourspace" / n})
        if (fs::exists(p, ec)) return true;
    if (d == d.parent_path()) break;
  }
  return false;
}

bool KnowsText(const fs::path& exe, const char* text);

// Neon's dashboard file, where neon.exe looks (neon\src\main.cpp OnConfigurePaths): game\ next to it, its own
// folder, Private\ or Private\Neon\ up the tree. A trimmed neon.exe (it knows "neon_core.xex") loads the core it
// cut from the user's dash.xex, and makes it itself from a dash.xex it finds.
bool NeonDataFound(const fs::path& exe) {
  std::error_code ec;
  const bool trimmed = KnowsText(exe, "neon_core.xex");
  std::vector<fs::path> dirs = {exe.parent_path() / "game", exe.parent_path()};
  for (fs::path d = exe.parent_path(); d.has_relative_path(); d = d.parent_path()) {
    dirs.push_back(d / "Private");
    dirs.push_back(d / "Private" / "Neon");
  }
  for (const fs::path& d : dirs)
    if ((trimmed && fs::exists(d / "neon_core.xex", ec)) || fs::exists(d / "dash.xex", ec)) return true;
  return false;
}

// Dropped on the launcher: a program's own files, which it takes in itself - Neon: dash.xex or a zip holding it ->
// neon.exe --neon_install (it keeps only what Neon needs, in game\ next to it, and leaves the rest behind); VLM-2:
// the N501 firmware update (nuon.zip / NUON.CD) -> vlm2.exe --install (a copy in its game\). A zip may be either:
// the tries run in turn until one takes it. On its own thread; the launcher reads the outcome.
struct DropInstall {
  struct Try {
    std::string id;     // the program (Prog::id)
    fs::path exe;
    std::wstring arg;   // before the file's path: L"--neon_install=" / L"--install="
  };
  std::atomic<int> state{0};   // 0 idle, 1 working, 2 done, 3 failed
  std::string error;           // (written before state becomes 3)
  std::string took;            // the program that took it (written before state becomes 2)
  std::thread worker;
  void Start(std::vector<Try> tries, const fs::path& source, const fs::path& log_dir) {
    if (worker.joinable()) worker.join();
    state = 1;
    error.clear();
    took.clear();
    worker = std::thread([this, tries, source, log_dir] {
      std::error_code ec;
      fs::create_directories(log_dir, ec);
      std::string last_error;
      for (const Try& t : tries) {
        const fs::path out = log_dir / (t.id + "_install.txt");
#ifdef _WIN32
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        HANDLE h = CreateFileW(out.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, nullptr);
        STARTUPINFOW si{sizeof(si)};
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = h;
        PROCESS_INFORMATION pi{};
        std::wstring cmd = L"\"" + t.exe.wstring() + L"\" \"" + t.arg + source.wstring() + L"\"";
        DWORD code = DWORD(-1);
        if (CreateProcessW(t.exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                           t.exe.parent_path().c_str(), &si, &pi)) {
          WaitForSingleObject(pi.hProcess, INFINITE);
          GetExitCodeProcess(pi.hProcess, &code);
          CloseHandle(pi.hProcess);
          CloseHandle(pi.hThread);
        }
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
#else
        DWORD code = DWORD(-1);
        std::string arg;
        for (wchar_t c : t.arg) arg += char(c);
        if (pid_t pid = macproc::Spawn(t.exe, {arg + source.string()}, t.exe.parent_path(), out)) {
          WaitForSingleObject(macproc::Handle(pid), ~DWORD(0));
          GetExitCodeProcess(macproc::Handle(pid), &code);
          CloseHandle(macproc::Handle(pid));
        }
#endif
        std::ifstream f(out);
        std::string line, last;
        while (std::getline(f, line))
          if (!line.empty()) last = line;
        std::fprintf(stderr, "launcher: %s install from %s: exit %lu (%s)\n", t.id.c_str(), source.string().c_str(),
                     code, last.c_str());
        if (code == 0) {
          took = t.id;
          state = 2;
          return;
        }
        last_error = (t.id == "neon" ? "Neon: " : "VLM-2: ") + (last.empty() ? std::string("it couldn't use that file") : last);
      }
      error = tries.size() > 1 ? "that file is neither Neon's dashboard nor the N501 firmware" : last_error;
      state = 3;
    });
  }
  ~DropInstall() {
    if (worker.joinable()) worker.join();
  }
};

Game Make(const Prog& p, const fs::path& base) {
  Game g{&p, {}, {}, {}};
  std::error_code ec;
  if (!IsSynth(p.id)) return g;   // (the Lightshow: MakeGames, from the others; ALSO BY LLAMASOFT: always ready)
  if (!p.setting) {   // ours: in its folder next to the launcher (a package), else next to it (build\)
    g.exe = base / p.in_folder / NativeName(p.exe);
    if (!fs::exists(g.exe, ec)) g.exe = base / NativeName(p.exe);
    if (!fs::exists(g.exe, ec)) {
      g.status = std::string(p.exe) + " not found";
      g.help = {std::string("It belongs in ") + p.in_folder + "\\ next to the launcher."};
      g.exe.clear();
      return g;
    }
    const fs::path here = g.exe.parent_path();   // its core next to it; its disk there, in game\ or up the tree
    const std::string id = p.id;
    if (id == "psy") {
      if (!fs::exists(here / ("vice_x64_libretro" LS_CORE_EXT), ec)) g.help.push_back("vice_x64_libretro" LS_CORE_EXT " (the C64) next to it");
      if (!FindUp(here, {"Psychedelia (1984)(Llamasoft).d64", "psychedelia.d64", "psychedelia.prg"}))
        g.help.push_back("the disk: Psychedelia (1984)(Llamasoft).d64 in its game\\");
    } else if (id == "csp") {
      if (!fs::exists(here / ("atari800_libretro" LS_CORE_EXT), ec)) g.help.push_back("atari800_libretro" LS_CORE_EXT " (the Atari 800) next to it");
      if (!FindUp(here, {"Colourspace A.atr", "colourspace.atr", "colourspace.xex"}))
        g.help.push_back("the disk: Colourspace A.atr in its game\\");
    } else if (id == "vlm") {
      if (!FindUp(here, {"VirtualLightMachine.jag"})) g.help.push_back("VirtualLightMachine.jag in its game\\");
    } else if (id == "vlm2") {
      // vlm2.dat, shipped (tools/vlm2_data.py); the Samsung's firmware update works as well, the user's to supply
      // (vlm2_main.cpp FindFirmware; a drop installs it as game\nuon.zip / NUON.CD / nuon.bin)
      if (!FindUp(here, {"vlm2.dat", "vlm2.bin", "nuon.zip", "NUON.CD", "nuon.bin", "VLM2\\vlm2.dat", "VLM2\\vlm2.bin", "VLM2\\nuon.zip", "VLM2\\NUON.CD"})) {
        g.status = "firmware needed";
        g.help = {"vlm2.dat is missing. The Samsung DVD-N501's firmware update works too:",
                  "Download nuon.zip from www.nuon-dome.com/n501firmware.html",
                  "and drop it on this window - no need to unzip it."};
        return g;
      }
    }
    if (!g.help.empty()) {
      g.status = "files needed";
      g.help.insert(g.help.begin(), "Missing:");
    }
    return g;
  }
  // from our other projects: the setting, its folder next to the launcher, the project's own build
  std::vector<fs::path> tried;
  const std::string set = settings::Str(p.setting, "");
  if (!set.empty()) tried.push_back(fs::path(set));
  tried.push_back(base / p.in_folder / NativeName(p.exe));
  for (const std::string& d : p.dev) tried.push_back((base / NativeName(d)).lexically_normal());
  for (const fs::path& t : tried)
    if (fs::exists(t, ec) && !fs::is_directory(t, ec)) {
      g.exe = t;
      if (std::string(p.id) == "nrev") {   // ours found; the game is the user's own
        g.dll = t;
        const fs::path dir = FindRevolution();
        g.exe = dir.empty() ? fs::path() : dir / kRevExe;
        if (dir.empty()) {
          g.status = "Gridrunner Revolution needed";
          g.help = {"Neon Rev runs inside your own Gridrunner Revolution (Llamasoft, 2010):",
                    "install it from Steam - it is on sale there (app 27810).",
                    "Elsewhere than Steam's libraries: set grrev_dir in userdata\\launcher_settings.txt."};
        } else if (UnderWine()) {   // Proton loads a d3d9.dll beside the game only with a native-first override
          const std::string opts = SteamLaunchOptions(kRevApp);
          if (opts != "?" && opts.find("d3d9") == std::string::npos) {
            g.status = "setup needed";
            g.help = {"One-time setup on the Steam Deck - in Steam:",
                      "Gridrunner Revolution > Properties > General > Launch Options:",
                      "    WINEDLLOVERRIDES=\"d3d9=n,b\" %command%"};
          }
        }
        return g;
      }
      if (std::string(p.id) == "cst") {   // Trip-A-Tron's exe (one that knows YAK.PRG) + the shareware disk
        if (!KnowsText(t, "colourspace_st")) {
          g.status = "tripatron.exe too old";
          g.help = {"This tripatron.exe predates Colourspace ST: use the one that came with this launcher."};
        } else if (!FindUp(t.parent_path(), {"colour_space_llamasoft.msa", "Colourspace ST\\colour_space_llamasoft.msa",
                                              "Colourspace ST\\YAK.PRG"})) {
          g.status = "files needed";
          g.help = {"Missing:", "the disk: colour_space_llamasoft.msa in Trip-A-Tron\\game\\Colourspace ST\\"};
        }
        return g;
      }
      if (std::string(p.id) == "neon" && !NeonDataFound(t)) {
        g.status = "dashboard file needed";
        g.help = {"Drop dash.xex, or the whole \"Xbox 360 Dashboard.zip\", on this window:",
                  "the Internet Archive has it - archive.org/details/xbox360dashboardxexformat.",
                  "Neon takes out only the part it needs (1.3 MB); the rest is left behind."};
      }
      return g;
    }
  g.status = std::string(p.exe) + " not found";
  g.help = {std::string("Looked for it in ") + p.in_folder + "\\ next to the launcher and in " + (base / NativeName(p.dev[0])).lexically_normal().string() + ";",
            std::string("or set ") + p.setting + " in userdata\\launcher_settings.txt to where it is."};
  return g;
}

std::vector<Game> MakeGames(const fs::path& base) {
  std::vector<Game> out;
  for (const Prog& p : Progs()) out.push_back(Make(p, base));
  int ready = 0;
  for (const Game& g : out)
    if (InShow(g.prog->id) && g.status.empty()) ++ready;
  for (Game& g : out)
    if (std::string(g.prog->id) == "show") {
      if (!lsshow::Available()) {
        g.status = "can't run on this PC";
#ifdef _WIN32
        g.help = {"It needs Windows' window capture (Windows 10 version 2004 or later) and Direct3D 11."};
#else
        g.help = {"It needs a graphics renderer for its mixing."};
#endif
      } else if (ready == 0) {
        g.status = "no light synths ready";
        g.help = {"It mixes the others: at least one of them has to be able to start."};
      }
    }
  return out;
}

// Seconds from a synth's start to a real light show in its showcase mode (measured 2026-11-22, with margin).
double Warmup(const std::string& id) {
  return id == "vlm" || id == "vlm2" ? 3 : id == "neon" ? 4 : id == "cst" ? 4 : id == "csp" ? 7 : id == "psy" ? 8 : 10;
}

// True if the program's file has this text in it (an option it knows: older builds don't).
bool KnowsText(const fs::path& exe, const char* text) {
  std::ifstream f(exe, std::ios::binary);
  const std::string all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  return all.find(text) != std::string::npos;
}
// True if the program's file mentions "--showcase" (Llamatron builds from before 2026-11-22 don't have it).
bool KnowsShowcase(const fs::path& exe) { return KnowsText(exe, "showcase"); }

// How each one runs in the Lightshow: windowed 1280x720 (captured, off-screen), its showcase mode, its own
// userdata (the show never changes the player's settings); music_file = tests (heard by none, played by all).
std::vector<lsshow::Synth> ShowPool(const std::vector<Game>& games, const fs::path& udir, const std::string& music_file) {
  std::vector<lsshow::Synth> pool;
  const std::string ud = (udir / "lightshow").string();
  const std::string music = music_file.empty() ? "" : " --music=\"" + fs::absolute(music_file).string() + "\"";
  const std::string fit = std::string(" --showcase-fit=") + (settings::Str("show_fit", "fill") == "whole" ? "whole" : "fill");
  for (const Game& g : games) {
    const std::string id = g.prog->id;
    if (!InShow(id) || !g.status.empty()) continue;
    if (id == "trip" && !KnowsShowcase(g.exe)) {   // an older build would sit on Trip-A-Tron's title screen
      std::fprintf(stderr, "show: %s has no --showcase (too old): Trip-A-Tron left out\n", g.exe.string().c_str());
      continue;
    }
    lsshow::Synth s{id, g.prog->title, g.prog->detail, g.exe, "", Warmup(id)};
    if (id == "nrev") {
      // Neon Rev: our DLL in the user's game (as the panel's A), plus neonrev_show.txt - its showcase: the window
      // 1280x720 off-screen, no menu / pad / text, the show's right stick flies and turns, a new scene each turn -
      // then Steam starts the game. It stays running for the whole show; afterwards closed and the folder put back.
      // (Only if the game isn't running already: then it sits this show out.) The Steam overlay draws into the game's
      // picture: README says how to turn it off for Gridrunner Revolution.
      const fs::path dir = g.exe.parent_path(), dll = g.dll;
      s.resident = true;
      s.proc = kRevExe;
      s.pad_arg = "-";   // (its stick block: named in the config, not on a command line)
      s.start = [dir, dll](const std::string& config) -> std::string {
        if (RevRunning()) return "Gridrunner Revolution is running already: Neon Rev sits this show out";
        std::string err = NeonRevInstall(dir, dll);
        if (err.empty()) {
          std::ofstream(dir / "neonrev_show.txt") << config;
          const std::wstring url = std::wstring(L"steam://rungameid/") + fs::path(kRevApp).wstring();
#ifdef _WIN32
          if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNOACTIVATE)) <= 32)
            err = "Steam couldn't be asked to start it";
#else
          err = "Neon Rev is Windows only";   // (never in the macOS list: Progs)
#endif
        }
        if (!err.empty()) NeonRevRestore(dir);
        else std::fprintf(stderr, "show: Neon Rev: Steam asked to start Gridrunner Revolution\n");
        return err;
      };
      s.stop = [dir] { NeonRevRestore(dir); };
      pool.push_back(s);
      continue;
    }
    if (id == "cst")
      s.args = "--program=YAK.PRG --showcase --window --window-size=1280x720 --userdata=\"" + (fs::path(ud) / "cst").string() + "\"" + music + fit;
    else if (id == "trip")
      s.args = "--program=TRIP.PRG --showcase --window --window-size=1280x720 --userdata=\"" + (fs::path(ud) / "trip").string() + "\"" + music + fit;
    else if (id == "neon") {
      // Render resolution (setting show_neon_res, 2026-11-24: no low-res Neon on a powerful PC): "neon" = as
      // Neon's own menu says (its render_scale; auto = the largest whole multiple the screen holds), else 1-3x.
      // (Was always 1x.)
#ifdef __APPLE__
      // macOS: 1x unless chosen - the show reads Neon's every frame back (show_frames), and at 2x that cost it
      // 60 -> 42 fps on an M4 Pro
      const std::string res = settings::Str("show_neon_res", "1");
#else
      const std::string res = settings::Str("show_neon_res", "neon");
#endif
      const std::string scale = res == "1" || res == "2" || res == "3" ? " --resolution_scale=" + res : "";
      // The viewer's sticks are Neon's own camera (2026-11-24): a build that knows --neon_show_pad gets them in its
      // pad 1 record; it stays non-interactive (--neon_pad=0: the real pad never reaches it, buttons included).
      // (Its help text is looked for: the option's name itself is built in code, not stored as text.)
      if (KnowsText(g.exe, "a shared memory block the launcher")) s.pad_arg = "--neon_show_pad=", s.pad_left = true;
      // (its preset: chosen each time it is started - lsshow Launch; once here, every Neon of a show began alike)
      s.args = "--fullscreen=false --window_width=1280 --window_height=720" + scale + " --neon_pad=0" +
               (music_file.empty() ? "" : " --neon_audio=\"" + fs::absolute(music_file).string() +
                                              "\" --neon_audio_volume=0");
    } else
      s.args = "--showcase --winsize=1280x720 --userdata=\"" + ud + "\"" + music + fit;
    // The others take the viewer's right stick (show_pad.cpp, a build that has it: its log line is looked for).
    if (id != "neon" && KnowsText(g.exe, "show pad: %s")) s.pad_arg = "--show-pad=";
    pool.push_back(s);
  }
  return pool;
}

// The manuals (Y): manuals\<id>.txt next to the launcher (a package), else the repo's Private\manuals\ (local, not in git:
// Colourspace's from its disk B, Trip-A-Tron's from Llamasoft on the ST, Neon's from minotaurproject.co.uk). The
// pixel font is ASCII: typographic quotes and dashes become plain ones, anything else '?'.
std::map<std::string, std::vector<std::string>> g_manuals;

void LoadManuals(const fs::path& base) {
  std::error_code ec;
  const fs::path dir = fs::exists(base / "manuals", ec) ? base / "manuals" : base / ".." / "Private" / "manuals";
  for (const Prog& p : Progs()) {
    std::ifstream f(dir / (std::string(p.id) + ".txt"), std::ios::binary);
    if (!f) continue;
    std::string all((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()), line;
    std::vector<std::string> lines;
    for (size_t k = 0; k < all.size(); ++k) {
      const unsigned char c = all[k];
      if (c == '\n') {
        lines.push_back(line);
        line.clear();
      } else if (c == '\r') {
      } else if (c == '\t') {
        line += "    ";
      } else if (c < 0x80) {
        line += char(c);
      } else if (c == 0xE2 && k + 2 < all.size() && uint8_t(all[k + 1]) == 0x80) {   // UTF-8 punctuation
        const uint8_t d = all[k + 2];
        line += d == 0x98 || d == 0x99 ? "'" : d == 0x9C || d == 0x9D ? "\"" : d == 0x93 || d == 0x94 ? "-"
              : d == 0xA6 ? "..." : "?";
        k += 2;
      } else if (c >= 0xC0) {   // another UTF-8 character: one '?'
        line += '?';
        while (k + 1 < all.size() && (uint8_t(all[k + 1]) & 0xC0) == 0x80) ++k;
      } else {
        line += '?';
      }
    }
    if (!line.empty()) lines.push_back(line);
    g_manuals[p.id] = std::move(lines);
  }
}

std::vector<lsview::Entry> ViewEntries(const std::vector<Game>& games) {
  std::vector<lsview::Entry> out;
  for (const Game& g : games) {
    lsview::Entry e;
    e.id = g.prog->id;
    e.title = g.prog->title;
    e.line1 = g.prog->detail;
    e.line2 = g.prog->by;
    e.blurb = g.prog->blurb;
    e.status = g.status;
    e.help = g.help;
    e.ready = g.status.empty();
    e.manual = g_manuals.count(g.prog->id) != 0;
    e.history = !g.prog->card.empty();
    if (std::string(g.prog->id) == "more") e.action = "SEE THE LIST";
    out.push_back(e);
  }
  return out;
}

#ifdef _WIN32
// A process's visible top-level window, if it has one yet.
HWND FindProcessWindow(DWORD pid) {
  struct Want { DWORD pid; HWND hwnd; } want{pid, nullptr};
  EnumWindows(
      [](HWND h, LPARAM p) -> BOOL {
        auto* w = reinterpret_cast<Want*>(p);
        DWORD owner = 0;
        GetWindowThreadProcessId(h, &owner);
        if (owner == w->pid && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) {
          w->hwnd = h;
          return FALSE;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&want));
  return want.hwnd;
}

// Brings our window to the front even when Windows' foreground lock refuses a plain SetForegroundWindow: joins the
// foreground window's input queue for the call; if that is still refused, a synthetic Alt tap makes us the process
// that received the last input, which the lock allows. Returns true when we have the front.
bool ForceForeground(HWND me) {
  if (!me) return false;
  if (GetForegroundWindow() == me) return true;
  if (IsIconic(me)) ShowWindow(me, SW_RESTORE);
  const HWND fg = GetForegroundWindow();
  DWORD fg_thread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
  const DWORD my_thread = GetCurrentThreadId();
  // Not tied to a program too busy to answer (2026-12-06: Gridrunner Revolution loading for 9 s had the front, and
  // attaching to it froze the Lightshow that long): it must answer within 20 ms.
  DWORD_PTR answer = 0;
  if (fg_thread && fg_thread != my_thread &&
      !SendMessageTimeoutW(fg, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 20, &answer))
    fg_thread = 0;
  const bool attached = fg_thread && fg_thread != my_thread && AttachThreadInput(my_thread, fg_thread, TRUE);
  BringWindowToTop(me);
  SetForegroundWindow(me);
  SetActiveWindow(me);
  SetFocus(me);
  if (attached) AttachThreadInput(my_thread, fg_thread, FALSE);
  if (GetForegroundWindow() != me) {
    INPUT in[2]{};
    in[0].type = in[1].type = INPUT_KEYBOARD;
    in[0].ki.wVk = in[1].ki.wVk = VK_MENU;
    in[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, in, sizeof(INPUT));
    SetForegroundWindow(me);
  }
  return GetForegroundWindow() == me;
}

// Starts a program in its own folder; returns its process handle (nullptr on failure).
HANDLE StartProgram(const fs::path& exe, const std::string& args) {
  AllowSetForegroundWindow(ASFW_ANY);   // we have the foreground, so the program may take it
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  std::wstring cmd = L"\"" + exe.wstring() + L"\"";
  if (!args.empty()) cmd += L" " + fs::path(args).wstring();
  const std::wstring dir = exe.parent_path().wstring();
  if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi))
    return nullptr;
  CloseHandle(pi.hThread);
  return pi.hProcess;
}

// A program that exits with this code has started its successor (Neon restarting for a new render resolution): the
// launcher keeps waiting, on the newest process of the same program.
constexpr DWORD kRestartedCode = 75;

// The most recently started process running `exe` (its file name), opened for waiting; nullptr if none.
HANDLE NewestProcess(const fs::path& exe) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return nullptr;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  HANDLE best = nullptr;
  ULONGLONG best_time = 0;
  const std::wstring name = exe.filename().wstring();
  for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
    if (_wcsicmp(pe.szExeFile, name.c_str()) != 0) continue;
    HANDLE h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
    if (!h) continue;
    FILETIME created{}, ex{}, k{}, u{};
    GetProcessTimes(h, &created, &ex, &k, &u);
    const ULONGLONG t = (ULONGLONG(created.dwHighDateTime) << 32) | created.dwLowDateTime;
    if (!best || t > best_time) {
      if (best) CloseHandle(best);
      best = h, best_time = t;
    } else {
      CloseHandle(h);
    }
  }
  CloseHandle(snap);
  return best;
}
#else
// macOS: the child program activates itself (SDL); the launcher raises its own window with SDL_RaiseWindow.
HWND FindProcessWindow(DWORD) { return nullptr; }
bool ForceForeground(HWND me) {
  if (me) SDL_RaiseWindow(static_cast<SDL_Window*>(me));
  return GetForegroundWindow() == me;
}
HANDLE StartProgram(const fs::path& exe, const std::string& args) {
  return macproc::Handle(macproc::Spawn(exe, macproc::SplitArgs(args), exe.parent_path()));
}
constexpr DWORD kRestartedCode = 75;
HANDLE NewestProcess(const fs::path&) { return nullptr; }   // (Neon's restart: not on macOS yet)
#endif

// The first open pad (the settings menu reads its held buttons).
SDL_Gamepad* FirstPad() {
  int n = 0;
  SDL_JoystickID* ids = SDL_GetGamepads(&n);
  SDL_Gamepad* pad = nullptr;
  for (int k = 0; k < n && !pad; ++k) pad = SDL_GetGamepadFromID(ids[k]);
  SDL_free(ids);
  return pad;
}

// Tests (--show-play=S:<what>): the viewer scripted - hold / freeze (a tap at S), lx= ly= lt= rt= (held from S at
// that value; 0 lets go).
struct TestPlay {
  double at;
  std::string what;
  bool done = false;
};
void ApplyTestPlay(const std::string& what, lsshow::Viewer* tap, lsshow::Viewer* held) {
  if (what == "hold") tap->hold = true;
  else if (what == "freeze") tap->freeze = true;
  else if (what.size() > 3 && what[2] == '=') {
    const float v = float(std::atof(what.c_str() + 3));
    const std::string k = what.substr(0, 2);
    (k == "lx" ? held->lx : k == "ly" ? held->ly : k == "lt" ? held->lt : k == "rx" ? held->rx : k == "ry" ? held->ry
                                                                                            : held->rt) = v;
  }
}

}  // namespace

int main(int argc, char** argv) {
  std::string shot, music_file;
  int shot_frame = 90, select_arg = -1, card_arg = -1, manual_arg = -1, scroll_arg = 0, autostart = -1, more_arg = -1;
  bool menu_test = false, show_now = false, show_full = false, steam_button_arg = false;   // --show-full: fullscreen even with --show-quit (tests)
  std::string drop_arg;                          // tests: --drop=<file> as if dropped on the window
  std::string show_only;                         // tests: only these synths in the show ("trip" or "psy,vlm")
  std::string show_tr;                           // tests: every change this way (lsshow::Options::only)
  double show_len = 0, show_quit = 0;            // tests: seconds on air; quit the launcher after S s of show
  std::map<double, std::string> show_shots;      // tests: S -> a picture of the show at S s
  std::vector<TestPlay> show_play;               // tests: the viewer scripted (--show-play=S:<what>)
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto val = [&](const char* key) -> const char* {
      const size_t n = std::strlen(key);
      return a.compare(0, n, key) == 0 ? argv[i] + n : nullptr;
    };
    if (const char* v = val("--shot=")) shot = v;
    else if (const char* v = val("--frames=")) shot_frame = std::max(1, std::atoi(v));
    else if (const char* v = val("--select=")) select_arg = std::atoi(v);
    else if (const char* v = val("--card=")) card_arg = std::atoi(v);
    else if (const char* v = val("--manual=")) manual_arg = std::atoi(v);
    else if (const char* v = val("--more=")) more_arg = std::atoi(v);   // ALSO BY LLAMASOFT open on row N
    else if (const char* v = val("--scroll=")) scroll_arg = std::atoi(v);
    else if (const char* v = val("--music=")) music_file = v;
    else if (const char* v = val("--drop=")) drop_arg = v;
    else if (const char* v = val("--autostart=")) autostart = std::atoi(v);
    else if (a == "--menu") menu_test = true;
    else if (a == "--steam-button") steam_button_arg = true;   // tests: add to Steam / its art at start (logged)
    else if (a == "--lightshow") show_now = true;
    else if (a == "--show-full") show_full = true;
    else if (const char* v = val("--show-only=")) show_only = v;
    else if (const char* v = val("--show-tr=")) show_tr = v;
    else if (const char* v = val("--show-play=")) {
      const std::string sv = v;
      if (sv.find(':') != std::string::npos) show_play.push_back({std::atof(sv.c_str()), sv.substr(sv.find(':') + 1)});
    }
    else if (const char* v = val("--show-len=")) show_len = std::atof(v);
    else if (const char* v = val("--show-quit=")) show_quit = std::atof(v);
    else if (const char* v = val("--show-shot=")) {
      const char* c = std::strchr(v, ':');
      if (c) show_shots[std::atof(std::string(v, c).c_str())] = c + 1;
    }
  }
  // The Lightshow's window capture (C++/WinRT) wants a multi-threaded apartment, before SDL touches COM.
#ifdef _WIN32
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  SetProcessDPIAware();
#endif
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  const fs::path base(SDL_GetBasePath());
  const fs::path udir = UserDataDir(base);
  fs::create_directories(udir);
  settings::SetDefaultText(kDefaults);
  settings::Load((udir / "launcher_settings.txt").string());

  // Direct3D 11, its device usable from other threads: the Lightshow's capture shares it (ls_show.h; else the
  // capture's free-threaded frame pool fails). Any other renderer if that can't be had (no Lightshow then).
  SDL_SetHint(SDL_HINT_RENDER_DIRECT3D_THREADSAFE, "1");
  SDL_Window* win =
      SDL_CreateWindow("Lightsynth Collection", 1280, 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
#ifdef _WIN32
  SDL_Renderer* ren = win ? SDL_CreateRenderer(win, "direct3d11") : nullptr;
#else
  SDL_Renderer* ren = win ? SDL_CreateRenderer(win, nullptr) : nullptr;   // (Metal; the Lightshow mixes on it too)
#endif
  if (ren) lsshow::Init(ren);
  else if (win) ren = SDL_CreateRenderer(win, nullptr);
  if (!ren) {
    std::fprintf(stderr, "window: %s\n", SDL_GetError());
    return 1;
  }
  SDL_SetRenderVSync(ren, 1);
  SDL_HideCursor();   // pad / keyboard only
  if (show_full || (settings::Num("fullscreen", 1) != 0 && shot.empty() && show_quit <= 0)) SDL_SetWindowFullscreen(win, true);

  if (!music_file.empty()) music::StartTestFile(music_file);
  else music::StartLoopback();

  // the art: art\ next to the program (a package), else the repo's Art\panels (build\lightsynth.exe)
  const fs::path art = fs::exists(base / "art") ? base / "art" : base / ".." / "Art" / "panels";
  lsview::Init(ren, art);
  LoadManuals(base);
  {
    std::vector<lsview::MoreItem> items;
    for (const MoreGame& m : kMore)
      items.push_back({m.key, m.title, m.line, m.app ? "OPEN ITS STEAM PAGE" : "OPEN THE PROJECT PAGE (GITHUB)"});
    lsview::SetMore(items, kMoreFirstOurs);
  }
  std::vector<Game> games;
  int sel = 0;
  // The list (again after a program, or when hide_missing changes): the selection stays on the same one.
  auto reload_games = [&] {
    const std::string was = sel < int(games.size()) ? games[sel].prog->id : "psy";
    std::vector<Game> all = MakeGames(base), shown;
    if (settings::Num("hide_missing", 0) != 0)
      for (Game& g : all)
        if (g.status.empty()) shown.push_back(g);
    games = shown.empty() ? all : shown;   // (never an empty list)
    sel = 0;
    for (int k = 0; k < int(games.size()); ++k)
      if (was == games[k].prog->id) sel = k;
    lsview::SetEntries(ViewEntries(games));
  };
  reload_games();
  fs::path nrev_putback_start;   // (still locked: the main loop tries again)
  {   // Neon Rev: a run cut short (the launcher closed or crashed while the game ran) left our d3d9.dll in the game
    const fs::path rev = FindRevolution();
    if (!rev.empty() && NeonRevLeftOver(rev)) {
      if (RevRunning()) {   // (running: Neon Rev may be on - leave it)
      } else if (!NeonRevRestore(rev, 1000)) nrev_putback_start = rev;
    }
  }
  if (select_arg >= 0 && select_arg < int(games.size())) sel = select_arg;
  int card = -1, card_scroll = 0;   // the history card open (entry), its scroll
  if (card_arg >= 0 && card_arg < int(games.size())) {
    sel = card = card_arg;
    card_scroll = scroll_arg;
  }
  // the manual open (entry), where each one was left (wrapped lines), its page size (from the last draw)
  int manual = -1, manual_page = 20, manual_total = 0;
  std::map<std::string, int> manual_pos;
  if (manual_arg >= 0 && manual_arg < int(games.size()) && g_manuals.count(games[manual_arg].prog->id)) {
    sel = manual = manual_arg;
    manual_pos[games[manual].prog->id] = scroll_arg;
  }
  // ---- ALSO BY LLAMASOFT: the list (A on its panel); A on a row opens the page ----
  bool more_open = false;
  int more_sel = 0;
  std::string more_msg;
  if (more_arg >= 0) {
    for (int k = 0; k < int(games.size()); ++k)
      if (std::string(games[k].prog->id) == "more") sel = k;
    more_open = true;
    more_sel = std::min(more_arg, int(std::size(kMore)) - 1);
  }
  auto more_move = [&](int d) {
    more_sel = std::clamp(more_sel + d, 0, int(std::size(kMore)) - 1);
    more_msg.clear();
  };
  auto more_link = [&] {   // Steam pages in the Steam client when there is one (on the Deck: always), else the browser
    const MoreGame& m = kMore[more_sel];
    std::string url = m.url;
    if (m.app && (UnderWine() || SteamThere())) url = std::string("steam://store/") + m.app;
    else if (!m.app && UnderWine()) url = "steam://openurl/" + url;   // (gaming mode: Steam's own browser)
    if (std::getenv("LAUNCHER_DRY_URL")) std::fprintf(stderr, "launcher: would open %s\n", url.c_str());
    else if (!SDL_OpenURL(url.c_str())) { more_msg = "could not open " + url; return; }
    more_msg = m.app ? "opening the Steam page..." : "opening the project page...";
  };
  // A program's own file dropped on the window - Neon's dashboard (dash.xex or the Internet Archive's zip), VLM-2's
  // firmware update (nuon.zip / NUON.CD): see DropInstall.
  std::string message;
  DropInstall drop_install;
  auto select_id = [&](const std::string& id) {
    for (int k = 0; k < int(games.size()); ++k)
      if (games[k].prog->id == id) sel = k;
  };
  auto take_drop = [&](const fs::path& file) {
    if (drop_install.state == 1) return;
    std::string ext = file.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    auto exe_of = [&](const char* id) {
      for (const Prog& p : Progs())
        if (std::string(p.id) == id) return Make(p, base).exe;
      return fs::path();
    };
    std::vector<DropInstall::Try> tries;
    const fs::path vlm2 = exe_of("vlm2"), neon = exe_of("neon");
    if ((ext == ".zip" || ext == ".cd" || ext == ".bin") && !vlm2.empty()) tries.push_back({"vlm2", vlm2, L"--install="});
    if ((ext == ".zip" || ext == ".xex") && !neon.empty()) tries.push_back({"neon", neon, L"--neon_install="});
    if (tries.empty()) {
      menu::Toast(ext == ".zip" || ext == ".xex" || ext == ".cd"
                      ? "The program for that file isn't here"
                      : "Drop Neon's dash.xex / dashboard zip, or VLM-2's nuon.zip, here",
                  SDL_GetTicksNS());
      return;
    }
    if (tries.size() == 1) select_id(tries[0].id);
    message = tries.size() > 1 ? "LOOKING INSIDE THE ZIP..."
              : tries[0].id == "neon" ? "NEON: TAKING NEON OUT OF " + std::string(ext == ".zip" ? "THE ZIP..." : "DASH.XEX...")
                                      : std::string("VLM-2: CHECKING THE FIRMWARE...");
    std::error_code aec;
    drop_install.Start(std::move(tries), fs::absolute(file, aec), udir);   // (the installer runs in its own folder)
  };
  if (!drop_arg.empty()) take_drop(fs::path(drop_arg));
  auto has_manual = [&](int i) { return i >= 0 && i < int(games.size()) && g_manuals.count(games[i].prog->id); };
  auto manual_scroll = [&](int d) {   // d lines (clamped when drawn)
    int& p = manual_pos[games[manual].prog->id];
    p = std::clamp(p + d, 0, std::max(0, manual_total - manual_page));
  };
  uint64_t pad_next = 0;   // d-pad held: repeat
  double stick_lines = 0;  // the left stick scrolls smoothly

  HANDLE child = nullptr;
  uint64_t child_started = 0, child_first_push = 0, last_push = 0;
  int child_pushed = 0;        // times the program's window was brought to the front
  std::string starting;        // "STARTING ..." shown underneath while it loads
  uint64_t ignore_until = 0;   // input that arrives just after a program quits is not for us
  bool running = true;
  uint64_t last_frame = 0;
  int frames = 0, pending = -1;
  float stick_x = 0.f, stick_y = 0.f;

  // ---- the Lightshow: runs inside the launcher's loop (below); the viewer plays, B / Back / Esc end it ----
  uint64_t show_started = 0, show_front_last = 0;
  auto begin_show = [&](int i) {
    lsshow::Options o;
    o.seconds = show_len > 0 ? show_len : std::max(10.0, settings::Num("show_seconds", 40));
    o.captions = settings::Num("show_captions", 1) != 0;
    o.view_entry = i;
    o.only = show_tr;   // (tests: --show-tr)
    std::vector<lsshow::Synth> pool = ShowPool(games, udir, music_file);
    if (!show_only.empty())
      std::erase_if(pool, [&](const lsshow::Synth& s) { return ("," + show_only + ",").find("," + s.id + ",") == std::string::npos; });
    lsshow::Begin(pool, o);
    // the mixer is what is seen: above the synths (which warm up below normal, and run at normal on air)
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    show_started = SDL_GetTicksNS();
    SDL_SetWindowAlwaysOnTop(win, true);
    message.clear();
  };

  int starting_i = -1;
  fs::path nrev_dir;              // Neon Rev: the game's folder while our d3d9.dll is in it
  uint64_t nrev_wait_since = 0;   // Neon Rev: Steam asked to start the game; waiting for its process
  bool nrev_deck = false;         // Neon Rev on the Deck: the game seen in Linux's process list, followed there
  int nrev_deck_misses = 0;
  uint64_t nrev_deck_check = 0, nrev_beat_last = 0;
  fs::path nrev_putback = nrev_putback_start;   // Neon Rev: the game ended but its folder couldn't be put back yet
  uint64_t nrev_putback_last = 0;
  auto draw_starting = [&] {
    lsview::DrawStarting(ren, starting_i, starting);
    SDL_RenderPresent(ren);
  };
  auto start = [&](int i) {
    const Game& g = games[i];
    starting_i = i;
    message.clear();
    if (!g.status.empty()) {
      message = std::string(g.prog->title) + ": " + g.status;
      return;
    }
    if (std::string(g.prog->id) == "show") {
      begin_show(i);
      return;
    }
    if (std::string(g.prog->id) == "nrev") {   // our d3d9.dll into the user's game, then Steam starts the game
      const fs::path dir = g.exe.parent_path();
      if (RevRunning()) {
        message = "Gridrunner Revolution is already running - close it first";
        return;
      }
      const std::string err = NeonRevInstall(dir, g.dll);
      if (!err.empty()) {
        message = "Neon Rev: " + err;
        return;
      }
      nrev_dir = dir;
      starting = "STARTING NEON REV THROUGH STEAM...";
      draw_starting();
      if (!SDL_OpenURL((std::string("steam://rungameid/") + kRevApp).c_str())) {
        NeonRevRestore(dir, 2000);
        nrev_dir.clear();
        starting.clear();
        message = "could not ask Steam to start Gridrunner Revolution";
        return;
      }
      if (autostart >= 0) std::fprintf(stderr, "launcher: Neon Rev: d3d9.dll in %s, asked Steam\n", dir.string().c_str());
      nrev_wait_since = SDL_GetTicksNS();
      return;
    }
    starting = std::string("STARTING ") + g.prog->title + "...";
    draw_starting();
    child = StartProgram(g.exe, g.prog->args);
    if (!child) {
      starting.clear();
      message = "could not start " + g.exe.string();
      return;
    }
    if (autostart >= 0) std::fprintf(stderr, "launcher: started %s %s\n", g.exe.string().c_str(), g.prog->args);
    child_started = SDL_GetTicksNS();
    child_pushed = 0;
  };
  auto move = [&](int d) {
    if (pending >= 0) return;
    sel = std::clamp(sel + d, 0, int(games.size()) - 1);
    message.clear();
  };
  auto request_start = [&](int i) {   // A / Enter: the warp, then the start (straight away when it can't start)
    if (pending >= 0) return;
    card = -1;
    if (std::string(games[i].prog->id) == "more") {   // the list, no warp
      more_open = true;
      more_msg.clear();
      return;
    }
    if (!games[i].status.empty()) {
      start(i);
      return;
    }
    pending = i;
    lsview::StartWarp(i);
  };
  auto toggle_card = [&] {
    if (pending >= 0 || (card < 0 && games[sel].prog->card.empty())) return;   // (ALSO BY LLAMASOFT has none)
    card = card >= 0 ? -1 : sel;
    card_scroll = 0;
  };
  auto toggle_fullscreen = [&] {
    const bool on = !(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN);
    SDL_SetWindowFullscreen(win, on);
    settings::Save("fullscreen", on ? "1" : "0");
  };

  // ---- Steam: add the collection as a non-Steam game with its library art (the settings menu, or the key S; the
  // Tempest Collection's Y - here Y is the manual). In Steam already (always on the Deck): the art only. ----
#ifdef _WIN32
  wchar_t self_buf[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, self_buf, MAX_PATH);
  const fs::path self_exe(self_buf);
#else
  const fs::path self_exe = fs::path(argv[0]);
#endif
  const fs::path steam_art = fs::exists(base / "steam_art") ? base / "steam_art" : base / ".." / "Art" / "steam";
  steamsc::Shortcut shortcut = steamsc::Find(SteamRoots(), self_exe.filename().wstring());
  uint64_t steam_confirm_until = 0;   // "choose it again" (Steam is running and has to close)
  auto steam_button = [&] {
    message.clear();
    if (shortcut.config.empty()) { message = "Steam not found"; return; }
    if (!fs::exists(steam_art)) { message = "no steam_art folder next to the launcher"; return; }
    if (shortcut.found) {   // in Steam already: the art only (Steam may run)
      const std::string err = steamsc::WriteArt(shortcut, steam_art);
      message = err.empty() ? "Steam art set - Steam shows it after a restart" : err;
      return;
    }
    if (UnderWine()) {   // the Deck: it runs from Steam, so it is in there under another name or account
      message = "add " + self_exe.filename().string() + " to Steam in desktop mode";
      return;
    }
    const fs::path steam_exe = SteamExePath();
    bool reopen = false;
    HANDLE running_steam = std::getenv("LAUNCHER_STEAM_NOT_RUNNING") ? nullptr : FindProcess(L"steam.exe");   // (tests)
    if (HANDLE h = running_steam) {   // Steam keeps the list in memory: it has to close first
      CloseHandle(h);
      const uint64_t now = SDL_GetTicksNS();
      if (now > steam_confirm_until) {
        steam_confirm_until = now + 6000000000ull;
        message = "Steam closes for a moment to add it - choose it again";
        return;
      }
      steam_confirm_until = 0;
      if (steam_exe.empty() || !RunDetached(steam_exe, L"-shutdown")) { message = "could not close Steam"; return; }
      const uint64_t t0 = SDL_GetTicksNS();
      bool closed = false;
      while (SDL_GetTicksNS() - t0 < 40000000000ull) {   // up to 40 s
        lsview::DrawStarting(ren, -1, "CLOSING STEAM...");
        SDL_RenderPresent(ren);
        SDL_Event e;
        while (SDL_PollEvent(&e)) {}
        SDL_Delay(250);
        HANDLE s = FindProcess(L"steam.exe");
        if (!s) { closed = true; break; }
        CloseHandle(s);
      }
      if (!closed) { message = "Steam did not close - try again with Steam closed"; return; }
      SDL_Delay(1000);   // (its last writes)
      reopen = true;
    }
    std::string err = steamsc::Add(shortcut, "Lightsynth Collection", self_exe, self_exe);
    if (err.empty()) err = steamsc::WriteArt(shortcut, steam_art);
    if (reopen && !steam_exe.empty()) RunDetached(steam_exe, L"");
    message = err.empty() ? "added to Steam as Lightsynth Collection" : err;
    shortcut = steamsc::Find(SteamRoots(), self_exe.filename().wstring());
  };
  constexpr int kSteamAction = menu::kGameAction + 1;
  if (steam_button_arg) {
    steam_button();
    std::fprintf(stderr, "launcher: steam button: %s (shortcut %s, appid %u, %s)\n", message.c_str(),
                 shortcut.found ? "found" : "not found", shortcut.appid, shortcut.config.string().c_str());
  }

  // ---- the settings menu (Back / Esc), the programs' shared one ----
  {
    menu::SetAccent(1.f, 120 / 255.f, 60 / 255.f);
    menu::SetPausedNote(false);
    menu::Page p;
    p.Button("Resume", menu::kClose, true);
    p.Header("LAUNCHER");
    p.Button("Fullscreen", menu::kToggleFullscreen);
    if (!shortcut.config.empty() && (shortcut.found || !UnderWine()))   // (Steam found; on the Deck only the art)
      p.Button(shortcut.found ? "Steam library art" : "Add to Steam", kSteamAction);
    p.Choice("Background motion", "motion", {"full", "reduced", "still"}, {"Full", "Reduced", "Still"});
    p.Choice("Backgrounds play the music", "react", {"1", "0"}, {"On", "Off"});
    p.Choice("Hide programs that can't start here", "hide_missing", {"0", "1"}, {"Off", "On"});
    p.Header("LIGHTSHOW");
    p.Choice("Each light synth on air", "show_seconds", {"40", "20", "60", "90", "180"},
             {"40 seconds", "20 seconds", "1 minute", "90 seconds", "3 minutes"});
    p.Choice("Captions", "show_captions", {"1", "0"}, {"On", "Off"});
    p.Choice("Older synths' pictures", "show_fit", {"fill", "whole"}, {"Fill the screen", "Whole, with bars"});
    p.Choice("Neon's render resolution", "show_neon_res", {"neon", "1", "2", "3"},
             {"As in Neon's own settings", "720p (light on the GPU)", "1440p", "4K"});
    p.Header("");
    p.Button("Quit the collection", menu::kQuit, true);
    menu::SetPage("LIGHTSYNTH COLLECTION - SETTINGS", std::move(p));
  }
  std::string hide_was = settings::Str("hide_missing", "0");
  auto apply_settings = [&] {   // every frame: what the menu may have changed
    const std::string m = settings::Str("motion", "full");
    lsview::SetMotion(m == "still" ? 0.f : m == "reduced" ? 0.35f : 1.f);
    lsview::SetReactive(settings::Num("react", 1) != 0);
    const std::string hide = settings::Str("hide_missing", "0");
    if (hide != hide_was) {
      hide_was = hide;
      reload_games();
    }
  };
  if (menu_test) menu::Open(true);
  if (autostart >= 0 && autostart < int(games.size())) start(autostart);

#ifdef _WIN32
  HWND me = static_cast<HWND>(
      SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
#else
  HWND me = win;
  macproc::g_me = win;
#endif
  // After a program exits: keep taking the front back for a few seconds, until we have held it for a moment.
  uint64_t reclaim_until = 0, reclaim_last = 0, front_since = 0;
  if (show_now)
    for (int k = 0; k < int(games.size()); ++k)
      if (std::string(games[k].prog->id) == "show") {
        sel = k;
        start(k);
      }
  auto end_show = [&] {
    lsshow::End();
    SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS);
    SDL_SetWindowAlwaysOnTop(win, false);
    ignore_until = SDL_GetTicksNS() + 400000000ull;   // (the press that ended it is not for the picker)
    reclaim_until = SDL_GetTicksNS() + 3000000000ull;
    reclaim_last = front_since = 0;
    last_frame = 0;
  };
  while (running) {
    if (lsshow::Running()) {
      const uint64_t now = SDL_GetTicksNS();
      const double t = (now - show_started) / 1e9;
      // The viewer (2026-11-24, lsshow::Viewer): A / Space hold, X / F freeze, sticks and triggers (keys: arrows,
      // Q / E) play; B / Back / Esc / Backspace / a click end the show (was: any key or button). Not in its first
      // half second: the press that started it.
      lsshow::Viewer view;
      SDL_Event e;
      static uint64_t t_poll = 0, t_poll_prev = 0;   // (timing: the event pump, this frame and the one before)
      t_poll_prev = t_poll;
      t_poll = SDL_GetTicksNS();
      // The viewer's pad: kept from the pad events, never looked up each frame (FirstPad asks SDL for the list of
      // pads; once a frame that stalled the show 100-250 ms while synths were starting up).
      static SDL_Gamepad* view_pad = nullptr;
      static bool view_pad_set = false;
      if (!view_pad_set) view_pad = FirstPad(), view_pad_set = true;
      for (uint64_t t_ev = SDL_GetTicksNS(); SDL_PollEvent(&e); t_ev = SDL_GetTicksNS()) {
        // (the hitch hunt: an event that took long to come, or a pad / joystick / focus event)
        if (const double ms = (SDL_GetTicksNS() - t_ev) / 1e6;
            ms > 30 || (e.type >= SDL_EVENT_JOYSTICK_AXIS_MOTION && e.type < SDL_EVENT_FINGER_DOWN &&
                        e.type != SDL_EVENT_JOYSTICK_AXIS_MOTION && e.type != SDL_EVENT_GAMEPAD_AXIS_MOTION &&
                        e.type != SDL_EVENT_JOYSTICK_UPDATE_COMPLETE && e.type != SDL_EVENT_GAMEPAD_UPDATE_COMPLETE) ||
            e.type == SDL_EVENT_WINDOW_FOCUS_LOST || e.type == SDL_EVENT_WINDOW_FOCUS_GAINED)
          std::fprintf(stderr, "launcher: %.2f s: event 0x%X after %.1f ms\n", t, unsigned(e.type), ms);
        if (e.type == SDL_EVENT_QUIT) running = false;
        else if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
          SDL_Gamepad* opened = SDL_OpenGamepad(e.gdevice.which);
          if (!view_pad) view_pad = opened;
        } else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
          if (view_pad && SDL_GetGamepadID(view_pad) == e.gdevice.which) view_pad = nullptr, view_pad_set = false;
        } else if (t <= 0.5) continue;
        else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
          if (e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) view.hold = true;
          else if (e.gbutton.button == SDL_GAMEPAD_BUTTON_WEST) view.freeze = true;
          else if (e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST || e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) end_show();
        } else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
          if (e.key.scancode == SDL_SCANCODE_SPACE) view.hold = true;
          else if (e.key.scancode == SDL_SCANCODE_F) view.freeze = true;
          else if (e.key.scancode == SDL_SCANCODE_ESCAPE || e.key.scancode == SDL_SCANCODE_BACKSPACE) end_show();
        } else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
          end_show();
        }
      }
      t_poll = SDL_GetTicksNS() - t_poll;
      const uint64_t t_view0 = SDL_GetTicksNS();
      {
        const bool* ks = SDL_GetKeyboardState(nullptr);
        auto dead = [](float v) {   // stick: 0.15 dead zone, rescaled
          const float m = std::fabs(v) < 0.15f ? 0.f : (std::fabs(v) - 0.15f) / 0.85f;
          return std::clamp(v < 0 ? -m : m, -1.f, 1.f);
        };
        if (SDL_Gamepad* pad = view_pad) {
          view.lx = dead(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX) / 32767.f);
          view.ly = -dead(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) / 32767.f);
          view.rx = dead(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX) / 32767.f);
          view.ry = -dead(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY) / 32767.f);
          view.lt = std::clamp((SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 32767.f - 0.05f) / 0.95f, 0.f, 1.f);
          view.rt = std::clamp((SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 32767.f - 0.05f) / 0.95f, 0.f, 1.f);
        }
        if (ks[SDL_SCANCODE_LEFT]) view.lx = -1;
        if (ks[SDL_SCANCODE_RIGHT]) view.lx = 1;
        if (ks[SDL_SCANCODE_UP]) view.ly = 1;
        if (ks[SDL_SCANCODE_DOWN]) view.ly = -1;
        if (ks[SDL_SCANCODE_Q]) view.lt = 1;
        if (ks[SDL_SCANCODE_E]) view.rt = 1;
        if (!lsshow::Running()) view = lsshow::Viewer{};
        static lsshow::Viewer test_held;   // tests: --show-play=S:<what>
        for (TestPlay& p : show_play)
          if (!p.done && t >= p.at) p.done = true, ApplyTestPlay(p.what, &view, &test_held);
        if (test_held.lx) view.lx = test_held.lx;
        if (test_held.ly) view.ly = test_held.ly;
        if (test_held.lt) view.lt = test_held.lt;
        if (test_held.rt) view.rt = test_held.rt;
        if (test_held.rx) view.rx = test_held.rx;
        if (test_held.ry) view.ry = test_held.ry;
        lsshow::Play(view);
      }
      static uint64_t t_view = 0;
      t_view = SDL_GetTicksNS() - t_view0;
      if (!running || !lsshow::Running()) {
        if (lsshow::Running()) lsshow::End();
        else end_show();
        continue;
      }
      // (timing: who has the front, and what a late frame spent its time on - the blip hunt)
      static HWND fg_was = nullptr;
      if (HWND fg = GetForegroundWindow(); fg != fg_was) {
        DWORD pid = 0;
        GetWindowThreadProcessId(fg, &pid);
        std::fprintf(stderr, "launcher: %.2f s: the front is now %s (pid %lu)\n", t, fg == me ? "ours" : "another window",
                     pid);
        fg_was = fg;
      }
      uint64_t t_front = SDL_GetTicksNS();
      // a synth's new window may have taken the front: take it back (only then: never from another program)
      if (lsshow::FrontWanted() && GetForegroundWindow() != me && now - show_front_last > 250000000ull) {
        show_front_last = now;
        SDL_RaiseWindow(win);
        ForceForeground(me);
      }
      t_front = SDL_GetTicksNS() - t_front;
      const double dt = last_frame ? (now - last_frame) / 1e9 : 1.0 / 60;
      last_frame = now;
      const uint64_t t_up0 = SDL_GetTicksNS();
      const music::Frame mf = music::Analyse(dt);
      lsview::SetMusic(mf);
      lsshow::Update(mf, dt);
      const uint64_t t_draw0 = SDL_GetTicksNS();
      lsshow::Draw(ren);
      static uint64_t t_present = 0;   // the last present's own time
      static double frame_s = 0;       // the display's frame
      if (frame_s == 0) {
        const SDL_DisplayMode* dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(win));
        frame_s = dm && dm->refresh_rate > 0 ? 1.0 / dm->refresh_rate : 1.0 / 60;
      }
      // (a late frame = the frame before took long: its numbers are the ones logged)
      static std::string prev_line;
      if (dt > frame_s * 1.6 && t > 1)
        std::fprintf(stderr, "launcher: %.2f s: late frame %.1f ms - the frame before: %s, present %.1f ms\n", t,
                     dt * 1e3, prev_line.c_str(), t_present / 1e6);
      {
        const std::string notes = lsshow::TakeNotes();
        char b[160];
        std::snprintf(b, sizeof b, "events %.1f, viewer %.1f, front %.1f, update %.1f, draw %.1f", t_poll / 1e6,
                      t_view / 1e6, t_front / 1e6, (t_draw0 - t_up0) / 1e6, (SDL_GetTicksNS() - t_draw0) / 1e6);
        prev_line = b + (notes.empty() ? "" : " (" + notes + ")");
      }
      (void)t_poll_prev;
      t_present = SDL_GetTicksNS();
      for (auto it = show_shots.begin(); it != show_shots.end();)
        if (t >= it->first) {
          if (SDL_Surface* img = SDL_RenderReadPixels(ren, nullptr)) {
            SDL_SaveBMP(img, it->second.c_str());
            SDL_DestroySurface(img);
            std::fprintf(stderr, "launcher: show shot %s at %.1f s\n", it->second.c_str(), t);
          }
          it = show_shots.erase(it);
        } else {
          ++it;
        }
      SDL_RenderPresent(ren);
      t_present = SDL_GetTicksNS() - t_present;
      if (show_quit > 0 && t >= show_quit) {
        lsshow::End();
        running = false;
      }
      continue;
    }
    if (reclaim_until && !child) {
      const uint64_t now = SDL_GetTicksNS();
      if (now > reclaim_until) {
        reclaim_until = 0;
      } else if (GetForegroundWindow() == me) {
        if (!front_since) front_since = now;
        else if (now - front_since > 1500000000ull) reclaim_until = 0;   // held: done
      } else if (now - reclaim_last > 250000000ull) {
        front_since = 0;
        reclaim_last = now;
        SDL_RaiseWindow(win);
        const bool ok = ForceForeground(me);
        if (autostart >= 0) std::fprintf(stderr, "launcher: taking the front back: %s\n", ok ? "ok" : "refused");
      }
    }
    if (!nrev_putback.empty() && !child && !nrev_wait_since &&
        SDL_GetTicksNS() - nrev_putback_last > 2000000000ull) {   // Neon Rev: put back, once the DLL lets go
      nrev_putback_last = SDL_GetTicksNS();
      if (RevRunning()) {   // (started again meanwhile - by Steam: our DLL then puts it back itself)
      } else if (NeonRevRestore(nrev_putback, 0) || !NeonRevLeftOver(nrev_putback)) nrev_putback.clear();
    }
    if (!nrev_dir.empty() && SDL_GetTicksNS() - nrev_beat_last > 2000000000ull) {   // (the run is ours: our DLL sees it)
      nrev_beat_last = SDL_GetTicksNS();
      NeonRevHeartbeat(nrev_dir);
    }
    if (nrev_deck) {   // Neon Rev on the Deck: the game runs in Steam's prefix - followed in Linux's process list
      if (SDL_GetTicksNS() - nrev_deck_check > 1000000000ull) {
        nrev_deck_check = SDL_GetTicksNS();
        if (LinuxProcessRunning(kRevExe)) nrev_deck_misses = 0;
        else if (++nrev_deck_misses >= 2) {
          nrev_deck = false;
          if (autostart >= 0) std::fprintf(stderr, "launcher: Neon Rev: the game ended (Linux's process list)\n");
          if (!NeonRevRestore(nrev_dir, 3000)) nrev_putback = nrev_dir;
          nrev_dir.clear();
          starting.clear();
          SDL_ShowWindow(win);
          reload_games();
          SDL_RaiseWindow(win);
          ForceForeground(me);
          reclaim_until = SDL_GetTicksNS() + 6000000000ull;
          reclaim_last = front_since = 0;
          ignore_until = SDL_GetTicksNS() + 400000000ull;
          last_frame = 0;
        }
      }
      if (nrev_deck) {
        SDL_Event e;
        while (SDL_PollEvent(&e))
          if (e.type == SDL_EVENT_GAMEPAD_ADDED) SDL_OpenGamepad(e.gdevice.which);
        SDL_Delay(100);
        continue;
      }
    }
    if (nrev_wait_since) {   // Neon Rev: Steam starts the game (Steam itself first, if it wasn't running)
      const uint64_t t = SDL_GetTicksNS() - nrev_wait_since;
      if (UnderWine() && LinuxProcessRunning(kRevExe)) {   // the Deck: in Steam's prefix, out of our list
        nrev_wait_since = 0;
        nrev_deck = true;
        nrev_deck_misses = 0;
        nrev_deck_check = SDL_GetTicksNS();
        if (autostart >= 0) std::fprintf(stderr, "launcher: Neon Rev: the game is running (Linux's process list) after %.1f s\n", t / 1e9);
        continue;
      }
      if (HANDLE h = FindProcess(kRevExe)) {
        nrev_wait_since = 0;
        child = h;
        child_started = SDL_GetTicksNS();
        child_pushed = 0;
        if (autostart >= 0) std::fprintf(stderr, "launcher: Neon Rev: the game is running (pid %lu) after %.1f s\n",
                                         GetProcessId(h), t / 1e9);
      } else if (t > 120000000000ull) {   // 2 minutes
        nrev_wait_since = 0;
        if (!NeonRevRestore(nrev_dir, 2000)) nrev_putback = nrev_dir;
        nrev_dir.clear();
        starting.clear();
        message = "Gridrunner Revolution didn't start - is Steam running and signed in?";
      } else {
        draw_starting();
        SDL_Event e;
        while (SDL_PollEvent(&e))
          if (e.type == SDL_EVENT_GAMEPAD_ADDED) SDL_OpenGamepad(e.gdevice.which);
        SDL_Delay(250);
        continue;
      }
    }
    if (child) {   // a program is running on top: give it the front, wait for it, then come back
      if (WaitForSingleObject(child, 50) == WAIT_OBJECT_0) {
        DWORD code = 0;
        GetExitCodeProcess(child, &code);
        if (autostart >= 0) std::fprintf(stderr, "launcher: program ended (exit code %lu)\n", code);
        CloseHandle(child);
        child = nullptr;
        if (!nrev_dir.empty()) {   // Neon Rev: the game folder as it was (still locked: tried again below)
          if (!NeonRevRestore(nrev_dir, 3000)) nrev_putback = nrev_dir;
          nrev_dir.clear();
        }
        if (code == kRestartedCode && starting_i >= 0) {   // it restarted itself: wait on its successor
          if (HANDLE next = NewestProcess(games[starting_i].exe)) {
            if (autostart >= 0)
              std::fprintf(stderr, "launcher: program restarted, following pid %lu\n", GetProcessId(next));
            child = next;
            child_started = SDL_GetTicksNS();
            child_pushed = 0;
            continue;
          }
        }
        starting.clear();
        reload_games();
        SDL_RaiseWindow(win);
        ForceForeground(me);
        reclaim_until = SDL_GetTicksNS() + 6000000000ull;
        reclaim_last = front_since = 0;
        ignore_until = SDL_GetTicksNS() + 400000000ull;
        last_frame = 0;
      } else {
        // Its window to the front when it appears, and once more a second later (after it goes fullscreen).
        const uint64_t t = SDL_GetTicksNS() - child_started;
        if (child_pushed < 2 && t < 20000000000ull && (child_pushed == 0 || t > child_first_push + 1000000000ull)) {
          if (HWND h = FindProcessWindow(GetProcessId(child))) {
            const BOOL ok = SetForegroundWindow(h);
            if (autostart >= 0)
              std::fprintf(stderr, "launcher: program window to the front at %.2f s: %s\n", t / 1e9, ok ? "ok" : "refused");
            if (child_pushed++ == 0) child_first_push = t;
          }
        }
        // While we still have the front in its first 30 s, its window gets it (windows that come late or are
        // replaced); never taken from another program the player switched to.
        const uint64_t now = SDL_GetTicksNS();
        if (t < 30000000000ull && now - last_push > 500000000ull && GetForegroundWindow() == me) {
          if (HWND h = FindProcessWindow(GetProcessId(child))) {
            last_push = now;
            SetForegroundWindow(h);
          }
        }
      }
      SDL_Event e;
      while (SDL_PollEvent(&e)) {
        if (e.type == SDL_EVENT_GAMEPAD_ADDED) SDL_OpenGamepad(e.gdevice.which);
      }
      continue;
    }
    const bool focused = (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) != 0;
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      const bool live = SDL_GetTicksNS() >= ignore_until && focused;
      if (e.type == SDL_EVENT_QUIT) running = false;
      else if (e.type == SDL_EVENT_GAMEPAD_ADDED) SDL_OpenGamepad(e.gdevice.which);
      else if (e.type == SDL_EVENT_DROP_FILE && e.drop.data)
        take_drop(fs::path(std::u8string(reinterpret_cast<const char8_t*>(e.drop.data))));
      else if (menu::IsOpen()) {   // the menu reads the held state itself (below)
      } else if (more_open) {   // ALSO BY LLAMASOFT: up / down, A opens the page, B / Back / Esc closes
        if (e.type == SDL_EVENT_KEY_DOWN && live) {
          switch (e.key.scancode) {
            case SDL_SCANCODE_UP: more_move(-1); break;
            case SDL_SCANCODE_DOWN: more_move(1); break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: more_link(); break;
            case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: more_open = false; break;
            case SDL_SCANCODE_F11: toggle_fullscreen(); break;
            default: break;
          }
        } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && live) {
          switch (e.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: more_move(-1); break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: more_move(1); break;
            case SDL_GAMEPAD_BUTTON_SOUTH: more_link(); break;
            case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_BACK: more_open = false; break;
            default: break;
          }
        } else if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY && live) {
          const float v = e.gaxis.value / 32767.f;   // one row per push past half way
          if ((v > 0.5f && stick_y <= 0.5f) || (v < -0.5f && stick_y >= -0.5f)) more_move(v > 0 ? 1 : -1);
          stick_y = v;
        }
      } else if (manual >= 0) {   // the manual: scroll, page, close
        if (e.type == SDL_EVENT_KEY_DOWN && live) {
          switch (e.key.scancode) {
            case SDL_SCANCODE_UP: manual_scroll(-1); break;
            case SDL_SCANCODE_DOWN: manual_scroll(1); break;
            case SDL_SCANCODE_LEFT: case SDL_SCANCODE_PAGEUP: manual_scroll(-manual_page + 1); break;
            case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_PAGEDOWN: case SDL_SCANCODE_SPACE:
              manual_scroll(manual_page - 1);
              break;
            case SDL_SCANCODE_HOME: manual_scroll(-manual_total); break;
            case SDL_SCANCODE_END: manual_scroll(manual_total); break;
            case SDL_SCANCODE_M: case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE: manual = -1; break;
            case SDL_SCANCODE_F11: toggle_fullscreen(); break;
            default: break;
          }
        } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && live) {
          switch (e.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: manual_scroll(-1); pad_next = SDL_GetTicksNS() + 350000000ull; break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: manual_scroll(1); pad_next = SDL_GetTicksNS() + 350000000ull; break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: manual_scroll(-manual_page + 1); break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: manual_scroll(manual_page - 1); break;
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: manual_scroll(-10 * (manual_page - 1)); break;
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: manual_scroll(10 * (manual_page - 1)); break;
            case SDL_GAMEPAD_BUTTON_NORTH: case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_BACK: manual = -1; break;
            default: break;
          }
        }
      } else if (e.type == SDL_EVENT_KEY_DOWN && live) {
        if (e.key.scancode == SDL_SCANCODE_M && has_manual(sel)) {   // the manual (from the picker or the card)
          card = -1;
          manual = sel;
          continue;
        }
        if (card >= 0) {   // the history card: up / down scroll, X / Esc / Backspace close, Enter starts
          switch (e.key.scancode) {
            case SDL_SCANCODE_UP: --card_scroll; break;
            case SDL_SCANCODE_DOWN: ++card_scroll; break;
            case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: request_start(sel); break;
            case SDL_SCANCODE_H: case SDL_SCANCODE_X: case SDL_SCANCODE_ESCAPE: case SDL_SCANCODE_BACKSPACE:
              card = -1;
              break;
            default: break;
          }
          continue;
        }
        switch (e.key.scancode) {
          case SDL_SCANCODE_LEFT: move(-1); break;
          case SDL_SCANCODE_RIGHT: move(1); break;
          case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE: request_start(sel); break;
          case SDL_SCANCODE_H: case SDL_SCANCODE_X: toggle_card(); break;
          case SDL_SCANCODE_S: if (pending < 0) steam_button(); break;   // (add to Steam / its art; also in the menu)
          case SDL_SCANCODE_ESCAPE: if (!e.key.repeat && pending < 0) menu::Open(); break;
          case SDL_SCANCODE_F11: toggle_fullscreen(); break;
          default: break;
        }
      } else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && live) {
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH && has_manual(sel) && pending < 0) {
          card = -1;
          manual = sel;
          continue;
        }
        if (card >= 0) {
          switch (e.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: --card_scroll; break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: ++card_scroll; break;
            case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: request_start(sel); break;
            case SDL_GAMEPAD_BUTTON_WEST: case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_BACK: card = -1; break;
            default: break;
          }
          continue;
        }
        switch (e.gbutton.button) {
          case SDL_GAMEPAD_BUTTON_DPAD_LEFT: case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: move(-1); break;
          case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: move(1); break;
          case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: request_start(sel); break;
          case SDL_GAMEPAD_BUTTON_WEST: toggle_card(); break;
          case SDL_GAMEPAD_BUTTON_EAST: running = false; break;
          case SDL_GAMEPAD_BUTTON_BACK: if (pending < 0) menu::Open(); break;
          default: break;
        }
      } else if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && live) {
        const float v = e.gaxis.value / 32767.f;   // one step per push past half way
        if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) {
          if (card < 0 && v > 0.5f && stick_x <= 0.5f) move(1);
          if (card < 0 && v < -0.5f && stick_x >= -0.5f) move(-1);
          stick_x = v;
        } else if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
          if (card >= 0 && v > 0.5f && stick_y <= 0.5f) ++card_scroll;
          if (card >= 0 && v < -0.5f && stick_y >= -0.5f) --card_scroll;
          stick_y = v;
        }
      }
    }

    if (menu::IsOpen()) {
      const menu::Nav nav = focused ? menu::ReadNav(FirstPad(), SDL_GetKeyboardState(nullptr)) : menu::Nav{};
      switch (menu::Update(nav, SDL_GetTicksNS())) {
        case menu::kQuit: running = false; break;
        case menu::kToggleFullscreen: toggle_fullscreen(); break;
        case kSteamAction:   // (the menu closes: the outcome is the line under the panels)
          menu::Close();
          steam_button();
          break;
        default: break;
      }
      if (!menu::IsOpen()) ignore_until = SDL_GetTicksNS() + 150000000ull;   // (the closing press is not for us)
    }
    apply_settings();
    if (pending >= 0 && !lsview::Warping()) {   // the start warp has played: start it
      const int i = pending;
      pending = -1;
      start(i);
      continue;
    }
    const uint64_t now_ns = SDL_GetTicksNS();
    const double dt = shot.empty() ? (last_frame ? (now_ns - last_frame) / 1e9 : 1.0 / 60) : 1.0 / 60;
    last_frame = now_ns;
    if (manual >= 0 && focused && !menu::IsOpen()) {   // held d-pad: repeat; the left stick: smooth scrolling
      if (SDL_Gamepad* pad = FirstPad()) {
        const bool up = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP);
        const bool down = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        if ((up || down) && pad_next && now_ns >= pad_next) {
          manual_scroll(down ? 1 : -1);
          pad_next = now_ns + 45000000ull;
        }
        if (!up && !down) pad_next = 0;
        const float v = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) / 32767.f;
        if (std::fabs(v) > 0.2f) {   // up to 60 lines a second, gentle near the middle
          const float k = (std::fabs(v) - 0.2f) / 0.8f;
          stick_lines += (v > 0 ? 1 : -1) * k * k * 60.0 * dt;
          const int whole = int(stick_lines);
          if (whole) {
            manual_scroll(whole);
            stick_lines -= whole;
          }
        } else {
          stick_lines = 0;
        }
      }
    }
    if (const int st = drop_install.state; st >= 2) {   // a dropped file: the outcome
      drop_install.state = 0;
      reload_games();
      if (st == 2) {
        select_id(drop_install.took);
        if (drop_install.took == "neon") {
          message = "NEON IS READY";
          menu::Toast("Neon kept only what it needs - the rest of the file is not used", now_ns);
        } else {
          message = "VLM-2 IS READY";
          menu::Toast("Copied into VLM-2\\game: choose whose VLM-2 in its menu, under Effects", now_ns);
        }
      } else {
        message = drop_install.error;
        for (char& c : message) c = char(std::toupper(static_cast<unsigned char>(c)));
      }
    }
    lsview::SetMusic(music::Analyse(dt));
    lsview::Draw(ren, sel, dt, message);
    if (card >= 0) card_scroll = lsview::DrawCard(ren, card, games[card].prog->card, card_scroll);
    if (more_open) lsview::DrawMore(ren, more_sel, shot.empty() ? dt : 1.0 / 60, more_msg);
    if (manual >= 0) {
      int& p = manual_pos[games[manual].prog->id];
      p = lsview::DrawManual(ren, manual, g_manuals[games[manual].prog->id], p, &manual_page, &manual_total);
    }
    {
      int ow = 0, oh = 0;
      SDL_GetRenderOutputSize(ren, &ow, &oh);
      if (menu::Shown()) menu::Draw(ren, ow, oh);
      menu::DrawToast(ren, ow, oh, SDL_GetTicksNS());
    }
    ++frames;
    if (frames == 2 && !music::Active() && shot.empty())
      menu::Toast("Can't listen to the PC's sound (WASAPI loopback)", SDL_GetTicksNS());
    if (!shot.empty() && frames >= shot_frame) {
      if (SDL_Surface* img = SDL_RenderReadPixels(ren, nullptr)) {
        SDL_SaveBMP(img, shot.c_str());
        SDL_DestroySurface(img);
      }
      running = false;
    }
    SDL_RenderPresent(ren);
  }
  lsshow::End();
  SDL_HideWindow(win);
  lsshow::Finish();   // (Neon Rev from a show: the game closed and its folder put back before we go)
  lsview::Shutdown();
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
