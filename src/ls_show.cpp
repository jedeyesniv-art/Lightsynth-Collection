// ls_show.cpp - see ls_show.h.
#include "ls_show.h"

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <dwmapi.h>
#include <tlhelp32.h>
#else   // the macOS port: the synths' pictures come through shared memory (show_frames), not window capture
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <random>
#include <thread>

#include "ls_view.h"
#ifdef _WIN32
#include "mix_capture.h"
#else
#include "show_frames.h"
#endif
#ifdef __APPLE__
#include "mac_camera.h"
#endif
#include "show_pad.h"

namespace fs = std::filesystem;

namespace lsshow {
namespace {

bool g_available = false;

// ---- the synths' processes and windows ----

#ifdef _WIN32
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

// Where the synths' windows go: past the right edge of all the screens (Windows keeps capturing a window there; a
// minimised one it would not). Each synth puts itself there (--showcase-pos, its own process: SyncPos) - 2026-11-23,
// the blip hunt: moving another process's window from here (SetWindowLongPtr / SetWindowPos) waits for that
// process to answer, and one still starting up took 300 ms: the mix froze for that long at every new synth.
POINT OffscreenPos() {
  return {GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) + 64, 0};
}

// Is the window off every screen (where the synth puts itself)? GetWindowRect only reads: it never waits on the
// window's program.
bool IsOffscreen(HWND h) {
  RECT r{}, screens{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN), 0, 0};
  screens.right = screens.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
  screens.bottom = screens.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
  RECT overlap{};
  return GetWindowRect(h, &r) && !IntersectRect(&overlap, &r, &screens);
}

HANDLE g_job = nullptr;   // every synth started: closed with the show (or the launcher)
#else
// macOS: each synth draws in a borderless window past the screens' right edge (macOS leaves a borderless window
// where it is put; it still draws there at full rate) and sends its frames through show_frames.
struct POINT { long x, y; };
POINT OffscreenPos() { return {20000, 0}; }
int GetCurrentProcessId() { return int(getpid()); }
SDL_Renderer* g_ren = nullptr;   // (the readers' textures)
#endif
std::vector<std::thread> g_closers;   // resident synths being closed and put back (Finish waits for them)

// What took time on the launcher's thread since the launcher last asked (TakeNotes: a late frame's log line).
std::string g_notes;
uint64_t Ms0() { return SDL_GetTicksNS(); }
void Note(const char* what, uint64_t t0) {
  const double ms = (SDL_GetTicksNS() - t0) / 1e6;
  if (ms < 0.5) return;
  char b[96];
  std::snprintf(b, sizeof b, "%s%s %.1f ms", g_notes.empty() ? "" : ", ", what, ms);
  g_notes += b;
}

// One synth: its process (started on a worker thread: CreateProcess took 55 ms), its window, its capture.
struct Live {
  const Synth* s = nullptr;
#ifdef _WIN32
  PROCESS_INFORMATION pi{};
#else
  pid_t pid = 0;
  show_frames::Reader src;   // its frames (the block made before it starts)
  std::string pad_name;
#endif
  std::thread starter;
  std::atomic<int> started{0};   // 0 starting, 1 running, 2 couldn't start
#ifdef _WIN32
  HWND window = nullptr;
  double window_age = 0;   // seconds since its window was found
  bool capturing = false;  // the capture was started (once the window was off-screen)
  mixcap::Source src;
#endif
  double age = 0;
  bool failed = false;
  // the viewer's sticks for a synth that takes them itself (Synth::pad_arg): a shared block, written every frame
#ifdef _WIN32
  HANDLE pad_map = nullptr;
#endif
  show_pad::Block* pad = nullptr;
  // a resident one (Synth::resident): start() put it in place (stop() is owed), the wait for its process can be cut short
  std::atomic<bool> installed{false}, cancel{false};
  bool Ready() const { return !failed && src.Texture() && age >= s->warmup; }
  ~Live() {
    cancel = true;
    if (starter.joinable()) starter.join();
    src.Stop();
#ifdef _WIN32
    if (pad) UnmapViewOfFile(pad);
    if (pad_map) CloseHandle(pad_map);
    if (s->resident) {   // asked to close (its DLL saves nothing), then put back - on a thread: the show never waits
      const HANDLE h = pi.hProcess;
      const HWND w = window;
      std::function<void()> stop = installed ? s->stop : nullptr;
      g_closers.push_back(std::thread([h, w, stop] {
        if (h) {
          if (w) PostMessageW(w, WM_CLOSE, 0, 0);
          if (WaitForSingleObject(h, 4000) != WAIT_OBJECT_0) TerminateProcess(h, 0);
          WaitForSingleObject(h, 3000);
          CloseHandle(h);
        }
        if (stop) stop();
      }));
      return;
    }
    if (pi.hProcess) {
      TerminateProcess(pi.hProcess, 0);
      CloseHandle(pi.hProcess);
      CloseHandle(pi.hThread);
    }
#else
    if (pad) munmap(pad, sizeof(show_pad::Block));
    if (!pad_name.empty()) shm_unlink(pad_name.c_str());
    if (pid > 0) {   // asked to quit; reaped on a thread of its own (waiting here froze the mix up to 200 ms)
      kill(pid, SIGTERM);
      std::thread([p = pid] {
        int status = 0;
        for (int i = 0; i < 200 && waitpid(p, &status, WNOHANG) == 0; ++i) SDL_Delay(10);   // up to 2 s
        if (waitpid(p, &status, WNOHANG) == 0) {
          kill(p, SIGKILL);
          waitpid(p, &status, 0);
        }
      }).detach();
    }
#endif
  }
};

// The resident synth between its turns on air (Synth::resident): kept running, polled, captured.
std::unique_ptr<Live> g_resident;

uint64_t g_front_until = 0;

#ifdef _WIN32
// A process by its exe's name (a resident synth, started by Steam): its pid, 0 if none.
DWORD FindPid(const std::wstring& exe) {
  DWORD pid = 0;
  const HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return 0;
  PROCESSENTRY32W e{sizeof e};
  for (BOOL ok = Process32FirstW(snap, &e); ok && !pid; ok = Process32NextW(snap, &e))
    if (!_wcsicmp(e.szExeFile, exe.c_str())) pid = e.th32ProcessID;
  CloseHandle(snap);
  return pid;
}


// The resident one, asked for (Synth::resident): its config lines (where its window goes, its stick block), start(),
// then its process found by name on the starter thread (Steam takes a while: up to 2 minutes, as the launcher waits).
void LaunchResident(Live* lp, const std::string& pad_name) {
  // ON the primary screen (its top left), at the bottom of the z-order behind the show: Direct3D 9 (the game's)
  // presents only what lies on a screen - off every screen its capture was the window's blank white (2026-12-06:
  // the game's own frames fine, the capture 255 white; on a screen, right). The other synths' newer APIs draw it all.
  const POINT pos{0, 0};
  std::string config = "launcher = " + std::to_string(GetCurrentProcessId()) + "\npos = " + std::to_string(pos.x) +
                       "," + std::to_string(pos.y) + "\nsize = 1280,720\n";
  if (!pad_name.empty()) config += "pad = " + pad_name + "\n";
  g_front_until = SDL_GetTicksNS() + 150000000000ull;   // (Steam's "starting" window, the game's first window)
  lp->starter = std::thread([lp, config] {
    const Synth& s = *lp->s;
    const std::string err = s.start ? s.start(config) : "no way to start it";
    if (!err.empty()) {
      std::fprintf(stderr, "show: %s: %s\n", s.id.c_str(), err.c_str());
      lp->started = 2;
      return;
    }
    lp->installed = true;
    for (int i = 0; i < 480 && !lp->cancel; ++i) {   // (2 minutes)
      if (const DWORD pid = FindPid(s.proc)) {
        lp->pi.hProcess = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_SET_INFORMATION |
                                          PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        lp->pi.dwProcessId = pid;
        lp->started = lp->pi.hProcess ? 1 : 2;
        return;
      }
      Sleep(250);
    }
    std::fprintf(stderr, "show: %s: its process didn't appear\n", s.id.c_str());
    lp->started = 2;
  });
}
#else
// macOS: no resident synths (Neon Rev, the only one, is Windows only)
void LaunchResident(Live* lp, const std::string&) { lp->failed = true; }
#endif

