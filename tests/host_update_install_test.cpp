// The updater with no network (docs/status/update-check.md): the URLs and which hosts a download may go to, the package's zip read from memory (stored and deflated entries, a wrong CRC, a missing or encrypted entry), and
// the swap of the program's files in a folder of its own, with the player's files beside them left alone.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "check.h"
#include "host/release_url.h"
#include "host/update_check.h"
#include "host/update_install.h"
#include "host/update_zip.h"

int g_failures = 0;

namespace {

using namespace kamata::host;
namespace fs = std::filesystem;

void urls() {
  const std::optional<Url> github = parseUrl("https://GitHub.com/danisandoval/Kamata/releases/download/v1.0.2/x.zip?token=a#frag");
  CHECK(github && github->https && github->host == "github.com" && github->port == 443 && github->path == "/danisandoval/Kamata/releases/download/v1.0.2/x.zip?token=a");
  const std::optional<Url> local = parseUrl("http://localhost:8123");
  CHECK(local && !local->https && local->host == "localhost" && local->port == 8123 && local->path == "/");
  CHECK(parseUrl("https://github.com?x=1")->path == "/?x=1");
  CHECK(!parseUrl("ftp://github.com/x") && !parseUrl("github.com/x") && !parseUrl("https://") && !parseUrl("https://user@github.com/x"));
  CHECK(!parseUrl("https://github.com:0/x") && !parseUrl("https://github.com:99999/x") && !parseUrl("https://git hub.com/x") && !parseUrl("https://github.com:80a/x"));

  // The hosts a download may go to: HTTPS to GitHub's release hosts, nothing else.
  const auto allowed = [](const char* text, const char* testBase = nullptr) {
    const std::optional<Url> url = parseUrl(text);
    return url && downloadAllowed(*url, testBase ? parseUrl(testBase) : std::nullopt);
  };
  CHECK(allowed("https://github.com/x") && allowed("https://objects.githubusercontent.com/x") && allowed("https://release-assets.githubusercontent.com/x?sp=r"));
  CHECK(!allowed("http://github.com/x"));                         // not HTTPS
  CHECK(!allowed("https://evil.example.com/x") && !allowed("https://github.com.evil.example/x") && !allowed("https://raw.githubusercontent.com/x"));
  CHECK(!allowed("https://localhost/x"));
  // With a test base only that host, over HTTP.
  CHECK(allowed("http://localhost:8123/a", "http://localhost:8123"));
  CHECK(!allowed("https://localhost/a", "http://localhost:8123") && !allowed("https://github.com/x", "http://localhost:8123") && !allowed("http://127.0.0.1:8123/a", "http://localhost:8123"));
  CHECK(!allowed("http://localhost:9999/a", "http://localhost:8123"));   // the port too

  CHECK(parseTestBase("http://localhost:8123") && parseTestBase("http://127.0.0.1:9") && parseTestBase("http://localhost:8123/"));
  CHECK(!parseTestBase("https://localhost:8123") && !parseTestBase("http://example.com") && !parseTestBase("http://localhost.evil.example") && !parseTestBase("http://localhost:8123/x") && !parseTestBase(""));
}

// ---- A zip built here ----

std::uint32_t crc32(const std::string& data) {
  std::uint32_t crc = 0xffffffffu;
  for (const char c : data) {
    crc ^= static_cast<unsigned char>(c);
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}

struct Member {
  std::string name;
  std::string data;            // the inflated bytes (for the CRC and the size)
  std::string stored;          // what the zip holds (the data itself, or its raw deflate)
  unsigned method = 0;         // 0 stored, 8 deflated
  unsigned flags = 0;
  std::optional<std::uint32_t> crcOverride;
  std::optional<std::uint32_t> sizeOverride;         // the inflated size the directory states
  std::optional<unsigned> nameLengthOverride;        // the name length the directory states
  std::optional<std::uint32_t> localOverride;        // the local header's offset the directory states
};

void put16(std::string& s, unsigned v) {
  s += static_cast<char>(v & 0xff);
  s += static_cast<char>((v >> 8) & 0xff);
}
void put32(std::string& s, std::uint32_t v) {
  put16(s, v & 0xffff);
  put16(s, v >> 16);
}

std::string makeZip(const std::vector<Member>& members) {
  std::string zip, directory;
  for (const Member& m : members) {
    const std::uint32_t crc = m.crcOverride.value_or(crc32(m.data));
    const std::uint32_t local = static_cast<std::uint32_t>(zip.size());
    put32(zip, 0x04034b50u);
    put16(zip, 20), put16(zip, m.flags), put16(zip, m.method), put16(zip, 0), put16(zip, 0x21);
    put32(zip, crc), put32(zip, static_cast<std::uint32_t>(m.stored.size())), put32(zip, static_cast<std::uint32_t>(m.data.size()));
    put16(zip, static_cast<unsigned>(m.name.size())), put16(zip, 0);
    zip += m.name + m.stored;
    put32(directory, 0x02014b50u);
    put16(directory, 20), put16(directory, 20), put16(directory, m.flags), put16(directory, m.method), put16(directory, 0), put16(directory, 0x21);
    put32(directory, crc), put32(directory, static_cast<std::uint32_t>(m.stored.size())), put32(directory, m.sizeOverride.value_or(static_cast<std::uint32_t>(m.data.size())));
    put16(directory, m.nameLengthOverride.value_or(static_cast<unsigned>(m.name.size()))), put16(directory, 0), put16(directory, 0), put16(directory, 0), put16(directory, 0);
    put32(directory, 0), put32(directory, m.localOverride.value_or(local));
    directory += m.name;
  }
  const std::uint32_t directoryAt = static_cast<std::uint32_t>(zip.size());
  zip += directory;
  put32(zip, 0x06054b50u);
  put16(zip, 0), put16(zip, 0), put16(zip, static_cast<unsigned>(members.size())), put16(zip, static_cast<unsigned>(members.size()));
  put32(zip, static_cast<std::uint32_t>(directory.size())), put32(zip, directoryAt), put16(zip, 0);
  return zip;
}

// The text below, deflated by zlib at level 9 (raw deflate, as a zip holds it): checked here to inflate to exactly it.
const std::string kReadme = "Kamata README line one, line one, line one, line one.\n"
                            "Kamata README line one, line one, line one, line one.\n"
                            "Kamata README line one, line one, line one, line one.\n";
const unsigned char kReadmeDeflated[] = {0xf3, 0x4e, 0xcc, 0x4d, 0x2c, 0x49, 0x54, 0x08, 0x72, 0x75, 0x74, 0xf1, 0x75, 0x55, 0xc8, 0xc9, 0xcc, 0x4b, 0x55, 0xc8, 0xcf, 0x4b, 0xd5, 0xc1, 0xcb, 0xd2, 0xe3, 0xf2, 0xa6, 0xa3, 0x2e, 0x00};

std::string program(const std::string& tag) { return "MZ" + tag; }

// The four files of a package for `version`, the program stored and the README deflated.
std::vector<Member> packageMembers(const Version& version, const std::string& exeTag) {
  const std::string folder = "Kamata-" + versionText(version) + "/";
  Member exe{folder + "kamata.exe", program(exeTag), program(exeTag), 0};
  Member readme{folder + "README.txt", kReadme, std::string(reinterpret_cast<const char*>(kReadmeDeflated), sizeof kReadmeDeflated), 8};
  Member licence{folder + "LICENSE", "GPL text", "GPL text", 0};
  Member notices{folder + "THIRD_PARTY_NOTICES.txt", "notices " + exeTag, "notices " + exeTag, 0};
  return {exe, readme, licence, notices};
}

void zips() {
  const Version v{1, 0, 2};
  const std::vector<std::string> wanted = packageEntries(v);
  std::vector<ZipEntry> out;
  std::string error;

  // The package: stored and deflated entries, in the order asked, decoys of the player's files in it ignored.
  std::vector<Member> members = packageMembers(v, "new");
  members.push_back(Member{"Kamata-1.0.2/kamata.ini", "decoy", "decoy", 0});
  CHECK(readZip(makeZip(members), wanted, out, error));
  CHECK(out.size() == 4 && out[0].name == wanted[0] && out[0].data == "MZnew" && out[1].data == kReadme && out[2].data == "GPL text" && out[3].data == "notices new");
  std::vector<Member> reversed(members.rbegin(), members.rend());
  CHECK(readZip(makeZip(reversed), wanted, out, error) && out[0].data == "MZnew" && out[1].data == kReadme);   // the order of the zip does not matter

  // A wrong CRC-32, on a stored and on a deflated entry.
  members = packageMembers(v, "new");
  members[0].crcOverride = 1;
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("CRC") != std::string::npos);
  members = packageMembers(v, "new");
  members[1].crcOverride = 1;
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("CRC") != std::string::npos);

