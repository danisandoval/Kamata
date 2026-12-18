// The DLSS add-on installer (dlss_addon.h; K9 AA2). Windows only: WinHTTP, CNG, WinTrust, DXGI, and miniz's inflate. Adapted from Fukami's src/app/dlss_addon.cpp (see the header).
#include "host/live/dlss_addon.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <dxgi.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>

#include "host/file_bytes.h"
#include "host/live/https_get.h"
#include "host/release_url.h"
#include "miniz.h"

namespace kamata::host::dlss {

namespace fs = std::filesystem;

const Release& pinnedRelease() {
  // From the release asset streamline-sdk-v2.14.16.zip (276016170 bytes, GitHub's digest sha256:32041e51db0cab709a271b72a352281b690c2abbd669a827809401a5dd23956b), its bin/x64 production DLLs
  // (not development/). The offsets, lengths and sizes are the zip's central directory read once; the hashes are of the inflated files (they equal Fukami's installed copies, checked on
  // this PC). A new version changes this table and third_party/streamline together.
  static const Release release{
      "Streamline 2.14.16 (DLSS 310)",
      "https://github.com/NVIDIA-RTX/Streamline/releases/download/v2.14.16/streamline-sdk-v2.14.16.zip",
      276016170u,
      {
          {"sl.interposer.dll", "bin/x64/sl.interposer.dll", 60146344u, 284576u, 284521u, 652928u, "b1d7395aebd7b9722841d64dcf7433680020b6a8e421f851c16d5ba0c2182edf"},
          {"sl.common.dll", "bin/x64/sl.common.dll", 58724729u, 390662u, 390611u, 843904u, "38eea3b4209afc455636ea372b5933d65fcc13becec6c84d101dcfc4d8648f75"},
          {"sl.dlss.dll", "bin/x64/sl.dlss.dll", 59951332u, 195012u, 194963u, 422016u, "18871eea87c90345da97d8109faa81ea7d5840e8d99b51b55b0e46cfa177f84e"},
          {"nvngx_dlss.dll", "bin/x64/nvngx_dlss.dll", 2278945u, 31123415u, 31123363u, 58956912u, "d00b5b0ab29c3ca101b70c3a5ecb3a01b7ef33766a3383a28a18623083e6123e"},
      },
      true};
  return release;
}

std::uint64_t downloadBytes(const Release& release) {
  std::uint64_t total = 0;
  for (const FilePin& pin : release.files) total += pin.length;
  return total;
}

bool installed(const fs::path& dir, const Release& release) {
  std::error_code ec;
  for (const FilePin& pin : release.files)
    if (fs::file_size(dir / pin.name, ec) != pin.size || ec) return false;
  return true;
}

bool verified(const fs::path& dir, const Release& release) {
  if (!installed(dir, release)) return false;
  for (const FilePin& pin : release.files) {
    std::ifstream in(dir / pin.name, std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() != pin.size || sha256Hex(bytes) != pin.sha256) return false;
  }
  return true;
}

// ---- checks ----------------------------------------------------------------

namespace {

std::uint32_t le16(const std::uint8_t* p) { return std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8; }
std::uint32_t le32(const std::uint8_t* p) { return le16(p) | le16(p + 2) << 16; }

std::string narrow(std::wstring_view text) {
  std::string out;
  for (const wchar_t c : text) out.push_back(c < 128 ? static_cast<char>(c) : '?');
  return out;
}

}  // namespace

std::vector<std::uint8_t> unpackEntry(std::span<const std::uint8_t> entry, const FilePin& pin, std::string& why) {
  if (entry.size() != pin.length || entry.size() < 30 || le32(entry.data()) != 0x04034b50u) return why = std::string(pin.name) + ": not a zip entry", std::vector<std::uint8_t>{};
  const std::uint32_t method = le16(entry.data() + 8), nameLength = le16(entry.data() + 26), extraLength = le16(entry.data() + 28);
  const std::string_view name(reinterpret_cast<const char*>(entry.data() + 30), std::min<std::size_t>(nameLength, entry.size() - 30));
  if (name != pin.zipPath || method != 8 || 30u + nameLength + extraLength + pin.compressedSize != pin.length)
    return why = std::string(pin.name) + ": the zip entry is not the pinned one", std::vector<std::uint8_t>{};
  std::vector<std::uint8_t> out(pin.size);
  // Raw deflate, as in a zip (no zlib header: flags 0).
  const std::size_t produced = tinfl_decompress_mem_to_mem(out.data(), out.size(), entry.data() + 30 + nameLength + extraLength, static_cast<std::size_t>(pin.compressedSize), 0);
  if (produced == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED || produced != pin.size) return why = std::string(pin.name) + ": the data does not inflate to the pinned size", std::vector<std::uint8_t>{};
  if (sha256Hex(out) != pin.sha256) return why = std::string(pin.name) + ": SHA-256 differs from the pinned one", std::vector<std::uint8_t>{};
  return out;
}

bool signedByNvidia(const fs::path& file, std::string& why) {
  WINTRUST_FILE_INFO info{};
  info.cbStruct = sizeof info;
  info.pcwszFilePath = file.c_str();
  WINTRUST_DATA data{};
  data.cbStruct = sizeof data;
  data.dwUIChoice = WTD_UI_NONE;
  // No revocation fetch: the pinned SHA-256 already names the exact file; the signature says it is NVIDIA's and intact.
  data.fdwRevocationChecks = WTD_REVOKE_NONE;
  data.dwUnionChoice = WTD_CHOICE_FILE;
  data.pFile = &info;
  data.dwStateAction = WTD_STATEACTION_VERIFY;
  data.dwProvFlags = WTD_REVOCATION_CHECK_NONE;
  GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
  const LONG status = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
  bool nvidia = false;
  if (status == ERROR_SUCCESS) {
    CRYPT_PROVIDER_DATA* provider = WTHelperProvDataFromStateData(data.hWVTStateData);
    CRYPT_PROVIDER_SGNR* signer = provider ? WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) : nullptr;
    if (signer && signer->csCertChain > 0 && signer->pasCertChain && signer->pasCertChain[0].pCert) {
      wchar_t organisation[256] = {};
      CertGetNameStringW(signer->pasCertChain[0].pCert, CERT_NAME_ATTR_TYPE, 0, const_cast<char*>(szOID_ORGANIZATION_NAME), organisation, 256);
      nvidia = std::wstring_view(organisation) == L"NVIDIA Corporation";
      if (!nvidia) why = narrow(file.filename().native()) + ": signed by \"" + narrow(organisation) + "\", not NVIDIA";
    } else {
      why = narrow(file.filename().native()) + ": no signer certificate";
    }
  } else {
    char code[16];
    std::snprintf(code, sizeof code, "0x%08lX", static_cast<unsigned long>(status));
    why = narrow(file.filename().native()) + ": no valid signature (" + code + ")";
  }
  data.dwStateAction = WTD_STATEACTION_CLOSE;
  WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
  return nvidia;
}

