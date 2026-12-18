// The real requests of the update check and the updater (docs/status/update-check.md), by hand: with KAMATA_UPDATE_NET_TEST=1 it asks GitHub for the latest release and prints the tag it reads and whether it is newer than
// this program (KAMATA_UPDATE_NET_PACKAGE=1 too: and downloads the package into memory and checks it). Without the variable it exits 77 (skipped), so no test run ever touches the network.
#define _CRT_SECURE_NO_WARNINGS   // std::getenv
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "host/kamata_version.h"
#include "host/live/https_get.h"
#include "host/live/update_fetch.h"
#include "host/update_check.h"
#include "host/update_zip.h"

int main() {
  const char* on = std::getenv("KAMATA_UPDATE_NET_TEST");
  if (on == nullptr || std::string(on) != "1") {
    std::printf("host_update_net: skipped (set KAMATA_UPDATE_NET_TEST=1 to ask GitHub)\n");
    return 77;
  }
  const kamata::host::live::UpdateAnswer answer = kamata::host::live::fetchLatestRelease(kamata::host::live::updateEndpoints(), KAMATA_VERSION_STRING);
  if (!answer.ok) {
    std::printf("host_update_net: no answer: %s\n", answer.why.c_str());
    return 1;
  }
  const std::optional<std::string> tag = kamata::host::extractTagName(answer.body);
  std::printf("host_update_net: %zu bytes, tag_name = %s\n", answer.body.size(), tag ? tag->c_str() : "(none)");
  if (!tag) return 1;
  const auto latest = kamata::host::parseVersion(*tag);
  std::printf("host_update_net: parsed %s, this is %s, newer: %s\n", latest ? kamata::host::versionText(*latest).c_str() : "(not a release number)", KAMATA_VERSION_STRING,
              latest && kamata::host::isNewer(*latest, {KAMATA_VERSION_MAJOR, KAMATA_VERSION_MINOR, KAMATA_VERSION_PATCH}) ? "yes" : "no");
  if (!latest) return 1;
  // With KAMATA_UPDATE_NET_PACKAGE=1 too: the release's package (into memory, nothing written), its SHA-256 against the digest of the answer, and its entries read. With KAMATA_UPDATE_BASE=http://localhost:<port> a
  // local server stands in for GitHub (the developer's way to try the redirect and the checks).
  const char* package = std::getenv("KAMATA_UPDATE_NET_PACKAGE");
  if (package == nullptr || std::string(package) != "1") return 0;
  using namespace kamata::host;
  const std::optional<std::string> digest = extractAssetSha256(answer.body, assetName(*latest));
  const live::UpdateAnswer zip = live::fetchPackage(live::updateEndpoints(), *latest, KAMATA_VERSION_STRING);
  if (!zip.ok) {
    std::printf("host_update_net: no package: %s\n", zip.why.c_str());
    return 1;
  }
  const std::string sum = live::sha256Hex({reinterpret_cast<const std::uint8_t*>(zip.body.data()), zip.body.size()});
  std::printf("host_update_net: %s, %zu bytes, SHA-256 %s, the answer's digest %s\n", assetName(*latest).c_str(), zip.body.size(), sum.c_str(), digest ? digest->c_str() : "(none)");
  std::vector<ZipEntry> entries;
  std::string error;
  if (!readZip(zip.body, packageEntries(*latest), entries, error)) {
    std::printf("host_update_net: the package is not read: %s\n", error.c_str());
    return 1;
  }
  for (const ZipEntry& entry : entries) std::printf("host_update_net:   %s, %zu bytes\n", entry.name.c_str(), entry.data.size());
  return digest && *digest == sum ? 0 : 1;
}
