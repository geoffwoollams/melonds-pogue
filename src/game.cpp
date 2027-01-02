#include "game.h"

#include "audio.h"
#include "console.h"
#include "graphics.h"
#include "input.h"
#include "microphone.h"
#include "roms.h"
#include "save.h"
#include "screens.h"
#include "script.h"
#include "settings.h"
#include "states.h"
#include "texts.h"
#include "video.h"
#include "watch.h"
#include "wireless.h"

#include <pogue_overlay_gl.h>
#include <pogue_overlay_sdl3.h>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <ucontext.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <thread>

namespace pogue {

namespace {

constexpr uint64_t SECOND = 1'000'000'000;
constexpr uint64_t MOUSE_IDLE = 3000; // milliseconds

enum Item : uint32_t { SCREENS_ITEM = 1, SWAP_ITEM, LID_ITEM };

std::string s_hang; // for tests: where the main thread gets stuck, as by a mistake in the core or a driver
int s_hang_seconds; // 0: for ever

struct Runner
{
  PogueOverlay* overlay = nullptr;
  PogueOverlaySDL3* helper = nullptr;
  PogueOverlayGL* gl = nullptr;
  std::string name; // for screenshots
  bool running = true, paused = false;
  bool wants_pause = false; // the menu does
  bool menu = true; // there is one
  bool fast = false; // as fast as it goes, without sound: for tests
  bool hardware = false;
  int scale = 1;
  screens::Layout layout = screens::AUTO;
  int first = 0; // the main screen: 0 the upper one
  std::vector<screens::Layout> choices; // in the menu
  bool lid_shown = false;
  uint64_t mouse_at = 0;
  bool mouse_hidden = false;
  int volume = -1; // chosen in the menu, and not in its file yet
  uint64_t state_at = 0; // when the state that is being written was asked for
  int state_held = 0; // milliseconds the game stood still for it

