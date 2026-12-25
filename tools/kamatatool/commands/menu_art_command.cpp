#include "commands/menu_art_command.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "assets/executable_image.h"
#include "assets/game_files.h"
#include "assets/image_string.h"
#include "assets/menu/menu_art.h"
#include "assets/menu/menu_blocks.h"
#include "command.h"
#include "core/hash.h"
#include "core/png_writer.h"
#include "menu/trace_reader.h"
#include "expectations.h"

namespace kamata::tool {
namespace {

constexpr const char* kUsage = "usage: kamatatool menu-art <disc> [--trace menu.kmtr] [--out folder] [--sources] [--threads N] [--expect key=value]...\n";

struct Options {
  std::string disc, out, trace;
  bool sources = false;   // K8 R7: print the sources that write each of the menus' sprites and fonts (entry/section:sheet), as the race rows are printed
  unsigned threads = 1;   // --threads N: the sources played on N threads (the art and its digest are the same for every N)
  Expectations expectations;
};

bool parse(std::span<const std::string_view> args, Options& options) {
  if (args.empty()) return false;
  options.disc = std::string(args[0]);
  for (std::size_t i = 1; i < args.size(); ++i) {
    if (args[i] == "--out" && i + 1 < args.size()) {
      options.out = std::string(args[++i]);
    } else if (args[i] == "--sources") {
      options.sources = true;
    } else if (args[i] == "--threads" && i + 1 < args.size()) {
      const std::string value(args[++i]);
      char* end = nullptr;
      const unsigned long n = std::strtoul(value.c_str(), &end, 10);
      if (value.empty() || *end != '\0' || n == 0 || n > 64) return false;
      options.threads = static_cast<unsigned>(n);
    } else if (args[i] == "--trace" && i + 1 < args.size()) {
      options.trace = std::string(args[++i]);
    } else if (args[i] == "--expect" && i + 1 < args.size()) {
      if (!options.expectations.add(args[++i])) return false;
    } else {
      return false;
    }
  }
  return true;
}


// The calls of a trace in the form the checks read: every call of every tick in order, with its integer arguments (and the returned word when the trace holds it: version 2).
struct TraceFunction {
  std::uint32_t address = 0;
  std::uint8_t ints = 0;
};
struct TraceCall {
  std::uint32_t function = 0;
  std::vector<std::uint32_t> words;
  bool hasReturn = false;
  std::uint32_t v0 = 0;
};
struct TraceTick {
  std::vector<TraceCall> calls;
};
struct LoadedTrace {
  std::vector<TraceFunction> functions;
  std::vector<TraceTick> ticks;
  std::int32_t functionAt(std::uint32_t address) const {
    for (std::size_t i = 0; i < functions.size(); ++i) {
      if (functions[i].address == address) return static_cast<std::int32_t>(i);
    }
    return -1;
  }
};

bool loadTrace(const std::string& path, LoadedTrace& out, std::string& error) {
  menutest::MenuTrace trace;
  if (!trace.open(path, error)) return false;
  std::vector<menutest::TraceTick> ticks;
  menutest::MenuTrace::Before before;
  if (!trace.readSpan(trace.firstTick(), trace.lastTick(), ticks, before, error)) return false;
  for (const menutest::TraceFunction& f : trace.functions()) out.functions.push_back({f.address, f.ints});
  for (const menutest::TraceTick& tick : ticks) {
    TraceTick t;
    for (const menutest::TraceCall& call : tick.calls) t.calls.push_back({call.function, call.ints, call.hasReturn, call.v0});
    out.ticks.push_back(std::move(t));
  }
  return true;
}

// The colour table against a trace. The trace logs a call's arguments, not its result, so the check pairs each colour fetch `0x258048(id)` with the next logged calls (up to `kLookahead` that are not
// fetches): the table's word for `id` should be an integer argument of one of them. A fade lowers a colour's alpha before the draw (`0x257F00`), so a call whose argument equals the word in its red, green
// and blue bytes only is counted apart (alpha-only difference).
struct ColourCheck {
  std::size_t calls = 0, exact = 0, alphaOnly = 0, unmatched = 0, returned = 0;   // `returned`: the fetches whose result the trace holds (version 2), compared exactly
  std::vector<std::uint32_t> idsNeverMatched;
};

ColourCheck checkColours(const LoadedTrace& trace, const assets::MenuColours& colours) {
  constexpr std::size_t kLookahead = 8;
  constexpr std::uint32_t kColourFetch = 0x258048;
  ColourCheck check;
  std::vector<const TraceCall*> calls;
  for (const auto& tick : trace.ticks) {
    for (const auto& call : tick.calls) calls.push_back(&call);
  }
  const std::int32_t fetch = trace.functionAt(kColourFetch);
  if (fetch < 0) return check;
  std::map<std::uint32_t, std::pair<std::size_t, std::size_t>> perId;   // id: calls, calls that matched
  for (std::size_t i = 0; i < calls.size(); ++i) {
    if (static_cast<std::int32_t>(calls[i]->function) != fetch || calls[i]->words.empty()) continue;
    const std::uint32_t id = calls[i]->words[0], want = colours.at(id);
    int best = 2;   // 0 exact, 1 alpha only, 2 none
    if (calls[i]->hasReturn) {   // version 2: the call's own result is in the trace
      ++check.calls;
      ++check.returned;
      const bool same = calls[i]->v0 == want, rgb = (calls[i]->v0 & 0xFFFFFF) == (want & 0xFFFFFF);   // a fade has lowered the alpha of an entry in place
      check.exact += same;
      check.alphaOnly += !same && rgb;
      check.unmatched += !rgb;
      auto& entry = perId[id];
      ++entry.first;
      entry.second += rgb;
      continue;
    }
    for (std::size_t j = i + 1, seen = 0; j < calls.size() && seen < kLookahead && best != 0; ++j) {
      if (static_cast<std::int32_t>(calls[j]->function) == fetch) continue;
      ++seen;
      const TraceFunction& f = trace.functions[calls[j]->function];
      for (std::uint8_t a = 0; a < f.ints; ++a) {
        const std::uint32_t arg = calls[j]->words[a];
        if (arg == want) { best = 0; break; }
        if ((arg & 0xFFFFFF) == (want & 0xFFFFFF)) best = 1;
      }
    }
    ++check.calls;
    check.exact += best == 0;
    check.alphaOnly += best == 1;
    check.unmatched += best == 2;
    auto& entry = perId[id];
    ++entry.first;
    entry.second += best != 2;
  }
  for (const auto& [id, counts] : perId) {
    if (counts.second == 0) check.idsNeverMatched.push_back(id);
  }
  return check;
}

template <class T>
std::uint64_t mix(std::uint64_t digest, const T& value) { return core::fnv1a64(&value, sizeof value, digest); }

// The strings the trace's text calls name: `0x250458(font, x, y, string, colour)`, `0x250720` the same with a shadow, `0x250788(font, string)`. A string argument below the release's range end and at or above its
// start is an address in the executable and is read by `readImageString`; the others are on the stack or built at run time (K8_PLAN.md 3.2) and are counted, not read.
struct TextCheck {
  std::size_t calls = 0, inExecutable = 0, read = 0, failed = 0, distinct = 0;
  std::uint64_t digest = core::kFnvOffset;
};

TextCheck checkText(const LoadedTrace& trace, const assets::ExecutableImage& image, const assets::MenuRelease& release) {
  TextCheck check;
  std::set<std::uint32_t> seen;
  struct Reader { std::uint32_t address; std::size_t stringArgument; };
  const Reader readers[] = {{0x250458, 3}, {0x250720, 3}, {0x250788, 1}};
  for (const auto& tick : trace.ticks) {
    for (const auto& call : tick.calls) {
      const std::uint32_t address = trace.functions[call.function].address;
      for (const Reader& r : readers) {
        if (address != r.address || call.words.size() <= r.stringArgument) continue;
        ++check.calls;
        const std::uint32_t at = call.words[r.stringArgument];
        if (at < release.stringsFirst || at >= release.stringsEnd) continue;
        ++check.inExecutable;
        if (!seen.insert(at).second) { ++check.read; continue; }
        assets::ImageReader reader(image);
        const auto text = assets::readImageString(reader, at);
        if (!text.ok()) { ++check.failed; continue; }
        ++check.read;
        check.digest = mix(check.digest, at);
        check.digest = core::fnv1a64(text.value.data(), text.value.size(), check.digest);
      }
    }
  }
  check.distinct = seen.size();
  return check;
}

// The numbers the art's digest and the report are built from.
struct ArtTotals {
  std::uint64_t digest = core::kFnvOffset;
  std::size_t resolved = 0, ambiguous = 0, unresolved = 0, pictures = 0;
  std::size_t fontsWithPicture = 0;
  std::size_t raceResolved = 0;
};

ArtTotals digestArt(const assets::MenuArt& art, const assets::MenuBlocks& blocks) {
  ArtTotals t;
  for (const std::uint32_t word : art.colours.words) t.digest = mix(t.digest, word);
  for (const assets::MenuSprite& sprite : art.sprites) {
    const assets::SpriteRecord& r = sprite.record;
    t.digest = mix(mix(mix(mix(mix(mix(mix(t.digest, r.texture), r.x), r.y), r.u), r.v), r.width), r.height);
    (sprite.pictures.empty() ? t.unresolved : sprite.pictures.size() == 1 ? t.resolved : t.ambiguous) += 1;
    t.pictures += sprite.pictures.size();
    for (const assets::MenuPicture& p : sprite.pictures) t.digest = mix(mix(t.digest, p.source), p.sheet);
  }
  for (const assets::MenuFont& font : art.fonts) {
    t.fontsWithPicture += font.pictures.empty() ? 0 : 1;
    t.digest = mix(mix(mix(mix(t.digest, font.font.id), font.font.texture), font.font.cellWidth), font.font.cellHeight);
    for (const std::uint8_t a : font.font.advance) t.digest = mix(t.digest, a);
    for (const assets::MenuFontPicture& p : font.pictures) t.digest = mix(mix(mix(t.digest, p.picture.source), p.picture.sheet), p.writtenCharacters);
  }
  for (const assets::RgbaSheet& sheet : art.sheets) {
    t.digest = mix(mix(t.digest, sheet.width), sheet.height);
    t.digest = core::fnv1a64(sheet.rgba.data(), sheet.rgba.size(), t.digest);
  }
  for (const assets::MenuBlockPack& pack : blocks.packs) {
    t.digest = mix(mix(t.digest, pack.entry), pack.sections.size());
    for (const assets::MenuBlockSection& s : pack.sections) t.digest = mix(mix(mix(t.digest, s.bytes), s.relocationCount), s.chain);
  }
  return t;
}

void printColoursSpritesFonts(const assets::MenuArt& art, const ArtTotals& t) {
  std::printf("colours %zu (words 0xE8 %08x, 0xEA %08x, 0xEB %08x)\n", art.colours.words.size(), art.colours.at(0xE8), art.colours.at(0xEA), art.colours.at(0xEB));
  std::printf("sprites %zu: %zu with one picture, %zu with several, %zu with none (%zu pictures)\n", art.sprites.size(), t.resolved, t.ambiguous, t.unresolved, t.pictures);
  std::printf("sprites with no picture:");
  for (std::size_t i = 0; i < art.sprites.size(); ++i) {
    if (art.sprites[i].pictures.empty()) std::printf(" %zu", i);
  }
  std::printf("\n");
  for (const assets::MenuFont& font : art.fonts) {
    std::int32_t best = 0;
    for (const assets::MenuFontPicture& p : font.pictures) best = std::max(best, p.writtenCharacters);
    std::printf("font %d: cell %d x %d, %zu pictures, most glyph cells written %d of %u\n", font.font.id, font.font.cellWidth, font.font.cellHeight, font.pictures.size(), best, assets::kFontCharacters);
  }
}

// The race-side table and sheet (K8 R6): the sources that write each row's cell, as entry/section:sheet. Mixes what it prints into the digest.
void printRacePictures(const assets::MenuArt& art, ArtTotals& t) {
  const auto racePictures = [&](const char* name, std::size_t row, const assets::MenuSprite& sprite) {
    std::printf("%s %zu (%d x %d):", name, row, sprite.record.width, sprite.record.height);
    for (const assets::MenuPicture& p : sprite.pictures) {
      const assets::MenuSource& s = art.sources[static_cast<std::size_t>(p.source)];
      std::printf(" %u/%d:%d", s.entry, s.section, p.sheet);
      t.digest = mix(mix(t.digest, p.source), p.sheet);
    }
    std::printf("\n");
  };
  for (std::size_t i = 0; i < art.raceSprites.size(); ++i) {
    racePictures("race row", i, art.raceSprites[i]);
    t.raceResolved += art.raceSprites[i].pictures.empty() ? 0 : 1;
  }
  racePictures("race sheet", 0, art.raceSheet);
}

// `--sources`: the sources behind the race box, the courses, every sprite and every font.
void printSourceListing(const assets::MenuArt& art) {
  const assets::SpriteRecord& box = art.raceBox;
  std::printf("race box (%d x %d at %d, %d, cell %d, %d, register %016llx), plates:", box.width, box.height, box.x, box.y, box.u, box.v, static_cast<unsigned long long>(box.texture));
  for (const std::int32_t sheet : art.raceBoxPlates) std::printf(" %d", sheet);
  std::printf("\nrace courses (sprite %u + course %% 7):", art.raceCourseSprite);
  for (const std::int32_t sheet : art.raceCourses) std::printf(" %d", sheet);
  std::printf("\nrace course names (sprite %u):", art.raceCourseNameSprite);
  for (const std::int32_t sheet : art.raceCourseNames) std::printf(" %d", sheet);
  std::printf("\n");   // not mixed into the digest: a listing only
  for (std::size_t i = 0; i < art.sprites.size(); ++i) {
    const assets::MenuSprite& sprite = art.sprites[i];
    std::printf("sprite %zu (%d x %d at %d, %d):", i, sprite.record.width, sprite.record.height, sprite.record.x, sprite.record.y);
    for (const assets::MenuPicture& p : sprite.pictures) {
      const assets::MenuSource& s = art.sources[static_cast<std::size_t>(p.source)];
      std::printf(" %u/%d:%d", s.entry, s.section, p.sheet);
    }
    std::printf("\n");
  }
  for (const assets::MenuFont& font : art.fonts) {
    std::printf("font %d sources:", font.font.id);
    for (const assets::MenuFontPicture& p : font.pictures) {
      const assets::MenuSource& s = art.sources[static_cast<std::size_t>(p.picture.source)];
      std::printf(" %u/%d:%d(%d)", s.entry, s.section, p.picture.sheet, p.writtenCharacters);
    }
    std::printf("\n");
  }
}

void printBlockPacks(const assets::MenuBlocks& blocks) {
  for (const assets::MenuBlockPack& pack : blocks.packs) {
    std::size_t relocated = 0, bytes = 0;
    for (const assets::MenuBlockSection& s : pack.sections) { relocated += s.relocationCount > 0 ? 1 : 0; bytes += s.bytes; }
    std::printf("entry %u: %zu sections, %zu bytes, %zu with a relocation table\n", pack.entry, pack.sections.size(), bytes, relocated);
  }
}

// The checks against a trace (`--trace`): fills both and prints their lines. False (with the reason printed) when the trace cannot be loaded.
bool checkAgainstTrace(const std::string& path, const assets::MenuArt& art, const assets::ExecutableImage& image, const assets::MenuRelease& release, ColourCheck& colourCheck, TextCheck& textCheck) {
  LoadedTrace trace;
  std::string traceError;
  if (!loadTrace(path, trace, traceError)) { std::fprintf(stderr, "kamatatool: %s\n", traceError.c_str()); return false; }
  colourCheck = checkColours(trace, art.colours);
  std::printf("trace: %zu ticks; %zu colour fetches: %zu equal an argument of a following call, %zu in red, green and blue only (a fade changed the alpha), %zu matched nothing; ids that never matched:", trace.ticks.size(), colourCheck.calls, colourCheck.exact, colourCheck.alphaOnly, colourCheck.unmatched);
  for (const std::uint32_t id : colourCheck.idsNeverMatched) std::printf(" %u", id);
  std::printf("\n");
  textCheck = checkText(trace, image, release);
  std::printf("trace text: %zu calls, %zu name a string of the executable (%zu distinct), %zu of them read, %zu unreadable; digest %s\n", textCheck.calls, textCheck.inExecutable, textCheck.distinct, textCheck.read, textCheck.failed, core::toHex16(textCheck.digest).c_str());
  return true;
}

// Writes every sheet as `sheet-NNNN.png` in `folder`; returns the number that failed to write.
std::uint64_t writeSheets(const std::string& folder, const assets::MenuArt& art) {
  std::uint64_t failures = 0;
  std::filesystem::create_directories(folder);
  for (std::size_t i = 0; i < art.sheets.size(); ++i) {
    const assets::RgbaSheet& sheet = art.sheets[i];
    char name[32];
    std::snprintf(name, sizeof name, "sheet-%04zu.png", i);
    const core::Status s = core::writePng(std::filesystem::path(folder) / name, sheet.width, sheet.height, sheet.rgba);
    if (!s.ok()) { std::fprintf(stderr, "kamatatool: %s\n", s.error.c_str()); ++failures; }
  }
  return failures;
}

}  // namespace

int runMenuArt(std::span<const std::string_view> args) {
  Options options;
  if (!parse(args, options)) { std::fputs(kUsage, stderr); return kExitError; }
  auto game = assets::GameFiles::open(std::filesystem::path(options.disc));
  if (!game.ok()) { std::fprintf(stderr, "kamatatool: %s\n", game.error.c_str()); return kExitError; }
  auto bytes = assets::readWholeFile(game.value->files(), game.value->release().bootExecutable);
  if (!bytes.ok()) { std::fprintf(stderr, "kamatatool: %s\n", bytes.error.c_str()); return kExitError; }
  auto image = assets::ExecutableImage::parse(std::move(bytes.value));
  if (!image.ok()) { std::fprintf(stderr, "kamatatool: %s\n", image.error.c_str()); return kExitError; }

  const auto started = std::chrono::steady_clock::now();
  const auto art = assets::buildMenuArt(*game.value, image.value, options.threads);
  if (!art.ok()) { std::fprintf(stderr, "kamatatool: %s\n", art.error.c_str()); return kExitError; }
  const auto blocks = assets::readMenuBlocks(game.value->archive(), game.value->release().menu);
  if (!blocks.ok()) { std::fprintf(stderr, "kamatatool: %s\n", blocks.error.c_str()); return kExitError; }
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

  ArtTotals totals = digestArt(art.value, blocks.value);
  printColoursSpritesFonts(art.value, totals);
  printRacePictures(art.value, totals);
  if (options.sources) printSourceListing(art.value);
  std::printf("sources %zu, sheets %zu\n", art.value.sources.size(), art.value.sheets.size());
  printBlockPacks(blocks.value);
  std::printf("read in %.2f s, digest %s\n", seconds, core::toHex16(totals.digest).c_str());

  std::uint64_t failures = 0;
  ColourCheck colourCheck;
  TextCheck textCheck;
  if (!options.trace.empty() && !checkAgainstTrace(options.trace, art.value, image.value, game.value->release().menu, colourCheck, textCheck)) return kExitError;
  if (!options.out.empty()) failures = writeSheets(options.out, art.value);

  const auto figure = [&](const std::string& key) -> std::string {
    if (key == "colours") return std::to_string(art.value.colours.words.size());
    if (key == "sprites") return std::to_string(art.value.sprites.size());
    if (key == "sprites_resolved") return std::to_string(totals.resolved + totals.ambiguous);
    if (key == "sprites_ambiguous") return std::to_string(totals.ambiguous);
    if (key == "sprites_unresolved") return std::to_string(totals.unresolved);
    if (key == "race_rows") return std::to_string(art.value.raceSprites.size());
    if (key == "race_rows_resolved") return std::to_string(totals.raceResolved);
    if (key == "race_sheet_pictures") return std::to_string(art.value.raceSheet.pictures.size());
    if (key == "race_box_plates") return std::to_string(std::count_if(art.value.raceBoxPlates.begin(), art.value.raceBoxPlates.end(), [](std::int32_t s) { return s >= 0; }));   // K8 R7
    if (key == "race_courses") return std::to_string(std::count_if(art.value.raceCourses.begin(), art.value.raceCourses.end(), [](std::int32_t s) { return s >= 0; }));
    if (key == "race_course_names") return std::to_string(std::count_if(art.value.raceCourseNames.begin(), art.value.raceCourseNames.end(), [](std::int32_t s) { return s >= 0; }));
    if (key == "fonts") return std::to_string(art.value.fonts.size());
    if (key == "fonts_with_picture") return std::to_string(totals.fontsWithPicture);
    if (key == "sources") return std::to_string(art.value.sources.size());
    if (key == "sheets") return std::to_string(art.value.sheets.size());
    if (key == "digest") return core::toHex16(totals.digest);
    if (key == "text_calls") return std::to_string(textCheck.calls);
    if (key == "text_in_executable") return std::to_string(textCheck.inExecutable);
    if (key == "text_distinct") return std::to_string(textCheck.distinct);
    if (key == "text_unreadable") return std::to_string(textCheck.failed);
    if (key == "text_digest") return core::toHex16(textCheck.digest);
    if (key == "colour_fetches") return std::to_string(colourCheck.calls);
    if (key == "colour_returned") return std::to_string(colourCheck.returned);
    if (key == "colour_exact") return std::to_string(colourCheck.exact);
    if (key == "colour_alpha_only") return std::to_string(colourCheck.alphaOnly);
    if (key == "colour_unmatched") return std::to_string(colourCheck.unmatched);
    if (key == "colour_ids_never_matched") return std::to_string(colourCheck.idsNeverMatched.size());
    return {};
  };
  return options.expectations.check(figure, failures == 0 ? kExitOk : kExitError);
}

}  // namespace kamata::tool
