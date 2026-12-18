#include "host/live/update_fetch.h"

#include <cstdlib>
#include <optional>

#include "host/live/https_get.h"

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

constexpr const char* kGithubApi = "https://api.github.com/repos/danisandoval/Kamata/releases/latest";
constexpr const char* kGithub = "https://github.com";

// The environment variable KAMATA_UPDATE_BASE, empty when it is not set.
std::string testBaseText() {
#ifdef _WIN32
  char buffer[512];
  const DWORD length = GetEnvironmentVariableA("KAMATA_UPDATE_BASE", buffer, static_cast<DWORD>(sizeof buffer));
  return length > 0 && length < sizeof buffer ? std::string(buffer, length) : std::string();
#else
  const char* base = std::getenv("KAMATA_UPDATE_BASE");
  return base ? base : "";
#endif
}

HttpTimeouts timeoutsOf(std::chrono::milliseconds step) {
  const int ms = static_cast<int>(step.count());
  return {ms, ms, ms, ms};
}

}  // namespace

UpdateEndpoints updateEndpoints() {
  UpdateEndpoints endpoints{*parseUrl(kGithubApi), *parseUrl(kGithub), {}};
  if (const std::string base = testBaseText(); !base.empty()) {
    if (const std::optional<Url> test = parseTestBase(base)) {
      endpoints.api = *test;
      endpoints.api.path = "/repos/danisandoval/Kamata/releases/latest";
      endpoints.download = *test;
      endpoints.testBase = *test;
    }
  }
  return endpoints;
}

UpdateAnswer fetchLatestRelease(const UpdateEndpoints& endpoints, const std::string& userAgentVersion) {
  UpdateAnswer answer;
  HttpSession session("Kamata/" + userAgentVersion, timeoutsOf(kUpdateStepTimeout));
  bool tooLong = false;
  GetOptions options;
  options.accept = "application/vnd.github+json";
  options.onlyStatus = 200;
  options.deadline = std::chrono::steady_clock::now() + kUpdateTotalTimeout;
  const HttpReply reply = session.get(endpoints.api, options, [&](const std::uint8_t* bytes, std::size_t size) {
    if (answer.body.size() + size > kUpdateBodyCap) return tooLong = true, false;
    answer.body.append(reinterpret_cast<const char*>(bytes), size);
    return true;
  });
  if (tooLong) {
    answer.body.clear();
    answer.why = "the answer is longer than " + std::to_string(kUpdateBodyCap) + " bytes";
    return answer;
  }
  if (!reply.ok) {
    answer.body.clear();
    answer.why = reply.why;
    return answer;
  }
  if (reply.status != 200) {
    answer.why = endpoints.api.host + " answered HTTP " + std::to_string(reply.status) + (reply.location.empty() ? "" : " (a redirect: not followed)");
    return answer;
  }
  answer.ok = true;
  return answer;
}

UpdateAnswer fetchPackage(const UpdateEndpoints& endpoints, const Version& version, const std::string& userAgentVersion) {
  UpdateAnswer answer;
  HttpSession session("Kamata/" + userAgentVersion, timeoutsOf(kPackageStepTimeout));
  Url url = endpoints.download;
  url.path = assetPath(version);
  bool tooLong = false;
  GetOptions options;
  options.accept = "application/octet-stream";
  options.onlyStatus = 200;
  options.deadline = std::chrono::steady_clock::now() + kPackageTotalTimeout;
  const HttpReply reply = session.getFollowing(
      url, options,
      [&](const std::uint8_t* bytes, std::size_t size) {
        if (answer.body.size() + size > kPackageCap) return tooLong = true, false;
        answer.body.append(reinterpret_cast<const char*>(bytes), size);
        return true;
      },
      kMaxRedirects, [&](const Url& to) { return downloadAllowed(to, endpoints.testBase); });
  if (tooLong) {
    answer.body.clear();
    answer.why = "the package is longer than " + std::to_string(kPackageCap) + " bytes";
    return answer;
  }
  if (!reply.ok) {
    answer.body.clear();
    answer.why = reply.why;
    return answer;
  }
  if (reply.status != 200) {
    answer.why = reply.finalUrl.host + " answered HTTP " + std::to_string(reply.status);
    return answer;
  }
  answer.ok = true;
  return answer;
}

}  // namespace kamata::host::live
