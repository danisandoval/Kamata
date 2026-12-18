#include "host/live/https_get.h"

#include <optional>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <bcrypt.h>
#include <winhttp.h>

#include <cstdio>
#endif

namespace kamata::host::live {

#ifdef _WIN32

std::string sha256Hex(std::span<const std::uint8_t> data) {
  BCRYPT_ALG_HANDLE alg = nullptr;
  if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
  std::uint8_t digest[32];
  const bool ok = BCryptHash(alg, nullptr, 0, const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), digest, sizeof digest) == 0;
  BCryptCloseAlgorithmProvider(alg, 0);
  if (!ok) return {};
  std::string hex;
  for (const std::uint8_t b : digest) {
    char two[3];
    std::snprintf(two, sizeof two, "%02x", b);
    hex += two;
  }
  return hex;
}

namespace {

struct Handle {
  HINTERNET h = nullptr;
  Handle() = default;
  explicit Handle(HINTERNET v) : h(v) {}
  Handle(const Handle&) = delete;
  Handle& operator=(const Handle&) = delete;
  ~Handle() {
    if (h) WinHttpCloseHandle(h);
  }
};

std::wstring widen(std::string_view text) {
  std::wstring out;
  for (const char c : text) out.push_back(static_cast<unsigned char>(c));   // ASCII only: hosts, paths, versions
  return out;
}

std::string narrow(std::wstring_view text) {
  std::string out;
  for (const wchar_t c : text) out.push_back(c < 128 ? static_cast<char>(c) : '?');
  return out;
}

// A header's value, empty when the response has none.
std::string header(const Handle& request, DWORD which) {
  DWORD size = 0;
  WinHttpQueryHeaders(request.h, which, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &size, WINHTTP_NO_HEADER_INDEX);
  if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0 || size > 64 * 1024) return {};   // a signed asset URL is long, not that long
  std::wstring value(size / sizeof(wchar_t), L'\0');
  if (!WinHttpQueryHeaders(request.h, which, WINHTTP_HEADER_NAME_BY_INDEX, value.data(), &size, WINHTTP_NO_HEADER_INDEX)) return {};
  value.resize(size / sizeof(wchar_t));
  return narrow(value);
}

bool isRedirect(unsigned status) { return status == 301 || status == 302 || status == 303 || status == 307 || status == 308; }

}  // namespace

struct HttpSession::State {
  Handle session;
};

HttpSession::HttpSession(const std::string& userAgent, const HttpTimeouts& timeouts) : state_(std::make_unique<State>()) {
  state_->session.h = WinHttpOpen(widen(userAgent).c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);   // the agent string is the User-Agent header
  if (!state_->session.h) return;
  WinHttpSetTimeouts(state_->session.h, timeouts.resolve, timeouts.connect, timeouts.send, timeouts.receive);
  DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
  if (!WinHttpSetOption(state_->session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof protocols)) {
    protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;   // a Windows without TLS 1.3 in WinHTTP
    WinHttpSetOption(state_->session.h, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof protocols);
  }
}

HttpSession::~HttpSession() = default;

bool HttpSession::opened() const { return state_ && state_->session.h != nullptr; }

