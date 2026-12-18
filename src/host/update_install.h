#pragma once
// The updater's swap (docs/status/update-check.md): a release's files put in place beside the running program. Files only (no network, no window), so that a test runs it in a folder of its own.
//
// Adapted from Stratos src/host/update_install.{h,cpp} at commit 12e66a2, the owner's code.
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "host/update_zip.h"

namespace kamata::host {

// Puts `entries` (packageEntries' order, as readZip gives them: the program first) in place beside `exe`, the running program:
// - the program: written as <exe>.new, the running one renamed to <exe>.old (Windows allows renaming a running exe), then <exe>.new to <exe>; a failed step puts the old one back. It must start with "MZ".
// - the other files (README.txt, LICENSE, THIRD_PARTY_NOTICES.txt): replaced whole; a failure there is one line of `notes`, not a failed update.
// Nothing else in the folder is touched (kamata.ini, career.kcar, last_race.krpl, the logs, disc\, dlss\). False with `error` set when the program stays as it was.
// When the new program cannot be put in place and the old one cannot be put back either, `error` says so and names <exe>.old, which the player can rename back.
bool installUpdate(const std::filesystem::path& exe, const std::vector<ZipEntry>& entries, std::vector<std::string>& notes, std::string& error);

// The same with the file rename made by `rename` (a seam: a test fails the Nth move; the first is the program aside, the second the new one in place, the third the old one back).
using RenameFn = std::function<void(const std::filesystem::path& from, const std::filesystem::path& to, std::error_code& ec)>;
bool installUpdate(const std::filesystem::path& exe, const std::vector<ZipEntry>& entries, std::vector<std::string>& notes, std::string& error, const RenameFn& rename);

// Removes <exe>.old and <exe>.new, which an update (or one that failed half-way) left: the program it replaced may still have been running. Quiet: false when one is there and could not be removed yet.
bool removeUpdateLeftovers(const std::filesystem::path& exe);

}  // namespace kamata::host