std::unique_ptr<Live> Launch(const Synth& s) {
  if (s.resident && g_resident && g_resident->s == &s) return std::move(g_resident);   // (running already)
  auto l = std::make_unique<Live>();
  l->s = &s;
  Live* lp = l.get();
  // its window made off-screen by the synth itself (the launcher never moves another program's window and waits)
  const POINT pos = OffscreenPos();
  std::string where = (s.id == "neon" ? " --neon_showcase_pos=" : " --showcase-pos=") + std::to_string(pos.x) +
                      "," + std::to_string(pos.y);
  if (std::getenv("LS_SHOW_NO_POS")) where.clear();   // (tests: the synth stays where it opens; moved after 3 s)
  if (s.id == "neon") {   // a new preset each time it comes on (of 100), none of the last 12 (picked once a
                          // show, every Neon of that show began on the same scene)
    static std::mt19937 rng{uint32_t(SDL_GetTicksNS() ^ GetCurrentProcessId())};
    static std::vector<int> recent;
    int p;
    do p = int(rng() % 100);
    while (std::find(recent.begin(), recent.end(), p) != recent.end());
    recent.push_back(p);
    if (recent.size() > 12) recent.erase(recent.begin());
    where += " --neon_preset=" + std::to_string(p);
    std::fprintf(stderr, "show: neon preset %d\n", p);
  }
#ifndef _WIN32
  {   // its frames' block, made before it starts (it opens it by name)
    static int n = 0;
    const std::string name = show_frames::NameFor(GetCurrentProcessId(), ++n);
    if (l->src.Create(name)) where += (s.id == "neon" ? " --neon_show_frames=" : " --show-frames=") + name;
    else std::fprintf(stderr, "show: no frame block for %s\n", s.id.c_str());
  }
  if (!s.pad_arg.empty()) {   // its stick block (POSIX shared memory)
    static int n = 0;
    const std::string name = "/lsp." + std::to_string(GetCurrentProcessId()) + "." + std::to_string(++n);
    shm_unlink(name.c_str());
    if (const int fd = shm_open(name.c_str(), O_RDWR | O_CREAT | O_EXCL, 0600); fd >= 0) {
      if (ftruncate(fd, sizeof(show_pad::Block)) == 0) {
        void* m = mmap(nullptr, sizeof(show_pad::Block), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m != MAP_FAILED) l->pad = static_cast<show_pad::Block*>(m);
      }
      close(fd);
      l->pad_name = name;
    }
    if (l->pad) {
      *l->pad = show_pad::Block{show_pad::kMagic};
      where += " " + s.pad_arg + name;
    } else {
      std::fprintf(stderr, "show: no stick block for %s\n", s.id.c_str());
    }
  }
  l->starter = std::thread([lp, where] {
    const Synth& s = *lp->s;
    // a Windows-style command line as words (as the launcher's mac_proc.h SplitArgs: spaces split, quotes group)
    std::vector<std::string> words{s.exe.string()};
    {
      std::string cur;
      bool quoted = false, any = false;
      for (char c : s.args + where) {
        if (c == '"') quoted = !quoted, any = true;
        else if (c == ' ' && !quoted) {
          if (any || !cur.empty()) words.push_back(cur);
          cur.clear(), any = false;
        } else cur += c;
      }
      if (any || !cur.empty()) words.push_back(cur);
    }
    std::vector<char*> argv;
    for (auto& w : words) argv.push_back(w.data());
    argv.push_back(nullptr);
    // SDL_MAC_BACKGROUND_APP: a background app, so a synth starting never takes the front (or the screen) from
    // the launcher; it draws all the same
    std::vector<std::string> env_s;
    for (char** e = environ; *e; ++e) env_s.push_back(*e);
    env_s.push_back("SDL_MAC_BACKGROUND_APP=1");
#ifdef __linux__
    // No window at all: SDL's offscreen driver (Vulkan's headless surface). Wayland lets no program place its window
    // off the screen; the pictures reach the show through show_frames.
    std::erase_if(env_s, [](const std::string& e) {
      return e.rfind("SDL_VIDEO_DRIVER=", 0) == 0 || e.rfind("SDL_VIDEODRIVER=", 0) == 0;
    });
    env_s.push_back("SDL_VIDEO_DRIVER=offscreen");
#endif
    std::vector<char*> envp;
    for (auto& e : env_s) envp.push_back(e.data());
    envp.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addchdir_np(&fa, s.exe.parent_path().c_str());
    pid_t pid = 0;
    const int err = posix_spawn(&pid, s.exe.c_str(), &fa, nullptr, argv.data(), envp.data());
    posix_spawn_file_actions_destroy(&fa);
    lp->pid = err == 0 ? pid : 0;
    lp->started = err == 0 ? 1 : 2;
  });
  return l;
}
#else
  if (!s.pad_arg.empty()) {   // its stick block, made before it starts (it opens it by name)
    static int n = 0;
    const std::string name = "Local\\LightsynthShowPad_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(++n);
    l->pad_map = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(show_pad::Block), name.c_str());
    if (l->pad_map) l->pad = static_cast<show_pad::Block*>(MapViewOfFile(l->pad_map, FILE_MAP_WRITE, 0, 0, sizeof(show_pad::Block)));
    if (l->pad) {
      *l->pad = show_pad::Block{show_pad::kMagic};
      where += " " + s.pad_arg + name;
      if (s.resident) LaunchResident(l.get(), name);
    } else {
      std::fprintf(stderr, "show: no stick block for %s (%lu)\n", s.id.c_str(), GetLastError());
    }
  }
  if (s.resident) {
    if (!l->starter.joinable()) LaunchResident(l.get(), "");
    return l;
  }
  const HANDLE job = g_job;
  l->starter = std::thread([lp, where, job] {
    const Synth& s = *lp->s;
    std::wstring cmd = L"\"" + s.exe.wstring() + L"\" " + fs::path(s.args + where).wstring();
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWNOACTIVATE;   // (a hint: its first ShowWindow should not take the front)
    const std::wstring dir = s.exe.parent_path().wstring();
    // below normal while it warms up (its start-up can't starve the ones on air); normal once on air (TakeNext)
    if (!CreateProcessW(s.exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS, nullptr, dir.c_str(), &si, &lp->pi)) {
      lp->started = 2;
      return;
    }
    if (job) AssignProcessToJobObject(job, lp->pi.hProcess);
    ResumeThread(lp->pi.hThread);
    lp->started = 1;
  });
  return l;
}
#endif


