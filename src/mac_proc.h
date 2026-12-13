// mac_proc.h - the launcher's process handling on macOS (the macOS port): the few Win32 calls ls_launcher.cpp makes
// on its child programs, done with posix_spawn / waitpid, under the same names so the Windows code stays as it is.
// A "HANDLE" here is a child's pid. Foreground handling is SDL's (SDL_RaiseWindow); GetForegroundWindow says whether
// our own window has the input focus.
#pragma once
#ifndef _WIN32

#include <SDL3/SDL.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using HANDLE = void*;
using HWND = void*;
using DWORD = unsigned long;
using BOOL = int;
constexpr DWORD WAIT_OBJECT_0 = 0;
constexpr DWORD WAIT_TIMEOUT = 258;
constexpr int NORMAL_PRIORITY_CLASS = 0, ABOVE_NORMAL_PRIORITY_CLASS = 0;

extern char** environ;

namespace macproc {

inline SDL_Window* g_me = nullptr;             // the launcher's window (GetForegroundWindow)
inline std::map<pid_t, DWORD> g_exit_codes;    // children reaped by WaitForSingleObject

inline pid_t Pid(HANDLE h) { return pid_t(reinterpret_cast<intptr_t>(h)); }
inline HANDLE Handle(pid_t p) { return reinterpret_cast<HANDLE>(intptr_t(p)); }

// A Windows-style command line ("--a --b=\"c d\"") as argv words: spaces split, double quotes group (and go).
inline std::vector<std::string> SplitArgs(const std::string& s) {
  std::vector<std::string> out;
  std::string cur;
  bool quoted = false, any = false;
  for (char c : s) {
    if (c == '"') { quoted = !quoted; any = true; }
    else if (c == ' ' && !quoted) {
      if (any || !cur.empty()) out.push_back(cur);
      cur.clear();
      any = false;
    } else cur += c;
  }
  if (any || !cur.empty()) out.push_back(cur);
  return out;
}

// Starts exe with args in dir (its own folder); stdout / stderr to out_file when given. Returns the pid or 0.
inline pid_t Spawn(const std::filesystem::path& exe, const std::vector<std::string>& args,
                   const std::filesystem::path& dir, const std::filesystem::path& out_file = {}) {
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addchdir_np(&fa, dir.c_str());
  if (!out_file.empty()) {
    posix_spawn_file_actions_addopen(&fa, 1, out_file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
  }
  std::vector<std::string> words{exe.string()};
  words.insert(words.end(), args.begin(), args.end());
  std::vector<char*> argv;
  for (auto& w : words) argv.push_back(w.data());
  argv.push_back(nullptr);
  pid_t pid = 0;
  const int err = posix_spawn(&pid, exe.c_str(), &fa, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&fa);
  return err == 0 ? pid : 0;
}

}  // namespace macproc

// ---- the Win32 names the launcher uses ----
inline DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
  const pid_t pid = macproc::Pid(h);
  if (macproc::g_exit_codes.count(pid)) return WAIT_OBJECT_0;
  const uint64_t until = SDL_GetTicks() + ms;
  for (;;) {
    int status = 0;
    const pid_t r = waitpid(pid, &status, WNOHANG);
    if (r == pid || r < 0) {
      macproc::g_exit_codes[pid] = r == pid && WIFEXITED(status) ? DWORD(WEXITSTATUS(status)) : DWORD(1);
      return WAIT_OBJECT_0;
    }
    if (ms != ~DWORD(0) && SDL_GetTicks() >= until) return WAIT_TIMEOUT;
    SDL_Delay(5);
  }
}
inline BOOL GetExitCodeProcess(HANDLE h, DWORD* code) {
  auto it = macproc::g_exit_codes.find(macproc::Pid(h));
  if (it == macproc::g_exit_codes.end()) return 0;
  *code = it->second;
  return 1;
}
inline BOOL CloseHandle(HANDLE h) {
  macproc::g_exit_codes.erase(macproc::Pid(h));
  return 1;
}
inline DWORD GetProcessId(HANDLE h) { return DWORD(macproc::Pid(h)); }
inline HANDLE GetCurrentProcess() { return nullptr; }
inline DWORD GetCurrentProcessId() { return DWORD(getpid()); }
inline void Sleep(DWORD ms) { usleep(useconds_t(ms) * 1000); }
inline BOOL SetPriorityClass(HANDLE, int) { return 1; }
inline HWND GetForegroundWindow() {
  return macproc::g_me && (SDL_GetWindowFlags(macproc::g_me) & SDL_WINDOW_INPUT_FOCUS) ? HWND(macproc::g_me) : nullptr;
}
inline DWORD GetWindowThreadProcessId(HWND h, DWORD* pid) {
  if (pid) *pid = h ? DWORD(getpid()) : 0;
  return 0;
}
inline BOOL SetForegroundWindow(HWND) { return 0; }

#endif  // !_WIN32