  // How the game keeps to the console's own speed
  uint64_t due = 0;
  bool vsync = false, vsync_failed = false;
  uint64_t measured_at = 0;
  int measured = 0;
  double fps = 0;
  bool longest_reset = true;
  uint64_t longest = 0;
  int off = 0; // seconds in a row that weren't at the display's rate
};
Runner r;

// For a crash's lines in log.txt. Only what a signal handler may do: no printf
char* Put(char* at, const char* text, size_t most = 60)
{
  while (*text && most--) *at++ = *text++;
  return at;
}

char* PutNumber(char* at, uint64_t number, unsigned base = 16)
{
  if (base == 16) at = Put(at, "0x");
  char digits[24];
  int count = 0;
  do digits[count++] = "0123456789abcdef"[number % base]; while (number /= base);
  while (count) *at++ = digits[--count];
  return at;
}

// The signal, where it happened, and each caller's file and place in it, to be looked up in the program as it was built
void WriteCrash(int number, const siginfo_t* info, const void* context)
{
  const char* const name = number == SIGSEGV ? " SIGSEGV" : number == SIGBUS ? " SIGBUS" : number == SIGILL ? " SIGILL"
                           : number == SIGFPE ? " SIGFPE" : " SIGABRT";
  const mcontext_t& registers = static_cast<const ucontext_t*>(context)->uc_mcontext;
#ifdef __aarch64__
  const uint64_t counter = registers.pc;
#else
  const uint64_t counter = registers.gregs[REG_RIP];
#endif
  char line[200];
  char* end = Put(PutNumber(Put(line, "error crashed: signal "), number, 10), name);
  end = PutNumber(Put(end, " at "), counter);
  // (a signal that was sent, as by abort, has no address)
  if (info->si_code > 0) end = PutNumber(Put(end, ", for the address "), reinterpret_cast<uintptr_t>(info->si_addr));
  *end++ = '\n';
  [[maybe_unused]] ssize_t wrote = write(LogFile(), line, size_t(end - line));
  void* callers[40];
  const int count = backtrace(callers, 40);
  for (int i = 0; i < count; ++i)
  {
    Dl_info where{};
    const bool known = dladdr(callers[i], &where) && where.dli_fname;
    const char* file = known ? where.dli_fname : "?";
    for (const char* c = file; *c; ++c)
      if (*c == '/') file = c + 1;
    end = Put(Put(line, "  "), file);
    *end++ = '+';
    end = PutNumber(end, reinterpret_cast<uintptr_t>(callers[i]) - (known ? reinterpret_cast<uintptr_t>(where.dli_fbase) : 0));
    *end++ = ' ';
    end = Put(end, known && where.dli_sname ? where.dli_sname : "", 90);
    *end++ = '\n';
    wrote = write(LogFile(), line, size_t(end - line));
  }
}

void Crashed(int number, siginfo_t* info, void* context)
{
  // A crash while the lines about one are written ends the program at once
  static thread_local volatile std::sig_atomic_t writing;
  if (writing)
  {
    std::signal(number, SIG_DFL);
    raise(number);
    return;
  }
  if (!watch::Ending()) graphics::TryAnother("its driver crashed");
  save::Ending();
  save::WriteInCrash();
  static const char log[] = "error crashed: the game's program stopped by mistake\n";
  static const char json[] = "{\"error\": {\"code\": \"crashed\", \"message\": \"the emulator stopped by mistake\"}}\n";
  [[maybe_unused]] ssize_t wrote = write(LogFile(), log, sizeof log - 1);
  wrote = write(STDOUT_FILENO, json, sizeof json - 1);
  static std::atomic<bool> written;
  if (!written.exchange(true))
  {
    writing = 1;
    // Finding the callers takes the loader's lock: should the crash have left that held, the program still ends
    std::signal(SIGALRM, SIG_DFL);
    alarm(5);
    WriteCrash(number, info, context);
  }
  std::signal(number, SIG_DFL);
  raise(number);
}

void HandleSignals()
{
  struct sigaction end{};
  end.sa_handler = [](int) { watch::End(); };
  for (const int number : {SIGTERM, SIGINT, SIGHUP}) sigaction(number, &end, nullptr);
  struct sigaction late{};
  late.sa_handler = [](int) { if (!watch::Ending()) graphics::TryAnother("its driver doesn't answer"); };
  sigaction(SIGALRM, &late, nullptr);
  // The unwinder is loaded at its first use: that is now, not in the handler
  void* first[1];
  backtrace(first, 1);
  static uint8_t stack[1 << 16];
  const stack_t alternate{stack, 0, sizeof stack};
  sigaltstack(&alternate, nullptr);
  // The core puts one of its own before that for SIGSEGV, and passes on what isn't its
  struct sigaction crash{};
  crash.sa_sigaction = Crashed;
  crash.sa_flags = SA_ONSTACK | SA_NODEFER | SA_SIGINFO;
  for (const int number : {SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL}) sigaction(number, &crash, nullptr);
}

int StoredVolume()
{
  const std::string& chosen = Get("volume");
  if (chosen != "last") return std::atoi(chosen.c_str());
  const auto text = ReadFile(DataFolder() / "volume", 8);
  return text && !text->empty() ? std::clamp(std::atoi(std::string(text->begin(), text->end()).c_str()), 0, 100) : 100;
}

void SetVolume(int percent)
{
  audio::SetVolume(percent);
  if (Get("volume") == "last") r.volume = percent;
}

// Once the player is done with it: a file's way to the disk can take longer than a step of the slider
void KeepVolume()
{
  if (r.volume < 0) return;
  const std::string text = std::to_string(r.volume);
  r.volume = -1;
  WriteFile(DataFolder() / "volume", text.data(), text.size());
}

// ---- the screens

screens::Rect PictureArea()
{
  screens::Rect area;
  pogue_overlay_picture_rect(r.overlay, &area.x, &area.y, &area.width, &area.height);
  return area;
}

// With two windows there is one screen in each
bool TwoWindows() { return video::Other(); }

screens::Places Places()
{
  const screens::Layout layout = TwoWindows() ? screens::WINDOWS : r.layout == screens::WINDOWS ? screens::AUTO : r.layout;
  return screens::Arrange(layout, PictureArea(), Number("screen_gap"), r.first);
}

screens::Places OtherPlaces()
{
  screens::Rect area;
  SDL_GetWindowSizeInPixels(video::Other(), &area.width, &area.height);
  return screens::Other(area, r.first);
}

video::Pointer Pointer()
{
  const input::Held& held = input::Last();
  return {held.pointer, held.touched, held.x, held.y};
}

// For input: the mouse in either window
bool FindDot(SDL_WindowID id, float x, float y, bool clamp, double* dot_x, double* dot_y)
{
  SDL_Window* window = SDL_GetWindowFromID(id);
  if (!window) return false;
  const screens::Rect at = (window == video::Other() ? OtherPlaces() : Places()).lower;
  if (at.width <= 0 || at.height <= 0) return false;
  const double density = SDL_GetWindowPixelDensity(window);
  const double to_x = (x * density - at.x) * console::WIDTH / at.width, to_y = (y * density - at.y) * console::HEIGHT / at.height;
  if (!clamp && (to_x < 0 || to_y < 0 || to_x >= console::WIDTH || to_y >= console::HEIGHT)) return false;
  *dot_x = std::clamp(to_x, 0.0, console::WIDTH - 1.0), *dot_y = std::clamp(to_y, 0.0, console::HEIGHT - 1.0);
  return true;
}

// What the largest screen could have on this monitor, full screen, so that nothing changes with the window's size
int BestScale()
{
  if (!r.hardware) return 1;
  if (const std::string& chosen = Get("resolution"); chosen != "auto") return std::atoi(chosen.c_str());
  screens::Rect all{0, 0, 1920, 1080};
  if (video::Inside()) SDL_GetWindowSizeInPixels(video::Window(), &all.width, &all.height);
  else if (const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(video::Window())))
    all.width = int(float(mode->w) * mode->pixel_density), all.height = int(float(mode->h) * mode->pixel_density);
  const screens::Layout layout = TwoWindows() ? screens::WINDOWS : r.layout == screens::WINDOWS ? screens::AUTO : r.layout;
  return std::clamp(screens::Scale(screens::Arrange(layout, all, Number("screen_gap"), r.first)), 1, 6);
}

void ShowItem(Item id, const std::string& text, const std::vector<const char*>& choices = {}, int chosen = -1)
{
  PogueOverlayItem item{};
  item.id = id;
  item.text = text.c_str();
  item.choices = choices.empty() ? nullptr : choices.data();
  item.choice_count = int32_t(choices.size());
  item.chosen = chosen;
  pogue_overlay_set_item(r.overlay, &item);
}

void ShowScreens()
{
  static constexpr texts::Text TEXTS[] = {texts::AUTOMATIC, texts::ABOVE, texts::BESIDE, texts::LARGE, texts::WINDOWS};
  r.choices = {screens::AUTO, screens::ABOVE, screens::BESIDE, screens::LARGE};
  if (TwoWindows() || video::OtherFits()) r.choices.push_back(screens::WINDOWS);
  std::vector<const char*> names;
  int chosen = 0;
  for (size_t i = 0; i < r.choices.size(); ++i)
  {
    names.push_back(texts::Say(TEXTS[r.choices[i]]));
    if (r.choices[i] == r.layout) chosen = int(i);
  }
  ShowItem(SCREENS_ITEM, texts::Say(texts::SCREENS), names, chosen);
}

void ShowLid()
{
  r.lid_shown = console::LidClosed();
  ShowItem(LID_ITEM, texts::Say(r.lid_shown ? texts::OPEN_LID : texts::CLOSE_LID));
}

fs::path ScreensFile() { return DataFolder() / "screens"; }

// As the settings say, or else as it was chosen last
void ReadScreens()
{
  std::string layout = Get("screens"), first = Get("main_screen");
  if (const auto file = ReadFile(ScreensFile(), 64))
  {
    const std::string text(file->begin(), file->end());
    const size_t space = text.find(' ');
    if (!Given("screens")) layout = text.substr(0, space);
    if (!Given("main_screen") && space != text.npos) first = text.substr(space + 1);
  }
  for (int i = 0; i < screens::LAYOUTS; ++i)
    if (layout == screens::NAMES[i]) r.layout = screens::Layout(i);
  r.first = first == "bottom";
}

// After any change: the second window comes or goes
void ApplyScreens()
{
  if (r.layout == screens::WINDOWS) video::OpenOther(r.name);
  else video::CloseOther();
  if (const int scale = BestScale(); scale != r.scale && console::Loaded()) r.scale = scale, console::SetScale(scale), Log("resolution: %d times", scale);
  ShowScreens();
  r.due = 0;
}

void ChooseScreens(screens::Layout layout, int first)
{
  r.layout = layout, r.first = first;
  const std::string text = std::string(screens::NAMES[layout]) + (first ? " bottom" : " top");
  WriteFile(ScreensFile(), text.data(), text.size());
  Log("screens: %s", text.c_str());
  ApplyScreens();
}

void SetLid(bool closed)
{
  if (closed == console::LidClosed()) return;
  Log("lid: %s", closed ? "closed" : "open");
  console::SetLid(closed);
}

void ShowSlot(int slot) { pogue_overlay_set_slot(r.overlay, slot, states::Time(slot)); }

// Once a state's file is written, or `now`. `tell`: the menu, which waits for it
void KeepState(bool now, bool tell)
{
  const auto done = states::Written(now);
  if (!done) return;
  Log("state %d: %s in %d ms, %d of them between two frames", done->slot + 1, done->worked ? "saved" : "error not saved",
      int(SDL_GetTicks() - r.state_at), r.state_held);
  ShowSlot(done->slot);
  if (tell) pogue_overlay_state_result(r.overlay, done->worked);
}

void SaveState(int slot)
{
  KeepState(true, false); // the one before, if the menu didn't wait for it
  r.state_at = SDL_GetTicks();
  const bool worked = states::Save(slot);
  r.state_held = int(SDL_GetTicks() - r.state_at);
  r.measured_at = 0, r.off = 0; // the second in which this held the game up says nothing about the display's rhythm
  if (worked) return;
  Log("state %d: error not saved", slot + 1);
  pogue_overlay_state_result(r.overlay, false);
}

bool LoadState(int slot)
{
  if (wireless::Linked())
  {
    Log("state %d: not loaded while playing with others", slot + 1);
    return false;
  }
  KeepState(true, false);
  const uint64_t start = SDL_GetTicks();
  const bool worked = states::Load(slot);
  r.measured_at = 0, r.off = 0; // the second in which this held the game up says nothing about the display's rhythm
  Log("state %d: %s in %d ms", slot + 1, worked ? "loaded" : "error not loaded", int(SDL_GetTicks() - start));
  return worked;
}

// The two screens as they are in the window, or one above the other if each has a window
bool Shoot(const fs::path& path)
{
  if (!TwoWindows()) return video::SaveScreenshot(Places(), path);
  const int gap = Number("screen_gap"), scale = std::max(screens::Scale(Places()), 1);
  return video::SaveScreenshot(screens::Arrange(screens::ABOVE, {0, 0, console::WIDTH * scale, (console::HEIGHT * 2 + gap) * scale}, gap, 0), path);
}

bool Screenshot()
{
  const char* folder = SDL_GetUserFolder(SDL_FOLDER_SCREENSHOTS);
  if (!folder) folder = SDL_GetUserFolder(SDL_FOLDER_PICTURES);
  const fs::path in = folder ? fs::path(folder) : DataFolder() / "screenshots";
  std::error_code error;
  fs::create_directories(in, error);
  char time[32];
  const std::time_t now = std::time(nullptr);
  std::strftime(time, sizeof time, " %Y-%m-%d %H-%M-%S", std::localtime(&now));
  std::string name = r.name.substr(0, 200);
  while (!ValidUtf8(name)) name.pop_back();
  for (char& c : name)
    if (c == '/' || uint8_t(c) < ' ') c = '_';
  if (name.empty() || name[0] == '.') name = "Nintendo DS" + name;
  fs::path path = in / (name + time + ".png");
  for (int i = 2; fs::exists(path, error); ++i) path = in / (name + time + " " + std::to_string(i) + ".png");
  return Shoot(path);
}

void DoActions()
{
  PogueOverlayAction action;
  while (pogue_overlay_sdl3_next_action(r.helper, &action))
  {
    switch (action.type)
    {
      case POGUE_OVERLAY_MENU_OPENED:
        input::LetGo();
        save::Flush();
        break;
      case POGUE_OVERLAY_MENU_CLOSED: input::TakeUp(); break;
      case POGUE_OVERLAY_SET_PAUSED:
        r.wants_pause = action.a;
        break;
      case POGUE_OVERLAY_SAVE_STATE: SaveState(action.a); break;
      case POGUE_OVERLAY_LOAD_STATE: pogue_overlay_state_result(r.overlay, LoadState(action.a)); break;
      case POGUE_OVERLAY_SET_VOLUME: SetVolume(action.a); break;
      case POGUE_OVERLAY_SCREENSHOT: pogue_overlay_screenshot_result(r.overlay, Screenshot()); break;
      case POGUE_OVERLAY_HOST_ITEM:
        if (action.a == SCREENS_ITEM && action.b >= 0 && size_t(action.b) < r.choices.size()) ChooseScreens(r.choices[size_t(action.b)], r.first);
        else if (action.a == SWAP_ITEM) ChooseScreens(r.layout, !r.first);
        else if (action.a == LID_ITEM) SetLid(!console::LidClosed());
        pogue_overlay_close(r.overlay);
        break;
      case POGUE_OVERLAY_QUIT: r.running = false; break;
      default: break;
    }
  }
}

void DoEvent(SDL_Event event)
{
  // Controllers come and go whether or not the menu is open
  if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED) input::Event(event);
  if (!input::Ours(event)) return;
  // The second window is closed with the game, and its keys are the first one's
  if (SDL_Window* other = video::Other(); other && event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST &&
                                          event.window.windowID == SDL_GetWindowID(other))
  {
    if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) r.running = false;
    return;
  }
  if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) event.key.windowID = SDL_GetWindowID(video::Window());
  if (event.type == SDL_EVENT_MOUSE_MOTION)
  {
    r.mouse_at = SDL_GetTicks();
    if (r.mouse_hidden) SDL_ShowCursor(), r.mouse_hidden = false;
  }
  // Another display can have another rate
  if (event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED || event.type == SDL_EVENT_WINDOW_FOCUS_GAINED ||
      event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN)
    r.vsync_failed = false, r.due = 0, r.measured_at = 0;
  if (event.type == SDL_EVENT_KEY_DOWN && (event.key.scancode == SDL_SCANCODE_F11 ||
                                           (event.key.scancode == SDL_SCANCODE_RETURN && event.key.mod & SDL_KMOD_ALT)))
  {
    if (!event.key.repeat && !video::Inside()) SDL_SetWindowFullscreen(video::Window(), !(SDL_GetWindowFlags(video::Window()) & SDL_WINDOW_FULLSCREEN));
    return;
  }
  if (event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN)
    if (video::Other()) SDL_SetWindowFullscreen(video::Other(), event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN);
  // A monitor came or went
  if (event.type == SDL_EVENT_DISPLAY_ADDED || event.type == SDL_EVENT_DISPLAY_REMOVED)
  {
    if (!video::OtherFits()) video::CloseOther();
    ApplyScreens();
  }
  if (pogue_overlay_sdl3_event(r.helper, &event)) return;
  if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) r.running = false;
  // While the menu has them, nothing goes to the game
  if (pogue_overlay_has_input(r.overlay)) return;
  if (event.type != SDL_EVENT_GAMEPAD_ADDED && event.type != SDL_EVENT_GAMEPAD_REMOVED) input::Event(event);
}

