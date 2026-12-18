// The program's entry: `kamata --race ...` runs a race from the user's disc, headless (host/race_command.h: no SDL is started and no device made) or in a window
// (host/live/live_run.h). Everything it keeps is beside kamata.exe, with the player's settings in kamata.ini and the disc unpacked at the first start (host/live/portable_launch.h).
#include <SDL3/SDL_main.h>

#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "host/apply_settings.h"
#include "host/kamata_version.h"
#include "host/launch_policy.h"
#include "host/live/console.h"
#include "host/live/device_support.h"
#include "host/live/dll_search.h"
#include "host/live/deterministic_run.h"
#include "host/live/failure_report.h"
#include "host/live/launch_dialogs.h"
#include "host/live/problem_dialog.h"
#include "host/live/relaunch.h"
#include "host/live/live_run.h"
#include "host/live/menus_shot.h"
#include "host/live/portable_launch.h"
#include "host/live/update_launch.h"
#include "host/live/user_data.h"
#include "host/options.h"
#include "host/path_text.h"
#include "host/prepared_race.h"
#include "host/race_command.h"
#include "host/settings_file.h"
#include "host/settings_menu.h"

namespace {

struct RunEnd {
  int code = 0;
  bool playerTold = false;   // the player saw why the run ends in a dialog already: no second box with the log
  bool showDialogs = false;  // the run is played by hand: a failure the program can name (a lost device, the memory run out) is told in a dialog, with an offer to start again where that helps
  std::optional<kamata::host::live::FailureReport> failure = std::nullopt;   // what a run that ended in a failure left in its slot
  std::vector<std::string> arguments = {};   // the command line without the program's name and a dropped CHD: what a restart is given
  bool updated = false;                      // an update was put in place of this program: it ends with 0, no window opened, and the new one is started with `arguments`
};

// --version and --help (alone as the first argument): the banner main() already printed is the answer to --version, --help adds the usage text. The run then ends with 0.
bool answeredInformationRequest(const std::vector<std::string_view>& args) {
  if (args.empty()) return false;
  const std::string_view first = args.front();
  if (first == "--version") return true;
  if (first == "--help" || first == "-h" || first == "/?") {
    std::printf("%s", kamata::host::raceUsage());
    return true;
  }
  return false;
}

RunEnd run(int argc, char** argv, kamata::host::live::LaunchFiles& files) {
  using namespace kamata::host;
  std::vector<std::string_view> args(argv + 1, argv + argc);
  if (answeredInformationRequest(args)) return {0, true};
  const std::string droppedChd = takeDroppedChd(args);   // a CHD dropped on kamata.exe: the first start's disc
  const auto line = parseCommandLine(args);
  if (!line.ok()) {
    std::fprintf(stderr, "kamata: %s\n%s", line.error.c_str(), raceUsage());
    return {kRaceExitError};
  }
  RaceOptions run = line.value.options;
  if (const auto environment = resolveEnvironment(run); !environment.ok()) {
    std::fprintf(stderr, "kamata: %s\n", environment.error.c_str());
    return {kRaceExitError};
  }
  if (const auto refused = checkDebugOptions(run); !refused.ok()) {
    std::fprintf(stderr, "kamata: %s\n", refused.error.c_str());
    return {kRaceExitError};
  }
  const LaunchPolicy policy = launchPolicyOf(run, !droppedChd.empty());
  if (const auto settled = live::settleLaunchFiles(files, run, policy); !settled.ok()) {
    std::fprintf(stderr, "kamata: %s\n", settled.error.c_str());
    return {kRaceExitError, policy.showDialogs};
  }
  if (policy.playerFiles) live::clearUpdateLeftovers(policy.showDialogs);   // kamata.exe.old and .new of the last update; after one, a box names the version now installed (host/live/update_launch.h)
  live::UpdateCheck updateCheck;   // asks GitHub for the latest release on its own thread while the disc is set up; answered just before the run starts (host/live/update_launch.h)
  updateCheck.start(run, policy, files.settings);
  applyPlayerSettings(run, files.settings, line.value.given, live::vendorUpscalersBuilt());   // kamata.ini where the command line said nothing, in a run played by hand (host/apply_settings.h)
  if (const auto disc = live::setUpRunDisc(files, run, policy, droppedChd); !disc.ok()) {
    std::fprintf(stderr, "kamata: %s\n", disc.error.c_str());
    return {kRaceExitError, policy.showDialogs};
  }
  if (policy.playerFiles && !run.headless) run.settingsMenu = settingsMenuSetupOf(files.root.folder / kSettingsFileName, files.settings.settingsShown, line.value.given);   // the in-game settings menu (Select or F1), over the ini beside the exe
  if (run.debugCameraCycle) {
    std::printf("debug: the camera button (V, the gamepad's North button) cycles the race camera's modes%s\n", run.replay.empty() ? "" : " (not in a race run from a replay file)");
  }
  if (run.autodrive) std::printf("autodrive: the game's autopilot drives the player's car with full throttle (ours, --autodrive; not in any recording)\n");
  if (run.devWinKey) std::printf("developer: --dev-win-key is on: F9 in a race ends it as a win in first place (the race is not recorded; docs/status/k8/v8-dev-win.md)\n");
  if (run.headless) return {runHeadlessRace(run)};
  RunEnd end;
  end.showDialogs = policy.showDialogs;
  end.arguments.assign(args.begin(), args.end());
  live::FailureSlot slot;
  if (updateCheck.finish(files.root.folder / kSettingsFileName, files.settings.updateNotified)) {   // the question, if a newer release is out, before the window opens; Yes puts it in place of this program
    end.updated = true;
    return end;
  }
  if (run.menus && run.shot) end.code = live::runMenusShot(run, slot);   // the game's menus alone on the deterministic run (K8 H0)
  else end.code = run.deterministic ? live::runDeterministic(run, slot) : live::runLive(run, slot);
  end.failure = std::move(slot.report);
  return end;
}

}  // namespace

