#include "host/release_url.h"

namespace kamata::host {

namespace {

// A decimal number of 1 to 5 digits (a port).
bool readPort(std::string_view text, unsigned& out) {
  if (text.empty() || text.size() > 5) return false;
  unsigned value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return false;
    value = value * 10 + static_cast<unsigned>(c - '0');
  }
  out = value;
  return true;
}

}  // namespace

std::optional<Url> parseUrl(std::string_view text) {
  Url url;
  if (text.rfind("https://", 0) == 0) {
    text.remove_prefix(8);
  } else if (text.rfind("http://", 0) == 0) {
    text.remove_prefix(7);
    url.https = false;
    url.port = 80;
  } else {
    return std::nullopt;
  }
  const std::size_t slash = text.find_first_of("/?#");
  std::string_view authority = text.substr(0, slash);
  std::string_view rest = slash == std::string_view::npos ? std::string_view() : text.substr(slash);
  if (authority.empty() || authority.find('@') != std::string_view::npos) return std::nullopt;
  if (const std::size_t colon = authority.find(':'); colon != std::string_view::npos) {
    unsigned port = 0;
    if (!readPort(authority.substr(colon + 1), port) || port == 0 || port > 65535) return std::nullopt;
    url.port = static_cast<std::uint16_t>(port);
    authority = authority.substr(0, colon);
  }
  for (const char c : authority)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return std::nullopt;
  url.host = std::string(authority);
  for (char& c : url.host)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  if (const std::size_t hash = rest.find('#'); hash != std::string_view::npos) rest = rest.substr(0, hash);
  url.path = rest.empty() ? std::string("/") : rest.front() == '?' ? "/" + std::string(rest) : std::string(rest);
  return url;
}

bool trustedHost(std::string_view host) { return host == "github.com" || host == "objects.githubusercontent.com" || host == "release-assets.githubusercontent.com"; }

bool downloadAllowed(const Url& to, const std::optional<Url>& testBase) {
  if (testBase) return !to.https && to.host == testBase->host && to.port == testBase->port;
  return to.https && trustedHost(to.host);
}

std::optional<Url> parseTestBase(std::string_view text) {
  const std::optional<Url> url = parseUrl(text);
  if (!url || url->https || (url->host != "localhost" && url->host != "127.0.0.1") || url->path != "/") return std::nullopt;
  return url;
}

}  // namespace kamata::host
