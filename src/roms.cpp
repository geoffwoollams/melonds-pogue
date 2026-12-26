#include "roms.h"

#include "archive.h"
#include "save.h"

#include <NDS_Header.h>
#include <SDL3/SDL_surface.h>
#include <miniz.h>

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>

namespace pogue {

namespace {

using melonDS::NDSBanner;
using melonDS::NDSHeader;

constexpr size_t HEADER = 0x200; // what all of them have
constexpr size_t MOST_FOUND = 10'000;

bool HasEnding(const std::string& name)
{
  const std::string ending = Lower(fs::path(name).extension().string());
  return ending == ".nds" || ending == ".dsi" || ending == ".srl";
}

bool HasArchiveEnding(const fs::path& path)
{
  const std::string ending = Lower(path.extension().string());
  return ending == ".zip" || ending == ".7z";
}

uint16_t Crc16(const uint8_t* data, size_t size)
{
  uint32_t crc = 0xFFFF;
  for (size_t i = 0; i < size; ++i)
  {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit) crc = crc >> 1 ^ (crc & 1 ? 0xA001 : 0);
  }
  return uint16_t(crc);
}

const char* Region(char letter)
{
  switch (letter)
  {
    case 'J': return "Japan";
    case 'E': case 'T': case 'B': case 'N': return "USA";
    case 'K': return "Korea";
    case 'C': return "China";
    case 'U': return "Australia";
    case 'O': return "USA, Europe";
    case 'A': return "World";
    case 'P': case 'D': case 'F': case 'I': case 'S': case 'H': case 'R': case 'V': case 'W': case 'X': case 'Y': case 'Z': case 'L': case 'M': case 'Q':
      return "Europe";
    default: return "";
  }
}

std::string Trim(std::string text)
{
  while (!text.empty() && uint8_t(text.back()) <= ' ') text.pop_back();
  while (!text.empty() && uint8_t(text.front()) <= ' ') text.erase(0, 1);
  return text;
}

// A banner's title is up to three lines: the name, more of the name, and who made it
std::string Title(const char16_t* title)
{
  std::u16string all;
  for (int i = 0; i < 128 && title[i]; ++i) all += title[i];
  std::vector<std::string> lines;
  std::string text = Utf8(all) + "\n";
  for (size_t at; (at = text.find('\n')) != text.npos; text.erase(0, at + 1))
    if (std::string line = Trim(text.substr(0, at)); !line.empty()) lines.push_back(line);
  if (lines.empty()) return {};
  std::string name = lines[0];
  for (size_t i = 1; i + 1 < lines.size(); ++i) name += (name.back() == ':' || name.back() == '-' ? " " : ": ") + lines[i];
  return name;
}

void ReadBanner(const uint8_t* data, size_t size, Game* game)
{
  static constexpr const char* LANGUAGES[] = {"ja", "en", "fr", "de", "it", "es", "zh", "ko"};
  if (size < offsetof(NDSBanner, ChineseTitle)) return;
  std::vector<uint8_t> copy(data, data + std::min(size, sizeof(NDSBanner)));
  copy.resize(sizeof(NDSBanner));
  const NDSBanner& banner = *reinterpret_cast<const NDSBanner*>(copy.data());
  const int version = banner.Version & 0xFF;
  if (version < 1 || version > 3 || Crc16(banner.Icon, offsetof(NDSBanner, ChineseTitle) - offsetof(NDSBanner, Icon)) != banner.CRC16[0]) return;
  const char16_t* const titles[] = {banner.JapaneseTitle, banner.EnglishTitle, banner.FrenchTitle, banner.GermanTitle,
                                    banner.ItalianTitle, banner.SpanishTitle, banner.ChineseTitle, banner.KoreanTitle};
  for (int i = 0; i < 6 + (version >= 2) + (version >= 3); ++i)
    if (std::string name = Title(titles[i]); !name.empty()) game->names.emplace_back(LANGUAGES[i], name);
  for (const auto& [language, name] : game->names)
    if (language == "en" || game->name.empty()) game->name = name;
  // Tiles of 8 x 8, two dots a byte
  game->icon.resize(32 * 32 * 4);
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < 32; ++x)
    {
      const uint8_t two = banner.Icon[(y / 8 * 4 + x / 8) * 32 + y % 8 * 4 + x % 8 / 2];
      const int index = x & 1 ? two >> 4 : two & 15;
      const uint16_t colour = banner.Palette[index];
      uint8_t* dot = &game->icon[size_t(y * 32 + x) * 4];
      for (int c = 0; c < 3; ++c)
      {
        const int five = colour >> (5 * c) & 31;
        dot[c] = uint8_t(five << 3 | five >> 2);
      }
      dot[3] = index ? 255 : 0;
    }
}