void HangHere(const char* place)
{
  if (s_hang != place) return;
  s_hang.clear();
  Log("hang: %s", place);
  const uint64_t until = SDL_GetTicks() + uint64_t(s_hang_seconds) * 1000;
  while (SDL_GetTicks() < until || !s_hang_seconds) {}
}

void Draw()
{
  int width, height;
  SDL_GetWindowSizeInPixels(video::Window(), &width, &height);
  const video::Pointer pointer = Pointer();
  if (TwoWindows()) video::DrawOther(OtherPlaces(), pointer);
  video::Draw(Places(), pointer, [] { HangHere("draw"); }, [&] {
    if (On("show_fps")) video::DrawNumber(PictureArea(), int(std::lround(r.fps)));
    pogue_overlay_gl_draw(r.gl, r.overlay, width, height);
  });
}

// The display's own rhythm is the smoothest, where it is the console's too
void ChooseVsync()
{
  static const bool x11 = std::string_view(SDL_GetCurrentVideoDriver()) == "x11";
  const double display = video::DisplayRate(), times = std::round(display / console::Rate());
  const bool same = times >= 1 && std::abs(display / times / console::Rate() - 1) < 0.007;
  r.vsync = same && !r.vsync_failed && !r.fast && !wireless::Linked();
  // Else the clock decides. X11 without a compositor would show parts of two pictures, and there a hidden window doesn't
  // wait, as it can on Wayland, which never shows parts
  video::SetVsync(r.vsync ? int(times) : x11 && !r.fast);
  Log("pace: %.3f frames a second, the display %.3f, %s", console::Rate(), display, r.vsync ? "with the display" : "by the clock");
}

