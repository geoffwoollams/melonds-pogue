#include "video.h"

#include "console.h"
#include "settings.h"
#include "watch.h"

#include <frontend/glad/glad.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>

// SDL's own pointer to the function in libdecor, which draws the window's frame where the desktop doesn't. Null without libdecor
extern "C" int (*WAYLAND_libdecor_dispatch)(struct libdecor*, int timeout);

namespace pogue::video {

namespace {

int (*s_libdecor_dispatch)(struct libdecor*, int);

// SDL waits here for a window's first event without a time limit. When SDL's thread for the pointer has read that event already,
// libdecor handles it and then waits for another, which doesn't come. SDL looks again each time this returns
int DispatchLibdecor(struct libdecor* context, int timeout) { return s_libdecor_dispatch(context, timeout < 0 ? 50 : timeout); }

void LimitLibdecor()
{
  if (!WAYLAND_libdecor_dispatch || WAYLAND_libdecor_dispatch == DispatchLibdecor) return;
  s_libdecor_dispatch = WAYLAND_libdecor_dispatch;
  WAYLAND_libdecor_dispatch = DispatchLibdecor;
}

SDL_Window* s_window;
SDL_GLContext s_context;
std::string s_card;
bool s_accelerated;

SDL_Window* s_other;

GLuint s_picture, s_program, s_vertex_array, s_sampler;
GLint s_u_size, s_u_shown, s_u_mode, s_u_layer;

enum Mode { SMOOTH, SHARP, RING, RING_PRESSED };

const char VERTEX[] = R"(#version 330 core
out vec2 at;
void main() {
  at = vec2(gl_VertexID & 1, 1 - (gl_VertexID >> 1));
  gl_Position = vec4(vec2(gl_VertexID & 1, gl_VertexID >> 1) * 2.0 - 1.0, 0.0, 1.0);
})";

// `size` is a screen's size in texels, `shown` its size in the window. The upper screen is layer 0
const char FRAGMENT[] = R"(#version 330 core
in vec2 at;
out vec4 colour;
uniform sampler2DArray picture;
uniform vec2 size;
uniform vec2 shown;
uniform int mode;
uniform float layer;

vec3 pick(vec2 texel) { return texture(picture, vec3(clamp(texel, vec2(0.5), size - 0.5) / size, layer)).rgb; }
// Sharp texels with edges one pixel of the window wide
vec3 sharp(vec2 texel) {
  vec2 scale = max(shown / size, 1.0);
  vec2 whole = floor(texel), part = fract(texel) - 0.5;
  vec2 edge = 0.5 - 0.5 / scale;
  return pick(whole + 0.5 + clamp((part - clamp(part, -edge, edge)) * scale, -0.5, 0.5));
}
// Where the window has fewer pixels than the picture, each covers several texels
vec3 smooth_(vec2 texel) {
  vec2 step = size / shown;
  if (max(step.x, step.y) <= 1.0) return pick(texel);
  vec2 q = step * 0.25;
  return 0.25 * (pick(texel - q) + pick(texel + q) + pick(texel + vec2(q.x, -q.y)) + pick(texel + vec2(-q.x, q.y)));
}
void main() {
  if (mode >= 2) {
    // Where the pen is: light within dark, to be seen on anything
    float far = length(at - 0.5) * 2.0, soft = 3.0 / shown.x;
    float disc = 1.0 - smoothstep(1.0 - soft, 1.0, far), hole = smoothstep(0.42 - soft, 0.42, far);
    float light = smoothstep(0.54 - soft, 0.54, far) * (1.0 - smoothstep(0.84, 0.84 + soft, far));
    colour = mode == 3 ? vec4(vec3(1.0 - smoothstep(0.84, 0.84 + soft, far)), disc * 0.9) : vec4(vec3(light), disc * hole * 0.9);
    return;
  }
  colour = vec4(mode == 1 ? sharp(at * size) : smooth_(at * size), 1.0);
})";