void Poll(Live* l, double dt) {
  if (!l || l->failed) return;
  l->age += dt;
  if (l->started == 0) return;   // (CreateProcess still going on its thread)
  if (l->starter.joinable()) {
    l->starter.join();
    if (l->started == 2) {
      std::fprintf(stderr, "show: could not start %s\n", l->s->exe.string().c_str());
      l->failed = true;
      return;
    }
#ifdef _WIN32
    std::fprintf(stderr, "show: started %s (pid %lu)\n", l->s->id.c_str(), l->pi.dwProcessId);
#else
    std::fprintf(stderr, "show: started %s (pid %d)\n", l->s->id.c_str(), int(l->pid));
#endif
  }
#ifndef _WIN32
  int status = 0;
  if (waitpid(l->pid, &status, WNOHANG) == l->pid) {
    std::fprintf(stderr, "show: %s ended by itself at %.1f s\n", l->s->id.c_str(), l->age);
    l->pid = 0;
    l->failed = true;
    return;
  }
  const uint64_t t0 = Ms0();
  if (l->src.Update(g_ren) && l->src.Frames() == 1)
    std::fprintf(stderr, "show: %s's first frame at %.1f s (%dx%d)\n", l->s->id.c_str(), l->age, l->src.Width(),
                 l->src.Height());
  Note("frames update", t0);
  if (!l->src.Texture() && l->age > 30) {
    std::fprintf(stderr, "show: %s sent no frames in 30 s\n", l->s->id.c_str());
    l->failed = true;
  }
}
#else
  if (WaitForSingleObject(l->pi.hProcess, 0) == WAIT_OBJECT_0) {
    std::fprintf(stderr, "show: %s ended by itself at %.1f s\n", l->s->id.c_str(), l->age);
    l->failed = true;
    return;
  }
  if (!l->window) {
    uint64_t t0 = Ms0();
    l->window = FindProcessWindow(l->pi.dwProcessId);
    Note("find window", t0);
    if (l->window) {
      RECT r{};
      GetWindowRect(l->window, &r);
      DWORD cloaked = 0;   // (Neon: cloaked while it is still on a screen; read-only, never waits)
      DwmGetWindowAttribute(l->window, DWMWA_CLOAKED, &cloaked, sizeof cloaked);
      char cls[64] = "";
      GetClassNameA(l->window, cls, sizeof cls);
      std::fprintf(stderr, "show: %s window %p (%s)\n", l->s->id.c_str(), static_cast<void*>(l->window), cls);
      std::fprintf(stderr, "show: %s window at %.1f s: %ld,%ld %ldx%ld%s%s\n", l->s->id.c_str(), l->age, r.left, r.top,
                   r.right - r.left, r.bottom - r.top,
                   IsOffscreen(l->window) ? " (off-screen)" : " (on a screen: it moves itself)",
                   cloaked ? ", cloaked" : "");
      g_front_until = std::max(g_front_until, SDL_GetTicksNS() + 3000000000ull);
    } else if (l->age > (l->s->resident ? 150 : 30)) {
      std::fprintf(stderr, "show: %s has no window after %.0f s\n", l->s->id.c_str(), l->age);
      l->failed = true;
    }
    return;
  }
  if (!l->capturing) {
    // Captured only once it is in its place: a capture started before the window changes its style / position
    // showed black (Neon, 2026-11-23). It moves itself; after 3 s it is moved without waiting for it.
    l->window_age += dt;
    // (a resident one - Neon Rev - stays on a screen behind the show: see LaunchResident)
    if (!IsOffscreen(l->window) && !l->s->resident) {
      if (l->window_age > 3) {
        const POINT p = OffscreenPos();
        SetWindowPos(l->window, HWND_BOTTOM, p.x, p.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        std::fprintf(stderr, "show: %s didn't move itself: moved (async)\n", l->s->id.c_str());
        l->window_age = -3;   // (another 3 s before asking again)
      }
      return;
    }
    // ... and not in its first 2 s (its graphics settling; every warm-up is longer anyway). (Neon's black capture,
    // 2026-11-23, was a window moved off-screen before its graphics started: Neon now moves itself once drawing.)
    if (l->window_age < 2) return;
    const uint64_t t0 = Ms0();
    l->src.StartAsync(l->window);   // (on a worker thread: ~8 ms of setting up)
    Note("capture start", t0);
    l->capturing = true;
    std::fprintf(stderr, "show: %s off-screen at %.1f s: capture starting\n", l->s->id.c_str(), l->age);
    return;
  }
  if (l->src.Failed()) {
    std::fprintf(stderr, "show: %s: its window can't be captured\n", l->s->id.c_str());
    l->failed = true;
    return;
  }
  const uint64_t t0 = Ms0();
  l->src.Update();
  Note("capture update", t0);
}
#endif

// ---- the music's moments (as performer.cpp: sections from the absolute loudness) ----

enum class Moment { kNone, kBeat, kPhrase, kBreakdown, kDrop };

struct Sections {
  double short_e = 0, long_e = 0, low_for = 0, before = 0;
  bool breakdown = false, armed = false;
  int beats = 0;
  Moment Step(const music::Frame& f, double dt) {
    const double loud = f.silent ? 0.0 : 0.6 * f.bass_level + 0.4 * f.level;
    short_e += (loud - short_e) * std::min(1.0, dt / 0.5);
    long_e += (loud - long_e) * std::min(1.0, dt / 8.0);
    const bool low = long_e > 0.2 && short_e < long_e - 0.08;   // ~5 dB under the recent level
    low_for = low ? low_for + dt : 0;
    if (!breakdown && low_for > 2.0) {
      breakdown = true;
      before = long_e;
      return Moment::kBreakdown;
    }
    if (breakdown && low_for > 4.0) armed = true;
    if (!f.beat) return Moment::kNone;
    ++beats;
    if (breakdown && short_e > before - 0.03) {
      breakdown = false;
      const bool drop = armed;
      armed = false;
      if (drop) return Moment::kDrop;
    }
    return beats % 16 == 0 ? Moment::kPhrase : Moment::kBeat;
  }
};

// ---- the director ----

// The ways from one synth to the next (step 3, 2026-11-23; like directing live TV):
//   fade in (the first), crossfade, cut, burst (the new one added at full over the old, which fades),
//   wipe (a soft edge sweeps the new one in: Wipe shapes), lighten (the new one rises through the old: at each
//   pixel the brighter of the two - its bright parts over the old picture, then the old fades),
//   duet (both on together for a while - added or lightened - until the music ends it: a drop, a phrase after the
//   shortest stay, or the longest).
enum class Tr { kNone, kFadeIn, kCrossfade, kCut, kBurst, kWipe, kLighten, kDuet };
enum class Wipe { kLeft, kRight, kDown, kUp, kDiagonal, kIris, kDoors, kShutters, kCount };
const char* const kWipeNames[] = {"from the left", "from the right", "from the top", "from the bottom", "diagonal",
                                  "iris", "doors", "shutters"};