  // A missing entry, a twice-held one, an encrypted one, another method, a deflate that is not one, a cut zip.
  members = packageMembers(v, "new");
  members.erase(members.begin() + 2);
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("LICENSE") != std::string::npos);
  members = packageMembers(v, "new");
  members.push_back(members[0]);
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("twice") != std::string::npos);
  members = packageMembers(v, "new");
  members[0].flags = 1;
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("encrypted") != std::string::npos);
  members = packageMembers(v, "new");
  members[2].method = 12;
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("method") != std::string::npos);
  members = packageMembers(v, "new");
  members[1].stored = "garbage that is no deflate stream at all";
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("inflate") != std::string::npos);
  // A directory that lies: an offset past the end, a name longer than the directory, a stored entry whose two sizes differ, wanted entries that inflate to more than 128 MiB together.
  members = packageMembers(v, "new");
  members[0].localOverride = 0xffffff00u;
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("local header") != std::string::npos);
  members = packageMembers(v, "new");
  members[0].nameLengthOverride = 60000;
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("directory") != std::string::npos);
  members = packageMembers(v, "new");
  members[2].stored = "short";
  members[2].data = "longer than stored";
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("two sizes") != std::string::npos);
  members = packageMembers(v, "new");
  for (int k = 0; k < 3; ++k) members[k].sizeOverride = 60u << 20;   // each under the entry's 64 MiB, together 180 MiB
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("more than") != std::string::npos);
  members = packageMembers(v, "new");
  members[0].sizeOverride = (64u << 20) + 1;
  CHECK(!readZip(makeZip(members), wanted, out, error) && error.find("too large") != std::string::npos);
  const std::string whole = makeZip(packageMembers(v, "new"));
  CHECK(!readZip(whole.substr(0, whole.size() - 30), wanted, out, error));
  CHECK(!readZip("PK", wanted, out, error) && !readZip(std::string(100, 'x'), wanted, out, error) && !readZip("", wanted, out, error));
  CHECK(!readZip(makeZip(packageMembers(v, "new")), packageEntries({1, 0, 3}), out, error));   // another version's folder: nothing there
}

