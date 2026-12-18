#include "host/live/relaunch.h"

#include <filesystem>
#include <iterator>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <spawn.h>

#include <vector>

extern char** environ;
#endif

#include "host/path_text.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace kamata::host::live {

namespace {

std::string quoted(const std::string& argument) {
  if (!argument.empty() && argument.find_first_of(" \t\n\v\"") == std::string::npos) return argument;
  std::string out = "\"";
  for (std::size_t i = 0;; ++i) {
    std::size_t backslashes = 0;
    while (i < argument.size() && argument[i] == '\\') ++i, ++backslashes;
    if (i == argument.size()) {
      out.append(backslashes * 2, '\\');
      break;
    }
    if (argument[i] == '"') out.append(backslashes * 2 + 1, '\\');
    else out.append(backslashes, '\\');
    out += argument[i];
  }
  return out + "\"";
}

}  // namespace

std::string relaunchCommandLine(const std::string& exe, const std::vector<std::string>& args) {
  std::string line = quoted(exe);
  for (const std::string& argument : args) line += " " + quoted(argument);
  return line;
}

std::filesystem::path runningProgramPath() {
#ifdef _WIN32
  wchar_t exe[32768];
  const DWORD length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
  if (length == 0 || length >= std::size(exe)) return {};
  return std::filesystem::path(exe);
#else
  return {};
#endif
}

bool relaunch(const std::vector<std::string>& args) {
#ifdef _WIN32
  const std::filesystem::path program = runningProgramPath();
  if (program.empty()) return false;
  const std::wstring exe = program.wstring();
  std::wstring line = pathFromUtf8(relaunchCommandLine(utf8Of(program), args)).wstring();
  STARTUPINFOW startup{};
  startup.cb = sizeof startup;
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) return false;
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return true;
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);   // asks for the size
  std::string exe(size, '\0');
  if (_NSGetExecutablePath(exe.data(), &size) != 0) return false;
  exe.resize(std::char_traits<char>::length(exe.c_str()));
  std::vector<std::string> words{exe};
  words.insert(words.end(), args.begin(), args.end());
  std::vector<char*> argv;
  for (std::string& word : words) argv.push_back(word.data());
  argv.push_back(nullptr);
  pid_t child = 0;
  return posix_spawn(&child, exe.c_str(), nullptr, nullptr, argv.data(), environ) == 0;
#else
  (void)args;
  return false;
#endif
}

}  // namespace kamata::host::live