GLuint Compile(GLenum type, const char* source)
{
  const GLuint shader = glCreateShader(type);
  glShaderSource(shader, 1, &source, nullptr);
  glCompileShader(shader);
  GLint good = 0;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &good);
  if (!good)
  {
    char text[1024];
    glGetShaderInfoLog(shader, sizeof text, nullptr, text);
    Log("error shader: %s", text);
  }
  return shader;
}

bool MakeProgram()
{
  const GLuint vertex = Compile(GL_VERTEX_SHADER, VERTEX), fragment = Compile(GL_FRAGMENT_SHADER, FRAGMENT);
  s_program = glCreateProgram();
  glAttachShader(s_program, vertex);
  glAttachShader(s_program, fragment);
  glLinkProgram(s_program);
  glDeleteShader(vertex);
  glDeleteShader(fragment);
  GLint good = 0;
  glGetProgramiv(s_program, GL_LINK_STATUS, &good);
  s_u_size = glGetUniformLocation(s_program, "size");
  s_u_shown = glGetUniformLocation(s_program, "shown");
  s_u_mode = glGetUniformLocation(s_program, "mode");
  s_u_layer = glGetUniformLocation(s_program, "layer");
  glGenSamplers(1, &s_sampler);
  for (const auto& [name, value] : {std::pair(GL_TEXTURE_MIN_FILTER, GL_LINEAR), std::pair(GL_TEXTURE_MAG_FILTER, GL_LINEAR),
                                    std::pair(GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE), std::pair(GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE)})
    glSamplerParameteri(s_sampler, name, value);
  glGenVertexArrays(1, &s_vertex_array);
  return good;
}

// OpenGL's state is the core's: it finds everything as it left it
class Mine
{
public:
  Mine()
  {
    for (size_t i = 0; i < SWITCHES.size(); ++i) on_[i] = glIsEnabled(SWITCHES[i]);
    for (size_t i = 0; i < NUMBERS.size(); ++i) glGetIntegerv(NUMBERS[i], &numbers_[i]);
    glGetIntegerv(GL_VIEWPORT, viewport_);
    glGetIntegerv(GL_SCISSOR_BOX, scissor_);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, clear_);
    glGetBooleanv(GL_COLOR_WRITEMASK, mask_);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &flat_);
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &array_);
    glGetIntegerv(GL_SAMPLER_BINDING, &sampler_);
    for (const GLenum each : SWITCHES) glDisable(each);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glClearColor(0, 0, 0, 1);
  }
  ~Mine()
  {
    for (size_t i = 0; i < SWITCHES.size(); ++i) on_[i] ? glEnable(SWITCHES[i]) : glDisable(SWITCHES[i]);
    glBindTexture(GL_TEXTURE_2D, GLuint(flat_));
    glBindTexture(GL_TEXTURE_2D_ARRAY, GLuint(array_));
    glBindSampler(0, GLuint(sampler_));
    glActiveTexture(GLenum(numbers_[0]));
    glUseProgram(GLuint(numbers_[1]));
    glBindVertexArray(GLuint(numbers_[2]));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(numbers_[3]));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(numbers_[4]));
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, GLuint(numbers_[5]));
    glBlendFuncSeparate(GLenum(numbers_[6]), GLenum(numbers_[7]), GLenum(numbers_[8]), GLenum(numbers_[9]));
    glBlendEquationSeparate(GLenum(numbers_[10]), GLenum(numbers_[11]));
    glViewport(viewport_[0], viewport_[1], viewport_[2], viewport_[3]);
    glScissor(scissor_[0], scissor_[1], scissor_[2], scissor_[3]);
    glClearColor(clear_[0], clear_[1], clear_[2], clear_[3]);
    glColorMask(mask_[0], mask_[1], mask_[2], mask_[3]);
  }
  Mine(const Mine&) = delete;
  Mine& operator=(const Mine&) = delete;