bool streamlineLoaded() { return GetModuleHandleW(L"sl.interposer.dll") != nullptr; }

bool nvidiaAdapterPresent() {
  IDXGIFactory1* factory = nullptr;
  try {
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory) return false;
  } catch (...) {   // dxgi.dll is delay-loaded: on a system without it the program's failure hook (delay_load_hook.cpp) throws here, and no DXGI is no NVIDIA adapter
    return false;
  }
  bool found = false;
  IDXGIAdapter1* adapter = nullptr;
  for (UINT i = 0; !found && SUCCEEDED(factory->EnumAdapters1(i, &adapter)); ++i) {
    DXGI_ADAPTER_DESC1 desc{};
    if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) found = desc.VendorId == 0x10DE;
    adapter->Release();
  }
  factory->Release();
  return found;
}

// ---- HTTPS -----------------------------------------------------------------

namespace {

// Only the release assets' hosts, over HTTPS (host/release_url.h `trustedHost`): asked of and followed to, nothing else.
bool trustedRequest(const Url& url) { return downloadAllowed(url, {}); }

// What one session of the fetcher keeps between the pieces: the connection's settings, and the download host's URL for the zip after GitHub's redirect.
struct Session {
  std::unique_ptr<live::HttpSession> http;
  std::optional<Url> location;