// What is asked of a file or of what an archive had in it: `read` gives a part of it, or less at its end
template <typename Read> bool Describe(Read&& read, size_t size, const std::string& file_name, Game* game, Problem* problem)
{
  const auto wrong = [&](const char* code, const std::string& what) {
    *problem = {code, game->path + " " + what};
    return false;
  };
  std::vector<uint8_t> raw = read(0, sizeof(NDSHeader));
  if (raw.size() < HEADER) return wrong("damaged", "is no Nintendo DS game, or damaged");
  raw.resize(sizeof(NDSHeader));
  const NDSHeader& header = *reinterpret_cast<const NDSHeader*>(raw.data());
  // Changed games often have the old sum, but the logo's is always the same
  if (Crc16(raw.data(), 0x15E) != header.HeaderCRC16 && header.NintendoLogoCRC16 != 0xCF56) return wrong("damaged", "is no Nintendo DS game, or damaged");
  const auto inside = [&](uint64_t at, uint64_t length) { return at >= HEADER && at + length <= size; };
  if (!inside(header.ARM9ROMOffset, header.ARM9Size) || !inside(header.ARM7ROMOffset, header.ARM7Size) ||
      header.ARM9Size > 0x3BFE00 || header.ARM7Size > 0x3BFE00)
    return wrong("damaged", "is damaged: a part of it is missing");
  if ((header.UnitCode & 3) == 3) return wrong("dsi-only", "is for the DSi only, and this plays games for the DS");
  game->homebrew = header.IsHomebrew();
  if (header.BannerOffset >= HEADER && header.BannerOffset < size)
  {
    const std::vector<uint8_t> banner = read(header.BannerOffset, sizeof(NDSBanner));
    ReadBanner(banner.data(), banner.size(), game);
  }
  if (game->name.empty()) game->name = fs::path(file_name).stem().string();
  const std::string code(header.GameCode, 4);
  const bool plain = std::all_of(code.begin(), code.end(), [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); });
  if (plain && !game->homebrew) game->id = code, game->region = Region(code[3]);
  else
  {
    // Homebrew has no code of its own, or one that all of it has
    const std::vector<uint8_t> program = read(header.ARM9ROMOffset, header.ARM9Size);
    char sum[16];
    std::snprintf(sum, sizeof sum, "-%08X", unsigned(mz_crc32(MZ_CRC32_INIT, program.data(), program.size())));
    for (const char c : Lower(game->name))
      if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) game->id += c;
      else if (!game->id.empty() && game->id.back() != '-') game->id += '-';
    while (!game->id.empty() && game->id.back() == '-') game->id.pop_back();
    game->id = (game->id.empty() ? "homebrew" : game->id.substr(0, 40)) + sum;
  }
  return true;
}

Problem NotReadable(const fs::path& path) { return {"missing", path.string() + " can't be read"}; }

} // namespace

std::optional<Game> ReadGame(const fs::path& path, bool whole, Problem* problem)
{
  Game game;
  std::error_code error;
  game.path = fs::absolute(path, error).lexically_normal().string();
  if (archive::Is(path))
  {
    archive::Found found;
    bool good = false;
    if (whole) found = archive::Read(path, HasEnding);
    else
      found.problem = archive::LookInside(path, HasEnding, [&](const std::string& name, size_t size, const archive::Part& read) {
        good = Describe(read, size, name, &game, problem);
      });
    if (found.problem == "several-games") *problem = {"several-games", game.path + " has several games in it"};
    else if (found.problem == "missing") *problem = {"not-ds", game.path + " has no Nintendo DS game in it"};
    else if (!found.problem.empty()) *problem = {"damaged", game.path + " is damaged"};
    if (!found.problem.empty()) return {};
    if (!whole) return good ? std::optional<Game>(std::move(game)) : std::nullopt;
    const auto read = [&](size_t at, size_t length) {
      const size_t from = std::min(at, found.data.size), to = std::min(from + length, found.data.size);
      return std::vector<uint8_t>(found.data.data.get() + from, found.data.data.get() + to);
    };
    if (!Describe(read, found.data.size, found.name, &game, problem)) return {};
    game.data = std::move(found.data);
    return game;
  }
  const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
  const off_t size = file < 0 ? -1 : lseek(file, 0, SEEK_END);
  const auto fill = [&](size_t at, uint8_t* data, size_t length) {
    size_t have = 0;
    while (have < length)
    {
      const ssize_t got = pread(file, data + have, length - have, off_t(at + have));
      if (got <= 0) break;
      have += size_t(got);
    }
    return have;
  };
  const auto read = [&](size_t at, size_t length) {
    std::vector<uint8_t> part(at < size_t(size) ? std::min(length, size_t(size) - at) : 0);
    part.resize(fill(at, part.data(), part.size()));
    return part;
  };
  bool good = size >= 0;
  if (!good) *problem = NotReadable(game.path);
  else if (size_t(size) > archive::MOST) good = false, *problem = {"damaged", game.path + " is too large for a Nintendo DS game"};
  good = good && Describe(read, size_t(size), path.filename().string(), &game, problem);
  if (good && whole)
  {
    game.data = {std::unique_ptr<uint8_t[]>(new uint8_t[size_t(size)]), size_t(size)};
    if (fill(0, game.data.data.get(), game.data.size) != game.data.size) good = false, *problem = NotReadable(game.path);
  }
  if (file >= 0) close(file);
  if (!good) return {};
  return game;
}

