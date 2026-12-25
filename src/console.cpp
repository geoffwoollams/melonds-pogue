#include "console.h"

#include "audio.h"
#include "microphone.h"
#include "roms.h"
#include "wireless.h"

#include <NDS.h>
#include <NDSCart.h>
#include <Args.h>
#include <GBACart.h>
#include <GPU_OpenGL.h>
#include <GPU_Soft.h>
#include <SPI_Firmware.h>
#include <Savestate.h>

#include <algorithm>
#include <cstring>
#include <ctime>

namespace pogue::console {

namespace {

using namespace melonDS;

std::unique_ptr<NDS> s_console;
bool s_hardware;
int s_scale = 1;

Firmware::Language Language(const std::string& code)
{
  static constexpr std::pair<const char*, Firmware::Language> ALL[] = {
    {"ja", Firmware::Japanese}, {"en", Firmware::English}, {"fr", Firmware::French}, {"de", Firmware::German},
    {"it", Firmware::Italian},  {"es", Firmware::Spanish}, {"zh", Firmware::Chinese}};
  for (const auto& [name, language] : ALL)
    if (code == name) return language;
  return Firmware::English;
}

// The settings a player would have made when they turned the console on for the first time
Firmware MakeFirmware(const Start& start)
{
  Firmware firmware(0);
  // The two copies have an update counter each, so both get the same
  for (Firmware::UserData& data : firmware.GetUserData())
  {
    std::fill(std::begin(data.Nickname), std::end(data.Nickname), u'\0');
    data.NameLength = u16(std::min<size_t>(start.player.size(), 10));
    std::copy_n(start.player.begin(), data.NameLength, data.Nickname);
    data.MessageLength = 0;
    std::fill(std::begin(data.Message), std::end(data.Message), u'\0');
    const Firmware::Language language = Language(start.language);
    const bool chinese = language == Firmware::Chinese;
    data.Settings = u16((data.Settings & ~Firmware::Reserved) | (chinese ? Firmware::English : language));
    if (chinese)
    {
      data.ExtendedSettings.Unknown0 = 1;
      data.ExtendedSettings.ExtendedLanguage = language;
      data.ExtendedSettings.SupportedLanguageMask = 0x7F;
    }
    data.FavoriteColor = u8(start.colour);
    data.BirthdayMonth = u8(start.birth_month), data.BirthdayDay = u8(start.birth_day);
  }
  auto& header = firmware.GetHeader();
  if (Language(start.language) == Firmware::Chinese) header.ConsoleType = Firmware::iQueDS;
  std::copy(start.address.begin(), start.address.end(), header.MacAddr.begin());
  header.UpdateChecksum();
  firmware.UpdateChecksums();
  return firmware;
}

} // namespace

bool Load(Start start)
{
  Game& game = *start.game;
  s_hardware = start.hardware;
  NDSCart::NDSCartArgs cartridge;
  if (!start.save.empty())
  {
    cartridge.SRAMLength = u32(start.save.size());
    cartridge.SRAM = std::make_unique<u8[]>(start.save.size());
    std::copy(start.save.begin(), start.save.end(), cartridge.SRAM.get());
  }
  if (game.homebrew && !start.sdcard.empty()) cartridge.SDCard = FATStorageArgs{start.sdcard.string(), 128u << 20, false, std::nullopt};
  auto cart = NDSCart::ParseROM(std::move(game.data.data), u32(game.data.size), nullptr, std::move(cartridge));
  game.data = {};
  if (!cart) return false;

  NDSArgs args;
  args.Firmware = MakeFirmware(start);
  if (!start.recompiler) args.JIT = std::nullopt;
  args.OutputSampleRate = audio::RATE;
  args.Interpolation = AudioInterpolation::None;
  s_console = std::make_unique<NDS>(std::move(args), nullptr);
  NDS& nds = *s_console;
  NDS::Current = &nds;
  if (start.hardware) nds.SetRenderer(std::make_unique<GLRenderer>(nds, false));
  else nds.SetRenderer(std::make_unique<SoftRenderer>(nds));
  if (start.hardware && !dynamic_cast<GLRenderer*>(&nds.GetRenderer()))
  {
    Log("error the graphics card can't draw this console's picture");
    s_console = nullptr;
    return false;
  }
  SetScale(start.hardware ? start.scale : 1);
  nds.SetNDSCart(std::move(cart));
  if (start.rumble) nds.SetGBACart(GBACart::LoadAddon(GBAAddon_RumblePak, nullptr));
  nds.Reset();
  SetClock();
  nds.SetupDirectBoot(fs::path(game.path).filename().string());
  nds.Start();
  nds.ReleaseScreen();
  return true;
}

void SetScale(int scale)
{
  s_scale = scale;
  RendererSettings settings{};
  settings.ScaleFactor = scale;
  settings.Threaded = true;
  settings.HiresCoordinates = true;
  settings.BetterPolygons = false;
  s_console->GetRenderer().SetRenderSettings(settings);
}

void Unload()
{
  if (!s_console) return;
  s_console->Stop();
  NDS::Current = nullptr;
  s_console = nullptr;
}

bool Loaded() { return bool(s_console); }

void RunFrame(const Held& held)
{
  NDS& nds = *s_console;
  nds.SetKeyMask(~uint32_t(held.buttons) & 0xFFF);
  if (held.touched) nds.TouchScreen(u16(std::clamp(held.x, 0, WIDTH - 1)), u16(std::clamp(held.y, 0, HEIGHT - 1)));
  else nds.ReleaseScreen();
  for (Renderer& renderer = nds.GetRenderer(); renderer.NeedsShaderCompile();)
  {
    int done, all;
    renderer.ShaderCompileStep(done, all);
  }
  wireless::Frame();
  nds.RunFrame();
  static int16_t samples[2 * 2048];
  while (const int count = nds.SPU.ReadOutput(samples, 2048)) audio::Add(samples, size_t(count));
}

double Rate() { return 33513982.0 / 560190.0; }

Picture GetPicture()
{
  Picture picture;
  void *upper = nullptr, *lower = nullptr;
  if (!s_console) return picture;
  if (s_console->GPU.GetFramebuffers(&upper, &lower)) picture.upper = static_cast<uint32_t*>(upper), picture.lower = static_cast<uint32_t*>(lower);
  else picture.texture = *static_cast<GLuint*>(upper), picture.width = WIDTH * s_scale, picture.height = HEIGHT * s_scale;
  return picture;
}

bool UpperIsMain() { return !s_console || s_console->PowerControl9 >> 15 & 1; }

void SetLid(bool closed)
{
  if (s_console && closed != s_console->IsLidClosed()) s_console->SetLidClosed(closed);
}

bool LidClosed() { return s_console && s_console->IsLidClosed(); }

void SetClock()
{
  const std::time_t now = std::time(nullptr);
  std::tm time;
  localtime_r(&now, &time);
  s_console->RTC.SetDateTime(std::clamp(time.tm_year + 1900, 2000, 2099), time.tm_mon + 1, time.tm_mday, time.tm_hour, time.tm_min, std::min(time.tm_sec, 59));
}

std::vector<uint8_t> SaveState()
{
  Savestate state;
  if (state.Error || !s_console->DoSavestate(&state) || state.Error) return {};
  state.Finish();
  const auto* data = static_cast<const uint8_t*>(state.Buffer());
  return {data, data + state.Length()};
}

bool LoadState(std::vector<uint8_t>& data)
{
  Savestate state(data.data(), u32(data.size()), false);
  if (state.Error || !s_console->DoSavestate(&state) || state.Error) return false;
  SetClock();
  return true;
}

const uint8_t* Save(size_t* size)
{
  *size = s_console ? s_console->GetNDSSaveLength() : 0;
  return s_console ? s_console->GetNDSSave() : nullptr;
}

bool HasStopped() { return s_console && !s_console->IsRunning(); }

} // namespace pogue::console
