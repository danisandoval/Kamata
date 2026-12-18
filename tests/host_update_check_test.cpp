// The launch's update check with no network (docs/status/update-check.md): a release number read, a tag found in GitHub's answer, two numbers compared, and the decision whether to ask the player.
#include <optional>
#include <string>
#include <vector>

#include "check.h"
#include "host/update_check.h"

int g_failures = 0;

namespace {

using namespace kamata::host;

void parsing() {
  CHECK(parseVersion("1.2.3") == std::optional<Version>(Version{1, 2, 3}));
  CHECK(parseVersion("v1.2.3") == std::optional<Version>(Version{1, 2, 3}));
  CHECK(parseVersion("V10.0.25") == std::optional<Version>(Version{10, 0, 25}));
  CHECK(!parseVersion(""));
  CHECK(!parseVersion("v"));
  CHECK(!parseVersion("1.2"));
  CHECK(!parseVersion("1.2.3.4"));
  CHECK(!parseVersion("1.2.3-rc1"));   // a pre-release is never offered
  CHECK(!parseVersion("v1.2.3+build5"));
  CHECK(!parseVersion("1..3"));
  CHECK(!parseVersion("1.2.x"));
  CHECK(!parseVersion("-1.2.3"));
  CHECK(!parseVersion(" 1.2.3"));
  CHECK(!parseVersion("1.2.3 "));
  CHECK(!parseVersion("1.2.99999999999"));   // too long for a part
  CHECK(versionText(Version{1, 10, 0}) == "1.10.0");
}

void tags() {
  CHECK(extractTagName(R"({"tag_name":"v1.2.0"})") == std::optional<std::string>("v1.2.0"));
  CHECK(extractTagName("  {\n  \"url\": \"https://x\",\n  \"tag_name\" :  \"1.2.0\" ,\n  \"name\": \"Kamata\"\n}") == std::optional<std::string>("1.2.0"));
  CHECK(!extractTagName(R"({"name":"Kamata"})"));   // no tag_name
  CHECK(!extractTagName(R"({"tag_name":null})"));
  CHECK(!extractTagName(R"({"tag_name":12})"));
  const std::string slash(1, '\\');   // the escapes are built from it: a backslash and a letter written in the source are read by some compilers inside a raw string
  CHECK(!extractTagName("{\"tag_name\":\"v1." + slash + "u0032.0\"}"));   // an escape in the value: refused
  CHECK(!extractTagName(R"({"tag_name":"v1.2.0)"));          // never ends
  CHECK(!extractTagName("[\"tag_name\"]"));                   // not an object
  CHECK(!extractTagName(""));
  // Escaped content elsewhere does not confuse the scan: a quote and braces inside strings, and a tag_name in a value, in a nested object and in an array are not the key.
  const std::string quoted = "{\"body\":\"a " + slash + "\"tag_name" + slash + "\": " + slash + "\"v9.9.9" + slash + "\" } {\",\"tag_name\":\"v1.3.0\"}";   // an escaped quote inside a string value
  CHECK(extractTagName(quoted) == std::optional<std::string>("v1.3.0"));
  CHECK(extractTagName(R"({"note":"tag_name","tag_name":"v2.0.0"})") == std::optional<std::string>("v2.0.0"));
  CHECK(!extractTagName(R"({"author":{"tag_name":"v9.9.9"},"assets":[{"tag_name":"v8.8.8"}]})"));
  CHECK(extractTagName(R"({"assets":[{"tag_name":"v8.8.8"}],"tag_name":"v1.0.1"})") == std::optional<std::string>("v1.0.1"));
  CHECK(!extractTagName("{\"tag" + slash + "u005fname\":\"v1.0.1\"}"));   // a key with an escape is not the key
}

void comparing() {
  const Version base{1, 0, 0};
  CHECK(isNewer({1, 0, 1}, base) && isNewer({1, 1, 0}, base) && isNewer({2, 0, 0}, base));
  CHECK(!isNewer({1, 0, 0}, base));   // equal
  CHECK(!isNewer({0, 9, 9}, base) && !isNewer({1, 0, 0}, {1, 0, 1}));
  CHECK(isNewer({1, 10, 0}, {1, 9, 0}) && !isNewer({1, 9, 0}, {1, 10, 0}));   // numbers, not text
  CHECK(isNewer({2, 0, 0}, {1, 99, 99}));
}

void deciding() {
  UpdateQuestion q;
  q.current = {1, 0, 0};
  q.latestTag = "v1.1.0";
  CHECK(updateToOffer(q) == std::optional<Version>(Version{1, 1, 0}));
  q.enabled = false;
  CHECK(!updateToOffer(q));   // switched off
  q.enabled = true;
  q.notified = "1.1.0";
  CHECK(!updateToOffer(q));   // asked about this one already
  q.notified = "1.0.5";
  CHECK(updateToOffer(q) == std::optional<Version>(Version{1, 1, 0}));   // asked about an older one only
  q.notified = "1.2.0";
  CHECK(!updateToOffer(q));   // asked about a later one (the release was withdrawn)
  q.notified = "soon";
  CHECK(updateToOffer(q));    // a note that does not read is no note
  q.notified.clear();
  q.latestTag = std::nullopt;
  CHECK(!updateToOffer(q));   // offline: no answer
  q.latestTag = "v1.0.0";
  CHECK(!updateToOffer(q));   // the same release
  q.latestTag = "v0.9.0";
  CHECK(!updateToOffer(q));   // an older one
  q.latestTag = "v1.1.0-rc1";
  CHECK(!updateToOffer(q));   // a pre-release
  q.latestTag = "nightly";
  CHECK(!updateToOffer(q));
}

// A release answer as GitHub gives it: two assets, one with a digest.
std::string answer(const std::string& digest) {
  return R"({"tag_name":"v1.4.0","author":{"name":"Kamata-1.4.0-win64.zip","digest":"sha256:)" + std::string(64, '0') + R"("},"assets":[{"name":"Kamata-1.4.0-source.zip","digest":"sha256:)" + std::string(64, 'b') +
         R"("},{"name":"Kamata-1.4.0-win64.zip","size":42,"digest":)" + digest + R"(,"state":"uploaded"}]})";
}