std::vector<Game> FindGames(const std::string& path, Problem* problem)
{
  std::error_code error;
  const fs::path at = fs::absolute(path, error);
  *problem = {};
  if (!fs::exists(at, error))
  {
    *problem = {"missing", "there is no " + at.string()};
    return {};
  }
  std::vector<Game> games;
  if (!fs::is_directory(at, error))
  {
    if (auto game = ReadGame(at, false, problem)) games.push_back(std::move(*game));
    return games;
  }
  std::vector<fs::path> files;
  for (fs::recursive_directory_iterator it(at, fs::directory_options::skip_permission_denied, error), end; !error && it != end; it.increment(error))
  {
    std::error_code ignored;
    if ((HasEnding(it->path().string()) || HasArchiveEnding(it->path())) && it->is_regular_file(ignored)) files.push_back(it->path());
    if (files.size() >= MOST_FOUND) break;
  }
  std::sort(files.begin(), files.end());
  Problem last;
  for (const fs::path& file : files)
    if (auto game = ReadGame(file, false, &last)) games.push_back(std::move(*game));
    else if (last.code != "not-ds") Log("%s", last.message.c_str());
  if (games.empty()) *problem = !last.code.empty() ? last : Problem{"not-ds", "there is no Nintendo DS game in " + at.string()};
  return games;
}

std::optional<Game> FindGame(const std::string& path, Problem* problem)
{
  std::error_code error;
  const fs::path at = fs::absolute(path, error);
  // A file is looked at once: unpacking takes long
  if (fs::exists(at, error) && !fs::is_directory(at, error)) return ReadGame(at, true, problem);
  const std::vector<Game> games = FindGames(path, problem);
  if (games.size() == 1) return ReadGame(games[0].path, true, problem);
  if (!games.empty()) *problem = {"several-games", "there are several games in " + path + ": info gives the path of each"};
  return {};
}

int PrintGames(const std::string& path, const std::string& icons)
{
  Problem problem;
  const std::vector<Game> games = FindGames(path, &problem);
  std::error_code error;
  // A folder without games is an answer too
  if (games.empty() && !fs::is_directory(path, error)) return Fail(problem.code.c_str(), problem.message);
  if (!icons.empty()) fs::create_directories(icons, error);
  Json json;
  json.Open('[');
  for (const Game& game : games)
  {
    json.Open('{').Key("path").Text(game.path).Key("system").Text("nds").Key("name").Text(game.name).Key("id").Text(game.id).Key("region").Text(game.region);
    json.Key("names").Open('{');
    for (const auto& [language, name] : game.names) json.Key(language).Text(name);
    json.Close('}');
    if (!icons.empty() && !game.icon.empty())
    {
      const fs::path file = fs::absolute(icons, error) / (game.id + ".png");
      SDL_Surface* picture = SDL_CreateSurfaceFrom(32, 32, SDL_PIXELFORMAT_RGBA32, const_cast<uint8_t*>(game.icon.data()), 32 * 4);
      if (picture && SDL_SavePNG(picture, file.c_str())) json.Key("icon").Text(file.string());
      SDL_DestroySurface(picture);
    }
    json.Key("homebrew").Bool(game.homebrew).Close('}');
  }
  json.Close(']').Print();
  return 0;
}

int PrintSaves(const std::string& path)
{
  Problem problem;
  const std::vector<Game> games = FindGames(path, &problem);
  if (games.empty()) return Fail(problem.code.c_str(), problem.message);
  Json json;
  json.Open('{').Key("saves").Open('[');
  for (const Game& game : games)
    for (const std::string& file : save::Files(game.id)) json.Text(file);
  json.Close(']').Key("shared").Bool(false).Close('}').Print();
  return 0;
}

} // namespace pogue
