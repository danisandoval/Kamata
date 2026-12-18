#include "host/update_check.h"

#include <utility>

namespace kamata::host {

namespace {

// One decimal part of a version: 1 to 9 digits (so that it fits an unsigned without a check), nothing else.
bool readPart(std::string_view text, unsigned& out) {
  if (text.empty() || text.size() > 9) return false;
  unsigned value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return false;
    value = value * 10 + static_cast<unsigned>(c - '0');
  }
  out = value;
  return true;
}

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// The index after the string that starts at `from` (a quote), or npos when it never ends. `escaped` tells whether it held a backslash.
std::size_t skipString(std::string_view json, std::size_t from, bool& escaped) {
  escaped = false;
  for (std::size_t i = from + 1; i < json.size(); ++i) {
    if (json[i] == '\\') {
      escaped = true;
      ++i;   // the escaped character is never the closing quote
    } else if (json[i] == '"') {
      return i + 1;
    }
  }
  return std::string_view::npos;
}

// ---- A small JSON reader: enough for GitHub's release answer (objects, arrays, strings, plain values) ----

struct Json {
  enum Kind { Null, Plain, String, Array, Object } kind = Null;
  std::string text;       // a string's value (escapes decoded), or a number's or literal's characters
  std::vector<Json> items;
  std::vector<std::pair<std::string, Json>> members;

  const Json* member(std::string_view key) const {
    for (const auto& [name, value] : members)
      if (name == key) return &value;
    return nullptr;
  }
};

class Reader {
 public:
  explicit Reader(std::string_view text) : s_(text) {}

  bool document(Json& out) {
    if (!value(out, 0)) return false;
    space();
    return i_ == s_.size();
  }

 private:
  void space() {
    while (i_ < s_.size() && isSpace(s_[i_])) ++i_;
  }

  static void utf8(unsigned cp, std::string& out) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xc0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3f));
    } else {
      out += static_cast<char>(0xe0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
      out += static_cast<char>(0x80 | (cp & 0x3f));
    }
  }

  bool string(std::string& out) {
    if (i_ >= s_.size() || s_[i_] != '"') return false;
    ++i_;
    while (i_ < s_.size()) {
      const char c = s_[i_++];
      if (c == '"') return true;
      if (static_cast<unsigned char>(c) < 0x20) return false;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (i_ >= s_.size()) return false;
      const char escape = s_[i_++];
      switch (escape) {
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          if (i_ + 4 > s_.size()) return false;
          unsigned cp = 0;
          for (int k = 0; k < 4; ++k) {
            const char h = s_[i_++];
            cp <<= 4;
            if (h >= '0' && h <= '9') cp |= static_cast<unsigned>(h - '0');
            else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned>(h - 'A' + 10);
            else return false;
          }
          utf8(cp >= 0xd800 && cp <= 0xdfff ? static_cast<unsigned>('?') : cp, out);   // a surrogate half: not needed here
          break;
        }
        default: return false;
      }
    }
    return false;
  }

  bool value(Json& out, int depth) {
    if (depth > 64) return false;
    space();
    if (i_ >= s_.size()) return false;
    const char c = s_[i_];
    if (c == '"') {
      out.kind = Json::String;
      return string(out.text);
    }
    if (c == '{') {
      out.kind = Json::Object;
      ++i_;
      space();
      if (i_ < s_.size() && s_[i_] == '}') return ++i_, true;
      for (;;) {
        space();
        std::string key;
        if (!string(key)) return false;
        space();
        if (i_ >= s_.size() || s_[i_] != ':') return false;
        ++i_;
        Json member;
        if (!value(member, depth + 1)) return false;
        out.members.emplace_back(std::move(key), std::move(member));
        space();
        if (i_ < s_.size() && s_[i_] == ',') {
          ++i_;
          continue;
        }
        if (i_ < s_.size() && s_[i_] == '}') return ++i_, true;
        return false;
      }
    }
    if (c == '[') {
      out.kind = Json::Array;
      ++i_;
      space();
      if (i_ < s_.size() && s_[i_] == ']') return ++i_, true;
      for (;;) {
        Json item;
        if (!value(item, depth + 1)) return false;
        out.items.push_back(std::move(item));
        space();
        if (i_ < s_.size() && s_[i_] == ',') {
          ++i_;
          continue;
        }
        if (i_ < s_.size() && s_[i_] == ']') return ++i_, true;
        return false;
      }
    }
    // A number or a literal: its characters as they are.
    const std::size_t from = i_;
    while (i_ < s_.size() && ((s_[i_] >= '0' && s_[i_] <= '9') || (s_[i_] >= 'a' && s_[i_] <= 'z') || s_[i_] == '-' || s_[i_] == '+' || s_[i_] == '.' || s_[i_] == 'E')) ++i_;
    if (i_ == from) return false;
    out.text = std::string(s_.substr(from, i_ - from));
    out.kind = out.text == "null" ? Json::Null : Json::Plain;
    return true;
  }

  std::string_view s_;
  std::size_t i_ = 0;
};

char lowerAscii(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

}  // namespace

