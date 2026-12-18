#pragma once
// The launch's check for a newer release and the updater's decisions (ours, docs/status/update-check.md): with no network, no window and no file, so that a test can run them all. Where the answer and the package
// come from is host/live/update_fetch.h; the package's files are host/update_zip.h and host/update_install.h; what is asked and written is host/live/update_launch.h.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kamata::host {

// A release number as the program and the release tags write it: major.minor.patch.
struct Version {
  unsigned major = 0, minor = 0, patch = 0;
  friend bool operator==(const Version&, const Version&) = default;
};

// "1.2.0" or "v1.2.0" (a capital V too); nothing else. A pre-release ("1.2.0-rc1"), a build suffix, a missing or extra part, a sign or a space is refused (nullopt), so that such a tag is never offered.
std::optional<Version> parseVersion(std::string_view text);

// "1.2.0": the text a version is shown and recorded as (`update_notified`).
std::string versionText(const Version& version);

// True when `latest` is a later release than `current` (numbers compared part by part: 1.10.0 is later than 1.9.0).
bool isNewer(const Version& latest, const Version& current);

// The `tag_name` of the top-level object of GitHub's "latest release" answer, or nullopt when the text is not an object with that key as a plain string. The scan reads strings with their escapes
// and counts the nesting, so a "tag_name" inside the release's author or assets is not taken; a value that holds an escape is refused (a real tag has none).
std::optional<std::string> extractTagName(std::string_view json);

// The SHA-256 (64 lower-case hex digits) GitHub gives as `digest` ("sha256:...") for the asset named `name` in the answer's top-level `assets` array, or nullopt (no such asset, no digest, another algorithm, an answer that is
// not a JSON object).
//
// Adapted from Stratos src/host/update_check.cpp at commit 12e66a2 (extract_asset_sha256 and its small JSON reader), the owner's code.
std::optional<std::string> extractAssetSha256(std::string_view json, std::string_view name);

// The release's package (scripts/package_release.py): "Kamata-1.2.0-win64.zip".
std::string assetName(const Version& version);

// Where the package is: a fixed pattern from the version, never a URL out of the answer ("/danisandoval/Kamata/releases/download/v1.2.0/Kamata-1.2.0-win64.zip", on github.com).
std::string assetPath(const Version& version);

// The files an update puts in place, as the package names them inside its versioned folder "Kamata-1.2.0/": kamata.exe first. Never kamata.ini, career.kcar, last_race.krpl, the logs, disc\ or dlss\ (the player's).
const std::vector<std::string>& updatedFiles();

// The package's entries an update takes: "Kamata-1.2.0/" + each of `updatedFiles()`, kamata.exe first.
std::vector<std::string> packageEntries(const Version& version);

// What decides whether the question offers "Update now" or only the download page.
struct InPlaceFacts {
  bool hasDigest = false;        // the answer gives the package's SHA-256: without it nothing could be checked
  std::string exeFileName;       // the running file's name
  bool folderWritable = false;   // the exe's folder can be written
};

// True when all hold: a digest, the running file is named kamata.exe (any case: kamata-console.exe gets the page only), and the folder can be written. Wine and Proton (the Steam Deck) update the same way.
bool updateInPlace(const InPlaceFacts& facts);

// What the launch knows when it decides.
struct UpdateQuestion {
  bool enabled = true;                  // kamata.ini's `check_updates` (and no KAMATA_NO_UPDATE_CHECK)
  Version current;                      // the running program
  std::optional<std::string> latestTag; // the answer's tag_name; nullopt when there was no answer (offline, a timeout, an error)
  std::string notified;                 // kamata.ini's `update_notified`: the version the player was already asked about, or empty
};

// The release to tell the player about, or nullopt: the check is on, there was an answer, its tag is a release number later than the running program's, and the player was not asked about it (or a later
// one) before.
std::optional<Version> updateToOffer(const UpdateQuestion& question);

}  // namespace kamata::host
