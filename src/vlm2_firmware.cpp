// VLM-2 native: finding the PE in the user's firmware file (see vlm2_firmware.h).
//
// The PE is a VM Labs COFF (magic 0x0120, 44-byte section headers) whose section payloads are raw deflate (section
// flag 0x10000), entry 0x805A0000. In a flash dump it sits at 0x60000; in the N501 update it is inside the updater
// (NUON.CD = a "NUONROM-DISK" holding nuon.run, whose data section carries the whole flash image), so we scan for it.
#include "vlm2_firmware.h"

#include <cstring>
#include <fstream>

#include "miniz.h"

namespace vlm2 {
namespace {

struct Version {
  const char* name;
  uint32_t bank_addr;
  uint32_t bands_addr;  // the analysis' band presets (5 x 26 words)
  bool newer;           // the 2002 renderer (Firmware::newer)
};
// The bank is the same 152 effects in both N501 ones; only where the PE keeps it differs (Private\VLM2\README.txt).
// 3.1.43.89 (2002, the RCA DRC480N's flash dump): the same 152 in the same order, some retuned, 0-9 with a wave of
// their own (docs/lightsynth/LIGHTSYNTH.md THE RCA'S VLM-2).
constexpr Version kVersions[] = {
    {"3.1.43.89", 0x8062644C, 0x806614AC, true},  // RCA DRC480N, BIOS 3.1.43.89
    {"1.3.51", 0x80637EA0, 0x8066D3CC, false},  // N501 update, BIOS ROM 1.3.52
    {"1.3.45", 0x80637A1C, 0x8066CF5C, false},  // N501 BIOS v1.2 (MoparStephen's VLM2-Nuon)
};
constexpr uint32_t kEntry = 0x805A0000, kEntryRca = 0x805A93E0;
constexpr uint32_t kCompressed = 0x10000;

bool ReadFile(const std::filesystem::path& p, std::vector<uint8_t>& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  f.seekg(0, std::ios::end);
  out.resize(size_t(f.tellg()));
  f.seekg(0);
  f.read(reinterpret_cast<char*>(out.data()), std::streamsize(out.size()));
  return bool(f);
}

// A zip: the member named NUON.CD (any folder, any case), else the largest member.
bool FromZip(const std::vector<uint8_t>& zip, std::vector<uint8_t>& out) {
  mz_zip_archive z;
  memset(&z, 0, sizeof z);
  if (!mz_zip_reader_init_mem(&z, zip.data(), zip.size(), 0)) return false;
  int pick = -1;
  mz_uint64 biggest = 0;
  for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&z); ++i) {
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(&z, i, &st) || st.m_is_directory) continue;
    std::string n = st.m_filename;
    for (char& c : n) c = char(toupper(static_cast<unsigned char>(c)));
    if (n.size() >= 7 && n.compare(n.size() - 7, 7, "NUON.CD") == 0) { pick = int(i); break; }
    if (st.m_uncomp_size > biggest) { biggest = st.m_uncomp_size; pick = int(i); }
  }
  bool ok = false;
  if (pick >= 0) {
    size_t n = 0;
    if (void* p = mz_zip_reader_extract_to_heap(&z, mz_uint(pick), &n, 0)) {
      out.assign(static_cast<uint8_t*>(p), static_cast<uint8_t*>(p) + n);
      mz_free(p);
      ok = true;
    }
  }
  mz_zip_reader_end(&z);
  return ok;
}

bool Inflate(const uint8_t* src, size_t n, std::vector<uint8_t>& out) {
  out.resize(n * 4 + 65536);
  for (int tries = 0; tries < 6; ++tries) {
    size_t got = tinfl_decompress_mem_to_mem(out.data(), out.size(), src, n, 0);  // raw deflate (no zlib header)
    if (got != TINFL_DECOMPRESS_MEM_TO_MEM_FAILED) { out.resize(got); return true; }
    out.resize(out.size() * 2);
  }
  return false;
}

// The PE's COFF header: magic 0x0120, 20-80 sections, 8-byte optional header starting with the entry 0x805A0000.
bool IsPe(const std::vector<uint8_t>& d, size_t o) {
  if (o + 28 > d.size() || Be16(&d[o]) != 0x0120) return false;
  const uint16_t ns = Be16(&d[o + 2]), oh = Be16(&d[o + 16]);
  return ns >= 20 && ns <= 80 && oh == 8 && (Be32(&d[o + 20]) == kEntry || Be32(&d[o + 20]) == kEntryRca) && o + 28 + size_t(ns) * 44 <= d.size();
}

