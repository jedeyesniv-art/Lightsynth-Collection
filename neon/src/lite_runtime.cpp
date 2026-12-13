// neon_lite (NATIVE.md, step 2): our own runtime for the recompiled code, instead of the ReXGlue SDK's
// (rexruntime.dll). Neon's code starts at our main() hook directly - the dashboard's C start-up never runs: it set
// up only the C runtime (Tools\startup_diff.py: nothing else Neon reads), and the few C runtime services Neon uses are
// hooked here (heap, per-thread data). Guest memory is one 4 GB reservation; the image comes from neon_core.xex.
//
// Guest map: 0x40000000 heap (ours, committed as it grows) | 0x6FFF0000 the processor block (r13) | 0x70000000
// Neon's stack (4 MB) | 0x92000000 the image + the dispatch table after it.

#include "lite_rt.h"

#include <rex/cvar.h>
#include <rex/hook.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#include <immintrin.h>
#include <windows.h>
#else   // the macOS port (Apple silicon)
#include <SDL3/SDL.h>
#include <mach-o/dyld.h>
#include <sys/mman.h>
#include <unistd.h>
#define _byteswap_ulong __builtin_bswap32
#define _byteswap_ushort __builtin_bswap16
#endif

extern const rex::PPCImageInfo PPCImageConfig;

REXCVAR_DEFINE_BOOL(fullscreen, false, "Neon", "Start fullscreen (else the settings menu's choice)");
REXCVAR_DEFINE_STRING(log_file, "", "Neon", "Write the log to this file (default: logs\\neon.log next to neon.exe)");
REXCVAR_DECLARE(int32_t, neon_exit_after);