private:
  static constexpr std::array<GLenum, 6> SWITCHES = {GL_BLEND, GL_CULL_FACE, GL_DEPTH_TEST, GL_SCISSOR_TEST, GL_STENCIL_TEST, GL_FRAMEBUFFER_SRGB};
  static constexpr std::array<GLenum, 12> NUMBERS = {GL_ACTIVE_TEXTURE, GL_CURRENT_PROGRAM, GL_VERTEX_ARRAY_BINDING, GL_DRAW_FRAMEBUFFER_BINDING,
    GL_READ_FRAMEBUFFER_BINDING, GL_PIXEL_UNPACK_BUFFER_BINDING, GL_BLEND_SRC_RGB, GL_BLEND_DST_RGB, GL_BLEND_SRC_ALPHA, GL_BLEND_DST_ALPHA,
    GL_BLEND_EQUATION_RGB, GL_BLEND_EQUATION_ALPHA};
  std::array<GLboolean, 6> on_;
  std::array<GLint, 12> numbers_;
  GLint viewport_[4], scissor_[4], flat_, array_, sampler_;
  GLfloat clear_[4];
  GLboolean mask_[4];
};

// Binds the console's last picture, and gives the size of a screen in it; false: there is none
bool BindPicture(int* width, int* height)
{
  const console::Picture picture = console::GetPicture();
  glActiveTexture(GL_TEXTURE0);
  *width = picture.width, *height = picture.height;
  if (picture.texture)
  {
    glBindTexture(GL_TEXTURE_2D_ARRAY, picture.texture);
    return true;
  }
  if (!picture.upper || !picture.lower) return false;
  if (!s_picture)
  {
    glGenTextures(1, &s_picture);
    glBindTexture(GL_TEXTURE_2D_ARRAY, s_picture);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, *width, *height, 2, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 0);
  }
  glBindTexture(GL_TEXTURE_2D_ARRAY, s_picture);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
  for (int layer = 0; layer < 2; ++layer)
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, layer, *width, *height, 1, GL_BGRA, GL_UNSIGNED_BYTE, layer ? picture.lower : picture.upper);
  return true;
}

// `from_x` and `from_y` are of the places' own zero in the target, which is `height` high. OpenGL counts from the bottom
void DrawScreens(const screens::Places& places, const Pointer& pointer, int from_x, int from_y, int height)
{
  int texels_x, texels_y;
  if (!BindPicture(&texels_x, &texels_y)) return;
  glBindSampler(0, s_sampler);
  glUseProgram(s_program);
  glBindVertexArray(s_vertex_array);
  glUniform2f(s_u_size, float(texels_x), float(texels_y));
  glUniform1i(s_u_mode, Get("screen") == "sharp" ? SHARP : SMOOTH);
  for (int layer = 0; layer < 2; ++layer)
  {
    const Rect& at = layer ? places.lower : places.upper;
    if (at.width <= 0 || at.height <= 0) continue;
    glViewport(at.x - from_x, height - (at.y - from_y) - at.height, at.width, at.height);
    glUniform2f(s_u_shown, float(at.width), float(at.height));
    glUniform1f(s_u_layer, float(layer));
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }
  if (const Rect& at = places.lower; pointer.shown && at.width > 0)
  {
    const int size = std::max(at.height / 14, 12);
    const int x = at.x - from_x + int((pointer.x + 0.5) * at.width / console::WIDTH), y = at.y - from_y + int((pointer.y + 0.5) * at.height / console::HEIGHT);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glViewport(x - size / 2, height - y - size / 2, size, size);
    glUniform2f(s_u_shown, float(size), float(size));
    glUniform1i(s_u_mode, pointer.pressed ? RING_PRESSED : RING);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisable(GL_BLEND);
  }
}

// The monitor that the first window isn't on
SDL_DisplayID OtherDisplay()
{
  int count = 0;
  SDL_DisplayID* all = SDL_GetDisplays(&count);
  const SDL_DisplayID here = SDL_GetDisplayForWindow(s_window);
  SDL_DisplayID other = 0;
  for (int i = 0; i < count && !other; ++i)
    if (all[i] != here) other = all[i];
  SDL_free(all);
  return other;
}

const char* Parent()
{
  const char* parent = std::getenv("POGUE_WINDOW_PARENT");
  return parent && *parent ? parent : nullptr;
}