// One sleep, not one for each millisecond as SDL_DelayPrecise has, nor its loop at the end that keeps the processor busy
void WaitFor(uint64_t nanoseconds)
{
  [[maybe_unused]] static const int prepared = prctl(PR_SET_TIMERSLACK, 1UL); // else the kernel may be 0.05 ms late to save power
  timespec until;
  clock_gettime(CLOCK_MONOTONIC, &until);
  nanoseconds += uint64_t(until.tv_nsec);
  until.tv_sec += time_t(nanoseconds / SECOND), until.tv_nsec = long(nanoseconds % SECOND);
  while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &until, nullptr) == EINTR) {}
}

void Pace()
{
  const uint64_t period = uint64_t(double(SECOND) / console::Rate()), now = SDL_GetTicksNS();
  if (!r.due)
  {
    ChooseVsync();
    r.due = now;
  }
  r.due += period;
  if (r.fast) return;
  // Held up for long: go on from here rather than hurry after it
  if (now > r.due + 4 * period) r.due = now;
  if (r.vsync) return;
  if (now < r.due) WaitFor(r.due - now);
}

void MeasurePace()
{
  const uint64_t now = SDL_GetTicksNS();
  static uint64_t last;
  if (last && !r.longest_reset && now - last > 3 * SECOND)
  {
    // The whole program was stopped (SIGSTOP), or the computer: that says nothing about the display, and the console's clock is behind
    Log("carried on after %.0f seconds", double(now - last) / SECOND);
    if (!wireless::Linked()) console::SetClock();
    r.longest_reset = true, r.measured_at = 0, r.due = 0;
  }
  if (!r.longest_reset) r.longest = std::max(r.longest, now - last);
  r.longest_reset = false;
  last = now;
  if (!r.measured_at) r.measured_at = now, r.measured = 0;
  else if (++r.measured, now - r.measured_at >= SECOND)
  {
    r.fps = double(r.measured) * SECOND / double(now - r.measured_at);
    // The display doesn't keep the rate it said, or a hidden window is held back. One second says nothing about it: the first
    // frames don't wait, and loading a state holds one up
    r.off = r.vsync && std::abs(r.fps / console::Rate() - 1) > 0.02 ? r.off + 1 : 0;
    if (r.off >= 2)
    {
      Log("warning pace: %.2f frames a second with the display", r.fps);
      r.vsync_failed = true;
      r.due = 0, r.off = 0;
    }
    r.measured_at = now, r.measured = 0;
  }
}

