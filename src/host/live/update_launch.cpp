#include "host/live/update_launch.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#include "host/file_bytes.h"
#include "host/kamata_version.h"
#include "host/live/https_get.h"
#include "host/live/launch_dialogs.h"
#include "host/live/relaunch.h"
#include "host/live/wine_detect.h"
#include "host/path_text.h"
#include "host/settings_file.h"
#include "host/update_check.h"
#include "host/update_install.h"
#include "host/update_zip.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace kamata::host::live {

namespace {

// The page the Yes opens: fixed here, never a URL out of the answer.
constexpr wchar_t kDownloadPage[] = L"https://github.com/danisandoval/Kamata/releases/latest";

// The most the start waits for the answer after `start` (the request's own limit is three seconds; this is the join's margin).
constexpr std::chrono::milliseconds kJoinWait{3200};

Version runningVersion() { return {KAMATA_VERSION_MAJOR, KAMATA_VERSION_MINOR, KAMATA_VERSION_PATCH}; }

void openDownloadPage() {
#ifdef _WIN32
  ShellExecuteW(nullptr, L"open", kDownloadPage, nullptr, nullptr, SW_SHOWNORMAL);
#endif
}

// The release `version`, downloaded, checked against `sha256` (the digest GitHub gives the package) and put in place beside `exe`. False and `error` otherwise (the program then stays as it was).
bool updateTo(const UpdateEndpoints& endpoints, const Version& version, const std::string& sha256, const std::filesystem::path& exe, std::string& error) {
  std::printf("update: downloading %s\n", assetName(version).c_str());
  std::fflush(stdout);
  const UpdateAnswer package = fetchPackage(endpoints, version, KAMATA_VERSION_STRING);
  if (!package.ok) return error = "the download failed: " + package.why, false;
  const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(package.body.data()), package.body.size());
  if (sha256Hex(bytes) != sha256) return error = "the download is not the release's file (its SHA-256 differs from GitHub's)", false;
  std::vector<ZipEntry> entries;
  if (!readZip(package.body, packageEntries(version), entries, error)) return error = "the package: " + error, false;
  std::vector<std::string> notes;
  if (!installUpdate(exe, entries, notes, error)) return false;
  for (const std::string& note : notes) std::printf("update: %s\n", note.c_str());
  return true;
}

}  // namespace

void clearUpdateLeftovers(bool tell) {
  const std::filesystem::path exe = runningProgramPath();
  if (exe.empty()) return;
  std::filesystem::path old = exe;
  old += ".old";
  std::error_code ec;
  const bool updated = std::filesystem::exists(old, ec);
  bool clean = removeUpdateLeftovers(exe);
  for (int tries = 0; updated && !clean && tries < 10; ++tries) {   // the old program is still ending
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    clean = removeUpdateLeftovers(exe);
  }
  if (!updated) return;
  std::printf("update: the first start of %s after an update%s\n", KAMATA_VERSION_STRING, clean ? "" : " (kamata.exe.old is still locked: removed at a later start)");
  if (tell) showLaunchMessage("Kamata: updated", "Kamata " KAMATA_VERSION_STRING " is installed. Your settings and your career are as they were.", false);
}

bool updateCheckWanted(const RaceOptions& options, const LaunchPolicy& policy, const PlayerSettings& settings) {
  if (!policy.showDialogs || !policy.playerFiles || options.headless || options.deterministic || (options.menus && options.shot)) return false;
  if (!settings.checkUpdates) return false;
#ifdef _WIN32
  return GetEnvironmentVariableA("KAMATA_NO_UPDATE_CHECK", nullptr, 0) <= 1;   // 0: not set, 1: set and empty (the size counts the end mark)
#else
  const char* off = std::getenv("KAMATA_NO_UPDATE_CHECK");
  return off == nullptr || *off == '\0';
#endif
}

UpdateCheck::~UpdateCheck() {
  if (thread_.joinable()) thread_.detach();
}