Wipe g_wipe = Wipe::kLeft;
Tr g_forced = Tr::kNone;   // tests (Options::only): every change this way
int g_forced_wipe = -1;    // ... and this wipe
int g_wipe_once = -1;      // the next wipe's shape (-1: a random one)
bool g_duet_add = true;      // the duet's look: added (true) or lightened
double g_duet_out = -1;      // g_tr_t when the duet's way out began (< 0: both still on)
double g_duet_out_len = 2;   // how long that takes
constexpr double kDuetIn = 2.5, kDuetMin = 8, kDuetMax = 20;   // seconds
std::vector<Synth> g_pool;
Options g_opt;
bool g_running = false;
std::unique_ptr<Live> g_air, g_next, g_old;   // on air, warming up, going out
int g_next_pick = -1;
double g_on = 0, g_wait = 0, g_time = 0;
Tr g_tr = Tr::kNone;
double g_tr_t = 0, g_tr_len = 0;
double g_caption_t = -1;   // seconds since the caption of the one on air began (< 0: none)
float g_silent_for = 0;
std::map<std::string, int> g_fails;
std::mt19937 g_rng;
Sections g_sec;

// ---- the viewer (Play): the mixer's effects, hold, freeze ----
Viewer g_in;   // this frame's sticks and triggers
struct Fx {
  float size = 0, glow = 0, pulse = 0, jitter = 0;   // size, glow -1..1; pulse, jitter 0..1
};
Fx g_live, g_frozen;   // the sticks' values eased (springing back); the frozen mix (eased to none when let go)
bool g_freeze = false, g_hold = false, g_move_on = false;
double g_move_wait = 0;
float g_env = 0;                                      // the light pulse (beats, RT presses), 1 .. 0
float g_shake_x = 0, g_shake_y = 0, g_shake_env = 0;  // the jitter's kick: direction and size, 1 .. 0
bool g_rt_down = false;
double g_hint_t = -1;   // seconds since the first synth came on air (the controls hint), < 0: not yet / shown
SDL_Texture* g_mix = nullptr;          // the mix, drawn here when an effect is on
SDL_Texture* g_trail[2] = {};          // echo trails (glow down): the last trail and the new one, in turn
int g_trail_i = 0;
bool g_trail_fresh = true;

// The effects now: while frozen the stronger of the frozen value and the stick's (no doubling while still pushed).
Fx Effects() {
  auto pick = [](float live, float frozen) { return std::fabs(live) > std::fabs(frozen) ? live : frozen; };
  return {pick(g_live.size, g_frozen.size), pick(g_live.glow, g_frozen.glow), pick(g_live.pulse, g_frozen.pulse),
          pick(g_live.jitter, g_frozen.jitter)};
}

// A shuffled bag: every synth comes round once, in a random order, before any comes again; never `not_id` (the one
// on air) unless it is the only one; -1 if none can run (two failures put one out of the show).
std::vector<int> g_bag;

int Pick(const std::string& not_id) {
  // (a resident one only from between its turns, ready: not while Steam is still starting it, nor while it is on)
  auto out = [&](int i) {
    return g_fails[g_pool[i].id] >= (g_pool[i].resident ? 1 : 2) ||
           (g_pool[i].resident && !(g_resident && g_resident->s == &g_pool[i] && g_resident->Ready()));
  };
  std::vector<int> ok;
  for (int i = 0; i < int(g_pool.size()); ++i)
    if (!out(i)) ok.push_back(i);
  if (ok.empty()) return -1;
  if (ok.size() == 1) return ok.front();
  std::erase_if(g_bag, [&](int i) { return out(i) || g_pool[i].id == not_id; });
  if (g_bag.empty()) {   // (a fresh bag; the one on air has just been seen, so it is left out of this one)
    for (int i : ok)
      if (g_pool[i].id != not_id) g_bag.push_back(i);
    std::shuffle(g_bag.begin(), g_bag.end(), g_rng);
  }
  const int i = g_bag.back();
  g_bag.pop_back();
  return i;
}

const char* TrName(Tr t) {
  switch (t) {
    case Tr::kFadeIn: return "fade in";
    case Tr::kCrossfade: return "crossfade";
    case Tr::kCut: return "cut";
    case Tr::kBurst: return "burst";
    case Tr::kWipe: return "wipe";
    case Tr::kLighten: return "lighten";
    case Tr::kDuet: return "duet";
    default: return "none";
  }
}
// One off air for good: closed - or, a resident one that still runs, kept for its next turn (below normal meanwhile).
void Retire(std::unique_ptr<Live>& l) {
  if (l && l->s->resident && !l->failed && !g_resident) {
#ifdef _WIN32
    if (l->pi.hProcess) SetPriorityClass(l->pi.hProcess, BELOW_NORMAL_PRIORITY_CLASS);
#endif
    g_resident = std::move(l);
    return;
  }
  l.reset();
}

// The next one goes on air (the one on air, if any, goes out with the transition).
void TakeNext(Tr tr, double len, const char* why) {
  g_old = std::move(g_air);
  g_air = std::move(g_next);
#ifdef _WIN32
  if (g_air->pi.hProcess) SetPriorityClass(g_air->pi.hProcess, NORMAL_PRIORITY_CLASS);   // (warmed up below normal)
#endif
  g_tr = tr;
  g_tr_t = 0;
  g_tr_len = len;
  g_on = g_wait = 0;
  g_caption_t = 0;
  g_duet_out = -1;
  g_hold = g_move_on = false;
  if (g_hint_t == -1) g_hint_t = 0;   // (the first one on air: the controls hint; -2 once shown)
  if (tr == Tr::kWipe)   // the test's shape, else this change's own (a drop's iris), else any
    g_wipe = g_forced_wipe >= 0 ? Wipe(g_forced_wipe)
             : g_wipe_once >= 0 ? Wipe(g_wipe_once)
                                : Wipe(g_rng() % unsigned(Wipe::kCount));
  g_wipe_once = -1;
  if (tr == Tr::kDuet) g_duet_add = g_rng() % 2 == 0;
  if (tr == Tr::kCut) {
    Retire(g_old);
    g_tr = Tr::kNone;
  }
  std::fprintf(stderr, "show: %.1f s: %s on air (%s%s%s %.1f s, %s)\n", g_time, g_air->s->id.c_str(), TrName(tr),
               tr == Tr::kWipe ? " " : tr == Tr::kDuet ? (g_duet_add ? ", added" : ", lightened") : "",
               tr == Tr::kWipe ? kWipeNames[int(g_wipe)] : "", len, why);
  g_next_pick = Pick(g_air->s->id);
}

// The one going out: its capture closed and its process ended (timed: on the drawing thread).
void DropOld() {
  const uint64_t t0 = Ms0();
  Retire(g_old);
  Note("close the old one", t0);
}

float Smooth(float k) {
  k = std::clamp(k, 0.f, 1.f);
  return k * k * (3 - 2 * k);
}

// How far a wipe has reached a point (u, v in 0..1 of the screen) at progress k: 0 = still the old one, 1 = the
// new one, a soft edge between. d(u, v) = when the edge gets there (0 first .. 1 last).
float WipeWeight(Wipe shape, float u, float v, float k, float aspect) {
  float d = 0;
  switch (shape) {
    case Wipe::kLeft: d = u; break;
    case Wipe::kRight: d = 1 - u; break;
    case Wipe::kDown: d = v; break;
    case Wipe::kUp: d = 1 - v; break;
    case Wipe::kDiagonal: d = (u + v) / 2; break;
    case Wipe::kIris: {   // a circle opening from the middle (round on the screen: aspect)
      const float x = (u - 0.5f) * aspect, y = v - 0.5f;
      d = std::sqrt(x * x + y * y) / std::sqrt(0.25f * aspect * aspect + 0.25f);
      break;
    }
    case Wipe::kDoors: d = std::fabs(u - 0.5f) * 2; break;      // opening from the middle, left and right
    case Wipe::kShutters: d = std::fabs(v - 0.5f) * 2; break;   // ... up and down
    default: break;
  }
  constexpr float e = 0.15f;   // the edge's softness
  return Smooth((k * (1 + e) - d) / e);
}