  // GitHub's release URL answers with a redirect to a signed, short-lived URL on its download host: followed once, with a one-byte range, and kept.
  bool resolve(const Release& release, std::string& why) {
    const std::optional<Url> start = parseUrl(release.url);
    if (!start) return why = "refused URL " + std::string(release.url) + " (HTTPS to GitHub only)", false;
    live::GetOptions options;
    options.range = "bytes=0-0";
    options.skipBody = true;
    const live::HttpReply reply = http->getFollowing(*start, options, {}, 3, trustedRequest);
    if (!reply.ok) return why = reply.why, false;
    if (reply.status != 206) return why = "the release download answered HTTP " + std::to_string(reply.status), false;
    location = reply.finalUrl;
    return true;
  }
};

}  // namespace

bool trustedUrl(std::string_view url) {
  const std::optional<Url> parts = parseUrl(url);
  return parts && trustedRequest(*parts);
}

Fetch httpsFetch(const Release& release) {
  auto state = std::make_shared<Session>();
  return [state, &release](std::uint64_t offset, std::uint64_t length, std::vector<std::uint8_t>& out, std::string& why, const std::function<bool(std::uint64_t)>& received) {
    if (!state->http) {
      // A generic agent: no name, version or machine detail of the player's.
      state->http = std::make_unique<live::HttpSession>("Kamata (DLSS add-on)", live::HttpTimeouts{});
      if (!state->http->opened()) {
        state->http.reset();
        return why = "WinHTTP did not start", false;
      }
    }
    if (!state->location && !state->resolve(release, why)) return false;
    const std::string span = std::to_string(offset) + "-" + std::to_string(offset + length - 1);
    const std::string range = "bytes=" + span;
    live::GetOptions options;
    options.range = range;
    options.onlyStatus = 206;
    out.clear();
    out.reserve(length);
    bool tooMuch = false, cancelled = false;
    const live::HttpSink sink = [&](const std::uint8_t* bytes, std::size_t size) {
      if (out.size() + size > length) return tooMuch = true, false;
      out.insert(out.end(), bytes, bytes + size);
      if (received && !received(size)) return cancelled = true, false;
      return true;
    };
    const live::HttpReply reply = state->http->getFollowing(*state->location, options, sink, 0, trustedRequest);
    if (tooMuch) return why = "the download host sent more than asked", false;
    if (cancelled) return why = "cancelled", false;
    if (!reply.ok) return why = reply.why, false;
    if (reply.status != 206) return why = "the download host did not answer the range (HTTP " + std::to_string(reply.status) + ")", false;
    // The range asked of the file of the pinned size, nothing else.
    if (reply.contentRange != "bytes " + span + "/" + std::to_string(release.zipSize)) return why = "the download host answered another range or another file", false;
    if (out.size() != length) return why = "the download ended early", false;
    return true;
  };
}

// ---- install ---------------------------------------------------------------

namespace {

class RealFileOps final : public FileOps {
 public:
  bool move(const fs::path& from, const fs::path& to, bool replace, std::string& why) const override {
    if (MoveFileExW(from.c_str(), to.c_str(), (replace ? MOVEFILE_REPLACE_EXISTING : 0) | MOVEFILE_WRITE_THROUGH)) return true;
    why = std::to_string(GetLastError());
    return false;
  }
};

}  // namespace

const FileOps& realFileOps() {
  static const RealFileOps ops;
  return ops;
}