void UpdateCheck::start(const RaceOptions& options, const LaunchPolicy& policy, const PlayerSettings& settings) {
  if (!updateCheckWanted(options, policy, settings) || thread_.joinable()) return;
  std::promise<UpdateAnswer> promise;
  answer_ = promise.get_future();
  started_ = std::chrono::steady_clock::now();
  endpoints_ = updateEndpoints();
  // Nothing of the check may end the start: a thread that cannot be made, or an exception in it, is one line in the log.
  try {
    thread_ = std::thread([promise = std::move(promise), endpoints = endpoints_]() mutable {
      UpdateAnswer answer;
      try {
        answer = fetchLatestRelease(endpoints, KAMATA_VERSION_STRING);
      } catch (const std::exception& e) {
        answer.ok = false;
        answer.why = e.what();
      }
      promise.set_value(std::move(answer));
    });
  } catch (const std::exception& e) {
    std::printf("update check: not started (%s)\n", e.what());
    answer_ = {};
  }
}

bool UpdateCheck::finish(const std::filesystem::path& iniFile, const std::string& alreadyNotified) {
  if (!thread_.joinable()) return false;
  if (answer_.wait_until(started_ + kJoinWait) != std::future_status::ready) {
    std::printf("update check: no answer in time, going on\n");
    thread_.detach();   // the request ends on its own timeouts; nothing waits for it
    return false;
  }
  thread_.join();
  const UpdateAnswer got = answer_.get();
  if (!got.ok) {
    std::printf("update check: no answer (%s)\n", got.why.c_str());
    return false;
  }
  UpdateQuestion question;
  question.current = runningVersion();
  question.latestTag = extractTagName(got.body);
  question.notified = alreadyNotified;
  if (!question.latestTag) {
    std::printf("update check: the answer has no tag_name\n");
    return false;
  }
  const std::optional<Version> offer = updateToOffer(question);
  std::printf("update check: latest release %s, this is %s%s\n", question.latestTag->c_str(), KAMATA_VERSION_STRING, offer ? " (newer)" : "");
  if (!offer) return false;
  const std::string latest = versionText(*offer);
  const std::optional<std::string> sha256 = extractAssetSha256(got.body, assetName(*offer));
  const std::filesystem::path exe = runningProgramPath();
  InPlaceFacts facts;
  facts.hasDigest = sha256.has_value();
  facts.exeFileName = utf8Of(exe.filename());
  facts.folderWritable = !exe.empty() && folderWritable(exe.parent_path());
  if (runningUnderWine()) std::printf("update check: under Wine or Proton\n");   // (the Deck updates as Windows does; the line tells a Deck log apart)
  std::fflush(stdout);   // the question may wait long; the log has the line meanwhile
  const auto record = [&] {
    if (const core::Status written = writeSetting(iniFile, "kamata", "update_notified", latest); !written.ok()) std::printf("update check: could not record %s in kamata.ini: %s\n", latest.c_str(), written.error.c_str());
  };
  if (!updateInPlace(facts)) {   // the page only
    std::printf("update check: the page only (digest %s, program %s, folder %s)\n", facts.hasDigest ? "yes" : "no", facts.exeFileName.c_str(), facts.folderWritable ? "writable" : "not writable");
    const std::string text = "Kamata " + latest + " is out (this is " KAMATA_VERSION_STRING ").\n\nOpen the download page in your browser? The game starts either way, and you are not asked about " + latest +
                             " again.\n\nTo stop these checks, set check_updates = false in kamata.ini.";
    if (askLaunchNotice("Kamata: a new version is out", text)) openDownloadPage();
    record();
    return false;
  }
  const std::string text = "Kamata " + latest + " is out (this is " KAMATA_VERSION_STRING ").\n\nUpdate now? Kamata downloads it from GitHub, puts it in place of this one and starts again. Your settings, your career and the unpacked disc are kept."
                           "\n\nChoosing No starts this version as it is, and you are not asked about " + latest + " again. To stop these checks, set check_updates = false in kamata.ini.";
  const bool yes = askLaunchNotice("Kamata: a new version is out", text);
  record();
  if (!yes) return false;
  std::string error;
  if (!updateTo(endpoints_, *offer, *sha256, exe, error)) {
    std::printf("update: %s\n", error.c_str());
    std::fflush(stdout);
    const std::string failure = "The update did not complete: " + error + ".\n\nThis version (" KAMATA_VERSION_STRING ") starts now. Open the download page of Kamata " + latest + "?";
    if (askLaunchNotice("Kamata: the update did not complete", failure)) openDownloadPage();
    return false;
  }
  std::printf("update: %s is in place; starting it\n", latest.c_str());
  std::fflush(stdout);
  return true;
}

}  // namespace kamata::host::live
