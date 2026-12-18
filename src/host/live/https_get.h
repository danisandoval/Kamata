#pragma once
// The one HTTPS GET of the program's two downloads (the DLSS add-on, host/live/dlss_addon.h, and the updater, host/live/update_fetch.h) and the SHA-256 both check what they got by. Windows only (WinHTTP, CNG);
// elsewhere a session never opens and the hash is empty. No window and no file.
//
// Moved out of dlss_addon.cpp (its WinHTTP client and sha256Hex), with the redirect loop both need; the updater's use is adapted from Stratos src/host/update_net.cpp at commit 12e66a2, the owner's code.
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "host/release_url.h"

namespace kamata::host::live {

// The SHA-256 of `data` as 64 lower-case hex digits; empty when the system cannot make one.
std::string sha256Hex(std::span<const std::uint8_t> data);

// WinHTTP's waits for one request, in milliseconds (resolve, connect, send, receive).
struct HttpTimeouts {
  int resolve = 15000, connect = 15000, send = 30000, receive = 30000;
};

// What one GET came to. `ok` is true when the answer arrived and, for a 200 or 206, its whole body went to the sink; `status`, `location` (a redirect's place, as the server wrote it) and `contentRange` (a 206's) are then set.
struct HttpReply {
  bool ok = false;
  unsigned status = 0;
  std::string location, contentRange;
  Url finalUrl;               // after `getFollowing`: the URL the last status came from
  bool stopped = false;       // the sink returned false
  std::string why;            // when not ok: one line for the log and the message
};

// Receives the body of a 200 or 206 piece by piece; false stops the read (`stopped`).
using HttpSink = std::function<bool(const std::uint8_t* bytes, std::size_t size)>;

// Whether a URL may be asked of (an HTTPS URL of a trusted host, host/release_url.h `downloadAllowed`).
using UrlAllowed = std::function<bool(const Url&)>;

using HttpDeadline = std::chrono::steady_clock::time_point;
inline constexpr HttpDeadline kNoDeadline = HttpDeadline::max();

// What one GET asks: `accept` and `range` (a Range header's value, "bytes=0-0") may be empty; a body is read only for `onlyStatus` when it is not 0 (a server that ignores a range and answers 200 is not read whole),
// and until `deadline`, checked between reads.
struct GetOptions {
  std::string_view accept, range;
  unsigned onlyStatus = 0;
  bool skipBody = false;   // no body is read for any status (a probe of the status and headers)
  HttpDeadline deadline = kNoDeadline;
};

// One WinHTTP session (TLS 1.2 and 1.3, the system's proxy, a fixed user agent) that makes GETs one after another.
class HttpSession {
 public:
  HttpSession(const std::string& userAgent, const HttpTimeouts& timeouts);
  ~HttpSession();
  HttpSession(const HttpSession&) = delete;
  HttpSession& operator=(const HttpSession&) = delete;

  bool opened() const;

  // One GET with no redirect followed. The body of a 200 or 206 (or of `onlyStatus`) goes to `sink`; any other status has no body read.
  HttpReply get(const Url& url, const GetOptions& options, const HttpSink& sink);

  // GET `url`, and on a redirect GET the place it names, at most `maxRedirects` times: every URL, the first too, must pass `allowed`, or the reply is a refusal. `finalUrl` is where the answer came from.
  HttpReply getFollowing(const Url& url, const GetOptions& options, const HttpSink& sink, int maxRedirects, const UrlAllowed& allowed);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace kamata::host::live
