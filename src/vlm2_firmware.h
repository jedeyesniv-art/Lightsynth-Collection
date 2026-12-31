// VLM-2 native: the user's Samsung DVD-N501 firmware -> the Presentation Engine (PE) -> VLM-2's effect bank.
// Accepts the N501 update (nuon.zip / NUON.CD: BIOS ROM 1.3.52, PE 1.3.51) or a 2 MB flash dump (BIOS v1.2, PE
// 1.3.45), the RCA DRC480N's dump (PE 3.1.43.89) - or vlm2.dat, VLM-2's own data out of the RCA's (tools/lightsynth/
// vlm2_data.py): the file we ship. The firmware itself is never in git or a release.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace vlm2 {

struct Section {
  std::string name;
  uint32_t addr = 0;           // where the PE loads it
  std::vector<uint8_t> bytes;  // inflated
};

struct Firmware {
  std::string version;             // "1.3.51"
  std::vector<Section> sections;   // the PE's sections with data
  bool newer = false;              // the 2002 renderer (3.1.43.89): see Ctx::newer
  uint32_t bank_addr = 0;          // VLM-2's built-in effect bank in PE memory
  std::vector<uint8_t> bank;       // from bank_addr to the end of its section
  std::vector<uint8_t> bands;      // the controller's analysis: 5 band presets x 26 words (0x208 bytes)

  // Bytes of the PE at a load address (nullptr when no section holds all n).
  const uint8_t* At(uint32_t addr, size_t n = 1) const;
};

// Loads and checks; on failure returns false with a message for the player in err.
bool LoadFirmware(const std::filesystem::path& file, Firmware& fw, std::string& err);

inline uint32_t Be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
inline uint16_t Be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }

}  // namespace vlm2