// ---- The swap ----

std::string readAll(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void writeAll(const fs::path& file, const std::string& text) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << text;
}

// A fresh folder holding an old program, the old files of the package and the player's files.
fs::path makeInstall(const std::string& name) {
  const fs::path folder = fs::temp_directory_path() / ("kamata_update_test_" + name);
  std::error_code ec;
  fs::remove_all(folder, ec);
  fs::create_directories(folder);
  writeAll(folder / "kamata.exe", program("old"));
  writeAll(folder / "README.txt", "old readme");
  writeAll(folder / "LICENSE", "old licence");
  writeAll(folder / "THIRD_PARTY_NOTICES.txt", "old notices");
  writeAll(folder / "kamata.ini", "[kamata]\nupdate_notified = 1.0.1\n");
  writeAll(folder / "career.kcar", "the player's career");
  writeAll(folder / "last_race.krpl", "the last race");
  writeAll(folder / "kamata.log", "log");
  fs::create_directories(folder / "disc");
  writeAll(folder / "disc" / "file.bin", "disc data");
  fs::create_directories(folder / "dlss");
  writeAll(folder / "dlss" / "nvngx_dlss.dll", "dlss data");
  return folder;
}

void checkPlayersFiles(const fs::path& folder) {
  CHECK(readAll(folder / "kamata.ini") == "[kamata]\nupdate_notified = 1.0.1\n");
  CHECK(readAll(folder / "career.kcar") == "the player's career");
  CHECK(readAll(folder / "last_race.krpl") == "the last race");
  CHECK(readAll(folder / "kamata.log") == "log");
  CHECK(readAll(folder / "disc" / "file.bin") == "disc data");
  CHECK(readAll(folder / "dlss" / "nvngx_dlss.dll") == "dlss data");
}

std::vector<ZipEntry> readPackage(const Version& version, const std::string& exeTag) {
  std::vector<ZipEntry> entries;
  std::string error;
  CHECK(readZip(makeZip(packageMembers(version, exeTag)), packageEntries(version), entries, error));
  return entries;
}

