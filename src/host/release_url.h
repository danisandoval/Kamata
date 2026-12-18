#pragma once
// The addresses the program fetches from GitHub, with no network: a URL cut into its parts, which hosts a download may go to or be sent on to, and the developer's test base (docs/status/update-check.md). Pure, so that
// the tests run every decision; the DLSS add-on (host/live/dlss_addon.h) and the updater (host/live/update_fetch.h) both use it.
//
// Adapted from Stratos src/host/update_check.{h,cpp} at commit 12e66a2 (parse_url, redirect_allowed), the owner's code; the trusted hosts are the DLSS add-on's.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace kamata::host {

// A URL's parts, for a request and its redirects.
struct Url {
  bool https = true;
  std::string host;            // lower case
  std::uint16_t port = 443;
  std::string path;            // with its query, starting with '/'
};

// "https://host[:port]/path" or "http://...": nothing else (no user info, a host of letters, digits, '.' and '-' only); a fragment is dropped. Nullopt for anything else.
std::optional<Url> parseUrl(std::string_view text);

// The hosts a GitHub release download may be asked of or be sent on to: the release page's host and the two hosts its downloads redirect to (GitHub's release-asset storage), not every githubusercontent.com name.
bool trustedHost(std::string_view host);

// Whether a download may go to `to`: HTTPS to a trusted host. With a test base only that host and port, over HTTP.
bool downloadAllowed(const Url& to, const std::optional<Url>& testBase);

// The developer's test base (KAMATA_UPDATE_BASE): "http://localhost[:port]" or "http://127.0.0.1[:port]" with no path; anything else is refused (nullopt) and GitHub stays.
std::optional<Url> parseTestBase(std::string_view text);

}  // namespace kamata::host