// A windowed program (no terminal of its own): its words go to its parent's pipes, the terminal it was started from, or the log file, and an error with no terminal shows in a message box (console.h).
int main(int argc, char** argv) {
  using namespace kamata::host::live;
  restrictDllSearch();   // first: nothing is loaded by name from beside the program or from the current folder from here on (the imports that could be were delay-loaded)
  LaunchFiles files = readLaunchFiles();   // the data root and kamata.ini, before the console: the log's place is in them
  std::string log;
  const ConsoleKind console = openConsole([&files] { return logFilePath(files.root, files.settings.logFile); }, log);
  std::printf("Kamata %s\n", KAMATA_VERSION_STRING);   // the log's first line (and what --version answers)
  const std::string logPath = log.empty() ? logFilePath(files.root, files.settings.logFile) : log;   // a terminal's run has no log: the dump and the dialog name the log's place all the same
  if (!logFileNamedByLauncher()) reportCrashes(console, logPath, true, kamata::host::narrowPathOf(files.root.folder).value_or(std::string()));   // never a throw before the crash report is set up (user_data.cpp)
  RunEnd end = run(argc, argv, files);
  bool restart = end.updated;   // the update's new program is started with the same command line
  if (end.code != 0) {   // a failure the program can name (the device lost, the memory out) is told in its own dialog; the log's tail is the box for the rest
    const FailureEnd told = concludeFailure(end.failure, end.showDialogs, logPath);
    end.playerTold = end.playerTold || told != FailureEnd::NotTold;
    restart = told == FailureEnd::Restart;
  }
  if (!logFileNamedByLauncher() && !end.playerTold) reportFailure(console, end.code, log);
  if (restart) {   // last: the streams are flushed and the log closed, so that the new run can keep it as kamata.prev.log
    std::fflush(nullptr);
    if (console == ConsoleKind::LogFile) {
      std::fclose(stdout);
      std::fclose(stderr);
    }
    // An update's new program that did not start: the player is told in a box (an update is only ever made in a run that shows dialogs; the log is closed by now, so the box is the notice).
    if (!relaunch(end.arguments) && end.updated && end.showDialogs) showLaunchMessage("Kamata: updated", "The update is in place, but Kamata could not start again. Start Kamata again to play the new version.", true);
  }
  return end.code;
}