// For tests: what the player does while the main thread is stuck, and so can't run the script
void DoLater(const std::string& what, double seconds)
{
  static std::string action;
  action = what;
  SDL_AddTimer(Uint32(seconds * 1000), [](void*, SDL_TimerID, Uint32) -> Uint32 {
    SDL_Event event{};
    const SDL_WindowID window = SDL_GetWindowID(video::Window());
    if (action == "close")
    {
      event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
      event.window.windowID = window;
      SDL_PushEvent(&event);
    }
    else if (action == "button")
    {
      int width, height;
      SDL_GetWindowSize(video::Window(), &width, &height);
      for (const bool down : {true, false})
      {
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.windowID = window;
        event.button.button = SDL_BUTTON_LEFT;
        event.button.down = down;
        event.button.x = float(width - 10), event.button.y = 10;
        SDL_PushEvent(&event);
      }
    }
    else if (action == "keys")
      for (const SDL_Scancode code : {SDL_SCANCODE_LSHIFT, SDL_SCANCODE_ESCAPE})
      {
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.windowID = window;
        event.key.scancode = code;
        event.key.mod = SDL_KMOD_LSHIFT;
        event.key.down = true;
        SDL_PushEvent(&event);
      }
    return 0;
  }, nullptr);
}

void DoScript(const std::vector<std::string>& words)
{
  const std::string &what = words[0], &value = words.size() > 1 ? words[1] : what;
  const int number = std::atoi(value.c_str());
  if (what == "quit") r.running = false;
  else if (what == "shot") Shoot(value);
  else if (what == "window")
  {
    Draw();
    video::SaveWindow(value);
  }
  else if (what == "save") SaveState(number - 1);
  else if (what == "load") LoadState(number - 1);
  else if (what == "other") video::SaveOther(OtherPlaces(), Pointer(), value);
  else if (what == "lid") SetLid(value == "closed");
  else if (what == "swap") ChooseScreens(r.layout, !r.first);
  else if (what == "screens")
  {
    for (int i = 0; i < screens::LAYOUTS; ++i)
      if (value == screens::NAMES[i]) ChooseScreens(screens::Layout(i), r.first);
  }
  else if (what == "size" && words.size() > 2) SDL_SetWindowSize(video::Window(), number, std::atoi(words[2].c_str()));
  // The mouse at a dot of the lower screen: down, move, up
  else if (what == "pen" && words.size() > 1)
  {
    const screens::Places places = TwoWindows() ? OtherPlaces() : Places();
    const screens::Rect at = places.lower.width ? places.lower : Places().lower;
    SDL_Window* window = TwoWindows() && places.lower.width ? video::Other() : video::Window();
    const float density = SDL_GetWindowPixelDensity(window);
    static float x, y;
    if (words.size() > 3)
      x = (float(at.x) + (std::strtof(words[2].c_str(), nullptr) + 0.5f) * float(at.width) / console::WIDTH) / density,
      y = (float(at.y) + (std::strtof(words[3].c_str(), nullptr) + 0.5f) * float(at.height) / console::HEIGHT) / density;
    SDL_Event event{};
    if (value == "move")
    {
      event.type = SDL_EVENT_MOUSE_MOTION;
      event.motion.windowID = SDL_GetWindowID(window), event.motion.x = x, event.motion.y = y, event.motion.state = SDL_BUTTON_LMASK;
    }
    else
    {
      event.type = value == "down" ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
      event.button.windowID = SDL_GetWindowID(window), event.button.button = SDL_BUTTON_LEFT, event.button.down = value == "down";
      event.button.x = x, event.button.y = y;
    }
    SDL_PushEvent(&event);
  }
  else if (what == "fast") r.fast = value == "on", r.due = 0;
  else if (what == "menu") pogue_overlay_open(r.overlay);
  else if (what == "crash")
  {
    const auto write = [](uintptr_t address) { *reinterpret_cast<volatile int*>(address) = 0; };
    // A signal that was sent, an address no processor has (no page fault), a thread that runs no console, or an ordinary fault
    if (value == "sent") raise(SIGSEGV);
    else if (value == "wild") write(uintptr_t(1) << 63);
    else if (value == "thread") std::thread(write, 0).join();
    else write(0);
  }
  else if (what == "term") raise(SIGTERM);
  else if (what == "hang")
  {
    if (value == "sound") audio::Hang(), Log("hang: sound");
    else if (value == "disk") save::Hang(), Log("hang: disk");
    else s_hang = value, s_hang_seconds = words.size() > 2 ? std::atoi(words[2].c_str()) : 0;
  }
  else if (what == "later" && words.size() > 2) DoLater(words[2], std::atof(value.c_str()));
  else if (what == "held")
  {
    const input::Held& held = input::Last();
    Log("held: %x, pen %s %.0f %.0f%s, %s%s", unsigned(held.buttons), held.touched ? "down" : "up", held.x, held.y, held.blows ? ", blows" : "",
        pogue_overlay_has_input(r.overlay) ? "menu" : "game", SDL_GetKeyboardFocus() ? "" : ", not in front");
  }
  else if (what == "shake") input::Rumble(16);
  else if (what == "report")
  {
    const audio::Report sound = audio::Measure();
    Log("report: %.2f frames a second, longest %.1f ms; sound waiting %.1f/%.1f/%.1f ms, ran out %d times", r.fps, double(r.longest) / 1e6,
        sound.lowest, sound.average, sound.highest, sound.ran_out);
    r.longest = 0;
    wireless::Report();
  }
  else Log("error script: %s?", what.c_str());
}

