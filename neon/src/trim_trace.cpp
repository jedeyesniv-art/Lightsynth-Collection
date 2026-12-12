// Tracing for the trimmed Neon build (Tools\trim.py): which recompiled functions are called through a pointer.
//
// Direct calls are plain C++ calls in the generated code, so trim.py follows them itself. Calls through a pointer
// (bctrl: vtables, callbacks, the C runtime's tables) go through the dispatch table the runtime fills from
// PPCFuncMappings at IMAGE_BASE + IMAGE_SIZE (8 bytes per 4-byte guest instruction). With --neon_trace_calls=<file>,
// every filled slot gets a small trampoline that knows its guest address: the first call through it appends the
// address to the file, puts the real function back in the slot and calls it. Installed at the C runtime's entry
// point, before anything guest-side runs.

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/image_info.h>
#include <rex/logging.h>
#include <rex/logging/api.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

#ifdef _WIN32
#include <windows.h>
#elif defined(NEON_TRIMMED)
#error "the trimmed build's safety net patches x86 trampolines: Windows only (build the whole dashboard on macOS)"
#endif

REXCVAR_DEFINE_STRING(neon_trace_calls, "", "Neon",
                      "Tests (trimming): append every function first called through a pointer to this file");

REXCVAR_DECLARE(int32_t, neon_exit_after);

extern const rex::PPCImageInfo PPCImageConfig;

namespace {

struct Traced {
  PPCFunc* original;
  PPCFunc** slot;
};

std::mutex g_mutex;
std::unordered_map<uint32_t, Traced> g_traced;
FILE* g_file = nullptr;

// Reached from a trampoline: r8 = the guest address (a third argument the PPCFunc never had).
extern "C" void NeonTraceHit(PPCContext& ctx, uint8_t* base, uint32_t address) {
  PPCFunc* original = nullptr;
  {
    std::lock_guard lock(g_mutex);
    auto it = g_traced.find(address);
    if (it != g_traced.end()) {
      original = it->second.original;
      *it->second.slot = original;
      std::fprintf(g_file, "%08X\n", address);
      std::fflush(g_file);
      g_traced.erase(it);
    }
  }
  if (!original)  // another thread was first: the slot holds the original now
    original = *reinterpret_cast<PPCFunc**>(base + PPCImageConfig.image_base + PPCImageConfig.image_size +
                                            uint64_t(address - PPCImageConfig.code_base) * 2);
  original(ctx, base);
}

}  // namespace

// A line "# <text>" in the trace (native_driver.cpp marks where Neon's own main starts: Tools\reach.py reads only
// what follows it).
void NeonTraceMark(const char* text) {
  std::lock_guard lock(g_mutex);
  if (g_file) std::fprintf(g_file, "# %s\n", text), std::fflush(g_file);
}