HttpReply HttpSession::get(const Url& url, const GetOptions& options, const HttpSink& sink) {
  HttpReply reply;
  reply.finalUrl = url;
  const auto fail = [&reply](std::string why) {
    reply.ok = false;
    reply.why = std::move(why) + " (" + std::to_string(GetLastError()) + ")";
    return reply;
  };
  if (!opened()) return fail("WinHTTP did not start");
  Handle connection(WinHttpConnect(state_->session.h, widen(url.host).c_str(), url.port, 0));
  if (!connection.h) return fail("could not connect to " + url.host);
  Handle request(WinHttpOpenRequest(connection.h, L"GET", widen(url.path).c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, url.https ? WINHTTP_FLAG_SECURE : 0));
  if (!request.h) return fail("could not open the request");
  DWORD disable = WINHTTP_DISABLE_REDIRECTS;   // each place is checked by the caller
  WinHttpSetOption(request.h, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof disable);
  std::wstring headers;
  if (!options.accept.empty()) headers += L"Accept: " + widen(options.accept) + L"\r\n";
  if (!options.range.empty()) headers += L"Range: " + widen(options.range) + L"\r\n";
  if (!WinHttpSendRequest(request.h, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), headers.empty() ? 0 : static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
      !WinHttpReceiveResponse(request.h, nullptr))
    return fail("no answer from " + url.host);
  DWORD status = 0, size = sizeof status;
  if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX)) return fail("no status from " + url.host);
  reply.status = status;
  if (isRedirect(status)) {
    reply.location = header(request, WINHTTP_QUERY_LOCATION);
    reply.ok = true;
    return reply;
  }
  const bool statusWanted = options.onlyStatus != 0 ? status == options.onlyStatus : status == 200 || status == 206;
  const bool bodyWanted = statusWanted && !options.skipBody;
  if (!bodyWanted) {
    reply.ok = true;
    return reply;
  }
  reply.contentRange = header(request, WINHTTP_QUERY_CONTENT_RANGE);
  std::uint8_t buffer[64 * 1024];
  for (;;) {
    if (std::chrono::steady_clock::now() > options.deadline) {   // no system error to name here
      reply.why = "the answer from " + url.host + " took too long";
      return reply;
    }
    DWORD got = 0;
    if (!WinHttpReadData(request.h, buffer, sizeof buffer, &got)) return fail("the answer stopped");
    if (got == 0) break;
    if (sink && !sink(buffer, got)) {
      reply.stopped = true;
      reply.why = "stopped";
      return reply;
    }
  }
  reply.ok = true;
  return reply;
}

HttpReply HttpSession::getFollowing(const Url& first, const GetOptions& options, const HttpSink& sink, int maxRedirects, const UrlAllowed& allowed) {
  Url url = first;
  for (int hop = 0;; ++hop) {
    if (!allowed(url)) {
      HttpReply refused;
      refused.finalUrl = url;
      refused.why = "refused a URL on " + url.host + " (HTTPS to GitHub only)";
      return refused;
    }
    if (std::chrono::steady_clock::now() > options.deadline) {   // each hop may wait its own steps: the whole is bounded here
      HttpReply late;
      late.finalUrl = url;
      late.why = "the download took too long";
      return late;
    }
    HttpReply reply = get(url, options, sink);
    if (!reply.ok || !isRedirect(reply.status)) return reply;
    if (hop == maxRedirects) {
      reply.ok = false;
      reply.why = "too many redirects";
      return reply;
    }
    std::optional<Url> to = parseUrl(reply.location);
    if (!to && !reply.location.empty() && reply.location.front() == '/') {   // a path on the same host
      to = url;
      to->path = reply.location;
    }
    if (!to) {
      reply.ok = false;
      reply.why = reply.location.empty() ? "a redirect without a location" : "a redirect to " + reply.location.substr(0, 80) + ", which is no address to fetch";
      return reply;
    }
    url = *to;
  }
}

#else

std::string sha256Hex(std::span<const std::uint8_t>) { return {}; }

struct HttpSession::State {};

HttpSession::HttpSession(const std::string&, const HttpTimeouts&) {}
HttpSession::~HttpSession() = default;
bool HttpSession::opened() const { return false; }

HttpReply HttpSession::get(const Url& url, const GetOptions&, const HttpSink&) {
  HttpReply reply;
  reply.finalUrl = url;
  reply.why = "no downloads on this system";
  return reply;
}

HttpReply HttpSession::getFollowing(const Url& url, const GetOptions& options, const HttpSink& sink, int, const UrlAllowed&) {
  return get(url, options, sink);
}

#endif

}  // namespace kamata::host::live