const SDL_BlendMode& AddBlend() {   // pure addition of colour, whatever the captured alpha says
  static const SDL_BlendMode m = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE,
                                                            SDL_BLENDOPERATION_ADD, SDL_BLENDFACTOR_ZERO,
                                                            SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
  return m;
}
const SDL_BlendMode& MaxBlend() {   // the brighter of the two, per channel (lighten)
  static const SDL_BlendMode m = SDL_ComposeCustomBlendMode(SDL_BLENDFACTOR_ONE, SDL_BLENDFACTOR_ONE,
                                                            SDL_BLENDOPERATION_MAXIMUM, SDL_BLENDFACTOR_ZERO,
                                                            SDL_BLENDFACTOR_ONE, SDL_BLENDOPERATION_ADD);
  return m;
}

// A source's picture fitted into w x h (its aspect kept), blended onto what is there with weight k - or, with a
// weight function (u, v of the screen -> 0..1), as a mesh whose vertex colours carry it (wipes: any shape, soft).
void DrawLayer(SDL_Renderer* ren, Live* l, int w, int h, float k, const SDL_BlendMode& blend,
               const std::function<float(float, float)>& weight = nullptr) {
  if (!l || k <= 0.f) return;
  SDL_Texture* t = l->src.Texture();
  if (!t) return;
  const float sw = float(l->src.Width()), sh = float(l->src.Height());
  const float sc = std::min(w / sw, h / sh);
  const SDL_FRect dst{(w - sw * sc) / 2, (h - sh * sc) / 2, sw * sc, sh * sc};
  SDL_SetTextureBlendMode(t, blend);
  SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
  k = std::min(k, 1.f);
  if (!weight) {
    SDL_SetTextureColorModFloat(t, k, k, k);
    SDL_RenderTexture(ren, t, nullptr, &dst);
    return;
  }
  SDL_SetTextureColorModFloat(t, 1, 1, 1);
  constexpr int kCols = 64, kRows = 36;
  static std::vector<SDL_Vertex> v;
  static std::vector<int> idx;
  v.resize(size_t((kCols + 1) * (kRows + 1)));
  for (int r = 0; r <= kRows; ++r)
    for (int c = 0; c <= kCols; ++c) {
      const float tu = float(c) / kCols, tv = float(r) / kRows;
      const float x = dst.x + tu * dst.w, y = dst.y + tv * dst.h;
      const float m = k * std::clamp(weight(x / w, y / h), 0.f, 1.f);
      v[size_t(r * (kCols + 1) + c)] = {{x, y}, {m, m, m, 1}, {tu, tv}};
    }
  if (idx.empty())
    for (int r = 0; r < kRows; ++r)
      for (int c = 0; c < kCols; ++c) {
        const int a = r * (kCols + 1) + c, b = a + 1, d = a + kCols + 1, e = d + 1;
        idx.insert(idx.end(), {a, b, d, b, e, d});
      }
  SDL_RenderGeometry(ren, t, v.data(), int(v.size()), idx.data(), int(idx.size()));
}
}  // namespace

bool Init(SDL_Renderer* ren) {
#ifdef _WIN32
  g_available = mixcap::Init(ren);
#else
  g_ren = ren;   // (any renderer: the frames are plain textures)
  g_available = ren != nullptr;
#endif
  return g_available;
}

bool Available() { return g_available; }
bool Running() { return g_running; }
std::string TakeNotes() {
  std::string n;
  n.swap(g_notes);
  return n;
}
void Finish() {
  End();
  for (std::thread& t : g_closers)
    if (t.joinable()) t.join();
  g_closers.clear();
}
bool FrontWanted() { return g_running && SDL_GetTicksNS() < g_front_until; }

void Begin(const std::vector<Synth>& pool, const Options& o) {
  End();
  g_pool = pool;
  g_opt = o;
  g_fails.clear();
  g_rng.seed(uint32_t(SDL_GetTicksNS() ^ GetCurrentProcessId()));
  g_sec = Sections{};
  g_time = g_on = g_wait = 0;
  g_tr = Tr::kNone;
  g_caption_t = -1;
#ifdef _WIN32
  g_job = CreateJobObjectW(nullptr, nullptr);
  if (g_job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
  }
#endif
  g_forced = Tr::kNone, g_forced_wipe = -1;
  if (!o.only.empty()) {   // (tests)
    const std::string kind = o.only.substr(0, o.only.find(':'));
    for (Tr t : {Tr::kCut, Tr::kCrossfade, Tr::kBurst, Tr::kLighten, Tr::kDuet, Tr::kWipe})
      if (kind == TrName(t)) g_forced = t;
    if (const size_t c = o.only.find(':'); c != std::string::npos) {
      static const char* const kShapes[] = {"left", "right", "down", "up", "diagonal", "iris", "doors", "shutters"};
      for (int i = 0; i < int(Wipe::kCount); ++i)
        if (o.only.substr(c + 1) == kShapes[i]) g_forced_wipe = i;
    }
  }
  g_in = Viewer{};
  g_live = g_frozen = Fx{};
  g_freeze = g_hold = g_move_on = g_rt_down = false;
  g_env = g_shake_env = 0;
  g_hint_t = -1;
  g_trail_fresh = true;
  g_running = true;
  g_bag.clear();
  for (const Synth& s : g_pool)   // a resident one is asked for now (Steam: ~10 s); it joins the bag once ready
    if (s.resident && !g_resident) g_resident = Launch(s);
  g_next_pick = Pick("");
  std::fprintf(stderr, "show: begins with %zu synths, %.0f s each\n", g_pool.size(), g_opt.seconds);
}

void End() {
  if (!g_running) return;
  g_old.reset();
  g_air.reset();
  g_next.reset();
  g_resident.reset();
#ifdef _WIN32
  if (g_job) CloseHandle(g_job);
  g_job = nullptr;
#endif
  g_running = false;
#ifdef __APPLE__
  mac_camera::Stop();
#endif
  std::fprintf(stderr, "show: ends at %.1f s\n", g_time);
}

void Play(const Viewer& v) {
  g_in = v;
  if (!g_running) return;
  if (v.hold && g_air) {   // A: hold this one / move on (a second press while moving on holds again)
    if (g_hold) {
      g_hold = false, g_move_on = true, g_move_wait = 0;
      std::fprintf(stderr, "show: %.1f s: the viewer lets %s go\n", g_time, g_air->s->id.c_str());
    } else {
      g_hold = true, g_move_on = false;
      std::fprintf(stderr, "show: %.1f s: the viewer holds %s\n", g_time, g_air->s->id.c_str());
    }
  }
  if (v.freeze) {   // X: keep the current mix / let it go (eased back)
    g_freeze = !g_freeze;
    if (g_freeze) g_frozen = Effects();
    std::fprintf(stderr, "show: %.1f s: effects %s (size %.2f glow %.2f pulse %.2f jitter %.2f)\n", g_time,
                 g_freeze ? "frozen" : "let go", g_frozen.size, g_frozen.glow, g_frozen.pulse, g_frozen.jitter);
  }
}

