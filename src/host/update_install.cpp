#include "host/update_install.h"

#include "host/file_bytes.h"
#include "host/path_text.h"
#include "host/update_check.h"

namespace fs = std::filesystem;

namespace kamata::host {

namespace {

fs::path withSuffix(const fs::path& path, const char* suffix) {
  fs::path out = path;
  out += suffix;
  return out;
}

void renameFile(const fs::path& from, const fs::path& to, std::error_code& ec) { fs::rename(from, to, ec); }

}  // namespace

bool installUpdate(const fs::path& exe, const std::vector<ZipEntry>& entries, std::vector<std::string>& notes, std::string& error) { return installUpdate(exe, entries, notes, error, renameFile); }

bool installUpdate(const fs::path& exe, const std::vector<ZipEntry>& entries, std::vector<std::string>& notes, std::string& error, const RenameFn& rename) {
  const std::vector<std::string>& names = updatedFiles();
  if (entries.size() != names.size() || entries.empty()) return error = "the package's files are not all there", false;
  const std::string& program = entries[0].data;
  if (program.size() < 2 || program[0] != 'M' || program[1] != 'Z') return error = "the new program is not one", false;
  const fs::path fresh = withSuffix(exe, ".new"), old = withSuffix(exe, ".old");
  if (const core::Status written = replaceFileText(fresh, program); !written.ok()) return error = "the folder cannot be written: " + written.error, false;
  std::error_code ec;
  fs::remove(old, ec);   // an older update's; still locked, the rename below says so
  rename(exe, old, ec);
  if (ec) {
    error = "the program could not be moved aside: " + ec.message();
    fs::remove(fresh, ec);
    return false;
  }
  rename(fresh, exe, ec);
  if (ec) {
    error = "the new program could not be put in place: " + ec.message();
    std::error_code back;
    rename(old, exe, back);
    if (back) error += "; and the old program could not be put back: rename " + utf8Of(old) + " to kamata.exe by hand";
    std::error_code ignored;
    fs::remove(fresh, ignored);
    return false;
  }
  const fs::path folder = exe.parent_path();
  for (std::size_t k = 1; k < names.size(); ++k)
    if (const core::Status written = replaceFileText(folder / names[k], entries[k].data); !written.ok()) notes.push_back(names[k] + " not updated: " + written.error);
  return true;
}

bool removeUpdateLeftovers(const fs::path& exe) {
  bool clean = true;
  for (const char* suffix : {".old", ".new"}) {
    const fs::path leftover = withSuffix(exe, suffix);
    std::error_code ec;
    if (fs::exists(leftover, ec) && !(fs::remove(leftover, ec) && !ec)) clean = false;
  }
  return clean;
}

}  // namespace kamata::host