struct WindowError // Xlib's XErrorEvent
{
  int type;
  void* display;
  unsigned long id, serial;
  unsigned char code, request, minor;
};
std::atomic<unsigned long> s_inside_as;
std::atomic<bool> s_not_put_in, s_gone;

// The other program is gone, and this window with it: the game ends as if it was told to
void WindowIsGone()
{
  s_gone = true;
  watch::End();
}

int WindowFailed(void*, WindowError* error)
{
  constexpr int BAD_WINDOW = 3, BAD_DRAWABLE = 9;
  const unsigned long ours = s_inside_as;
  if (!ours) s_not_put_in = true;
  else if (error->id == ours && (error->code == BAD_WINDOW || error->code == BAD_DRAWABLE)) WindowIsGone();
  return 0;
}

struct WindowGone // Xlib's XDestroyWindowEvent
{
  int type;
  unsigned long serial;
  int sent;
  void* display;
  unsigned long told, window;
};

// Drawing into a window that is gone needn't fail
bool WindowEvent(void*, XEvent* event)
{
  constexpr int DESTROY_NOTIFY = 17;
  const auto* gone = reinterpret_cast<const WindowGone*>(event);
  if (gone->type == DESTROY_NOTIFY && gone->window == s_inside_as) WindowIsGone();
  return true;
}

// Puts the window into the other program's before it is ever seen
bool EnterParent()
{
  using Id = unsigned long;
  char* end = nullptr;
  const Id parent = std::strtoul(Parent(), &end, 10);
  if (!parent || *end) return SDL_SetError("POGUE_WINDOW_PARENT isn't a window's number: %s", Parent());
  const SDL_PropertiesID all = SDL_GetWindowProperties(s_window);
  void* display = SDL_GetPointerProperty(all, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
  const Id window = Id(SDL_GetNumberProperty(all, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
  if (!display) return SDL_SetError("POGUE_WINDOW_PARENT is for X11 only");
  SDL_SharedObject* library = SDL_LoadObject("libX11.so.6"); // SDL has it open too
  const auto find = [&](const char* name) { return library ? SDL_LoadFunction(library, name) : nullptr; };
  using Handler = int (*)(void*, WindowError*);
  const auto handle = reinterpret_cast<Handler (*)(Handler)>(find("XSetErrorHandler"));
  const auto measure = reinterpret_cast<int (*)(void*, Id, Id*, int*, int*, unsigned*, unsigned*, unsigned*, unsigned*)>(find("XGetGeometry"));
  const auto move = reinterpret_cast<int (*)(void*, Id, Id, int, int)>(find("XReparentWindow"));
  const auto sync = reinterpret_cast<int (*)(void*, int)>(find("XSync"));
  if (!handle || !measure || !move || !sync) return SDL_SetError("libX11.so.6 can't be used");
  sync(display, 0);
  handle(WindowFailed);
  Id root;
  int x, y;
  unsigned width, height, border, depth;
  if (!measure(display, parent, &root, &x, &y, &width, &height, &border, &depth)) s_not_put_in = true;
  else move(display, window, parent, 0, 0);
  sync(display, 0);
  if (s_not_put_in) return SDL_SetError("there is no window %lu to be in", parent);
  s_inside_as = window;
  SDL_SetX11EventHook(WindowEvent, nullptr);
  // Its size is only known once it is there
  SDL_ShowWindow(s_window);
  SDL_SyncWindow(s_window);
  SDL_GetWindowSizeInPixels(s_window, &x, &y);
  Log("window: in %lu, %dx%d", parent, x, y);
  return true;
}

bool SavePixels(int x, int y, int width, int height, const fs::path& path)
{
  if (width <= 0 || height <= 0) return false;
  std::vector<uint8_t> pixels(size_t(width) * height * 3), turned(pixels.size());
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glPixelStorei(GL_PACK_ROW_LENGTH, 0);
  glReadPixels(x, y, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
  const size_t row = size_t(width) * 3;
  for (int i = 0; i < height; ++i) std::memcpy(&turned[i * row], &pixels[(height - 1 - i) * row], row);
  SDL_Surface* surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGB24, turned.data(), int(row));
  const bool saved = surface && SDL_SavePNG(surface, path.c_str());
  SDL_DestroySurface(surface);
  return saved;
}

} // namespace

bool Open(const std::string& title, bool windowed, double aspect, SDL_WindowFlags flags)
{
  LimitLibdecor();
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
  SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
  // Two thirds of the display, or more of it where two screens are above each other
  int width = int(720 * aspect), height = 720;
  SDL_Rect display;
  if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &display))
  {
    height = std::clamp(display.h * (aspect < 1 ? 5 : 4) / 6, 240, 1600);
    if (height * aspect > display.w * 0.9) height = int(display.w * 0.9 / aspect);
    width = int(height * aspect);
  }
  s_window = SDL_CreateWindow(title.c_str(), width, height, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                              (Inside() ? SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS : windowed ? 0 : SDL_WINDOW_FULLSCREEN) | flags);
  if (!s_window) return false;
  if (Inside() && !EnterParent())
  {
    Close();
    return false;
  }
  s_context = SDL_GL_CreateContext(s_window);
  if (!s_context || !gladLoadGLLoader(reinterpret_cast<GLADloadproc>(SDL_GL_GetProcAddress)))
  {
    Close();
    return false;
  }
  s_card = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
  s_accelerated = s_card.find("llvmpipe") == s_card.npos && s_card.find("softpipe") == s_card.npos && s_card.find("SWR") == s_card.npos;
  Log("graphics: %s, OpenGL %s, %s", s_card.c_str(), glGetString(GL_VERSION), SDL_GetCurrentVideoDriver());
  SDL_GL_SetSwapInterval(0);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  return MakeProgram();
}