// The main thread is stuck, and a second one looks at what the player does. All of it is dealt with as ever if the main
// thread comes back, so this only looks for the wish to end
bool WantsOut(uint64_t stuck)
{
  constexpr uint64_t FROZEN = 10'000; // no disk or driver takes that long, so the menu won't open any more
  constexpr uint64_t FOR_MENU = 2'500;
  constexpr float BAR = 32, BUTTON = 46; // the title bar's, before its scale
  static SDL_Event events[256];
  if (SDL_HasEvent(SDL_EVENT_QUIT) || SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED)) return true;
  const bool keyboard = input::HasKeyboard();
  int count = !keyboard ? 0 : SDL_PeepEvents(events, int(std::size(events)), SDL_PEEKEVENT, SDL_EVENT_MOUSE_BUTTON_UP, SDL_EVENT_MOUSE_BUTTON_UP);
  int width, height;
  SDL_GetWindowSizeInPixels(video::Window(), &width, &height);
  const float density = SDL_GetWindowPixelDensity(video::Window()), bar = float(pogue_overlay_bar_height(r.overlay));
  for (int i = 0; i < count; ++i)
  {
    const SDL_MouseButtonEvent& button = events[i].button;
    const float x = button.x * density, y = button.y * density;
    if (button.button == SDL_BUTTON_LEFT && x >= float(width) - bar * BUTTON / BAR &&
        pogue_overlay_spot(r.overlay, x, y) == POGUE_OVERLAY_SPOT_BUTTON)
      return true;
  }
  if (!r.menu || stuck < FROZEN) return false;
  // What opens the menu, where quitting is
  const uint64_t now = SDL_GetTicksNS();
  const auto waited = [now](uint64_t at) { return now >= at + FOR_MENU * 1'000'000; };
  count = !keyboard ? 0 : SDL_PeepEvents(events, int(std::size(events)), SDL_PEEKEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_DOWN);
  for (int i = 0; i < count; ++i)
    if (events[i].key.scancode == SDL_SCANCODE_ESCAPE && events[i].key.mod & SDL_KMOD_SHIFT && waited(events[i].key.timestamp)) return true;
  count = SDL_PeepEvents(events, int(std::size(events)), SDL_PEEKEVENT, SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP);
  std::map<SDL_JoystickID, unsigned> held;
  for (int i = 0; i < count; ++i)
  {
    const SDL_GamepadButtonEvent& button = events[i].gbutton;
    const unsigned bit = button.button == SDL_GAMEPAD_BUTTON_BACK ? 1 : button.button == SDL_GAMEPAD_BUTTON_EAST ? 2 : 0;
    unsigned& now_held = held[button.which];
    now_held = button.down ? now_held | bit : now_held & ~bit;
    if (now_held == 3 && waited(button.timestamp)) return true;
  }
  return false;
}