void swaps() {
  const Version v{1, 0, 2};
  std::vector<std::string> notes;
  std::string error;

  // The happy path: the program, the readme, the licence and the notices replaced; the old program set aside as .old; the player's files untouched.
  fs::path folder = makeInstall("happy");
  CHECK(installUpdate(folder / "kamata.exe", readPackage(v, "new"), notes, error));
  CHECK(notes.empty());
  CHECK(readAll(folder / "kamata.exe") == "MZnew" && readAll(folder / "kamata.exe.old") == "MZold" && !fs::exists(folder / "kamata.exe.new"));
  CHECK(readAll(folder / "README.txt") == kReadme && readAll(folder / "LICENSE") == "GPL text" && readAll(folder / "THIRD_PARTY_NOTICES.txt") == "notices new");
  checkPlayersFiles(folder);

  // The next start removes what the update left, quietly (and a file that is not there is no failure).
  writeAll(folder / "kamata.exe.new", "half");
  CHECK(removeUpdateLeftovers(folder / "kamata.exe"));
  CHECK(!fs::exists(folder / "kamata.exe.old") && !fs::exists(folder / "kamata.exe.new") && readAll(folder / "kamata.exe") == "MZnew");
  CHECK(removeUpdateLeftovers(folder / "kamata.exe"));
  checkPlayersFiles(folder);

  // An older update's .old in the way is replaced.
  writeAll(folder / "kamata.exe.old", "MZolder");
  CHECK(installUpdate(folder / "kamata.exe", readPackage({1, 0, 3}, "newer"), notes, error));
  CHECK(readAll(folder / "kamata.exe") == "MZnewer" && readAll(folder / "kamata.exe.old") == "MZnew");

  // A program that is not one (no "MZ"): refused before anything is touched.
  folder = makeInstall("notmz");
  std::vector<ZipEntry> bad = readPackage(v, "new");
  bad[0].data = "<html>not found</html>";
  CHECK(!installUpdate(folder / "kamata.exe", bad, notes, error) && error.find("not one") != std::string::npos);
  CHECK(readAll(folder / "kamata.exe") == "MZold" && !fs::exists(folder / "kamata.exe.new") && !fs::exists(folder / "kamata.exe.old") && readAll(folder / "README.txt") == "old readme");
  checkPlayersFiles(folder);

  // Entries missing from the list: refused.
  folder = makeInstall("short");
  std::vector<ZipEntry> few = readPackage(v, "new");
  few.pop_back();
  CHECK(!installUpdate(folder / "kamata.exe", few, notes, error) && readAll(folder / "kamata.exe") == "MZold");

  // The folder cannot take the new program (its .new name is taken by a folder): the old program stays, with nothing set aside.
  folder = makeInstall("blocked");
  fs::create_directories(folder / "kamata.exe.new" / "inside");
  CHECK(!installUpdate(folder / "kamata.exe", readPackage(v, "new"), notes, error));
  CHECK(readAll(folder / "kamata.exe") == "MZold" && !fs::exists(folder / "kamata.exe.old") && readAll(folder / "README.txt") == "old readme");
  checkPlayersFiles(folder);

  // The renames' failures through the seam (the first moves the program aside, the second puts the new one in place, the third puts the old one back).
  const auto failing = [](std::vector<int> failAt) {
    auto count = std::make_shared<int>(0);
    return RenameFn([failAt, count](const fs::path& from, const fs::path& to, std::error_code& ec) {
      if (std::find(failAt.begin(), failAt.end(), ++*count) != failAt.end()) ec = std::make_error_code(std::errc::permission_denied);
      else fs::rename(from, to, ec);
    });
  };
  folder = makeInstall("aside");
  CHECK(!installUpdate(folder / "kamata.exe", readPackage(v, "new"), notes, error, failing({1})) && error.find("moved aside") != std::string::npos);
  CHECK(readAll(folder / "kamata.exe") == "MZold" && !fs::exists(folder / "kamata.exe.old") && !fs::exists(folder / "kamata.exe.new") && readAll(folder / "README.txt") == "old readme");
  folder = makeInstall("inplace");
  CHECK(!installUpdate(folder / "kamata.exe", readPackage(v, "new"), notes, error, failing({2})) && error.find("put in place") != std::string::npos && error.find("by hand") == std::string::npos);
  CHECK(readAll(folder / "kamata.exe") == "MZold" && !fs::exists(folder / "kamata.exe.new") && readAll(folder / "README.txt") == "old readme");   // rolled back
  folder = makeInstall("noback");
  CHECK(!installUpdate(folder / "kamata.exe", readPackage(v, "new"), notes, error, failing({2, 3})) && error.find("kamata.exe.old") != std::string::npos && error.find("by hand") != std::string::npos);
  CHECK(readAll(folder / "kamata.exe.old") == "MZold" && !fs::exists(folder / "kamata.exe.new"));   // the old program is where the message says
  checkPlayersFiles(folder);

  // Another file that cannot be replaced (a folder in the README's place) is a note, not a failed update.
  folder = makeInstall("note");
  fs::remove(folder / "README.txt");
  fs::create_directories(folder / "README.txt" / "inside");
  notes.clear();
  CHECK(installUpdate(folder / "kamata.exe", readPackage(v, "new"), notes, error));
  CHECK(notes.size() == 1 && notes[0].find("README.txt") != std::string::npos);
  CHECK(readAll(folder / "kamata.exe") == "MZnew" && readAll(folder / "LICENSE") == "GPL text");
  checkPlayersFiles(folder);

  std::error_code ec;
  for (const char* name : {"happy", "notmz", "short", "blocked", "aside", "inplace", "noback", "note"}) fs::remove_all(fs::temp_directory_path() / (std::string("kamata_update_test_") + name), ec);
}

}  // namespace

int main() {
  urls();
  zips();
  swaps();
  std::printf(g_failures == 0 ? "host_update_install: ok\n" : "host_update_install: FAILED\n");
  return g_failures == 0 ? 0 : 1;
}
