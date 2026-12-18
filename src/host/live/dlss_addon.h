#pragma once
// The DLSS add-on of the Windows launcher (K9 AA2). Kamata's DLAA (src/rhi/d3d12/dlss) loads NVIDIA's Streamline and DLSS DLLs from the `dlss` folder of the player's files (beside kamata.exe
// when that folder can be written: host/data_root.h); Kamata ships none of them (the DLSS runtime's licence is not compatible with GPL-3.0 distribution) and the repository holds none. With
// DLAA chosen and the files missing, the player is asked; on yes this fetches the four files from NVIDIA's own Streamline release on GitHub, pinned to one version: only their entries of the
// release zip (HTTP range reads, about 32 MB of 276), each inflated (miniz), its size and SHA-256 checked against the pins in dlss_addon.cpp and its Authenticode signature checked
// (WinVerifyTrust, signer organisation NVIDIA Corporation) before it is moved into the folder. Any failure leaves the folder as it was: the game then uses its own TAA, with the reason logged.
//
// Adapted from Fukami (rrv-recomp) src/app/dlss_addon.{h,cpp} at commit 0512bf73c0429a173b825034da6c78792585907c (file commit 527666aa), authors by git log --follow: Dani Sandoval (the
// commit also carries a Claude co-author trailer). GPL-3.0. The zlib inflate is miniz's, the names and the user agent are Kamata's.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "host/live/https_get.h"

namespace kamata::host::dlss {

// One file of the add-on: where it is in the release zip (its local header's offset and the whole entry's length, header + name + extra + deflate data) and what it must be once inflated.
struct FilePin {
  std::string_view name;      // file name in the dlss folder
  std::string_view zipPath;   // entry name in the zip
  std::uint64_t offset = 0;   // the local file header's offset in the zip
  std::uint64_t length = 0;   // 30 + name + extra + compressed size
  std::uint64_t compressedSize = 0;
  std::uint64_t size = 0;     // inflated size
  std::string_view sha256;
};

struct Release {
  std::string_view version;
  std::string_view url;       // HTTPS; GitHub answers with a redirect to its download host
  std::uint64_t zipSize = 0;
  std::vector<FilePin> files;
  bool checkSignature = true; // the tests' synthetic release turns it off
};

// Streamline 2.14.16 (NVIDIA-RTX/Streamline, 2026-10-16), the version of the headers in third_party/streamline.
const Release& pinnedRelease();
// NVIDIA's licence of the DLSS runtime, shown in the question.
constexpr std::string_view kLicenceUrl = "https://github.com/NVIDIA/DLSS/blob/main/LICENSE.txt";

std::uint64_t downloadBytes(const Release& release);   // the bytes the range reads fetch
// True when every file of the release is in `dir` with its pinned size (the cheap check).
bool installed(const std::filesystem::path& dir, const Release& release);
// True when every file is there with its pinned size AND SHA-256 (read and hashed: about 0.1 s): the check at every start, so a file replaced since the install is not loaded. Streamline checks
// its plugins' signatures when it loads them and the device checks the interposer's before loading it.
bool verified(const std::filesystem::path& dir, const Release& release);
// Whether `url` may be fetched or followed to: HTTPS, and a host of the release assets (github.com and the two hosts its release downloads redirect to: host/release_url.h), nothing else.
bool trustedUrl(std::string_view url);

// ---- pieces (exposed for the tests) ---------------------------------------
using live::sha256Hex;   // host/live/https_get.h: the SHA-256 as 64 lower-case hex digits (shared with the updater)
// The inflated file from one fetched zip entry (local header + data), checked against the pin. Empty + `why` on error.
std::vector<std::uint8_t> unpackEntry(std::span<const std::uint8_t> entry, const FilePin& pin, std::string& why);
// Authenticode: a valid embedded signature whose signer's organisation is NVIDIA Corporation.
bool signedByNvidia(const std::filesystem::path& file, std::string& why);
// True when one of the system's adapters is NVIDIA's (DXGI vendor id 0x10DE): the add-on is offered only there.
bool nvidiaAdapterPresent();
// True when Streamline's interposer is loaded in this process: DLAA not chosen must leave it false (no NVIDIA DLL is ever loaded for TAA or FSR).
bool streamlineLoaded();

// ---- install ---------------------------------------------------------------
struct Progress {
  std::uint64_t done = 0, total = 0;
};
struct Result {
  enum class Status { ok, cancelled, failed } status = Status::failed;
  std::string message;
};
// Reads `length` bytes at `offset` of the release zip into `out`. The default is HTTPS through WinHTTP.
using Fetch = std::function<bool(std::uint64_t offset, std::uint64_t length, std::vector<std::uint8_t>& out, std::string& why, const std::function<bool(std::uint64_t)>& received)>;
Fetch httpsFetch(const Release& release);
// The file operations the install's last stage (moving the checked files into the folder, with the old ones aside) makes: a seam so that a test can fail the Nth move. The real ones use
// MoveFileExW.
class FileOps {
 public:
  virtual ~FileOps() = default;
  // Moves `from` to `to` (replacing a file there when `replace`); false with the system's reason when it cannot.
  virtual bool move(const std::filesystem::path& from, const std::filesystem::path& to, bool replace, std::string& why) const = 0;
};
const FileOps& realFileOps();

// Fetches, checks and installs every file into `dir` (through `dir`\.download, removed afterwards). `progress` returns false to cancel. Nothing in `dir` changes unless every file passed: the
// old files are moved aside and put back when any move fails (`ops`).
Result install(const std::filesystem::path& dir, const Release& release, const Fetch& fetch, const std::function<bool(const Progress&)>& progress, const FileOps& ops = realFileOps());

// ---- the launcher's step ---------------------------------------------------
// What the launcher does when DLAA is chosen: nothing when `dir` holds the files already or there is no NVIDIA adapter (DLAA is then unavailable, said in the log); otherwise it asks the player
// (`ask`: the title and the text, true for yes) and, on yes, installs. Returns a line for the log (empty: nothing to say) and says in `ready` whether the files are there afterwards. A no, a
// cancel or any failure leaves `ready` false: the caller keeps the own TAA. `nvidia` is the adapter test (a seam for the tests).
struct Step {
  bool ready = false;
  std::string note;
};
Step settle(const std::filesystem::path& dir, const Release& release, const Fetch& fetch, const std::function<bool(const std::string& title, const std::string& text)>& ask, bool nvidia,
            const std::function<bool(const Progress&)>& progress = {}, const FileOps& ops = realFileOps());

}  // namespace kamata::host::dlss
