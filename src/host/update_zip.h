#pragma once
// A small reader of a release package (docs/status/update-check.md): the central directory of a zip held in memory and the entries asked for, stored or deflated, each checked by its CRC-32. No file and no
// network. Inflate and CRC are miniz's (libchdr's own copy: third_party/PROVENANCE.md; its archive API is compiled out and a second miniz would clash).
//
// Adapted from Stratos src/host/update_check.{h,cpp} at commit 12e66a2 (read_zip), the owner's code.
#include <string>
#include <string_view>
#include <vector>

namespace kamata::host {

struct ZipEntry {
  std::string name;   // as in the zip ("Kamata-1.2.0/kamata.exe")
  std::string data;
};

// The most one entry may hold inflated (64 MiB), and the most the wanted entries may hold inflated together (128 MiB).
inline constexpr unsigned kMaxZipEntryBytes = 64u << 20;
inline constexpr unsigned kMaxZipTotalBytes = 128u << 20;

// The entries of `zip` named in `wanted` (each must be there once, stored or deflated, its CRC-32 right, at most kMaxZipEntryBytes inflated, kMaxZipTotalBytes together), in the order of `wanted`. False with `error` set otherwise.
// No encryption (a flagged entry is refused), no ZIP64, one disk.
bool readZip(std::string_view zip, const std::vector<std::string>& wanted, std::vector<ZipEntry>& out, std::string& error);

}  // namespace kamata::host
