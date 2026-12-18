#pragma once
// Starting the program again after a failure the player asked to restart from (K10 H1).
#include <filesystem>
#include <string>
#include <vector>

namespace kamata::host::live {

// The command line that starts `exe` again with `args`, each argument quoted as CommandLineToArgvW reads it back (UTF-8 in and out): quoted when it holds a space, a quote or nothing, with the backslashes before a quote doubled.
std::string relaunchCommandLine(const std::string& exe, const std::vector<std::string>& args);

// The path of the running program as the system gave it at its start (GetModuleFileNameW; a rename of the file afterwards does not change it, which the updater relies on), or empty when the system gives none (and
// off Windows: only the updater asks).
std::filesystem::path runningProgramPath();

// Starts this program again with `args` (UTF-8, the arguments after the program's name), and returns whether it started. Called last, after the log and the streams are closed: the new run keeps the log of this one as
// `kamata.prev.log` and starts its own.
bool relaunch(const std::vector<std::string>& args);

}  // namespace kamata::host::live