namespace {

void Install(uint8_t* base) {
#ifndef _WIN32
  (void)base;
  REXLOG_WARN("trace: --neon_trace_calls writes x86 trampolines: Windows only");
  return;
#else
  const std::string path = REXCVAR_GET(neon_trace_calls);
  g_file = std::fopen(path.c_str(), "a");
  if (!g_file) {
    REXLOG_ERROR("trace: can't open {}", path);
    return;
  }
  size_t count = 0;
  for (const PPCFuncMapping* m = PPCImageConfig.func_mappings; m->guest; ++m) ++count;
  constexpr size_t kStub = 32;
  auto* code = static_cast<uint8_t*>(VirtualAlloc(nullptr, count * kStub, MEM_COMMIT | MEM_RESERVE,
                                                  PAGE_EXECUTE_READWRITE));
  if (!code) {
    REXLOG_ERROR("trace: no memory for {} trampolines", count);
    return;
  }
  uint8_t* table = base + PPCImageConfig.image_base + PPCImageConfig.image_size;
  size_t installed = 0;
  std::lock_guard lock(g_mutex);
  for (const PPCFuncMapping* m = PPCImageConfig.func_mappings; m->guest; ++m) {
    const uint32_t address = uint32_t(m->guest);
    auto** slot = reinterpret_cast<PPCFunc**>(table + uint64_t(address - PPCImageConfig.code_base) * 2);
    if (!*slot || g_traced.count(address)) continue;
    uint8_t* stub = code + installed * kStub;
    const uint64_t hit = reinterpret_cast<uint64_t>(&NeonTraceHit);
    stub[0] = 0x41; stub[1] = 0xB8; std::memcpy(stub + 2, &address, 4);  // mov r8d, address
    stub[6] = 0x48; stub[7] = 0xB8; std::memcpy(stub + 8, &hit, 8);      // mov rax, NeonTraceHit
    stub[16] = 0xFF; stub[17] = 0xE0;                                     // jmp rax
    g_traced[address] = {*slot, slot};
    *slot = reinterpret_cast<PPCFunc*>(stub);
    ++installed;
  }
  FlushInstructionCache(GetCurrentProcess(), code, count * kStub);
  REXLOG_INFO("trace: {} of {} functions traced through their dispatch slots, to {}", installed, count, path);
#endif
}

#ifdef NEON_TRIMMED
// The trimmed build's safety net: a call through a pointer to a function Tools\trim.py left out stops Neon with
// its address (in the log and a message box) instead of failing somewhere obscure. Its slot is empty in this
// build; it gets a trampoline like the tracer's (r8 = the address).
extern "C" const uint32_t kNeonDropped[];

extern "C" void NeonDroppedHit(PPCContext& ctx, uint8_t*, uint32_t address) {
  REXLOG_ERROR("trimmed build: Neon called 0x{:08X}, a dashboard function this build left out (from 0x{:08X}); "
               "add it to Tools\\trim.py's traces", address, uint32_t(ctx.lr));
  rex::FlushLogging();
  char text[256];
  std::snprintf(text, sizeof(text),
                "Neon reached a part of the dashboard this build leaves out (0x%08X).\n\nPlease report it with the "
                "log file.", address);
  if (REXCVAR_GET(neon_exit_after) <= 0)  // (tests: no box to wait on)
    MessageBoxA(nullptr, text, "Neon", MB_OK | MB_ICONERROR);
  TerminateProcess(GetCurrentProcess(), 3);
}

void InstallDropped(uint8_t* base) {
  size_t count = 0;
  while (kNeonDropped[count]) ++count;
  constexpr size_t kStub = 32;
  auto* code = static_cast<uint8_t*>(VirtualAlloc(nullptr, count * kStub, MEM_COMMIT | MEM_RESERVE,
                                                  PAGE_EXECUTE_READWRITE));
  if (!code) return;
  uint8_t* table = base + PPCImageConfig.image_base + PPCImageConfig.image_size;
  const uint64_t hit = reinterpret_cast<uint64_t>(&NeonDroppedHit);
  for (size_t i = 0; i < count; ++i) {
    const uint32_t address = kNeonDropped[i];
    auto** slot = reinterpret_cast<PPCFunc**>(table + uint64_t(address - PPCImageConfig.code_base) * 2);
    if (*slot) continue;  // filled after all (it shouldn't be)
    uint8_t* stub = code + i * kStub;
    stub[0] = 0x41; stub[1] = 0xB8; std::memcpy(stub + 2, &address, 4);  // mov r8d, address
    stub[6] = 0x48; stub[7] = 0xB8; std::memcpy(stub + 8, &hit, 8);      // mov rax, NeonDroppedHit
    stub[16] = 0xFF; stub[17] = 0xE0;                                     // jmp rax
    *slot = reinterpret_cast<PPCFunc*>(stub);
  }
  FlushInstructionCache(GetCurrentProcess(), code, count * kStub);
  REXLOG_INFO("trimmed build: {} dashboard functions left out, their slots stop with a message", count);
}
#endif

}  // namespace

// The C runtime's entry point (the XEX entry): the first guest code to run.
REX_EXTERN(__imp__xstart);
REX_HOOK_RAW(xstart) {
#ifdef NEON_TRIMMED
  InstallDropped(base);
#endif
  if (!REXCVAR_GET(neon_trace_calls).empty()) Install(base);
  __imp__xstart(ctx, base);
}