void Update(const music::Frame& f, double dt) {
  if (!g_running) return;
  dt = std::min(dt, 0.1);
  g_time += dt;
  g_silent_for = float(f.silent_for);
  if (g_hint_t >= 0 && (g_hint_t += dt) > 12) g_hint_t = -2;

  // The viewer's effects: the sticks eased (quick to rise, a gentle half second back), the frozen mix eased away
  // once let go; the beats kick the pulse and the jitter.
  {
    const auto ease = [&](float& v, float to, float rise, float fall) {
      const float tau = std::fabs(to) > std::fabs(v) ? rise : fall;
      v += (to - v) * (1 - std::exp(-float(dt) / tau));
    };
    // a synth that takes the sticks itself (Neon's camera) has them while it is on air: not the mixer's size / glow
    const bool own = g_air && g_air->pad && g_air->s->pad_left;
    ease(g_live.size, own ? 0.f : g_in.lx, 0.12f, 0.5f);
    ease(g_live.glow, own ? 0.f : g_in.ly, 0.12f, 0.5f);
    for (Live* l : {g_air.get(), g_next.get(), g_old.get()})
      if (l && l->pad) {
        const bool on = l == g_air.get();
        show_pad::Block b{show_pad::kMagic, l->pad->seq + 1, on ? 1u : 0u};
        if (on) b.lx = g_in.lx, b.ly = g_in.ly, b.rx = g_in.rx, b.ry = g_in.ry, b.lt = g_in.lt, b.rt = g_in.rt;
        b.held = on && g_hold ? 1u : 0u;
        *l->pad = b;
      }
    ease(g_live.pulse, g_in.rt, 0.05f, 0.5f);
    ease(g_live.jitter, g_in.lt, 0.05f, 0.5f);
    if (!g_freeze)
      for (float* v : {&g_frozen.size, &g_frozen.glow, &g_frozen.pulse, &g_frozen.jitter}) ease(*v, 0, 1, 0.5f);
    const Fx e = Effects();
    if (f.beat && e.pulse > 0.02f) g_env = std::max(g_env, 0.5f + 0.5f * float(f.beat_strength));
    if (g_in.rt > 0.35f && !g_rt_down) g_env = 1;   // a press fires one at once
    g_rt_down = g_in.rt > (g_rt_down ? 0.15f : 0.35f);
    g_env *= std::exp(-float(dt) / 0.2f);
    if (f.beat && e.jitter > 0.02f) {
      const float a = float(g_rng() % 6283) / 1000.f;
      g_shake_x = std::cos(a), g_shake_y = std::sin(a);
      g_shake_env = 0.4f + 0.6f * float(f.beat_strength);
    }
    g_shake_env *= std::exp(-float(dt) / 0.12f);
  }
  const Moment m = g_sec.Step(f, dt);
  for (Live* l : {g_air.get(), g_next.get(), g_old.get(), g_resident.get()}) Poll(l, dt);
  if (g_caption_t >= 0) g_caption_t += dt;
  if (g_resident && g_resident->failed) {   // (Steam didn't start it, it ended, or no window: out of this show)
    ++g_fails[g_resident->s->id];
    g_resident.reset();
  }

  // failures: the next one is replaced; the one on air gives way to the next if it is ready
  if (g_next && g_next->failed) {
    ++g_fails[g_next->s->id];
    g_next.reset();
    g_next_pick = Pick(g_air ? g_air->s->id : "");
  }
  if (g_old && g_old->failed) DropOld();
  if (g_air && g_air->failed) {
    ++g_fails[g_air->s->id];
    if (g_next && g_next->Ready()) {
      TakeNext(Tr::kCut, 0, "the one on air failed");
    } else {
      g_air.reset();
      DropOld();
      g_tr = Tr::kNone;
    }
  }
  if (g_next_pick < 0 && !g_next) g_next_pick = Pick(g_air ? g_air->s->id : "");
  if (g_next_pick < 0 && !g_air && !g_next && !g_resident) {   // nothing can run any more
    std::fprintf(stderr, "show: no synth will run\n");
    End();
    return;
  }

  // nothing on air yet (the start, or after a failure): the next one fades in as soon as it is ready
  if (!g_air) {
    if (!g_next && g_next_pick >= 0) g_next = Launch(g_pool[g_next_pick]);
    if (g_next && g_next->Ready()) TakeNext(Tr::kFadeIn, 2.5, "first");
    return;
  }

  g_on += dt;
  if (g_tr == Tr::kDuet) {   // both on until the music ends it (a drop at once; a phrase after the shortest stay)
    g_tr_t += dt;
    if (g_duet_out < 0) {
      const bool held = g_tr_t >= kDuetIn + kDuetMin;
      const char* why = m == Moment::kDrop ? "drop" : held && m == Moment::kPhrase ? "phrase"
                        : g_tr_t >= kDuetIn + kDuetMax ? "longest" : nullptr;
      if (why) {
        g_duet_out = g_tr_t;
        g_duet_out_len = m == Moment::kDrop ? 0.4 : 2.5;
        std::fprintf(stderr, "show: %.1f s: the duet ends (%s, %.1f s)\n", g_time, why, g_duet_out_len);
      }
    } else if (g_tr_t >= g_duet_out + g_duet_out_len) {
      g_tr = Tr::kNone;
      DropOld();
    }
    g_on = std::min(g_on, 0.0);   // (its time on air starts when it is alone)
    return;
  }
  if (g_tr != Tr::kNone) {
    g_tr_t += dt;
    if (g_tr_t >= g_tr_len) {
      g_tr = Tr::kNone;
      DropOld();
    }
    return;
  }
  // the next one starts warming up in time (3 s spare)
  if (!g_next && g_next_pick >= 0 && g_on >= g_opt.seconds - g_pool[g_next_pick].warmup - 3)
    g_next = Launch(g_pool[g_next_pick]);
  if (g_hold) return;   // the viewer keeps this one (the next one warms up and waits)
  if (g_move_on) {      // ... and has let it go: the next one at the next beat (or in 1.5 s), a quick change
    if (!g_next && g_next_pick >= 0) g_next = Launch(g_pool[g_next_pick]);
    if (!g_next || !g_next->Ready()) return;
    g_move_wait += dt;
    if (m == Moment::kDrop) {
      TakeNext(Tr::kBurst, 2.0, "the viewer moved on, a drop");
    } else if (m != Moment::kNone || g_move_wait > 1.5) {
      switch (g_rng() % 4) {
        case 0: TakeNext(Tr::kCut, 0, "the viewer moved on"); break;
        case 1: TakeNext(Tr::kBurst, 1.5, "the viewer moved on"); break;
        case 2: TakeNext(Tr::kCrossfade, 2.0, "the viewer moved on"); break;
        default: TakeNext(Tr::kWipe, 1.2, "the viewer moved on"); break;
      }
    }
    return;
  }
  if (g_on < g_opt.seconds || !g_next || !g_next->Ready()) return;

  // time's up: wait for a clear moment
  g_wait += dt;
  // The music picks the way: a drop bursts or irises in, a breakdown is a duet (the drop that ends it finishes the
  // change), a phrase any of the quick ones; nothing clear for a while: a crossfade.
  auto take = [&](Tr tr, double len, const char* why) {
    if (g_forced != Tr::kNone && g_forced != tr)
      tr = g_forced, len = tr == Tr::kCut ? 0 : tr == Tr::kDuet ? 0 : tr == Tr::kWipe ? 2.0 : 3.0;
    TakeNext(tr, len, why);
  };
  if (m == Moment::kDrop) {
    if (g_rng() % 2) {
      take(Tr::kBurst, 2.0, "drop");
    } else {
      g_wipe_once = int(Wipe::kIris);   // (a fast iris: the new one blasts out of the middle)
      take(Tr::kWipe, 0.8, "drop");
    }
  } else if (m == Moment::kBreakdown) {
    take(Tr::kDuet, 0, "breakdown");
  } else if (m == Moment::kPhrase) {
    switch (g_rng() % 6) {
      case 0: take(Tr::kCut, 0, "phrase"); break;
      case 1: take(Tr::kBurst, 1.5, "phrase"); break;
      case 2: take(Tr::kCrossfade, 3.0, "phrase"); break;
      case 3: take(Tr::kLighten, 4.0, "phrase"); break;
      default: take(Tr::kWipe, 1.2 + 0.4 * (g_rng() % 4), "phrase"); break;
    }
  } else if (g_wait > 16 && m == Moment::kBeat) {
    take(g_rng() % 2 ? Tr::kCrossfade : Tr::kWipe, 3.0, "a beat, after waiting");
  } else if (g_wait > 24 || (f.silent && g_wait > 4)) {
    take(Tr::kCrossfade, 5.0, f.silent ? "silence" : "waited long enough");
  }
}

