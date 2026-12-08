// neon_core.xex (see neon_core.h). The cut mirrors Tools/neon_core.py exactly; the result is checked against the
// SHA-256 Tools/trim.py computed with it, so the two can't drift apart silently.

#include "neon_core.h"

#include <fmt/format.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#else   // the macOS port: CommonCrypto's SHA-256, /usr/bin/tar for zips
#include <CommonCrypto/CommonDigest.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

#ifdef NEON_TRIMMED
extern "C" const uint32_t kNeonKeep[];
extern "C" const char kNeonCoreSha256[];
#endif

namespace neon_core {
namespace {

constexpr char kDashSha256[] = "38f9d594b923d2aaee0a0b79cc2a511172c6b8ed48d6ad4f243d8d05033f3ad1";
constexpr uint32_t kImageBase = 0x92000000;
constexpr uint32_t kCodeStart = 0x920A3000, kCodeEnd = 0x920A3000 + 0x3B2C4C;
constexpr size_t kMerge = 64;

uint32_t Be32(const std::vector<uint8_t>& d, size_t o) {
  return uint32_t(d[o]) << 24 | uint32_t(d[o + 1]) << 16 | uint32_t(d[o + 2]) << 8 | d[o + 3];
}
uint16_t Be16(const std::vector<uint8_t>& d, size_t o) { return uint16_t(d[o] << 8 | d[o + 1]); }
void Put32(std::vector<uint8_t>& d, size_t o, uint32_t v) {
  d[o] = uint8_t(v >> 24); d[o + 1] = uint8_t(v >> 16); d[o + 2] = uint8_t(v >> 8); d[o + 3] = uint8_t(v);
}

bool ReadFile(const std::filesystem::path& path, std::vector<uint8_t>& out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  out.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  return true;
}

bool WriteFile(const std::filesystem::path& path, const std::vector<uint8_t>& data) {
  const auto temp = std::filesystem::path(path).concat(".part");
  {
    std::ofstream file(temp, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    file.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    if (!file) return false;
  }
  std::error_code ec;
  std::filesystem::rename(temp, path, ec);
  return !ec;
}

#ifdef _WIN32
// Runs a program hidden and waits; its output goes to output_file.
DWORD RunHidden(std::wstring command, const std::filesystem::path& output_file) {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE out = CreateFileW(output_file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, nullptr);
  STARTUPINFOW si{sizeof(si)};
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = si.hStdError = out;
  PROCESS_INFORMATION pi{};
  DWORD code = DWORD(-1);
  if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
  }
  if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
  return code;
}

std::wstring Tar() {
  wchar_t dir[MAX_PATH];
  GetSystemDirectoryW(dir, MAX_PATH);
  return std::wstring(L"\"") + dir + L"\\tar.exe\"";
}

// tar -tf <zip> / tar -xf <zip> -C <dir> <member>, output to output_file; its exit code.
int RunTar(const std::filesystem::path& zip, const std::filesystem::path& into, const std::string& member,
           const std::filesystem::path& output_file) {
  if (into.empty()) return int(RunHidden(Tar() + L" -tf \"" + zip.wstring() + L"\"", output_file));
  const std::wstring m = std::filesystem::path(std::u8string(member.begin(), member.end())).wstring();
  return int(RunHidden(Tar() + L" -xf \"" + zip.wstring() + L"\" -C \"" + into.wstring() + L"\" \"" + m + L"\"",
                       output_file));
}
#else
int RunTar(const std::filesystem::path& zip, const std::filesystem::path& into, const std::string& member,
           const std::filesystem::path& output_file) {
  std::vector<std::string> args = {"/usr/bin/tar"};
  if (into.empty()) args.insert(args.end(), {"-tf", zip.string()});
  else args.insert(args.end(), {"-xf", zip.string(), "-C", into.string(), member});
  std::vector<char*> argv;
  for (auto& a : args) argv.push_back(a.data());
  argv.push_back(nullptr);
  posix_spawn_file_actions_t fa;
  posix_spawn_file_actions_init(&fa);
  posix_spawn_file_actions_addopen(&fa, 1, output_file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  posix_spawn_file_actions_adddup2(&fa, 1, 2);
  pid_t pid = 0;
  int status = -1;
  if (posix_spawn(&pid, argv[0], &fa, nullptr, argv.data(), environ) == 0) waitpid(pid, &status, 0);
  posix_spawn_file_actions_destroy(&fa);
  return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}
#endif

}  // namespace

std::string Sha256Hex(const uint8_t* data, size_t size) {
  uint8_t hash[32] = {};
#ifdef _WIN32
  if (!BCRYPT_SUCCESS(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(data), ULONG(size), hash,
                                 sizeof(hash))))
    return {};
#else
  CC_SHA256(data, CC_LONG(size), hash);
#endif
  std::string hex;
  for (uint8_t b : hash) hex += fmt::format("{:02x}", b);
  return hex;
}

const char* XexName() {
#ifdef NEON_TRIMMED
  return "neon_core.xex";
#else
  return "dash.xex";
#endif
}

std::string Help() {
  return "Neon needs dash.xex from the Xbox 360 \"Blades\" dashboard, version 2.0.1888 (SHA-256 "
         "38f9d594...3ad1). The Internet Archive has it: archive.org/details/xbox360dashboardxexformat, in "
         "\"Xbox 360 Dashboard.zip\" under Dashboards\\Blades. "
#ifdef NEON_TRIMMED
         "Drop the file (or the whole zip) on the Lightsynth Collection's launcher, or put dash.xex in the game "
         "folder next to neon.exe: Neon keeps only the part it needs (neon_core.xex).";
#else
         "Put it in the game folder next to neon.exe.";
#endif
}

std::string Check(const std::filesystem::path& path) {
  std::vector<uint8_t> data;
  if (!ReadFile(path, data)) return std::string(XexName()) + " not found.\n\n" + Help();
#ifdef NEON_TRIMMED
  const char* expected = kNeonCoreSha256;
#else
  const char* expected = kDashSha256;
#endif
  if (Sha256Hex(data.data(), data.size()) != expected)
    return "This " + std::string(XexName()) + " is a different file (another dashboard version?).\n\n" + Help();
  return {};
}

std::string Build(const std::vector<uint8_t>& dash, std::vector<uint8_t>& core) {
#ifndef NEON_TRIMMED
  (void)dash; (void)core;
  return "this build loads dash.xex itself";
#else
  if (Sha256Hex(dash.data(), dash.size()) != kDashSha256)
    return "That isn't dash.xex from the Blades dashboard 2.0.1888 (a different file or version).";
  const uint32_t pe_off = Be32(dash, 8), nhdr = Be32(dash, 0x14);
  uint32_t ff = 0, res = 0;
  for (uint32_t i = 0; i < nhdr; ++i) {
    const uint32_t key = Be32(dash, 0x18 + i * 8), value = Be32(dash, 0x18 + i * 8 + 4);
    if (key == 0x3FF) ff = value;
    if (key == 0x2FF) res = value;
  }
  if (!ff || !res || Be32(dash, ff) != 16 || Be16(dash, ff + 4) != 0 || Be16(dash, ff + 6) != 1)
    return "dash.xex: unexpected layout";
  const uint32_t data_size = Be32(dash, ff + 8), zero_size = Be32(dash, ff + 12);
  std::vector<uint8_t> image(dash.begin() + pe_off, dash.begin() + pe_off + data_size);
  image.resize(size_t(data_size) + zero_size, 0);
  auto zero = [&](uint32_t a, uint32_t e) {
    std::fill(image.begin() + (a - kImageBase), image.begin() + (e - kImageBase), uint8_t(0));
  };
  // left-out code: the gaps between the kept ranges
  uint32_t pos = kCodeStart;
  for (const uint32_t* k = kNeonKeep; k[0] || k[1]; k += 2) {
    if (k[0] > pos) zero(pos, k[0]);
    pos = std::max(pos, k[1]);
  }
  if (pos < kCodeEnd) zero(pos, kCodeEnd);
  // the other resources
  const uint32_t rsz = Be32(dash, res);
  for (uint32_t j = 0; j < (rsz - 4) / 16; ++j) {
    const size_t o = res + 4 + j * 16;
    char name[9] = {};
    std::memcpy(name, &dash[o], 8);
    if (std::strcmp(name, "neon") != 0) zero(Be32(dash, o + 8), Be32(dash, o + 8) + Be32(dash, o + 12));
  }
  // runs of {data, zeros}: zero stretches of kMerge bytes or more (or at the end) become zeros
  struct Run { size_t start, end, zero_end; };
  std::vector<Run> runs;
  const size_t n = image.size();
  size_t i = 0, start = 0;
  while (i < n) {
    if (image[i] == 0) {
      size_t j = i;
      while (j < n && image[j] == 0) ++j;
      if (j - i >= kMerge || j == n) { runs.push_back({start, i, j}); start = j; }
      i = j;
    } else {
      ++i;
    }
  }
  if (start < n) runs.push_back({start, n, n});
  // header: the old one, the file format info moved to its end, the body from the next page
  std::vector<uint8_t> ff_info(8 + runs.size() * 8);
  Put32(ff_info, 0, uint32_t(ff_info.size()));
  ff_info[4] = 0; ff_info[5] = 0; ff_info[6] = 0; ff_info[7] = 1;
  for (size_t r = 0; r < runs.size(); ++r) {
    Put32(ff_info, 8 + r * 8, uint32_t(runs[r].end - runs[r].start));
    Put32(ff_info, 12 + r * 8, uint32_t(runs[r].zero_end - runs[r].end));
  }
  const uint32_t new_ff = pe_off;
  const uint32_t new_pe = (new_ff + uint32_t(ff_info.size()) + 0xFFF) & ~0xFFFu;
  core.assign(dash.begin(), dash.begin() + pe_off);
  core.insert(core.end(), ff_info.begin(), ff_info.end());
  core.resize(new_pe, 0);
  Put32(core, 8, new_pe);
  for (uint32_t h = 0; h < nhdr; ++h)
    if (Be32(core, 0x18 + h * 8) == 0x3FF) Put32(core, 0x18 + h * 8 + 4, new_ff);
  for (const Run& r : runs) core.insert(core.end(), image.begin() + r.start, image.begin() + r.end);
  if (Sha256Hex(core.data(), core.size()) != kNeonCoreSha256)
    return "neon_core.xex came out different from what this build expects (an internal error)";
  return {};
#endif
}

std::string Install(const std::filesystem::path& source, const std::filesystem::path& game_dir) {
  std::vector<uint8_t> dash;
  std::error_code ec;
  if (!std::filesystem::is_regular_file(source, ec)) return "not found: " + source.string();
  std::vector<uint8_t> head;
  {
    std::ifstream file(source, std::ios::binary);
    char magic[4] = {};
    file.read(magic, 4);
    head.assign(magic, magic + 4);
  }
  if (head == std::vector<uint8_t>{'P', 'K', 3, 4}) {
    // a zip: list it, try every member called dash.xex (the right one passes the check)
#ifdef _WIN32
    wchar_t temp_root[MAX_PATH];
    GetTempPathW(MAX_PATH, temp_root);
    const auto temp = std::filesystem::path(temp_root) / fmt::format("neon_install_{}", GetCurrentProcessId());
#else
    const auto temp = std::filesystem::temp_directory_path(ec) / fmt::format("neon_install_{}", int(getpid()));
#endif
    std::filesystem::create_directories(temp, ec);
    const auto listing = temp / "list.txt";
    if (RunTar(source, {}, {}, listing) != 0) {
      std::filesystem::remove_all(temp, ec);
      return "couldn't read the zip";
    }
    std::ifstream list(listing);
    std::string line, found_error = "no dash.xex in the zip";
    bool done = false;
    while (!done && std::getline(list, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      std::string lower = line;
      std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(tolower(c)); });
      if (lower.size() < 8 || lower.compare(lower.size() - 8, 8, "dash.xex") != 0) continue;
      if (lower.size() > 8 && lower[lower.size() - 9] != '/') continue;  // not "$flash_dash.xex"
      if (RunTar(source, temp, line, temp / "x.txt") != 0) continue;
      if (ReadFile(temp / std::filesystem::path(std::u8string(line.begin(), line.end())), dash) &&
          Sha256Hex(dash.data(), dash.size()) == kDashSha256)
        done = true;
      else
        found_error = "the zip's dash.xex isn't the Blades 2.0.1888 one";
    }
    list.close();
    std::filesystem::remove_all(temp, ec);
    if (!done) return found_error;
  } else if (!ReadFile(source, dash)) {
    return "couldn't read " + source.string();
  }
  std::vector<uint8_t> core;
#ifdef NEON_TRIMMED
  if (std::string problem = Build(dash, core); !problem.empty()) return problem;
#else
  if (Sha256Hex(dash.data(), dash.size()) != kDashSha256)
    return "That isn't dash.xex from the Blades dashboard 2.0.1888 (a different file or version).";
  core = std::move(dash);
#endif
  std::filesystem::create_directories(game_dir, ec);
  if (!WriteFile(game_dir / XexName(), core)) return "couldn't write " + (game_dir / XexName()).string();
  return {};
}

}  // namespace neon_core
