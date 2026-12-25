#include "settings.h"

#include <algorithm>
#include <cstdlib>
#include <map>

namespace pogue {

namespace {

struct Setting
{
  const char* name;
  const char* fallback;
  std::vector<const char*> values; // empty: a number from `least` to `most`, or any text if those are both 0
  int least, most;
  const char* about;
};

const std::vector<const char*> SWITCH = {"on", "off"};

const Setting SETTINGS[] = {
  {"screens", "auto", {"auto", "above", "beside", "large", "windows"}, 0, 0,
   "The two screens: one above the other, side by side, one large with the other small beside it, or a window on each of two monitors; "
   "auto: above or beside, by the window's shape. Without it, as last chosen in the menu"},
  {"main_screen", "top", {"top", "bottom"}, 0, 0, "The screen that is large, on the left, or on the main monitor"},
  {"screen_gap", "8", {}, 0, 128, "The gap between the screens, in the console's own dots; on a console it is about 90"},
  {"resolution", "auto", {"auto", "1", "2", "3", "4", "5", "6", "7", "8"}, 0, 0,
   "Times the console's resolution 3D is drawn at; auto fits the display"},
  {"screen", "smooth", {"smooth", "sharp"}, 0, 0, "How the picture is made larger"},
  {"microphone", "off", SWITCH, 0, 0, "Games hear the computer's microphone; a button blows into it either way"},
  {"wireless", "on", SWITCH, 0, 0, "Consoles on this computer, the local network and a VPN find each other by themselves"},
  {"lan_peers", "", {}, 0, 0, "Other computers to look for with wireless that aren't found by themselves: addresses or names, with commas between"},
  {"player_name", "", {}, 0, 0, "The player's name in the console's settings, up to 10 letters; without it one is drawn, and kept"},
  {"language", "auto", {"auto", "en", "ja", "fr", "de", "it", "es", "zh"}, 0, 0, "The language in the console's settings; auto: the menu's, or English"},
  {"birthday", "01-01", {}, 0, 0, "The player's birthday in the console's settings, as MONTH-DAY"},
  {"rumble", "on", SWITCH, 0, 0, "A Rumble Pak is in the console's second slot, and the controller shakes"},
  {"show_fps", "off", SWITCH, 0, 0, "Frames a second in a corner of the picture"},
  {"volume", "last", {}, 0, 100, "0 to 100; without it, as it was last time"},
  {"recompiler", "auto", {"auto", "on", "off"}, 0, 0, "Runs the console's program much faster; auto: for all but homebrew, some of which it breaks"},
  {"renderer", "auto", {"auto", "opengl", "software"}, 0, 0, "auto: the graphics card, or the processor where that can't be used"},
  {"graphics_card", "auto", {"auto", "fast", "saving"}, 0, 0, "With two of them: the fast one, or the one that saves power; auto: the fast one"},
};

bool IsBirthday(const std::string& value)
{
  static constexpr int DAYS[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (value.size() != 5 || value[2] != '-' || value.find_first_not_of("0123456789-") != value.npos) return false;
  const int month = std::atoi(value.c_str()), day = std::atoi(value.c_str() + 3);
  return month >= 1 && month <= 12 && day >= 1 && day <= DAYS[month - 1];
}

std::map<std::string, std::string> g_set;

const Setting* Find(const std::string& name)
{
  for (const Setting& setting : SETTINGS)
    if (name == setting.name) return &setting;
  return nullptr;
}

} // namespace

std::string Set(const std::string& text)
{
  const size_t equals = text.find('=');
  if (equals == text.npos) return "--set takes NAME=VALUE, not " + text;
  const std::string name = text.substr(0, equals), value = text.substr(equals + 1);
  const Setting* setting = Find(name);
  if (!setting) return "there is no setting " + name;
  bool good;
  if (!setting->values.empty()) good = std::any_of(setting->values.begin(), setting->values.end(), [&](const char* v) { return value == v; });
  else if (name == "birthday") good = IsBirthday(value);
  else if (!setting->most)
    good = value.size() <= 2000 && std::none_of(value.begin(), value.end(), [](unsigned char c) { return c < ' ' || c > '~'; });
  else
    good = !value.empty() && value.size() <= 3 && value.find_first_not_of("0123456789") == value.npos &&
           std::atoi(value.c_str()) >= setting->least && std::atoi(value.c_str()) <= setting->most;
  if (!good) return name + " can't be " + (ValidUtf8(value) ? value.substr(0, 40) : "that");
  g_set[name] = value;
  return {};
}

const std::string& Get(const std::string& name)
{
  static const std::string nothing;
  if (const auto it = g_set.find(name); it != g_set.end()) return it->second;
  static std::map<std::string, std::string> fallbacks;
  if (const auto it = fallbacks.find(name); it != fallbacks.end()) return it->second;
  const Setting* setting = Find(name);
  return setting ? fallbacks.emplace(name, setting->fallback).first->second : nothing;
}

bool Given(const std::string& name) { return g_set.count(name); }
bool On(const std::string& name) { return Get(name) == "on"; }
int Number(const std::string& name) { return std::atoi(Get(name).c_str()); }

int PrintSettings()
{
  Json json;
  json.Open('[');
  for (const Setting& setting : SETTINGS)
  {
    json.Open('{').Key("name").Text(setting.name).Key("default").Text(setting.fallback);
    if (setting.values.empty() && !setting.most) json.Key("text").Bool(true);
    else if (setting.values.empty()) json.Key("least").Number(setting.least).Key("most").Number(setting.most);
    else
    {
      json.Key("values").Open('[');
      for (const char* value : setting.values) json.Text(value);
      json.Close(']');
    }
    json.Key("about").Text(setting.about).Close('}');
  }
  // Not for --set: a program that lists it takes this option of launch
  json.Open('{').Key("name").Text("--only-players").Key("default").Text("off").Key("option").Bool(true);
  json.Key("about").Text("Devices that --player doesn't name are ignored, the keyboard and mouse included").Close('}');
  json.Close(']').Print();
  return 0;
}

} // namespace pogue