bool ParsePe(const std::vector<uint8_t>& d, size_t base, Firmware& fw) {
  const uint16_t ns = Be16(&d[base + 2]), oh = Be16(&d[base + 16]);
  size_t h = base + 20 + oh;
  for (int i = 0; i < ns; ++i, h += 44) {
    const uint8_t* s = &d[h];
    char name[9] = {};
    memcpy(name, s, 8);
    const uint32_t pa = Be32(s + 8), size = Be32(s + 16), ptr = Be32(s + 20), flags = Be32(s + 40);
    if (!ptr || !size) continue;  // bss-like
    if (base + ptr + size > d.size()) return false;
    Section sec;
    sec.name = name;
    sec.addr = pa;
    if (flags & kCompressed) {
      if (!Inflate(&d[base + ptr], size, sec.bytes)) return false;
    } else {
      sec.bytes.assign(d.begin() + std::ptrdiff_t(base + ptr), d.begin() + std::ptrdiff_t(base + ptr + size));
    }
    fw.sections.push_back(std::move(sec));
  }
  return true;
}

}  // namespace

// vlm2.dat (tools/lightsynth/vlm2_data.py): the bank and the bands alone.
bool LoadData(const std::vector<uint8_t>& d, Firmware& fw) {
  constexpr size_t kHead = 40;
  if (d.size() <= kHead || Be32(&d[8]) != 1) return false;
  const size_t bank = Be32(&d[16]), bands = Be32(&d[20]);
  std::vector<uint8_t> all;
  if (!Inflate(&d[kHead], d.size() - kHead, all) || bank < 0x100 || bands != 0x208 || all.size() != bank + bands) return false;
  fw.newer = Be32(&d[12]) & 1;
  const char* v = reinterpret_cast<const char*>(&d[24]);
  fw.version.assign(v, strnlen(v, 16));
  fw.bank.assign(all.begin(), all.begin() + std::ptrdiff_t(bank));
  fw.bands.assign(all.begin() + std::ptrdiff_t(bank), all.end());
  return true;
}

const uint8_t* Firmware::At(uint32_t addr, size_t n) const {
  for (const Section& s : sections)
    if (addr >= s.addr && uint64_t(addr) - s.addr + n <= s.bytes.size()) return &s.bytes[addr - s.addr];
  return nullptr;
}

bool LoadFirmware(const std::filesystem::path& file, Firmware& fw, std::string& err) {
  fw = Firmware{};
  std::vector<uint8_t> d;
  if (!ReadFile(file, d)) { err = "can't read the file"; return false; }
  if (d.size() > 8 && memcmp(d.data(), "VLM2DATA", 8) == 0) {
    if (LoadData(d, fw)) return true;
    fw = Firmware{};
    err = "vlm2.dat is damaged";
    return false;
  }
  if (d.size() > 4 && d[0] == 'P' && d[1] == 'K' && d[2] == 3 && d[3] == 4) {
    std::vector<uint8_t> inner;
    if (!FromZip(d, inner)) { err = "can't open the zip"; return false; }
    d.swap(inner);
  }
  size_t pe = SIZE_MAX;
  if (IsPe(d, 0x60000)) pe = 0x60000;  // a flash dump: the N501's
  else if (IsPe(d, 0x50000)) pe = 0x50000;  // the RCA's
  for (size_t o = 0; pe == SIZE_MAX && o + 28 <= d.size(); o += 2)
    if (IsPe(d, o)) pe = o;
  if (pe == SIZE_MAX) { err = "no Presentation Engine we know in it (RCA DRC480N or Samsung DVD-N501)"; return false; }
  if (!ParsePe(d, pe, fw)) { err = "the Presentation Engine in it is damaged"; return false; }

  for (const Section& s : fw.sections) {
    if (s.name != "verinfo") continue;
    const char* t = reinterpret_cast<const char*>(s.bytes.data());
    const std::string text(t, strnlen(t, s.bytes.size()));
    const size_t at = text.find("PE version ");
    if (at != std::string::npos) {
      size_t e = at + 11;
      while (e < text.size() && (isdigit(static_cast<unsigned char>(text[e])) || text[e] == '.')) ++e;
      std::string v = text.substr(at + 11, e - at - 11);
      // "1.3.51.00." (". Copyright") -> "1.3.51"
      while (!v.empty() && v.back() == '.') v.pop_back();
      if (v.size() > 3 && v.compare(v.size() - 3, 3, ".00") == 0) v.resize(v.size() - 3);
      fw.version = v;
    }
  }
  for (const Version& v : kVersions) {
    if (fw.version != v.name) continue;
    fw.bank_addr = v.bank_addr;
    fw.newer = v.newer;
    if (const uint8_t* b = fw.At(v.bands_addr, 0x208)) fw.bands.assign(b, b + 0x208);
    for (const Section& s : fw.sections)
      if (v.bank_addr >= s.addr && v.bank_addr < s.addr + s.bytes.size())
        fw.bank.assign(s.bytes.begin() + (v.bank_addr - s.addr), s.bytes.end());
  }
  if (fw.bank.size() < 0x100 || fw.bands.size() != 0x208 || Be32(&fw.bank[4]) == 0 || Be32(&fw.bank[4]) > 160) {
    err = fw.version.empty() ? "the Presentation Engine has no version"
                             : "Presentation Engine " + fw.version + ": a version VLM-2 doesn't know yet";
    fw.bank.clear();
    return false;
  }
  return true;
}

}  // namespace vlm2