std::optional<Version> parseVersion(std::string_view text) {
  if (!text.empty() && (text.front() == 'v' || text.front() == 'V')) text.remove_prefix(1);
  const std::size_t first = text.find('.');
  if (first == std::string_view::npos) return std::nullopt;
  const std::size_t second = text.find('.', first + 1);
  if (second == std::string_view::npos) return std::nullopt;
  Version version;
  if (!readPart(text.substr(0, first), version.major) || !readPart(text.substr(first + 1, second - first - 1), version.minor) || !readPart(text.substr(second + 1), version.patch)) return std::nullopt;   // a fourth part's dot makes the last one fail
  return version;
}

std::string versionText(const Version& version) { return std::to_string(version.major) + "." + std::to_string(version.minor) + "." + std::to_string(version.patch); }

bool isNewer(const Version& latest, const Version& current) {
  if (latest.major != current.major) return latest.major > current.major;
  if (latest.minor != current.minor) return latest.minor > current.minor;
  return latest.patch > current.patch;
}

std::optional<std::string> extractTagName(std::string_view json) {
  std::size_t i = 0;
  while (i < json.size() && isSpace(json[i])) ++i;
  if (i >= json.size() || json[i] != '{') return std::nullopt;
  int depth = 0;
  char previous = 0;   // the last character that was not white space and not inside a string: '{' or ',' before a string at depth 1 means that the string is a key
  while (i < json.size()) {
    const char c = json[i];
    if (c == '"') {
      bool escaped = false;
      const std::size_t end = skipString(json, i, escaped);
      if (end == std::string_view::npos) return std::nullopt;
      if (depth == 1 && (previous == '{' || previous == ',') && !escaped && json.substr(i + 1, end - i - 2) == "tag_name") {
        std::size_t at = end;
        while (at < json.size() && isSpace(json[at])) ++at;
        if (at >= json.size() || json[at] != ':') return std::nullopt;
        ++at;
        while (at < json.size() && isSpace(json[at])) ++at;
        if (at >= json.size() || json[at] != '"') return std::nullopt;   // null or a number: no tag
        bool valueEscaped = false;
        const std::size_t valueEnd = skipString(json, at, valueEscaped);
        if (valueEnd == std::string_view::npos || valueEscaped) return std::nullopt;
        return std::string(json.substr(at + 1, valueEnd - at - 2));
      }
      previous = '"';
      i = end;
      continue;
    }
    if (c == '{' || c == '[') ++depth;
    if (c == '}' || c == ']') --depth;
    if (!isSpace(c)) previous = c;
    ++i;
  }
  return std::nullopt;
}

std::optional<std::string> extractAssetSha256(std::string_view json, std::string_view name) {
  Json root;
  if (!Reader(json).document(root) || root.kind != Json::Object) return std::nullopt;
  const Json* assets = root.member("assets");
  if (!assets || assets->kind != Json::Array) return std::nullopt;
  for (const Json& asset : assets->items) {
    if (asset.kind != Json::Object) continue;
    const Json* assetName = asset.member("name");
    if (!assetName || assetName->kind != Json::String || assetName->text != name) continue;
    const Json* digest = asset.member("digest");
    constexpr std::string_view kPrefix = "sha256:";
    if (!digest || digest->kind != Json::String || digest->text.size() != kPrefix.size() + 64 || digest->text.compare(0, kPrefix.size(), kPrefix) != 0) return std::nullopt;
    std::string hex = digest->text.substr(kPrefix.size());
    for (char& c : hex) {
      c = lowerAscii(c);
      if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return std::nullopt;
    }
    return hex;
  }
  return std::nullopt;
}

std::string assetName(const Version& version) { return "Kamata-" + versionText(version) + "-win64.zip"; }

std::string assetPath(const Version& version) { return "/danisandoval/Kamata/releases/download/v" + versionText(version) + "/" + assetName(version); }

const std::vector<std::string>& updatedFiles() {
  static const std::vector<std::string> files = {"kamata.exe", "README.txt", "LICENSE", "THIRD_PARTY_NOTICES.txt"};
  return files;
}

std::vector<std::string> packageEntries(const Version& version) {
  std::vector<std::string> entries;
  for (const std::string& file : updatedFiles()) entries.push_back("Kamata-" + versionText(version) + "/" + file);
  return entries;
}

bool updateInPlace(const InPlaceFacts& facts) {
  std::string name = facts.exeFileName;
  for (char& c : name) c = lowerAscii(c);
  return facts.hasDigest && name == "kamata.exe" && facts.folderWritable;
}

std::optional<Version> updateToOffer(const UpdateQuestion& question) {
  if (!question.enabled || !question.latestTag) return std::nullopt;
  const std::optional<Version> latest = parseVersion(*question.latestTag);
  if (!latest || !isNewer(*latest, question.current)) return std::nullopt;
  if (const std::optional<Version> told = parseVersion(question.notified); told && !isNewer(*latest, *told)) return std::nullopt;   // asked about this release (or a later one) already
  return latest;
}

}  // namespace kamata::host