void Loop()
{
  while (r.running && !watch::Ending())
  {
    script::Run(DoScript);
    if (!r.running) break;
    SDL_Event event;
    if (r.paused && !r.fast)
    {
      // Nothing moves but the menu
      const int32_t change = pogue_overlay_next_change(r.overlay);
      if (SDL_WaitEventTimeout(&event, script::Active() || states::Writing() ? 15 : change < 0 ? 100 : std::clamp(change, 8, 100))) DoEvent(event);
    }
    while (SDL_PollEvent(&event)) DoEvent(event);
    pogue_overlay_sdl3_update(r.helper);
    DoActions();
    KeepState(false, true);
    if (!r.running) break;
    if (!pogue_overlay_has_input(r.overlay)) KeepVolume();
    const bool linked = wireless::Linked();
    if (const bool pause = r.wants_pause && !linked; pause != r.paused)
    {
      r.paused = pause;
      audio::SetPaused(pause);
      if (!pause) console::SetClock();
    }
    if (static bool was; was != linked) was = linked, r.due = 0, Log("wireless: %s", linked ? "playing with others" : "alone");
    if (!r.mouse_hidden && !pogue_overlay_has_input(r.overlay) && SDL_GetTicks() - r.mouse_at > MOUSE_IDLE)
      SDL_HideCursor(), r.mouse_hidden = true;
    if (input::WantsSwap()) ChooseScreens(r.layout, !r.first);
    if (input::WantsLid()) SetLid(!console::LidClosed());
    if (!r.paused)
    {
      static uint16_t before;
      const input::Held held = input::Next();
      if (console::LidClosed() && held.buttons & ~before) SetLid(false);
      before = held.buttons;
      microphone::Blow(held.blows);
      {
        const watch::Away away;
        HangHere("frame");
        console::RunFrame({held.buttons, held.touched, int(held.x), int(held.y)});
      }
      save::Update();
      if (console::HasStopped())
      {
        Log("the console was turned off");
        r.running = false;
      }
    }
    if (r.lid_shown != console::LidClosed()) ShowLid();
    Draw();
    {
      const watch::Away away;
      HangHere("picture");
      video::Show();
    }
    graphics::Works();
    if (r.paused)
    {
      r.due = 0, r.measured_at = 0, r.longest_reset = true;
      continue;
    }
    MeasurePace();
    Pace();
  }
}

void MakeOverlay(const Launch& launch)
{
  PogueOverlaySettings settings;
  pogue_overlay_settings_init(&settings);
  if (!launch.title.empty() || !settings.title) settings.title = r.name.c_str();
  else r.name = settings.title;
  r.menu = settings.menu;
  if (video::Inside()) settings.bar = false;
  settings.log = [](void*, const char* line) { Log("menu: %s", line); };
  texts::Choose(settings.language ? settings.language : "");
  r.overlay = pogue_overlay_new(&settings);
}

// What the desktop knows the window by: POGUE_OVERLAY_APP_ID, the name of the game's own desktop entry, else "pogue-game".
// Not Pogue's own, as its entry's picture would then stand for every game
const char* AppId()
{
  const char* given = std::getenv("POGUE_OVERLAY_APP_ID");
  const size_t length = given ? std::strlen(given) : 0;
  const auto fine = [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '-' || c == '_'; };
  const bool fits = length && length <= 200 && std::all_of(given, given + length, fine);
  return fits ? given : "pogue-game";
}

void SetIcon()
{
  const char* path = std::getenv("POGUE_OVERLAY_ICON");
  if (SDL_Surface* icon = path && *path ? SDL_LoadPNG(path) : nullptr)
  {
    SDL_SetWindowIcon(video::Window(), icon);
    SDL_DestroySurface(icon);
  }
}

int End(int status)
{
  watch::End(status);
  HangHere("end");
  wireless::Close();
  microphone::Close();
  input::Close();
  audio::Close();
  if (r.gl) pogue_overlay_gl_free(r.gl);
  if (r.helper) pogue_overlay_sdl3_detach(r.helper);
  if (r.overlay) pogue_overlay_free(r.overlay);
  video::Close();
  if (!video::Gone()) SDL_Quit();
  return status;
}

// The address of the console's wireless. It stays the same for each data folder on each computer, as games know friends by it. The
// second copy that uses a folder at the same time has another, and keeps it too
std::array<uint8_t, 6> Address()
{
  uint64_t number = 0;
  for (int i = 1; i < 32; ++i)
  {
    const fs::path path = DataFolder() / ("wireless_address" + (i > 1 ? std::to_string(i) : ""));
    const int file = open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644); // held until the program ends
    if (file < 0) break;
    if (flock(file, LOCK_EX | LOCK_NB))
    {
      close(file);
      continue;
    }
    if (read(file, &number, sizeof number) == sizeof number && number) break;
    if (getrandom(&number, sizeof number, 0) == sizeof number && pwrite(file, &number, sizeof number, 0) == sizeof number) break;
  }
  if (!number) number = uint64_t(getpid()) * 0x9E3779B97F4A7C15;
  // A folder may be copied to another computer
  if (const auto machine = ReadFile("/etc/machine-id", 64))
    for (const uint8_t c : *machine) number = (number ^ c) * 0x100000001B3;
  return {0x00, 0x09, 0xBF, uint8_t(number >> 48), uint8_t(number >> 40), uint8_t(number >> 32)};
}

std::string ConsoleLanguage()
{
  if (Get("language") != "auto") return Get("language");
  // the console has Chinese only as China writes it
  const std::string language = texts::Language();
  return language == "zh-TW" ? "en" : language.substr(0, 2);
}

} // namespace

