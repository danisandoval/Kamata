#pragma once
// The launch's check for a newer release and the updater (ours, docs/status/update-check.md): started on a thread when the launch files are settled, so that it overlaps the disc's setup, and finished just before the
// run starts: the answer is read, and the player is asked once per release whether to update. "Update now" downloads the release's package from GitHub, checks it, puts it in place of the running program and asks
// the caller to start again; where that cannot be done safely (no digest in the answer, not kamata.exe, a folder that cannot be written, Wine) the question offers the download page, as before.
#include <filesystem>
#include <future>
#include <string>
#include <thread>

#include "host/launch_policy.h"
#include "host/live/update_fetch.h"
#include "host/options.h"
#include "host/player_settings.h"

namespace kamata::host::live {

// Whether a run checks at all: it is played by hand (shows dialogs, uses the player's files), has a window, is not deterministic and not the menus' shot run, kamata.ini's `check_updates` is true, and the
// environment variable KAMATA_NO_UPDATE_CHECK is empty or not set.
bool updateCheckWanted(const RaceOptions& options, const LaunchPolicy& policy, const PlayerSettings& settings);

// Removes what an update left beside the running program (`kamata.exe.old`, `kamata.exe.new`), quietly: a file still locked stays for the next start. Called at every start. A `kamata.exe.old` there means
// this is the first start after an update (only a swap that put the new program in place leaves one): with `tell`, a box then says which version is now installed (the Deck's playtest, 2026-12-13: the
// restart alone did not show that anything had changed). The old program may still be ending (it starts this one and then quits), so its removal is tried for up to about two seconds.
void clearUpdateLeftovers(bool tell);

class UpdateCheck {
 public:
  UpdateCheck() = default;
  ~UpdateCheck();   // a check still running is let go (it only touches its own state); nothing is asked
  UpdateCheck(const UpdateCheck&) = delete;
  UpdateCheck& operator=(const UpdateCheck&) = delete;

  // Starts the request on a thread when the run wants it (`updateCheckWanted`); otherwise does nothing.
  void start(const RaceOptions& options, const LaunchPolicy& policy, const PlayerSettings& settings);

  // Waits for the answer (never past about three seconds since `start`), and asks the question when there is a newer release the player was not asked about; either answer records the version as `update_notified`
  // in `iniFile`. On "Update now" the release is downloaded and put in place, and the result is true: the program must end and start again (host/live/relaunch.h). A failed update is told in a box (with the
  // download page offered) and the result is false: this version starts. Any other failure is one line in the log. Does nothing (false) when `start` started nothing.
  bool finish(const std::filesystem::path& iniFile, const std::string& alreadyNotified);

 private:
  std::future<UpdateAnswer> answer_;
  std::thread thread_;
  std::chrono::steady_clock::time_point started_;
  UpdateEndpoints endpoints_;
};

}  // namespace kamata::host::live