void Close()
{
  CloseOther();
  if (s_context) SDL_GL_DestroyContext(s_context);
  // (SDL would wait for ever for word that it is hidden)
  if (s_window && !s_gone) SDL_DestroyWindow(s_window);
  s_context = nullptr, s_window = nullptr;
}

SDL_Window* Window() { return s_window; }
bool Inside() { return Parent(); }
bool Gone() { return s_gone; }
bool Accelerated() { return s_accelerated; }
const std::string& Card() { return s_card; }

bool OtherFits() { return !Inside() && OtherDisplay(); }

bool OpenOther(const std::string& title)
{
  if (s_other) return true;
  const SDL_DisplayID display = Inside() ? 0 : OtherDisplay();
  if (!display) return false;
  const bool full = SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN;
  SDL_Rect area;
  int height = 576;
  if (SDL_GetDisplayUsableBounds(display, &area)) height = std::clamp(area.h * 2 / 3, 192, 1440);
  const SDL_PropertiesID wanted = SDL_CreateProperties();
  SDL_SetStringProperty(wanted, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title.c_str());
  SDL_SetNumberProperty(wanted, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display));
  SDL_SetNumberProperty(wanted, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED_DISPLAY(display));
  SDL_SetNumberProperty(wanted, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, height * 4 / 3);
  SDL_SetNumberProperty(wanted, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height);
  SDL_SetNumberProperty(wanted, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER, Sint64(SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                        (full ? SDL_WINDOW_FULLSCREEN : 0)));
  s_other = SDL_CreateWindowWithProperties(wanted);
  SDL_DestroyProperties(wanted);
  if (!s_other || !SDL_GL_MakeCurrent(s_other, s_context))
  {
    Log("warning no second window: %s", SDL_GetError());
    CloseOther();
    return false;
  }
  SDL_GL_SetSwapInterval(0); // the first window keeps the time
  SDL_GL_MakeCurrent(s_window, s_context);
  SDL_RaiseWindow(s_window);
  Log("window: a second one on another monitor");
  return true;
}

void CloseOther()
{
  if (!s_other) return;
  if (s_context) SDL_GL_MakeCurrent(s_window, s_context);
  SDL_DestroyWindow(s_other);
  s_other = nullptr;
}

SDL_Window* Other() { return s_other; }