void assets() {
  const Version v{1, 4, 0};
  CHECK(assetName(v) == "Kamata-1.4.0-win64.zip");
  CHECK(assetPath(v) == "/danisandoval/Kamata/releases/download/v1.4.0/Kamata-1.4.0-win64.zip");
  const std::vector<std::string> entries = packageEntries(v);
  CHECK(entries.size() == 4 && entries[0] == "Kamata-1.4.0/kamata.exe" && entries[1] == "Kamata-1.4.0/README.txt" && entries[2] == "Kamata-1.4.0/LICENSE" && entries[3] == "Kamata-1.4.0/THIRD_PARTY_NOTICES.txt");
  const std::string good(64, 'a');
  const std::string name = assetName(v);
  CHECK(extractAssetSha256(answer("\"sha256:" + good + "\""), name) == std::optional<std::string>(good));
  CHECK(extractAssetSha256(answer("\"sha256:" + std::string(64, 'A') + "\""), name) == std::optional<std::string>(std::string(64, 'a')));   // upper case read as lower
  CHECK(extractAssetSha256(answer("\"sha256:" + good + "\""), "Kamata-1.4.0-source.zip") == std::optional<std::string>(std::string(64, 'b')));   // the asset asked for, not the other
  CHECK(!extractAssetSha256(answer("\"sha256:" + good + "\""), "Kamata-1.4.1-win64.zip"));   // no such asset (the author's object of that name is no asset)
  CHECK(!extractAssetSha256(answer("null"), name));                                       // no digest
  CHECK(!extractAssetSha256(answer("\"sha512:" + good + "\""), name));                    // another algorithm
  CHECK(!extractAssetSha256(answer("\"sha256:" + good.substr(1) + "\""), name));          // too short
  CHECK(!extractAssetSha256(answer("\"sha256:" + std::string(64, 'g') + "\""), name));    // not hex
  CHECK(!extractAssetSha256(R"({"tag_name":"v1.4.0"})", name));                           // no assets
  CHECK(!extractAssetSha256("not json", name) && !extractAssetSha256("", name) && !extractAssetSha256("[]", name));
  CHECK(!extractAssetSha256(answer("\"sha256:" + good + "\"") + "x", name));              // trailing text
}

void inPlace() {
  InPlaceFacts facts;
  facts.hasDigest = true;
  facts.exeFileName = "kamata.exe";
  facts.folderWritable = true;
  CHECK(updateInPlace(facts));
  facts.exeFileName = "Kamata.EXE";
  CHECK(updateInPlace(facts));   // any case
  facts.exeFileName = "kamata-console.exe";
  CHECK(!updateInPlace(facts));  // the console build gets the page only
  facts.exeFileName = "kamata.exe";
  facts.hasDigest = false;
  CHECK(!updateInPlace(facts));
  facts.hasDigest = true;
  facts.folderWritable = false;
  CHECK(!updateInPlace(facts));
  facts.folderWritable = true;
  CHECK(updateInPlace(facts));   // all three: in place (under Proton too)
}

}  // namespace

int main() {
  parsing();
  tags();
  comparing();
  deciding();
  assets();
  inPlace();
  std::printf(g_failures == 0 ? "host_update_check: ok\n" : "host_update_check: FAILED\n");
  return g_failures == 0 ? 0 : 1;
}