int Play(const Launch& launch)
{
  const uint64_t started = SDL_GetTicks();
  std::error_code error;
  const fs::path data = DataFolder();
  Problem problem;
  std::optional<Game> game = FindGame(launch.path, &problem);
  if (!game) return Fail(problem.code.c_str(), problem.message);
  if (!script::Read()) return Fail("bad-script", "MELONDS_POGUE_SCRIPT can't be read");
  const std::string id = game->id;
  const fs::path states_folder = data / "states" / id, save_folder = save::Folder(id);
  for (const fs::path& folder : {states_folder, save_folder}) fs::create_directories(folder, error);
  if (error || access(states_folder.c_str(), W_OK) || access(save_folder.c_str(), W_OK)) return Fail("data-folder", "can't write to " + data.string());
  const uint64_t asked = SDL_GetTicks();
  if (!save::Lock(save_folder)) return Fail("already-running", "the game is running already");
  const int waited = int(SDL_GetTicks() - asked);
  StartLog(graphics::AnotherTry());
  Log("melonds-pogue %s", MELONDS_POGUE_VERSION);
  if (waited > 10) Log("the game was still ending: waited %d ms for it", waited);
  r.name = !launch.title.empty() ? launch.title : game->name;

  console::Start start;
  start.game = &*game;
  if (!save::Read(&start.save)) return Fail("save-unreadable", "the save in " + save_folder.string() + " can't be read");

  watch::Start();
  HandleSignals();
  // Early, so that the others' names are known when this one's is chosen
  if (!wireless::Open(On("wireless"), Get("lan_peers"), Get("player_name"), data)) Log("warning wireless: this copy plays alone");
  graphics::Choose();
  SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
  SDL_SetAppMetadata(r.name.c_str(), nullptr, AppId());
  input::Prepare();
  if (!SDL_Init(SDL_INIT_VIDEO)) return Fail("no-window", std::string("no window can be shown: ") + SDL_GetError()), End(1);
  MakeOverlay(launch);
  ReadScreens();
  const double high = console::HEIGHT, wide = console::WIDTH, gap = Number("screen_gap");
  const double aspect = r.layout == screens::BESIDE ? (wide * 2 + gap) / high : r.layout == screens::LARGE ? (wide * 1.33 + gap) / high
                      : r.layout == screens::WINDOWS && video::OtherFits() ? wide / high : wide / (high * 2 + gap);
  if (!video::Open(r.name, launch.windowed, aspect, pogue_overlay_sdl3_window_flags(r.overlay)))
  {
    const std::string reason = SDL_GetError();
    graphics::TryAnother(reason.c_str());
    return Fail("no-window", "no window with OpenGL 3.3 can be shown: " + reason), End(1);
  }
  SetIcon();
  r.helper = pogue_overlay_sdl3_attach(r.overlay, video::Window());
  input::Share(r.helper);
  r.gl = pogue_overlay_gl_new(reinterpret_cast<PogueOverlayGLFunction (*)(const char*)>(SDL_GL_GetProcAddress));
  video::Show();
  graphics::Opened();
  const std::string& renderer = Get("renderer");
  if (renderer != "software" && !video::Accelerated()) graphics::TryAnother("the processor draws in its place");

  // After the menu, which opens all it finds as it starts, and from here on those it is told of
  if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) Log("warning controllers: %s", SDL_GetError());
  script::Start();
  input::Open(FindDot);
  r.hardware = start.hardware = renderer == "opengl" || (renderer == "auto" && video::Accelerated());
  if (r.layout == screens::WINDOWS) video::OpenOther(r.name);
  r.scale = start.scale = BestScale();
  start.player = wireless::PlayerName();
  start.language = ConsoleLanguage();
  start.birth_month = std::atoi(Get("birthday").c_str()), start.birth_day = std::atoi(Get("birthday").c_str() + 3);
  start.address = Address();
  start.rumble = On("rumble");
  const std::string& recompiler = Get("recompiler");
  start.recompiler = recompiler == "on" || (recompiler == "auto" && !game->homebrew);
  if (game->homebrew) start.sdcard = save_folder / "sdcard.img";
  const std::string english = game->name, player = start.player;
  if (!console::Load(std::move(start)))
  {
    graphics::TryAnother("the game doesn't start with it");
    Fail("core-failed", "the game can't be started: log.txt says why");
    console::Unload();
    return End(1);
  }
  Log("game: %s, %s, %s, %d times the resolution, %s, player %s", id.c_str(), english.c_str(), r.hardware ? "OpenGL" : "software", r.scale,
      start.recompiler ? "recompiled" : "one by one", player.c_str());
  audio::Open();
  microphone::Open(On("microphone"));
  const int volume = StoredVolume();
  audio::SetVolume(volume);
  states::Open(states_folder);
  pogue_overlay_set_state_slots(r.overlay, states::SLOTS);
  for (int slot = 0; slot < states::SLOTS; ++slot) ShowSlot(slot);
  pogue_overlay_set_volume(r.overlay, volume);
  pogue_overlay_set_screenshot(r.overlay, true);
  ShowScreens();
  ShowItem(SWAP_ITEM, texts::Say(texts::SWAP));
  ShowLid();
  r.mouse_at = SDL_GetTicks();
  Log("started in %d ms", int(SDL_GetTicks() - started));

  watch::Look(WantsOut);
  Loop();
  Log(watch::Ending() ? "told to end" : "ended");
  // The player's last state has the time it needs. Who doesn't want to wait for the disk closes the window once more
  if (!watch::Ending() && states::Writing())
  {
    const watch::Away away;
    states::Wait();
  }
  watch::End();
  const bool saved = save::Flush();
  wireless::Close();
  console::Unload();
  const int status = saved ? 0 : Fail("save-not-written", "the save can't be written to " + save_folder.string());
  watch::End(status);
  KeepState(true, false);
  if (saved) KeepVolume();
  return End(status);
}

} // namespace pogue