namespace {

// The mix of the synths (on air, going out) as the transition has it, into the current target (w x h).
void DrawMix(SDL_Renderer* ren, int w, int h) {
  const float k = g_tr_len > 0 ? float(g_tr_t / g_tr_len) : 1.f;
  const float aspect = float(w) / float(std::max(h, 1));
  Live* old = g_old.get();
  Live* air = g_air.get();
  switch (g_tr) {
    case Tr::kFadeIn: DrawLayer(ren, air, w, h, Smooth(k), AddBlend()); break;
    case Tr::kCrossfade:
      DrawLayer(ren, old, w, h, 1 - Smooth(k), AddBlend());
      DrawLayer(ren, air, w, h, Smooth(k), AddBlend());
      break;
    case Tr::kBurst:   // the new one at full at once, added; the old fades under it
      DrawLayer(ren, old, w, h, 1 - Smooth(k), AddBlend());
      DrawLayer(ren, air, w, h, std::min(1.f, float(g_tr_t / 0.12)), AddBlend());
      break;
    case Tr::kWipe: {   // each point: the old one until the edge passes, then the new
      const Wipe shape = g_wipe;
      DrawLayer(ren, old, w, h, 1, AddBlend(), [&](float u, float v) { return 1 - WipeWeight(shape, u, v, k, aspect); });
      DrawLayer(ren, air, w, h, 1, AddBlend(), [&](float u, float v) { return WipeWeight(shape, u, v, k, aspect); });
      break;
    }
    case Tr::kLighten:   // the new one's bright parts rise through the old, then the old goes
      DrawLayer(ren, old, w, h, 1 - Smooth((k - 0.55f) / 0.45f), AddBlend());
      DrawLayer(ren, air, w, h, Smooth(k / 0.6f), MaxBlend());
      break;
    case Tr::kDuet: {   // in, both on (added at 0.7 each, or the brighter of the two), then the old goes
      const float in = Smooth(float(g_tr_t / kDuetIn));
      const float out = g_duet_out < 0 ? 0.f : Smooth(float((g_tr_t - g_duet_out) / g_duet_out_len));
      if (g_duet_add) {
        DrawLayer(ren, old, w, h, (1 - 0.3f * in) * (1 - out), AddBlend());
        DrawLayer(ren, air, w, h, 0.7f * in + 0.3f * out, AddBlend());
      } else {
        DrawLayer(ren, old, w, h, 1 - out, AddBlend());
        DrawLayer(ren, air, w, h, std::max(in, out), MaxBlend());
      }
      break;
    }
    default: DrawLayer(ren, air, w, h, 1, AddBlend()); break;
  }
}

// A w x h render target (made again when the size changes; null if the renderer can't).
SDL_Texture* Target(SDL_Renderer* ren, SDL_Texture*& t, int w, int h) {
  float tw = 0, th = 0;
  if (t && SDL_GetTextureSize(t, &tw, &th) && int(tw) == w && int(th) == h) return t;
  if (t) SDL_DestroyTexture(t);
  t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
  if (t) SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
  else std::fprintf(stderr, "show: no render target (%s): the viewer's effects are off\n", SDL_GetError());
  return t;
}

// The mix (src) onto the screen with the viewer's effects, all added onto black:
//   size: zoomed about the middle; smaller than the screen = mirrored tiles round it (a kaleidoscope);
//   jitter: the beat's kick moves it, and red / green / blue part a little;
//   glow up: brighter, and wider copies of it as a halo;
//   pulse: the light pulse's flash and a punch in.
void Compose(SDL_Renderer* ren, SDL_Texture* src, int w, int h, const Fx& e) {
  const float pulse = std::max(0.f, e.pulse) * g_env, jit = std::max(0.f, e.jitter), glow = std::max(0.f, e.glow);
  const float z = std::pow(2.f, e.size) * (1 + 0.06f * pulse);
  const float u = float(h) / 720.f;
  const float wob = float(g_time);
  const float ox = jit * (g_shake_x * g_shake_env * w * 0.03f + std::sin(wob * 11.3f) * 2 * u);
  const float oy = jit * (g_shake_y * g_shake_env * w * 0.03f + std::cos(wob * 9.7f) * 2 * u);
  SDL_SetTextureBlendMode(src, AddBlend());
  auto copy = [&](float scale, float r, float g, float b, float dx, float dy) {
    if (r <= 0.003f && g <= 0.003f && b <= 0.003f) return;
    SDL_SetTextureColorModFloat(src, std::min(r, 1.f), std::min(g, 1.f), std::min(b, 1.f));
    const float tw = w * z * scale, th = h * z * scale;
    const float cx = w / 2.f + ox + dx, cy = h / 2.f + oy + dy;
    // tiles round it, mirrored, wherever the screen would show black (smaller than the screen, or moved)
    const int nx = int(std::ceil(((w / 2.f + std::fabs(cx - w / 2.f)) / tw) - 0.5f));
    const int ny = int(std::ceil(((h / 2.f + std::fabs(cy - h / 2.f)) / th) - 0.5f));
    for (int iy = -ny; iy <= ny; ++iy)
      for (int ix = -nx; ix <= nx; ++ix) {
        const SDL_FRect r2{cx - tw / 2 + ix * tw, cy - th / 2 + iy * th, tw, th};
        if (r2.x > w || r2.y > h || r2.x + r2.w < 0 || r2.y + r2.h < 0) continue;
        const int flip = (ix & 1 ? SDL_FLIP_HORIZONTAL : 0) | (iy & 1 ? SDL_FLIP_VERTICAL : 0);
        SDL_RenderTextureRotated(ren, src, nullptr, &r2, 0, nullptr, SDL_FlipMode(flip));
      }
  };
  if (jit > 0.01f) {   // the colours part with the kick
    const float split = (1.5f + 9 * g_shake_env) * jit * u;
    copy(1, 1, 0, 0, -split, 0);
    copy(1, 0, 1, 0, 0, split * 0.5f);
    copy(1, 0, 0, 1, split, 0);
  } else {
    copy(1, 1, 1, 1, 0, 0);
  }
  if (glow > 0.01f) {   // brighter, and a halo of wider copies
    copy(1, 0.35f * glow, 0.35f * glow, 0.35f * glow, 0, 0);
    copy(1.04f, 0.45f * glow, 0.45f * glow, 0.45f * glow, 0, 0);
    copy(1.12f, 0.3f * glow, 0.3f * glow, 0.3f * glow, 0, 0);
    copy(1.25f, 0.18f * glow, 0.18f * glow, 0.18f * glow, 0, 0);
  }
  if (pulse > 0.01f) {   // the flash
    copy(1, 0.8f * pulse, 0.8f * pulse, 0.8f * pulse, 0, 0);
    copy(1.08f, 0.4f * pulse, 0.4f * pulse, 0.4f * pulse, 0, 0);
  }
  SDL_SetTextureColorModFloat(src, 1, 1, 1);
}

#ifdef __APPLE__
// Lightsynth Camera (mac_camera.h): while a video call shows it, the mix (without the viewer's effects, captions or
// notes) at 1280 x 720, 30 a second, read back and handed over. Called with the screen as the target.
SDL_Texture* g_cam = nullptr;
uint64_t g_cam_next_ns = 0;
void CameraFrame(SDL_Renderer* ren) {
  const uint64_t now = SDL_GetTicksNS();
  if (now < g_cam_next_ns || !Target(ren, g_cam, 1280, 720)) return;
  g_cam_next_ns = std::max(g_cam_next_ns + 33333333ull, now);
  if (g_cam_next_ns > now + 33333333ull) g_cam_next_ns = now + 33333333ull;
  SDL_SetRenderTarget(ren, g_cam);
  SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
  SDL_RenderClear(ren);
  if (g_air) DrawMix(ren, 1280, 720);
  SDL_Surface* s = SDL_RenderReadPixels(ren, nullptr);
  SDL_SetRenderTarget(ren, nullptr);
  if (!s) return;
  if (s->format != SDL_PIXELFORMAT_ARGB8888) {
    SDL_Surface* c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888);
    SDL_DestroySurface(s);
    if (!(s = c)) return;
  }
  mac_camera::Background(s->pixels, s->w, s->h, s->pitch);
  SDL_DestroySurface(s);
}
#endif

}  // namespace