namespace {

constexpr uint32_t kHeapBase = 0x40000000, kHeapEnd = 0x6F000000;
constexpr uint32_t kPcr = 0x6FFF0000, kThread = kPcr + 0x800;
constexpr uint32_t kStackBase = 0x70000000, kStackSize = 0x400000;
// The float mode the SDK's guest threads ran in (native_driver.cpp logs it: "host MXCSR"): exceptions masked,
// round to nearest; the guest code switches flush-to-zero itself (REX_SET_FLUSH_MODE).
constexpr uint32_t kMxcsr = 0x1F80;

uint8_t* g_base = nullptr;

#ifdef _WIN32
std::filesystem::path ExeDir() {
  wchar_t path[MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  return std::filesystem::path(std::wstring(path, n)).parent_path();
}

bool Commit(uint32_t address, uint32_t size) {
  return VirtualAlloc(g_base + address, size, MEM_COMMIT, PAGE_READWRITE) != nullptr;
}
#else
std::filesystem::path ExeDir() {
  char path[4096];
  uint32_t n = sizeof path;
  if (_NSGetExecutablePath(path, &n) != 0) return std::filesystem::current_path();
  return std::filesystem::weakly_canonical(path).parent_path();
}

// The 4 GB is mapped readable and writable at once (Load): macOS backs pages only when touched, zeroed.
bool Commit(uint32_t, uint32_t) { return g_base != nullptr; }
#endif

uint32_t Load32(uint32_t a) { return _byteswap_ulong(*reinterpret_cast<uint32_t*>(g_base + a)); }
void Store32(uint32_t a, uint32_t v) { *reinterpret_cast<uint32_t*>(g_base + a) = _byteswap_ulong(v); }

[[noreturn]] void Stop(const std::string& text) {
  REXLOG_ERROR("{}", text);
  rex::FlushLogging();
#ifdef _WIN32
  if (REXCVAR_GET(neon_exit_after) <= 0) {
    const std::wstring w = std::filesystem::path(std::u8string(text.begin(), text.end())).wstring();
    MessageBoxW(nullptr, w.c_str(), L"Neon", MB_OK | MB_ICONERROR);
  }
  TerminateProcess(GetCurrentProcess(), 3);
#else
  if (REXCVAR_GET(neon_exit_after) <= 0) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Neon", text.c_str(), nullptr);
  _exit(3);
#endif
  for (;;) {}
}

// ---- the log ----

std::mutex g_log_mutex;
FILE* g_log = nullptr;

FILE* LogFile() {
  if (g_log) return g_log;
  std::filesystem::path path = REXCVAR_GET(log_file);
  if (path.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(ExeDir() / "logs", ec);
    path = ExeDir() / "logs" / "neon.log";
    std::filesystem::rename(path, ExeDir() / "logs" / "neon.previous.log", ec);   // (the run before, kept)
  }
#ifdef _WIN32
  g_log = _wfopen(path.wstring().c_str(), L"w");
#else
  g_log = std::fopen(path.c_str(), "w");
#endif
  return g_log;
}

// ---- options ----

struct Option {
  bool* b = nullptr;
  int32_t* i = nullptr;
  std::string* s = nullptr;
  const char* help = nullptr;
};
std::map<std::string, Option, std::less<>>& Options() {
  static std::map<std::string, Option, std::less<>> options;
  return options;
}

// ---- the heap (the C runtime's HeapAlloc / HeapFree, hooked): first fit, lowest address, coalesced ----

std::mutex g_heap_mutex;
std::map<uint32_t, uint32_t> g_free;            // address -> size
std::unordered_map<uint32_t, uint32_t> g_used;  // address -> size
uint32_t g_top = kHeapBase, g_committed = kHeapBase, g_peak = 0;

uint32_t HeapAllocate(uint32_t size) {
  size = std::max<uint32_t>(16, (size + 15) & ~15u);
  std::lock_guard lock(g_heap_mutex);
  uint32_t p = 0;
  for (auto it = g_free.begin(); it != g_free.end(); ++it)
    if (it->second >= size) {
      p = it->first;
      const uint32_t rest = it->second - size;
      g_free.erase(it);
      if (rest) g_free[p + size] = rest;
      break;
    }
  if (!p) {
    if (size > kHeapEnd - g_top) return 0;
    p = g_top;
    g_top += size;
    if (g_top > g_committed) {
      const uint32_t want = (g_top - g_committed + 0x3FFFFF) & ~0x3FFFFFu;   // (4 MB steps)
      if (!Commit(g_committed, want)) return 0;
      g_committed += want;
    }
    g_peak = std::max(g_peak, g_top - kHeapBase);
  }
  g_used[p] = size;
  std::memset(g_base + p, 0, size);
  return p;
}

void HeapRelease(uint32_t p) {
  std::lock_guard lock(g_heap_mutex);
  auto u = g_used.find(p);
  if (u == g_used.end()) {
    if (p) REXLOG_WARN("heap: free of {:08X}, not a block", p);
    return;
  }
  uint32_t size = u->second;
  g_used.erase(u);
  auto next = g_free.find(p + size);
  if (next != g_free.end()) size += next->second, g_free.erase(next);
  auto after = g_free.lower_bound(p);
  if (after != g_free.begin()) {
    auto prev = std::prev(after);
    if (prev->first + prev->second == p) {
      p = prev->first, size += prev->second;
      g_free.erase(prev);
    }
  }
  if (p + size == g_top) g_top = p;   // (back to the untouched space)
  else g_free[p] = size;
}

}  // namespace

// ---- logging / options, as rex:: (src\lite\rex\*.h) ----

namespace neon_lite {

void Log(Level level, std::string_view text) {
  static const char* names[] = {"debug", "info", "warning", "error"};
  std::lock_guard lock(g_log_mutex);
  FILE* f = LogFile();
  if (!f) return;
#ifdef _WIN32
  SYSTEMTIME t;
  GetLocalTime(&t);
  std::fprintf(f, "[%04d-%02d-%02d %02d:%02d:%02d.%03d] [%s] [core] [t%lu] %.*s\n", t.wYear, t.wMonth, t.wDay,
               t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, names[int(level)], GetCurrentThreadId(),
               int(text.size()), text.data());
#else
  const auto now = std::chrono::system_clock::now();
  const std::time_t secs = std::chrono::system_clock::to_time_t(now);
  std::tm t{};
  localtime_r(&secs, &t);
  const int ms = int(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
  std::fprintf(f, "[%04d-%02d-%02d %02d:%02d:%02d.%03d] [%s] [core] [t%lu] %.*s\n", t.tm_year + 1900, t.tm_mon + 1,
               t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec, ms, names[int(level)], (unsigned long)SDL_GetCurrentThreadID(),
               int(text.size()), text.data());
#endif
  std::fflush(f);   // (every line: the Lightshow ends Neon by terminating it; Neon logs little)
}

}  // namespace neon_lite

namespace rex {
void FlushLogging() {
  std::lock_guard lock(g_log_mutex);
  if (g_log) std::fflush(g_log);
}
}  // namespace rex

namespace rex::cvar {

bool Register(const char* name, bool& (*storage)(), const char* help) {
  Options()[name] = {.b = &storage(), .help = help};
  return true;
}
bool Register(const char* name, int32_t& (*storage)(), const char* help) {
  Options()[name] = {.i = &storage(), .help = help};
  return true;
}
bool Register(const char* name, std::string& (*storage)(), const char* help) {
  Options()[name] = {.s = &storage(), .help = help};
  return true;
}

void Init(int argc, char** argv) {
  std::vector<std::string> unknown;
  for (int k = 1; k < argc; ++k) {
    std::string_view a = argv[k];
    if (!a.starts_with("--")) continue;
    a.remove_prefix(2);
    const size_t eq = a.find('=');
    const std::string_view name = a.substr(0, eq);
    const std::string value = eq == std::string_view::npos ? "true" : std::string(a.substr(eq + 1));
    auto it = Options().find(name);
    if (it == Options().end()) {
      unknown.emplace_back(name);
      continue;
    }
    Option& o = it->second;
    if (o.b) *o.b = value == "1" || value == "true";
    else if (o.i) *o.i = std::atoi(value.c_str());
    else if (o.s) *o.s = value;
  }
  for (const auto& u : unknown) REXLOG_WARN("unknown option --{} (ignored)", u);
}

std::string Text(std::string_view name) {
  auto it = Options().find(name);
  if (it == Options().end()) return {};
  const Option& o = it->second;
  return o.b ? (*o.b ? "true" : "false") : o.i ? std::to_string(*o.i) : o.s ? *o.s : std::string();
}

}  // namespace rex::cvar

// ---- what generated\lite\neon_pch.h calls ----

namespace neon_lite {

PPCFunc* ResolveIndirect(uint32_t address) {
  Stop(fmt::format("Neon called 0x{:08X} through a pointer: no such function in this build (neon_lite: add the "
                   "address to a trace in Tools\\reach\\ and run Tools\\lite.py)", address));
}

uint64_t TimeBase() {
#ifndef _WIN32
  using clock = std::chrono::steady_clock;
  static const clock::time_point t0 = clock::now();
  return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count() / 20);   // 50 MHz
#else
  static const double scale = [] {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return 50000000.0 / double(f.QuadPart);
  }();
  LARGE_INTEGER c;
  QueryPerformanceCounter(&c);
  return uint64_t(double(c.QuadPart) * scale);
#endif
}

std::recursive_mutex& GlobalMutex() {
  static std::recursive_mutex m;
  return m;
}

void MmioStore(uint32_t address, uint32_t value) {
  Stop(fmt::format("Neon wrote {:08X} to the GPU's register {:08X} (not expected)", value, address));
}
void MmioLoad(uint32_t address, uint32_t* value) {
  *value = 0;
  Stop(fmt::format("Neon read the GPU's register {:08X} (not expected)", address));
}

uint8_t* Base() { return g_base; }

std::string Load(const std::string& xex_path) {
  const rex::PPCImageInfo& image = PPCImageConfig;
#ifdef _WIN32
  g_base = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x100000000ull, MEM_RESERVE, PAGE_READWRITE));
#else
  void* m = mmap(nullptr, 0x100000000ull, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
  g_base = m == MAP_FAILED ? nullptr : static_cast<uint8_t*>(m);
#endif
  if (!g_base) return "no address space for the guest's 4 GB";

  // neon_core.xex (or dash.xex): the image is stored as {data, zeros} runs ("basic compression", uncompressed)
  std::ifstream in(std::filesystem::path(std::u8string(xex_path.begin(), xex_path.end())), std::ios::binary);
  std::vector<uint8_t> xex((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  auto be32 = [&](size_t o) { return o + 4 <= xex.size() ? _byteswap_ulong(*reinterpret_cast<const uint32_t*>(&xex[o])) : 0u; };
  auto be16 = [&](size_t o) { return o + 2 <= xex.size() ? _byteswap_ushort(*reinterpret_cast<const uint16_t*>(&xex[o])) : 0; };
  if (xex.size() < 0x18 || std::memcmp(xex.data(), "XEX2", 4) != 0) return "not an XEX file";
  const uint32_t pe_offset = be32(8), header_count = be32(0x14);
  uint32_t format = 0;
  for (uint32_t i = 0; i < header_count; ++i)
    if (be32(0x18 + i * 8) == 0x3FF) format = be32(0x18 + i * 8 + 4);
  if (!format || be16(format + 4) != 0 || be16(format + 6) != 1) return "not stored as plain runs (basic, uncompressed)";
  const uint32_t runs = (be32(format) - 8) / 8;
  if (!Commit(image.image_base, image.image_size)) return "no memory for the image";
  size_t from = pe_offset;
  uint32_t to = 0;
  for (uint32_t r = 0; r < runs; ++r) {
    const uint32_t data = be32(format + 8 + r * 8), zeros = be32(format + 12 + r * 8);
    if (from + data > xex.size() || uint64_t(to) + data + zeros > image.image_size) return "the image's runs don't fit";
    std::memcpy(g_base + image.image_base + to, xex.data() + from, data);
    from += data, to += data + zeros;
  }

  // the dispatch table after the image: one host pointer per 4 bytes of code (REX_LOOKUP_FUNC)
  const uint32_t table = image.image_base + image.image_size;
  const uint32_t table_size = ((image.code_size + 0x10000) * 2 + 0xFFFF) & ~0xFFFFu;
  if (!Commit(table, table_size)) return "no memory for the dispatch table";
  size_t functions = 0;
  for (const PPCFuncMapping* m = image.func_mappings; m->guest; ++m, ++functions)
    *reinterpret_cast<PPCFunc**>(g_base + table + uint64_t(uint32_t(m->guest) - image.code_base) * 2) = m->host;

  // the processor block r13 points at (+256 = the current thread; its +332 = thread id) and Neon's stack
  if (!Commit(kPcr, 0x10000) || !Commit(kStackBase, kStackSize)) return "no memory for the stack";
  Store32(kPcr + 256, kThread);
  Store32(kThread + 332, 1);
  REXLOG_INFO("lite: image {:08X}+{:X} from {} ({} runs), {} functions in the dispatch table", image.image_base,
              image.image_size, xex_path, runs, functions);
  return {};
}

void Start(PPCFunc* entry) {
  std::thread([entry] {
    PPCContext ctx{};
    ctx.fpscr.InitHost();
#if defined(__x86_64__) || defined(_M_X64)
    ctx.fpscr.csr = kMxcsr;
    ctx.fpscr.setcsr(kMxcsr);
#endif   // (ARM: InitHost's FPCR - round to nearest, no flush-to-zero, exceptions untrapped - is the same mode)
    ctx.r1.u64 = kStackBase + kStackSize - 0x100;
    ctx.r13.u64 = kPcr;
#ifdef _WIN32
    REXLOG_INFO("lite: Neon's thread, host MXCSR {:08X}", _mm_getcsr());
#else
    REXLOG_INFO("lite: Neon's thread, host FPCR {:08X}", ctx.fpscr.getcsr());
#endif
    entry(ctx, g_base);
  }).detach();
}

}  // namespace neon_lite

// ---- the C runtime's services, hooked ----

// GetProcessHeap's handle (the C runtime's malloc checks it is set).
REX_HOOK_RAW(sub_920AC290) { ctx.r3.u64 = kHeapBase; }
// RtlAllocateHeap(heap, flags, size)
REX_HOOK_RAW(sub_920AADF8) { ctx.r3.u64 = HeapAllocate(ctx.r5.u32); }
// RtlFreeHeap(heap, flags, pointer)
REX_HOOK_RAW(sub_920AB670) {
  HeapRelease(ctx.r5.u32);
  ctx.r3.u64 = 1;
}
// _getptd: the C runtime's per-thread data (errno, rand's seed, ...), made as its own code makes it - one block,
// Neon runs on one thread.
REX_HOOK_RAW(sub_920AD750) {
  static uint32_t ptd = [] {
    const uint32_t p = HeapAllocate(204);
    Store32(p + 0, 1);            // thread id (as the processor block's)
    Store32(p + 4, 0xFFFFFFFF);
    Store32(p + 20, 1);           // rand's seed
    Store32(p + 92, 0x92456908);  // the C runtime's multibyte info
    return p;
  }();
  ctx.r3.u64 = ptd;
}

// ---- the kernel / XAM functions the code can reach (generated\lite\lite_imports.txt): error paths only ----

// KeBugCheck(code): the C runtime's last resort (a failed malloc with no heap).
REX_HOOK_RAW(__imp__KeBugCheck) { Stop(fmt::format("Neon stopped: the C runtime's KeBugCheck({:X})", ctx.r3.u32)); }
// RtlRaiseException(record): an exception the code raises (the C runtime's float formatting).
REX_HOOK_RAW(__imp__RtlRaiseException) {
  Stop(fmt::format("Neon raised an exception (code {:08X})", ctx.r3.u32 ? Load32(ctx.r3.u32) : 0));
}
// RtlInitAnsiString(string, text): {length u16, maximum u16, buffer u32}.
REX_HOOK_RAW(__imp__RtlInitAnsiString) {
  const uint32_t s = ctx.r3.u32, text = ctx.r4.u32;
  const size_t n = text ? std::strlen(reinterpret_cast<const char*>(base + text)) : 0;
  const uint16_t length = uint16_t(std::min<size_t>(n, 0xFFFE));
  *reinterpret_cast<uint16_t*>(base + s) = _byteswap_ushort(length);
  *reinterpret_cast<uint16_t*>(base + s + 2) = _byteswap_ushort(uint16_t(text ? length + 1 : 0));
  Store32(s + 4, text);
}
// XamEnumerate(handle, ...): nothing to enumerate.
REX_HOOK_RAW(__imp__XamEnumerate) { ctx.r3.u64 = 0x12;   /* ERROR_NO_MORE_FILES */ }

// trim_trace.cpp's mark (no call tracing in this build)
void NeonTraceMark(const char*) {}