void Draw(const screens::Places& places, const Pointer& pointer, const std::function<void()>& first, const std::function<void()>& over)
{
  int height;
  SDL_GetWindowSizeInPixels(s_window, nullptr, &height);
  std::optional<watch::Away> away(std::in_place); // a driver can get stuck wherever it is asked for something
  const Mine mine;
  first();
  glClear(GL_COLOR_BUFFER_BIT);
  DrawScreens(places, pointer, 0, 0, height);
  away.reset();
  over();
}

void DrawOther(const screens::Places& places, const Pointer& pointer)
{
  int height;
  if (!s_other || SDL_GetWindowFlags(s_other) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED) || !SDL_GL_MakeCurrent(s_other, s_context)) return;
  SDL_GetWindowSizeInPixels(s_other, nullptr, &height);
  {
    const watch::Away away;
    {
      const Mine mine;
      glClear(GL_COLOR_BUFFER_BIT);
      DrawScreens(places, pointer, 0, 0, height);
    }
    SDL_GL_SwapWindow(s_other);
  }
  SDL_GL_MakeCurrent(s_window, s_context);
}

void DrawNumber(const Rect& where, int number)
{
  // Three by five dots each, a bit for each dot from the top left
  static const uint16_t digits[] = {0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF};
  int window_height;
  SDL_GetWindowSizeInPixels(s_window, nullptr, &window_height);
  const std::string text = std::to_string(std::clamp(number, 0, 999));
  const int dot = std::max(where.height / 180, 2);
  const auto box = [&](int x, int y, int width, int height, float light) {
    glScissor(where.x + x, window_height - where.y - y - height, width, height);
    glClearColor(light, light, light, 1);
    glClear(GL_COLOR_BUFFER_BIT);
  };
  glEnable(GL_SCISSOR_TEST);
  box(dot, dot, dot * (int(text.size()) * 4 + 1), dot * 7, 0);
  for (size_t i = 0; i < text.size(); ++i)
    for (int bit = 0; bit < 15; ++bit)
      if (digits[text[i] - '0'] >> (14 - bit) & 1) box(dot * (2 + int(i) * 4 + bit % 3), dot * (2 + bit / 3), dot, dot, 1);
  glDisable(GL_SCISSOR_TEST);
  glClearColor(0, 0, 0, 1);
}

namespace {
// Draws both screens into memory: the smallest picture with all of `places`
bool SavePlaces(const screens::Places& places, const Pointer& pointer, const Rect& all, const fs::path& path)
{
  if (all.width <= 0 || all.height <= 0) return false;
  const Mine mine;
  GLuint frame, texture;
  glGenFramebuffers(1, &frame);
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, all.width, all.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glBindTexture(GL_TEXTURE_2D, 0);
  glBindFramebuffer(GL_FRAMEBUFFER, frame);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
  glClear(GL_COLOR_BUFFER_BIT);
  DrawScreens(places, pointer, all.x, all.y, all.height);
  const bool saved = SavePixels(0, 0, all.width, all.height, path);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDeleteFramebuffers(1, &frame);
  glDeleteTextures(1, &texture);
  return saved;
}
} // namespace

bool SaveScreenshot(const screens::Places& places, const fs::path& path)
{
  const Rect &a = places.upper, &b = places.lower;
  const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
  return SavePlaces(places, {}, {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y}, path);
}

bool SaveOther(const screens::Places& places, const Pointer& pointer, const fs::path& path)
{
  Rect all;
  if (s_other) SDL_GetWindowSizeInPixels(s_other, &all.width, &all.height);
  return SavePlaces(places, pointer, all, path);
}

bool SaveWindow(const fs::path& path)
{
  int width, height;
  SDL_GetWindowSizeInPixels(s_window, &width, &height);
  const Mine mine;
  return SavePixels(0, 0, width, height, path);
}

void Show() { SDL_GL_SwapWindow(s_window); }

void SetVsync(int frames)
{
  if (!SDL_GL_SetSwapInterval(frames)) Log("warning vsync: %s", SDL_GetError());
}

double DisplayRate()
{
  const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(s_window));
  return mode ? mode->refresh_rate : 0;
}

} // namespace pogue::video