void Draw(SDL_Renderer* ren) {
  int w = 0, h = 0;
  SDL_GetRenderOutputSize(ren, &w, &h);
  SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
  SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
  SDL_RenderClear(ren);
  if (!g_running) return;
  if (!g_air) {   // warming up
    const std::string what = g_next ? "WARMING UP " + g_next->s->title + "..." : std::string("LIGHTSHOW");
    lsview::DrawStarting(ren, g_opt.view_entry, what);
    return;
  }
  const Fx e = Effects();
  const float trail = std::max(0.f, -e.glow);
  const bool fx = std::fabs(e.size) > 0.005f || e.glow > 0.005f || trail > 0.01f ||
                  (e.pulse > 0.01f && g_env > 0.01f) || e.jitter > 0.01f;
  if (!fx || !Target(ren, g_mix, w, h)) {
    DrawMix(ren, w, h);   // (nothing touched: straight onto the screen, as before)
    g_trail_fresh = true;
  } else {
    SDL_SetRenderTarget(ren, g_mix);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    DrawMix(ren, w, h);
    SDL_Texture* src = g_mix;
    // echo trails (glow down): the last trail faded, a touch bigger and turned, under the brighter of it and the mix
    if (trail > 0.01f && Target(ren, g_trail[0], w, h) && Target(ren, g_trail[1], w, h)) {
      SDL_Texture* prev = g_trail[g_trail_i];
      SDL_Texture* next = g_trail[g_trail_i ^ 1];
      SDL_SetRenderTarget(ren, next);
      SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
      SDL_RenderClear(ren);
      if (!g_trail_fresh) {
        // (0.95 at full: 40% longer than the first 0.93; more growth: a smeared blur, not echoes)
        const float d = 0.78f + 0.17f * trail, grow = 1 + 0.004f * trail;
        const SDL_FRect r{w * (1 - grow) / 2, h * (1 - grow) / 2, w * grow, h * grow};
        SDL_SetTextureBlendMode(prev, AddBlend());
        SDL_SetTextureColorModFloat(prev, d, d, d);
        SDL_RenderTextureRotated(ren, prev, nullptr, &r, 0.12 * trail, nullptr, SDL_FLIP_NONE);
        SDL_SetTextureColorModFloat(prev, 1, 1, 1);
      }
      SDL_SetTextureBlendMode(g_mix, MaxBlend());
      SDL_SetTextureColorModFloat(g_mix, 1, 1, 1);
      SDL_RenderTexture(ren, g_mix, nullptr, nullptr);
      g_trail_i ^= 1;
      g_trail_fresh = false;
      src = next;
    } else {
      g_trail_fresh = true;
    }
    SDL_SetRenderTarget(ren, nullptr);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    Compose(ren, src, w, h, e);
  }
#ifdef __APPLE__
  if (mac_camera::Watched()) CameraFrame(ren);
#endif
  if (g_opt.captions && g_caption_t >= 0) {   // from 1 s to 7 s after it came on
    const float t = float(g_caption_t);
    const float a = std::clamp((t - 1.f) / 0.6f, 0.f, 1.f) * std::clamp((7.f - t) / 0.8f, 0.f, 1.f);
    if (a > 0) lsview::DrawShowCaption(ren, g_air->s->id, g_air->s->title, g_air->s->line, a);
    if (t > 8) g_caption_t = -1;
  }
  // the viewer's marks: hold, moving on, frozen
  const float beat = 0.75f + 0.25f * std::sin(float(g_time) * 4);
  int row = 0;
  if (g_hold) lsview::DrawShowMark(ren, "HOLDING - A TO MOVE ON", row++, beat);
  else if (g_move_on) lsview::DrawShowMark(ren, "MOVING ON...", row++, 0.8f);
  if (g_freeze) lsview::DrawShowMark(ren, "EFFECTS FROZEN - X TO LET GO", row++, beat);
  if (g_silent_for > 4) {
    const float a = std::min(1.f, (g_silent_for - 4) / 1.f);
#ifdef __APPLE__
    lsview::DrawShowNote(ren, "PLAY SOME MUSIC ON THE MAC - THE SHOW FOLLOWS IT", a);
#else
    lsview::DrawShowNote(ren, "PLAY SOME MUSIC ON THE PC - THE SHOW FOLLOWS IT", a);
#endif
  } else if (g_hint_t >= 0) {   // the controls, once, under the first synth's caption
    const float t = float(g_hint_t);
    const float a = std::clamp((t - 2.f) / 0.8f, 0.f, 1.f) * std::clamp((11.f - t) / 1.f, 0.f, 1.f);
    if (a > 0)
      lsview::DrawShowNote(ren, "STICKS AND TRIGGERS PLAY WITH IT   A HOLD   X FREEZE   B END THE SHOW", a);
  }
}

}  // namespace lsshow
