#include "host/update_zip.h"

#include <cstdint>
#include <utility>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include "miniz.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace kamata::host {

namespace {

std::uint32_t le16(std::string_view s, std::size_t at) { return std::uint32_t(static_cast<unsigned char>(s[at])) | std::uint32_t(static_cast<unsigned char>(s[at + 1])) << 8; }
std::uint32_t le32(std::string_view s, std::size_t at) { return le16(s, at) | le16(s, at + 2) << 16; }

constexpr std::uint32_t kEndRecord = 0x06054b50u, kDirectoryEntry = 0x02014b50u, kLocalHeader = 0x04034b50u;

}  // namespace

bool readZip(std::string_view zip, const std::vector<std::string>& wanted, std::vector<ZipEntry>& out, std::string& error) {
  out.clear();
  // The end of the central directory: 22 bytes and a comment of at most 65535, at the very end.
  if (zip.size() < 22) return error = "not a zip (too short)", false;
  std::size_t end = std::string_view::npos;
  for (std::size_t at = zip.size() - 22 + 1; at-- > 0 && zip.size() - at <= 22 + 65535;)
    if (le32(zip, at) == kEndRecord) {
      end = at;
      break;
    }
  if (end == std::string_view::npos) return error = "not a zip (no end record)", false;
  if (le16(zip, end + 4) != 0 || le16(zip, end + 6) != 0) return error = "a zip on several disks", false;
  const std::uint32_t count = le16(zip, end + 10), directorySize = le32(zip, end + 12), directoryAt = le32(zip, end + 16);
  if (count == 0xffff || directoryAt == 0xffffffffu) return error = "a ZIP64 zip", false;
  if (std::size_t(directoryAt) + directorySize > end) return error = "the zip's directory lies outside it", false;
  out.resize(wanted.size());
  std::vector<bool> found(wanted.size(), false);
  // First the sizes alone: what the wanted entries would inflate to, together, before any is inflated.
  std::size_t total = 0;
  std::size_t p = directoryAt;
  for (std::uint32_t n = 0; n < count && p + 46 <= end && le32(zip, p) == kDirectoryEntry; ++n) {
    const std::uint32_t nameLength = le16(zip, p + 28);
    if (p + 46 + nameLength > end) break;
    const std::string_view name = zip.substr(p + 46, nameLength);
    for (const std::string& want : wanted)
      if (want == name) total += le32(zip, p + 24);
    p += 46 + std::size_t(nameLength) + le16(zip, p + 30) + le16(zip, p + 32);
  }
  if (total > kMaxZipTotalBytes) return error = "the package would inflate to more than " + std::to_string(kMaxZipTotalBytes >> 20) + " MiB", false;
  p = directoryAt;
  for (std::uint32_t n = 0; n < count; ++n) {
    if (p + 46 > end || le32(zip, p) != kDirectoryEntry) return error = "a broken zip directory", false;
    const std::uint32_t flags = le16(zip, p + 8), method = le16(zip, p + 10), crc = le32(zip, p + 16), compressedSize = le32(zip, p + 20), size = le32(zip, p + 24), nameLength = le16(zip, p + 28), extraLength = le16(zip, p + 30),
                        commentLength = le16(zip, p + 32), local = le32(zip, p + 42);
    if (p + 46 + nameLength > end) return error = "a broken zip directory", false;
    const std::string name(zip.substr(p + 46, nameLength));
    p += 46 + std::size_t(nameLength) + extraLength + commentLength;
    std::size_t k = 0;
    while (k < wanted.size() && wanted[k] != name) ++k;
    if (k == wanted.size()) continue;
    if (found[k]) return error = "the zip holds " + name + " twice", false;
    if (flags & 1u) return error = name + " is encrypted", false;
    if (method != 0 && method != 8) return error = name + ": compression method " + std::to_string(method), false;
    if (size > kMaxZipEntryBytes) return error = name + " is too large", false;
    if (std::size_t(local) + 30 > directoryAt || le32(zip, local) != kLocalHeader) return error = name + ": no local header", false;
    const std::size_t data = std::size_t(local) + 30 + le16(zip, local + 26) + le16(zip, local + 28);
    if (data + compressedSize > directoryAt) return error = name + " is cut short", false;
    std::string bytes;
    if (method == 0) {
      if (compressedSize != size) return error = name + ": stored with two sizes", false;
      bytes.assign(zip.substr(data, compressedSize));
    } else {
      bytes.resize(size);
      const std::size_t got = tinfl_decompress_mem_to_mem(bytes.data(), bytes.size(), zip.data() + data, compressedSize, 0);   // raw deflate, as in a zip
      if (got == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED || got != size) return error = name + " does not inflate", false;
    }
    const auto sum = static_cast<std::uint32_t>(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()));
    if (sum != crc) return error = name + ": wrong CRC-32", false;
    out[k] = ZipEntry{name, std::move(bytes)};
    found[k] = true;
  }
  for (std::size_t k = 0; k < wanted.size(); ++k)
    if (!found[k]) return error = "the zip has no " + wanted[k], false;
  return true;
}

}  // namespace kamata::host
