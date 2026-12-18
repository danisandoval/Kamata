#pragma once
// The two requests of the update check and the updater (docs/status/update-check.md): GitHub's "latest release" answer for this project, and the release's package, over HTTPS (host/live/https_get.h). Windows only
// (WinHTTP); elsewhere neither answers. No window and no file: the test that asks for the real answer (KAMATA_UPDATE_NET_TEST=1) links this alone.
#include <chrono>
#include <optional>
#include <string>

#include "host/release_url.h"
#include "host/update_check.h"

namespace kamata::host::live {

struct UpdateAnswer {
  bool ok = false;      // HTTP 200 and a body within the cap
  std::string body;     // the answer's text (JSON) or the package's bytes
  std::string why;      // when not ok: one line for the log and the message
};

inline constexpr std::size_t kUpdateBodyCap = 256 * 1024;                 // a longer answer is not read: it is no release record
inline constexpr std::size_t kPackageCap = 64u << 20;                     // the package: 64 MiB at most
inline constexpr std::chrono::milliseconds kUpdateStepTimeout{2500};      // each of WinHTTP's resolve, connect, send and receive waits for the answer
inline constexpr std::chrono::milliseconds kUpdateTotalTimeout{3000};     // the reading of the answer, checked between reads
inline constexpr std::chrono::milliseconds kPackageStepTimeout{15000};    // the same for the package
inline constexpr std::chrono::milliseconds kPackageTotalTimeout{60000};   // the whole download, redirects included
inline constexpr int kMaxRedirects = 5;
// These do not bound the answer's request as a whole (each WinHTTP step has its own wait): the start waits for it at most 3.2 s (host/live/update_launch.cpp) and the thread may outlive that.

// Where the requests go: GitHub, or with KAMATA_UPDATE_BASE=http://localhost:<port> (or 127.0.0.1; a developer's test server; any other value is refused and GitHub kept) that server for both the answer and the
// package, and then redirects go to that host alone, over HTTP.
struct UpdateEndpoints {
  Url api;                  // the "latest release" answer
  Url download;            // the package's host (its path: assetPath)
  std::optional<Url> testBase;   // with a test base: the one host and port a download may go to
};
UpdateEndpoints updateEndpoints();

// GET https://api.github.com/repos/danisandoval/Kamata/releases/latest with `User-Agent: Kamata/<userAgentVersion>` and `Accept: application/vnd.github+json`. Redirects are not followed (a host that is not GitHub's API is
// never reached), the proxy is the system's, and every failure comes back as ok = false with its reason.
UpdateAnswer fetchLatestRelease(const UpdateEndpoints& endpoints, const std::string& userAgentVersion);

// GET the package of `version` (`assetPath` on endpoints.download, a fixed pattern), following at most kMaxRedirects redirects, each HTTPS to a trusted host (host/release_url.h `downloadAllowed`): at most
// kPackageCap bytes in kPackageTotalTimeout.
UpdateAnswer fetchPackage(const UpdateEndpoints& endpoints, const Version& version, const std::string& userAgentVersion);

}  // namespace kamata::host::live