Result install(const fs::path& dir, const Release& release, const Fetch& fetch, const std::function<bool(const Progress&)>& progress, const FileOps& ops) {
  Progress p{0, downloadBytes(release)};
  bool cancelled = false;
  const auto received = [&](std::uint64_t bytes) {
    p.done += bytes;
    cancelled = progress && !progress(p);
    return !cancelled;
  };
  if (progress && !progress(p)) return {Result::Status::cancelled, "cancelled"};

  std::vector<std::vector<std::uint8_t>> files;
  for (const FilePin& pin : release.files) {
    std::vector<std::uint8_t> entry;
    std::string why;
    if (!fetch(pin.offset, pin.length, entry, why, received)) return cancelled ? Result{Result::Status::cancelled, "cancelled"} : Result{Result::Status::failed, std::string(pin.name) + ": " + why};
    std::vector<std::uint8_t> data = unpackEntry(entry, pin, why);
    if (data.empty()) return {Result::Status::failed, why};
    files.push_back(std::move(data));
  }

  // Written and checked beside the folder's files first; moved in only when all of them passed.
  std::error_code ec;
  fs::create_directories(dir, ec);
  const fs::path staging = dir / ".download";
  fs::remove_all(staging, ec);
  fs::create_directories(staging, ec);
  if (ec) return {Result::Status::failed, "could not create " + narrow(staging.native()) + ": " + ec.message()};
  const auto fail = [&](std::string why) {
    fs::remove_all(staging, ec);
    return Result{Result::Status::failed, std::move(why)};
  };
  for (std::size_t i = 0; i < files.size(); ++i) {
    const fs::path file = staging / release.files[i].name;
    {
      std::ofstream out(file, std::ios::binary | std::ios::trunc);
      out.write(reinterpret_cast<const char*>(files[i].data()), static_cast<std::streamsize>(files[i].size()));
      if (!out.good()) return fail("could not write " + narrow(file.native()));
    }
    if (const core::Status flushed = flushFileToDisk(file); !flushed.ok()) return fail(flushed.error);   // on the disk before it is moved into the game's folder (D1244)
    std::string why;
    if (release.checkSignature && !signedByNvidia(file, why)) return fail(why);
  }
  // All or nothing: a file already there is moved aside first, and any failure puts every one back (the staging folder then goes).
  const fs::path aside = dir / ".old";
  fs::remove_all(aside, ec);
  fs::create_directories(aside, ec);
  std::vector<std::size_t> movedAside, movedIn;
  const auto rollBack = [&] {
    for (const std::size_t i : movedIn) fs::remove(dir / release.files[i].name, ec);
    for (const std::size_t i : movedAside) {
      std::string ignored;
      ops.move(aside / release.files[i].name, dir / release.files[i].name, true, ignored);
    }
    fs::remove_all(aside, ec);
  };
  for (std::size_t i = 0; i < release.files.size(); ++i) {
    const FilePin& pin = release.files[i];
    if (fs::exists(dir / pin.name, ec)) {
      std::string why;
      if (!ops.move(dir / pin.name, aside / pin.name, true, why)) {
        rollBack();
        return fail("could not move the old " + std::string(pin.name) + " aside (" + why + ")");
      }
      movedAside.push_back(i);
    }
    std::string why;
    if (!ops.move(staging / pin.name, dir / pin.name, false, why)) {
      rollBack();
      return fail("could not move " + std::string(pin.name) + " into " + narrow(dir.native()) + " (" + why + ")");
    }
    movedIn.push_back(i);
  }
  fs::remove_all(aside, ec);
  fs::remove_all(staging, ec);
  return {Result::Status::ok, "installed " + std::string(release.version)};
}

// ---- the launcher's step ---------------------------------------------------

Step settle(const fs::path& dir, const Release& release, const Fetch& fetch, const std::function<bool(const std::string&, const std::string&)>& ask, bool nvidia,
            const std::function<bool(const Progress&)>& progress, const FileOps& ops) {
  Step step;
  if (installed(dir, release)) {
    step.ready = true;
    return step;
  }
  if (!nvidia) {
    step.note = "DLAA needs an NVIDIA graphics card, and none was found: the own TAA is used";
    return step;
  }
  const std::uint64_t megabytes = (downloadBytes(release) + (1u << 20) - 1) >> 20;
  const std::string text = "DLAA, the anti-aliasing you chose, needs NVIDIA's DLSS files, and they are not in " + narrow(dir.native()) +
                           ".\n\nDownload them now? About " + std::to_string(megabytes) + " MB from NVIDIA's " + std::string(release.version) +
                           " release on GitHub, each file checked against its fixed SHA-256 and NVIDIA's signature before it is kept. They are NVIDIA's and under NVIDIA's licence (" +
                           std::string(kLicenceUrl) + ").\n\nChoosing No keeps the game's own anti-aliasing (TAA) instead.";
  if (!ask || !ask("Kamata: DLSS files for DLAA", text)) {
    step.note = "DLAA was chosen and its files were not downloaded (answered no): the own TAA is used";
    return step;
  }
  const Result result = install(dir, release, fetch, progress, ops);
  if (result.status == Result::Status::ok) {
    step.ready = true;
    step.note = "DLSS files: " + result.message + " into " + narrow(dir.native());
  } else {
    step.note = std::string("DLSS files not installed (") + (result.status == Result::Status::cancelled ? "cancelled" : result.message) + "): the own TAA is used";
  }
  return step;
}

}  // namespace kamata::host::dlss
