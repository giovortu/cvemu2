#include "touch_controls.h"
#include "../font/font.h"
#include "../include/defs.h"
#include "../cpu/cpu6502.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

extern int LeftJoy;
extern void CheckCvKeysDown(int KeySymbol);
extern void CheckCvKeysUp(int KeySymbol);
extern SDL_Window *Screen;
extern SDL_Surface *WindowSurface;
extern SDL_Surface *RealWindowSurface;
extern SDL_Surface *CvScreen;
extern SDL_Rect CvRect;
extern bool sMenu, Paused, done;
extern void ShowMenu(void);

namespace
{

enum TouchKind
{
  TOUCH_NONE = 0,
  TOUCH_JOY,
  TOUCH_KEY,
  TOUCH_UI_MENU,
  TOUCH_UI_KBD,
  TOUCH_UI_HALF
};

struct ActiveFinger
{
  bool active = false;
  SDL_FingerID id = 0;
  TouchKind kind = TOUCH_NONE;
  int sdlKey = 0;
  int joyMask = -1; // -1 = centered, 0..7 = 8-way CreatiVision direction
};

struct KeyDef
{
  const char *label;
  int sdlKey;
};

// Left Half-Keyboard (4 rows x 6 cols) -> matches cv_left_kbd.bmp & CreatiVision Left Controller
static const KeyDef kLeftHalfKeys[4][6] = {
    {{"1", SDLK_1}, {"2", SDLK_2}, {"3", SDLK_3}, {"4", SDLK_4}, {"5", SDLK_5}, {"6", SDLK_6}},
    {{"CNT", SDLK_LCTRL}, {"Q", SDLK_q}, {"W", SDLK_w}, {"E", SDLK_e}, {"R", SDLK_r}, {"T", SDLK_t}},
    {{"<-", SDLK_BACKSPACE}, {"A", SDLK_a}, {"S", SDLK_s}, {"D", SDLK_d}, {"F", SDLK_f}, {"G", SDLK_g}},
    {{"SHFT", SDLK_LSHIFT}, {"Z", SDLK_z}, {"X", SDLK_x}, {"C", SDLK_c}, {"V", SDLK_v}, {"B", SDLK_b}},
};

// Right Half-Keyboard (4 rows x 6 cols) -> CreatiVision RightKeys + SPACE
static const KeyDef kRightHalfKeys[4][6] = {
    {{"7", SDLK_7}, {"8", SDLK_8}, {"9", SDLK_9}, {"0", SDLK_0}, {"'", SDLK_QUOTE}, {"/", SDLK_SLASH}},
    {{"Y", SDLK_y}, {"U", SDLK_u}, {"I", SDLK_i}, {"O", SDLK_o}, {"P", SDLK_p}, {"SP", SDLK_SPACE}},
    {{"H", SDLK_h}, {"J", SDLK_j}, {"K", SDLK_k}, {"L", SDLK_l}, {";", SDLK_SEMICOLON}, {"", 0}},
    {{"N", SDLK_n}, {"M", SDLK_m}, {",", SDLK_COMMA}, {".", SDLK_PERIOD}, {"CR", SDLK_RETURN}, {"", 0}},
};

struct ControlGeometry
{
  int rw = 0;
  int rh = 0;
  int baseUnit = 0;

  // Joystick
  int joyCx = 0;
  int joyCy = 0;
  int joyRadius = 0;
  SDL_Rect joyBounds = {0, 0, 0, 0};

  // Buttons B1 & B2
  int b1Cx = 0;
  int b1Cy = 0;
  int b2Cx = 0;
  int b2Cy = 0;
  int btnRadius = 0;
  SDL_Rect btnBounds = {0, 0, 0, 0};

  // Half-Keyboard (with header bar for L/R switch)
  SDL_Rect kbdBounds = {0, 0, 0, 0};
  SDL_Rect kbdHeaderRect = {0, 0, 0, 0};
  SDL_Rect kbdHalfBtnRect = {0, 0, 0, 0};
  SDL_Rect kbdImageRect = {0, 0, 0, 0};
  int kbdKeyW = 0;
  int kbdKeyH = 0;
  int kbdGap = 0;
  int kbdGridX = 0;
  int kbdGridY = 0;

  // Top-left vertical utility buttons
  SDL_Rect menuBtnRect = {0, 0, 0, 0};
  SDL_Rect kbdToggleRect = {0, 0, 0, 0};
  SDL_Rect startBtnRect = {0, 0, 0, 0};
  SDL_Rect resetBtnRect = {0, 0, 0, 0};
};

// 8-direction CreatiVision joystick active-low bitmasks (bits 0..6).
// Index 0 = Down (+90 deg), proceeding counterclockwise in 45-deg steps:
//   0: D  (1)     = 0x02,  1: DR (0+1+2) = 0x07,
//   2: R  (2)     = 0x04,  3: UR (2+3+6) = 0x4c,
//   4: U  (3)     = 0x08,  5: UL (3+4+5) = 0x38,
//   6: L  (5)     = 0x20,  7: DL (1+5+6) = 0x62.
static const int kJoy8LowBits[8] = {
    0x02, 0x07, 0x04, 0x4c,
    0x08, 0x38, 0x20, 0x62};

constexpr int kMaxFingers = 10;
ActiveFinger g_fingers[kMaxFingers];
TouchLayoutConfig g_cfg;
std::string g_configPath;
SDLFont *g_touchFont = nullptr;
SDL_Surface *g_blendPixel = nullptr;
SDL_Surface *g_leftKbdBmp = nullptr;
bool g_inLayoutEditor = false;
bool g_suppressed = false;
int g_appliedJoyLowBits = 0;
int g_activeJoyDir = -1; // -1 = centered, 0..7 = 8-way direction
float g_joyKnobDx = 0.0f;
float g_joyKnobDy = 0.0f;

// Cached offscreen surfaces for normal gameplay rendering (avoids ~2,800 alpha-blit
// scanlines and hundreds of temporary label allocations every frame on Android).
struct OverlayCache
{
  int rw = 0;
  int rh = 0;
  float scale = 0.0f;
  int joyRadius = 0;
  int knobRadius = 0;
  int btnRadius = 0;
  int kbdW = 0;
  int kbdH = 0;
  int pillW = 0;
  int pillH = 0;

  bool pillsShowKbd = false;
  bool pillsStartHeld = false;
  int pillsTop = 0;
  int pillsLeft = 0;
  int pillsTotalW = 0;
  int pillsTotalH = 0;

  int joyBasePad = 0;
  int joyBaseDir = -2;
  int knobPad = 0;
  int btnPad = 0;

  int kbdHalf = -1;
  uint32_t kbdHeldMask = 0xFFFFFFFFu;

  SDL_Surface *pillsSurf = nullptr;
  SDL_Surface *joyBaseSurf = nullptr;
  SDL_Surface *joyKnobSurf[2] = {nullptr, nullptr};
  SDL_Surface *b1Surf[2] = {nullptr, nullptr};
  SDL_Surface *b2Surf[2] = {nullptr, nullptr};
  SDL_Surface *kbdSurf = nullptr;
};
OverlayCache g_cache;

void freeSurfacePtr(SDL_Surface *&s)
{
  if (s)
  {
    SDL_FreeSurface(s);
    s = nullptr;
  }
}

void invalidateOverlayCache()
{
  freeSurfacePtr(g_cache.pillsSurf);
  freeSurfacePtr(g_cache.joyBaseSurf);
  freeSurfacePtr(g_cache.joyKnobSurf[0]);
  freeSurfacePtr(g_cache.joyKnobSurf[1]);
  freeSurfacePtr(g_cache.b1Surf[0]);
  freeSurfacePtr(g_cache.b1Surf[1]);
  freeSurfacePtr(g_cache.b2Surf[0]);
  freeSurfacePtr(g_cache.b2Surf[1]);
  freeSurfacePtr(g_cache.kbdSurf);
  g_cache.rw = 0;
  g_cache.rh = 0;
  g_cache.joyBaseDir = -2;
  g_cache.kbdHalf = -1;
  g_cache.kbdHeldMask = 0xFFFFFFFFu;
}

SDL_Surface *createTransparentSurface(int w, int h)
{
  if (w <= 0 || h <= 0)
    return nullptr;
  SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
  if (s)
  {
    SDL_FillRect(s, nullptr, SDL_MapRGBA(s->format, 0, 0, 0, 0));
    SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
  }
  return s;
}

float clampf(float v, float lo, float hi)
{
  return std::max(lo, std::min(hi, v));
}

bool isTvPlatform()
{
#if defined(CVEMU_ANDROID_TV)
  return true;
#elif defined(__ANDROID__)
  return SDL_IsAndroidTV() == SDL_TRUE;
#else
  return false;
#endif
}

void setDefaultLayout(TouchLayoutConfig &cfg)
{
#ifdef __ANDROID__
  cfg.enabled = !isTvPlatform();
  cfg.showKeyboard = !isTvPlatform();
#else
  cfg.enabled = false;
  cfg.showKeyboard = true;
#endif
  cfg.keyboardHalf = 0;
  cfg.scale = 1.0f;
  cfg.joyX = 0.105f;
  cfg.joyY = 0.72f;
  cfg.btnX = 0.895f;
  cfg.btnY = 0.76f;
  cfg.kbdX = 0.90f;
  cfg.kbdY = 0.22f;
}

void saveConfig()
{
  if (g_configPath.empty())
    return;
  FILE *f = fopen(g_configPath.c_str(), "w");
  if (!f)
    return;
  fprintf(f, "enabled=%d\n", g_cfg.enabled ? 1 : 0);
  fprintf(f, "showKeyboard=%d\n", g_cfg.showKeyboard ? 1 : 0);
  fprintf(f, "keyboardHalf=%d\n", g_cfg.keyboardHalf);
  fprintf(f, "scale=%.3f\n", g_cfg.scale);
  fprintf(f, "joyX=%.4f\n", g_cfg.joyX);
  fprintf(f, "joyY=%.4f\n", g_cfg.joyY);
  fprintf(f, "btnX=%.4f\n", g_cfg.btnX);
  fprintf(f, "btnY=%.4f\n", g_cfg.btnY);
  fprintf(f, "kbdX=%.4f\n", g_cfg.kbdX);
  fprintf(f, "kbdY=%.4f\n", g_cfg.kbdY);
  fclose(f);
  if (isTvPlatform())
  {
    g_cfg.enabled = false;
    g_cfg.showKeyboard = false;
  }
}

void loadConfig()
{
  setDefaultLayout(g_cfg);
  if (g_configPath.empty())
    return;
  FILE *f = fopen(g_configPath.c_str(), "r");
  if (!f)
    return;

  char line[128];
  while (fgets(line, sizeof(line), f))
  {
    int ival = 0;
    float fval = 0.0f;
    if (sscanf(line, "enabled=%d", &ival) == 1)
      g_cfg.enabled = (ival != 0);
    else if (sscanf(line, "showKeyboard=%d", &ival) == 1)
      g_cfg.showKeyboard = (ival != 0);
    else if (sscanf(line, "keyboardHalf=%d", &ival) == 1)
      g_cfg.keyboardHalf = (ival == 1) ? 1 : 0;
    else if (sscanf(line, "scale=%f", &fval) == 1)
      g_cfg.scale = clampf(fval, 0.6f, 1.5f);
    else if (sscanf(line, "joyX=%f", &fval) == 1)
      g_cfg.joyX = clampf(fval, 0.04f, 0.96f);
    else if (sscanf(line, "joyY=%f", &fval) == 1)
      g_cfg.joyY = clampf(fval, 0.08f, 0.94f);
    else if (sscanf(line, "btnX=%f", &fval) == 1)
      g_cfg.btnX = clampf(fval, 0.04f, 0.96f);
    else if (sscanf(line, "btnY=%f", &fval) == 1)
      g_cfg.btnY = clampf(fval, 0.08f, 0.94f);
    else if (sscanf(line, "kbdX=%f", &fval) == 1)
      g_cfg.kbdX = clampf(fval, 0.06f, 0.94f);
    else if (sscanf(line, "kbdY=%f", &fval) == 1)
      g_cfg.kbdY = clampf(fval, 0.08f, 0.92f);
  }
  fclose(f);
  if (isTvPlatform())
  {
    g_cfg.enabled = false;
    g_cfg.showKeyboard = false;
  }
}

ControlGeometry computeGeometry(int rw, int rh)
{
  ControlGeometry g;
  g.rw = rw;
  g.rh = rh;
  if (rw <= 0 || rh <= 0)
    return g;

  int minDim = std::min(rw, rh);
  g.baseUnit = std::max(56, static_cast<int>(minDim * 0.185f * g_cfg.scale));

  // Joystick (larger thumb area)
  g.joyRadius = g.baseUnit;
  g.joyCx = static_cast<int>(g_cfg.joyX * rw);
  g.joyCy = static_cast<int>(g_cfg.joyY * rh);
  g.joyCx = std::max(g.joyRadius + 10, std::min(rw - g.joyRadius - 10, g.joyCx));
  g.joyCy = std::max(g.joyRadius + 10, std::min(rh - g.joyRadius - 10, g.joyCy));
  g.joyBounds = {g.joyCx - g.joyRadius, g.joyCy - g.joyRadius, g.joyRadius * 2, g.joyRadius * 2};

  // Fire Buttons (B1 & B2, larger circular targets)
  g.btnRadius = std::max(32, static_cast<int>(g.baseUnit * 0.50f));
  int btnCx = static_cast<int>(g_cfg.btnX * rw);
  int btnCy = static_cast<int>(g_cfg.btnY * rh);
  int offsetX = static_cast<int>(g.btnRadius * 1.05f);
  int offsetY = static_cast<int>(g.btnRadius * 0.68f);
  btnCx = std::max(offsetX + g.btnRadius + 10, std::min(rw - offsetX - g.btnRadius - 10, btnCx));
  btnCy = std::max(offsetY + g.btnRadius + 10, std::min(rh - offsetY - g.btnRadius - 10, btnCy));
  g.b1Cx = btnCx - offsetX;
  g.b1Cy = btnCy + offsetY;
  g.b2Cx = btnCx + offsetX;
  g.b2Cy = btnCy - offsetY;
  int minBx = std::min(g.b1Cx, g.b2Cx) - g.btnRadius;
  int maxBx = std::max(g.b1Cx, g.b2Cx) + g.btnRadius;
  int minBy = std::min(g.b1Cy, g.b2Cy) - g.btnRadius;
  int maxBy = std::max(g.b1Cy, g.b2Cy) + g.btnRadius;
  g.btnBounds = {minBx, minBy, maxBx - minBx, maxBy - minBy};

  // Half-Keyboard (3:2 image aspect matching 720x480 cv_left_kbd.bmp + header bar)
  int kbdW = std::max(230, static_cast<int>(minDim * 0.39f * g_cfg.scale));
  kbdW = std::min(kbdW, rw - 16);
  int imgH = (kbdW * 2) / 3;
  int headerH = std::max(28, imgH / 7);
  int totalH = headerH + imgH;

  int kbdMarginX = (kbdW * 18) / 720;
  int kbdMarginY = (imgH * 18) / 480;
  g.kbdGap = std::max(2, (kbdW * 8) / 720);
  g.kbdKeyW = (kbdW - 2 * kbdMarginX - 5 * g.kbdGap) / 6;
  g.kbdKeyH = (imgH - 2 * kbdMarginY - 3 * g.kbdGap) / 4;

  int kbdCx = static_cast<int>(g_cfg.kbdX * rw);
  int kbdCy = static_cast<int>(g_cfg.kbdY * rh);
  int kbdLeft = std::max(8, std::min(rw - kbdW - 8, kbdCx - kbdW / 2));
  int kbdTop = std::max(8, std::min(rh - totalH - 8, kbdCy - totalH / 2));

  g.kbdBounds = {kbdLeft, kbdTop, kbdW, totalH};
  g.kbdHeaderRect = {kbdLeft, kbdTop, kbdW, headerH};
  g.kbdHalfBtnRect = {kbdLeft + 2, kbdTop + 2, kbdW - 4, headerH - 4};
  g.kbdImageRect = {kbdLeft, kbdTop + headerH, kbdW, imgH};
  g.kbdGridX = kbdLeft + kbdMarginX;
  g.kbdGridY = kbdTop + headerH + kbdMarginY;

  // Top-left utility buttons stacked vertically (MENU, KBD, START, F5 RST)
  int pillW = std::max(116, static_cast<int>(minDim * 0.195f));
  int pillH = std::max(40, static_cast<int>(minDim * 0.080f));
  int margin = std::max(10, minDim / 64);
  int pillGap = std::max(8, minDim / 88);
  g.menuBtnRect = {margin, margin, pillW, pillH};
  g.kbdToggleRect = {margin, margin + (pillH + pillGap) * 1, pillW, pillH};
  g.startBtnRect = {margin, margin + (pillH + pillGap) * 2, pillW, pillH};
  g.resetBtnRect = {margin, margin + (pillH + pillGap) * 3, pillW, pillH};

  return g;
}

bool pointInRect(int x, int y, const SDL_Rect &r)
{
  return x >= r.x && x < (r.x + r.w) && y >= r.y && y < (r.y + r.h);
}

bool pointInCircle(int x, int y, int cx, int cy, int r)
{
  int dx = x - cx;
  int dy = y - cy;
  return (dx * dx + dy * dy) <= (r * r);
}

void ensureBlendPixel()
{
  if (!g_blendPixel)
  {
    g_blendPixel = SDL_CreateRGBSurfaceWithFormat(0, 1, 1, 32, SDL_PIXELFORMAT_ARGB8888);
    if (g_leftKbdBmp)
  {
    SDL_FreeSurface(g_leftKbdBmp);
    g_leftKbdBmp = nullptr;
  }
  if (g_blendPixel)
      SDL_SetSurfaceBlendMode(g_blendPixel, SDL_BLENDMODE_BLEND);
  }
}

void fillAlphaRect(SDL_Surface *dst, const SDL_Rect &rect, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
  if (!dst || rect.w <= 0 || rect.h <= 0)
    return;
  ensureBlendPixel();
  if (!g_blendPixel)
    return;

  Uint32 *px = static_cast<Uint32 *>(g_blendPixel->pixels);
  *px = SDL_MapRGBA(g_blendPixel->format, r, g, b, a);
  SDL_Rect dstRect = rect;
  SDL_BlitScaled(g_blendPixel, nullptr, dst, &dstRect);
}

void drawRectOutline(SDL_Surface *dst, const SDL_Rect &rect, int thickness, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
  if (rect.w <= 0 || rect.h <= 0)
    return;
  fillAlphaRect(dst, {rect.x, rect.y, rect.w, thickness}, r, g, b, a);
  fillAlphaRect(dst, {rect.x, rect.y + rect.h - thickness, rect.w, thickness}, r, g, b, a);
  fillAlphaRect(dst, {rect.x, rect.y, thickness, rect.h}, r, g, b, a);
  fillAlphaRect(dst, {rect.x + rect.w - thickness, rect.y, thickness, rect.h}, r, g, b, a);
}

void drawAlphaCircle(SDL_Surface *dst, int cx, int cy, int radius, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
  if (!dst || radius <= 0)
    return;
  ensureBlendPixel();
  if (!g_blendPixel)
    return;

  Uint32 *px = static_cast<Uint32 *>(g_blendPixel->pixels);
  *px = SDL_MapRGBA(g_blendPixel->format, r, g, b, a);

  int step = (radius > 90) ? 2 : 1;
  for (int dy = -radius; dy <= radius; dy += step)
  {
    int dx = static_cast<int>(std::sqrt(static_cast<double>(radius * radius - dy * dy)));
    if (dx > 0)
    {
      SDL_Rect span = {cx - dx, cy + dy, dx * 2, step};
      SDL_BlitScaled(g_blendPixel, nullptr, dst, &span);
    }
  }
}

void drawAlphaRing(SDL_Surface *dst, int cx, int cy, int outerR, int thickness, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
  if (!dst || outerR <= 0 || thickness <= 0)
    return;
  ensureBlendPixel();
  if (!g_blendPixel)
    return;

  int innerR = std::max(0, outerR - thickness);
  Uint32 *px = static_cast<Uint32 *>(g_blendPixel->pixels);
  *px = SDL_MapRGBA(g_blendPixel->format, r, g, b, a);

  int step = (outerR > 90) ? 2 : 1;
  for (int dy = -outerR; dy <= outerR; dy += step)
  {
    int outDx = static_cast<int>(std::sqrt(static_cast<double>(outerR * outerR - dy * dy)));
    if (outDx <= 0)
      continue;
    int absDy = (dy < 0) ? -dy : dy;
    if (absDy >= innerR)
    {
      SDL_Rect span = {cx - outDx, cy + dy, outDx * 2, step};
      SDL_BlitScaled(g_blendPixel, nullptr, dst, &span);
    }
    else
    {
      int inDx = static_cast<int>(std::sqrt(static_cast<double>(innerR * innerR - dy * dy)));
      int w = outDx - inDx;
      if (w > 0)
      {
        SDL_Rect leftSpan = {cx - outDx, cy + dy, w, step};
        SDL_Rect rightSpan = {cx + inDx, cy + dy, w, step};
        SDL_BlitScaled(g_blendPixel, nullptr, dst, &leftSpan);
        SDL_BlitScaled(g_blendPixel, nullptr, dst, &rightSpan);
      }
    }
  }
}

void drawRoundedRect(SDL_Surface *dst, const SDL_Rect &rect, int radius, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
  if (!dst || rect.w <= 0 || rect.h <= 0)
    return;
  ensureBlendPixel();
  if (!g_blendPixel)
    return;

  int cr = std::min(radius, std::min(rect.w, rect.h) / 2);
  if (cr <= 1)
  {
    fillAlphaRect(dst, rect, r, g, b, a);
    return;
  }

  Uint32 *px = static_cast<Uint32 *>(g_blendPixel->pixels);
  *px = SDL_MapRGBA(g_blendPixel->format, r, g, b, a);

  // Center band
  SDL_Rect mid = {rect.x, rect.y + cr, rect.w, rect.h - cr * 2};
  if (mid.h > 0)
    SDL_BlitScaled(g_blendPixel, nullptr, dst, &mid);

  // Top and bottom rounded caps (2px bands for smooth curve at low blit count)
  int step = (cr > 12) ? 2 : 1;
  for (int i = 0; i < cr; i += step)
  {
    int dy = cr - i;
    int dx = static_cast<int>(std::sqrt(static_cast<double>(cr * cr - dy * dy)));
    int inset = cr - dx;
    int spanW = rect.w - inset * 2;
    int bandH = std::min(step, cr - i);
    if (spanW > 0 && bandH > 0)
    {
      SDL_Rect topBand = {rect.x + inset, rect.y + i, spanW, bandH};
      SDL_Rect botBand = {rect.x + inset, rect.y + rect.h - i - bandH, spanW, bandH};
      SDL_BlitScaled(g_blendPixel, nullptr, dst, &topBand);
      SDL_BlitScaled(g_blendPixel, nullptr, dst, &botBand);
    }
  }
}

void drawScaledLabel(SDL_Surface *dst, int cx, int cy, int targetH, const char *text, int maxW = 0);

void drawModernPill(SDL_Surface *dst, const SDL_Rect &rect, const char *label,
                    Uint8 bgR, Uint8 bgG, Uint8 bgB, Uint8 bgA,
                    Uint8 accR, Uint8 accG, Uint8 accB, bool active)
{
  int cr = std::max(8, rect.h / 4);
  // Subtle elevation shadow
  SDL_Rect shadow = {rect.x + 2, rect.y + 4, rect.w, rect.h};
  drawRoundedRect(dst, shadow, cr, 4, 8, 14, 115);

  // Outer rim highlight / border
  drawRoundedRect(dst, rect, cr,
                  active ? accR : static_cast<Uint8>(std::min(255, bgR + 75)),
                  active ? accG : static_cast<Uint8>(std::min(255, bgG + 85)),
                  active ? accB : static_cast<Uint8>(std::min(255, bgB + 95)),
                  active ? 235 : 195);

  // Main body inset by 2px
  SDL_Rect body = {rect.x + 2, rect.y + 2, rect.w - 4, rect.h - 4};
  drawRoundedRect(dst, body, std::max(6, cr - 2), bgR, bgG, bgB, bgA);

  // Subtle top glass sheen
  SDL_Rect sheen = {body.x + cr / 2, body.y + 2, std::max(1, body.w - cr), std::max(2, body.h / 3)};
  fillAlphaRect(dst, sheen, 255, 255, 255, active ? 34 : 20);

  // Left vertical accent indicator bar
  int barW = std::max(5, rect.h / 12);
  int barPadY = std::max(8, rect.h / 5);
  SDL_Rect bar = {body.x + std::max(6, cr / 2), body.y + barPadY, barW, std::max(4, body.h - barPadY * 2)};
  drawRoundedRect(dst, bar, barW / 2, accR, accG, accB, 235);

  // Centered label (shifted right of the accent bar)
  int textLeft = bar.x + bar.w + 4;
  int textAreaW = std::max(24, (body.x + body.w - 6) - textLeft);
  int labelH = std::max(16, (rect.h * 52) / 100);
  drawScaledLabel(dst, textLeft + textAreaW / 2, rect.y + rect.h / 2, labelH, label, textAreaW);
}

void drawModernRoundButton(SDL_Surface *dst, int cx, int cy, int radius, const char *label,
                           Uint8 baseR, Uint8 baseG, Uint8 baseB,
                           Uint8 litR, Uint8 litG, Uint8 litB, bool held)
{
  // Drop shadow
  drawAlphaCircle(dst, cx + 2, cy + 5, radius + 3, 4, 8, 14, 120);
  // Metallic outer bezel
  drawAlphaCircle(dst, cx, cy, radius + 3, 30, 42, 60, 210);
  // Main dome
  Uint8 dr = held ? litR : baseR;
  Uint8 dg = held ? litG : baseG;
  Uint8 db = held ? litB : baseB;
  drawAlphaCircle(dst, cx, cy, radius - 1, dr, dg, db, held ? 230 : 205);
  // Subtle inner face (darker bottom depth + inner rim)
  drawAlphaRing(dst, cx, cy, radius - 1, std::max(3, radius / 18),
                static_cast<Uint8>(std::min(255, dr + 55)),
                static_cast<Uint8>(std::min(255, dg + 55)),
                static_cast<Uint8>(std::min(255, db + 55)), held ? 210 : 145);
  // Soft top specular highlight
  int specR = std::max(8, (radius * 42) / 100);
  drawAlphaCircle(dst, cx, cy - (radius * 34) / 100, specR, 255, 255, 255, held ? 52 : 34);
  // Crisp label
  drawScaledLabel(dst, cx, cy, std::max(18, (radius * 54) / 100), label, (radius * 14) / 10);
}

void drawScaledLabel(SDL_Surface *dst, int cx, int cy, int targetH, const char *text, int maxW)
{
  if (!dst || !g_touchFont || !text || !*text)
    return;

  int tw = stringWidth(g_touchFont, "%s", text);
  if (tw <= 0)
    return;

  const int srcH = 14;
  SDL_Surface *tmp = SDL_CreateRGBSurfaceWithFormat(0, tw + 2, srcH, 32, SDL_PIXELFORMAT_ARGB8888);
  if (!tmp)
    return;

  SDL_FillRect(tmp, nullptr, SDL_MapRGBA(tmp->format, 0, 0, 0, 0));
  SDL_SetSurfaceBlendMode(tmp, SDL_BLENDMODE_BLEND);
  drawString(tmp, g_touchFont, 1, 1, "%s", text);

  int scale = std::max(1, targetH / srcH);
  if (maxW > 0)
  {
    while (scale > 1 && (tw + 2) * scale > maxW)
      --scale;
  }
  SDL_Rect dstRect = {
      cx - ((tw + 2) * scale) / 2,
      cy - (srcH * scale) / 2,
      (tw + 2) * scale,
      srcH * scale};
  SDL_BlitScaled(tmp, nullptr, dst, &dstRect);
  SDL_FreeSurface(tmp);
}

bool isKeyHeldByAnyFinger(int sdlKey)
{
  if (sdlKey == 0)
    return false;
  for (int i = 0; i < kMaxFingers; ++i)
  {
    if (g_fingers[i].active && g_fingers[i].kind == TOUCH_KEY && g_fingers[i].sdlKey == sdlKey)
      return true;
  }
  return false;
}

void pressTouchKey(ActiveFinger &f, int sdlKey)
{
  if (f.sdlKey == sdlKey)
    return;

  int oldKey = f.sdlKey;
  f.sdlKey = sdlKey;

  if (oldKey != 0 && !isKeyHeldByAnyFinger(oldKey))
    CheckCvKeysUp(oldKey);

  if (sdlKey != 0)
    CheckCvKeysDown(sdlKey);
}

void releaseTouchKey(ActiveFinger &f)
{
  if (f.sdlKey == 0)
    return;
  int oldKey = f.sdlKey;
  f.sdlKey = 0;
  if (!isKeyHeldByAnyFinger(oldKey))
    CheckCvKeysUp(oldKey);
}

void applyCombinedJoyMask()
{
  int combinedLowBits = 0;
  int activeDir = -1;
  for (int i = 0; i < kMaxFingers; ++i)
  {
    if (g_fingers[i].active && g_fingers[i].kind == TOUCH_JOY && g_fingers[i].joyMask >= 0)
    {
      activeDir = g_fingers[i].joyMask;
      combinedLowBits |= kJoy8LowBits[activeDir & 7];
    }
  }

  if (g_appliedJoyLowBits != combinedLowBits)
  {
    LeftJoy |= g_appliedJoyLowBits;
    LeftJoy &= ~combinedLowBits;
    if (isKeyHeldByAnyFinger(SDLK_LCTRL))
      LeftJoy &= 0x7f;
    g_appliedJoyLowBits = combinedLowBits;
  }
  g_activeJoyDir = activeDir;
}

int computeJoyMaskFromOffset(int dx, int dy, int radius, float &outNormDx, float &outNormDy)
{
  float dist = std::sqrt(static_cast<float>(dx * dx + dy * dy));
  float maxR = static_cast<float>(std::max(1, radius));
  if (dist > maxR)
  {
    outNormDx = dx / dist;
    outNormDy = dy / dist;
  }
  else
  {
    outNormDx = dx / maxR;
    outNormDy = dy / maxR;
  }

  float deadzone = std::max(2.0f, maxR * 0.05f);
  if (dist < deadzone)
    return -1;

  // Screen coords: +x is Right (0 deg), +y is Down (+90 deg).
  // Angle from Down (+y) going counterclockwise towards Right (+x):
  // atan2(dx, dy) gives 0 at Down, +pi/2 at Right, +-pi at Up, -pi/2 at Left.
  double angle = std::atan2(static_cast<double>(dx), static_cast<double>(dy));
  if (angle < 0.0)
    angle += 2.0 * M_PI;

  const double sector = (2.0 * M_PI) / 8.0;
  int dir = static_cast<int>(std::floor((angle + sector * 0.5) / sector)) & 7;
  return dir;
}

int hitTestKeyboardKey(const ControlGeometry &g, int px, int py)
{
  if (!g_cfg.showKeyboard)
    return 0;
  const KeyDef(&keys)[4][6] = (g_cfg.keyboardHalf == 0) ? kLeftHalfKeys : kRightHalfKeys;
  for (int r = 0; r < 4; ++r)
  {
    for (int c = 0; c < 6; ++c)
    {
      if (keys[r][c].sdlKey == 0)
        continue;
      SDL_Rect kr = {
          g.kbdGridX + c * (g.kbdKeyW + g.kbdGap),
          g.kbdGridY + r * (g.kbdKeyH + g.kbdGap),
          g.kbdKeyW,
          g.kbdKeyH};
      if (pointInRect(px, py, kr))
        return keys[r][c].sdlKey;
    }
  }
  return 0;
}

ActiveFinger *findFinger(SDL_FingerID id)
{
  for (int i = 0; i < kMaxFingers; ++i)
  {
    if (g_fingers[i].active && g_fingers[i].id == id)
      return &g_fingers[i];
  }
  return nullptr;
}

ActiveFinger *allocFinger(SDL_FingerID id)
{
  ActiveFinger *existing = findFinger(id);
  if (existing)
    return existing;
  for (int i = 0; i < kMaxFingers; ++i)
  {
    if (!g_fingers[i].active)
    {
      g_fingers[i] = ActiveFinger{};
      g_fingers[i].active = true;
      g_fingers[i].id = id;
      return &g_fingers[i];
    }
  }
  return nullptr;
}

void drawControlsOverlay(SDL_Surface *dst, const ControlGeometry &g, bool editMode, int selectedGroup)
{
  if (!editMode)
  {
    // Fast cached path for 50 FPS gameplay (especially critical on high-DPI Android displays).
    int knobR = std::max(22, static_cast<int>(g.joyRadius * 0.37f));
    if (g_cache.rw != g.rw || g_cache.rh != g.rh || g_cache.scale != g_cfg.scale ||
        g_cache.joyRadius != g.joyRadius || g_cache.btnRadius != g.btnRadius ||
        g_cache.kbdW != g.kbdBounds.w || g_cache.kbdH != g.kbdBounds.h ||
        g_cache.pillW != g.menuBtnRect.w || g_cache.pillH != g.menuBtnRect.h)
    {
      invalidateOverlayCache();
      g_cache.rw = g.rw;
      g_cache.rh = g.rh;
      g_cache.scale = g_cfg.scale;
      g_cache.joyRadius = g.joyRadius;
      g_cache.knobRadius = knobR;
      g_cache.btnRadius = g.btnRadius;
      g_cache.kbdW = g.kbdBounds.w;
      g_cache.kbdH = g.kbdBounds.h;
      g_cache.pillW = g.menuBtnRect.w;
      g_cache.pillH = g.menuBtnRect.h;

      // Pre-render joystick knob (idle & active)
      g_cache.knobPad = 8;
      int ks = (knobR + g_cache.knobPad) * 2;
      int kcx = knobR + g_cache.knobPad;
      int kcy = knobR + g_cache.knobPad;
      for (int st = 0; st < 2; ++st)
      {
        bool act = (st == 1);
        g_cache.joyKnobSurf[st] = createTransparentSurface(ks, ks);
        if (g_cache.joyKnobSurf[st])
        {
          drawAlphaCircle(g_cache.joyKnobSurf[st], kcx + 2, kcy + 5, knobR + 2, 4, 8, 14, 130);
          drawAlphaCircle(g_cache.joyKnobSurf[st], kcx, kcy, knobR,
                          act ? 48 : 52, act ? 155 : 74, act ? 225 : 108, 220);
          drawAlphaRing(g_cache.joyKnobSurf[st], kcx, kcy, knobR, std::max(3, knobR / 14),
                        act ? 140 : 155, act ? 230 : 185, 255, 210);
          drawAlphaCircle(g_cache.joyKnobSurf[st], kcx, kcy - (knobR * 28) / 100,
                          std::max(6, (knobR * 38) / 100), 255, 255, 255, act ? 50 : 32);
        }
      }

      // Pre-render B1 & B2 buttons (idle & pressed)
      g_cache.btnPad = 10;
      int bs = (g.btnRadius + g_cache.btnPad) * 2;
      int bc = g.btnRadius + g_cache.btnPad;
      for (int st = 0; st < 2; ++st)
      {
        bool held = (st == 1);
        g_cache.b1Surf[st] = createTransparentSurface(bs, bs);
        if (g_cache.b1Surf[st])
          drawModernRoundButton(g_cache.b1Surf[st], bc, bc, g.btnRadius, "B1",
                                182, 46, 62, 238, 86, 98, held);
        g_cache.b2Surf[st] = createTransparentSurface(bs, bs);
        if (g_cache.b2Surf[st])
          drawModernRoundButton(g_cache.b2Surf[st], bc, bc, g.btnRadius, "B2",
                                38, 118, 198, 82, 182, 248, held);
      }
    }

    // 1. Joystick base (re-render only when active 8-way direction changes)
    if (!g_cache.joyBaseSurf || g_cache.joyBaseDir != g_activeJoyDir)
    {
      g_cache.joyBasePad = 10;
      int js = (g.joyRadius + g_cache.joyBasePad) * 2;
      int jcx = g.joyRadius + g_cache.joyBasePad;
      int jcy = g.joyRadius + g_cache.joyBasePad;
      if (!g_cache.joyBaseSurf)
        g_cache.joyBaseSurf = createTransparentSurface(js, js);
      else
        SDL_FillRect(g_cache.joyBaseSurf, nullptr, SDL_MapRGBA(g_cache.joyBaseSurf->format, 0, 0, 0, 0));

      if (g_cache.joyBaseSurf)
      {
        drawAlphaCircle(g_cache.joyBaseSurf, jcx + 2, jcy + 4, g.joyRadius + 4, 4, 8, 14, 105);
        drawAlphaCircle(g_cache.joyBaseSurf, jcx, jcy, g.joyRadius, 18, 26, 42, 165);
        drawAlphaRing(g_cache.joyBaseSurf, jcx, jcy, g.joyRadius, std::max(3, g.joyRadius / 36),
                      105, 138, 185, 175);
        drawAlphaRing(g_cache.joyBaseSurf, jcx, jcy, (g.joyRadius * 58) / 100, 2, 120, 150, 190, 65);
        fillAlphaRect(g_cache.joyBaseSurf,
                      {jcx - g.joyRadius + 16, jcy - 1, (g.joyRadius - 16) * 2, 2}, 145, 175, 215, 50);
        fillAlphaRect(g_cache.joyBaseSurf,
                      {jcx - 1, jcy - g.joyRadius + 16, 2, (g.joyRadius - 16) * 2}, 145, 175, 215, 50);
        for (int d = 0; d < 8; ++d)
        {
          double ang = d * (2.0 * M_PI / 8.0);
          int tx = jcx + static_cast<int>(std::sin(ang) * (g.joyRadius - 14));
          int ty = jcy + static_cast<int>(std::cos(ang) * (g.joyRadius - 14));
          int pr = (d % 2 == 0) ? std::max(4, g.joyRadius / 34) : std::max(3, g.joyRadius / 46);
          bool active = (g_activeJoyDir == d);
          drawAlphaCircle(g_cache.joyBaseSurf, tx, ty, active ? pr + 2 : pr,
                          active ? 90 : 150, active ? 225 : 175, active ? 255 : 210, active ? 240 : 120);
        }
        g_cache.joyBaseDir = g_activeJoyDir;
      }
    }
    if (g_cache.joyBaseSurf)
    {
      SDL_Rect dr = {g.joyCx - g.joyRadius - g_cache.joyBasePad,
                     g.joyCy - g.joyRadius - g_cache.joyBasePad,
                     g_cache.joyBaseSurf->w, g_cache.joyBaseSurf->h};
      SDL_BlitSurface(g_cache.joyBaseSurf, nullptr, dst, &dr);
    }

    int knobX = g.joyCx + static_cast<int>(g_joyKnobDx * (g.joyRadius - knobR));
    int knobY = g.joyCy + static_cast<int>(g_joyKnobDy * (g.joyRadius - knobR));
    int joyIdx = (g_appliedJoyLowBits != 0) ? 1 : 0;
    if (g_cache.joyKnobSurf[joyIdx])
    {
      SDL_Rect kr = {knobX - knobR - g_cache.knobPad, knobY - knobR - g_cache.knobPad,
                     g_cache.joyKnobSurf[joyIdx]->w, g_cache.joyKnobSurf[joyIdx]->h};
      SDL_BlitSurface(g_cache.joyKnobSurf[joyIdx], nullptr, dst, &kr);
    }

    // 2. Fire Buttons B1 & B2
    int b1Idx = isKeyHeldByAnyFinger(SDLK_LCTRL) ? 1 : 0;
    int b2Idx = isKeyHeldByAnyFinger(SDLK_LSHIFT) ? 1 : 0;
    if (g_cache.b1Surf[b1Idx])
    {
      SDL_Rect r1 = {g.b1Cx - g.btnRadius - g_cache.btnPad, g.b1Cy - g.btnRadius - g_cache.btnPad,
                     g_cache.b1Surf[b1Idx]->w, g_cache.b1Surf[b1Idx]->h};
      SDL_BlitSurface(g_cache.b1Surf[b1Idx], nullptr, dst, &r1);
    }
    if (g_cache.b2Surf[b2Idx])
    {
      SDL_Rect r2 = {g.b2Cx - g.btnRadius - g_cache.btnPad, g.b2Cy - g.btnRadius - g_cache.btnPad,
                     g_cache.b2Surf[b2Idx]->w, g_cache.b2Surf[b2Idx]->h};
      SDL_BlitSurface(g_cache.b2Surf[b2Idx], nullptr, dst, &r2);
    }

    // 3. Half-Keyboard (re-render only when keyboard half or held keys change)
    if (g_cfg.showKeyboard)
    {
      const KeyDef(&keys)[4][6] = (g_cfg.keyboardHalf == 0) ? kLeftHalfKeys : kRightHalfKeys;
      uint32_t heldMask = 0;
      for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 6; ++c)
          if (keys[r][c].sdlKey != 0 && isKeyHeldByAnyFinger(keys[r][c].sdlKey))
            heldMask |= (1u << (r * 6 + c));

      if (!g_cache.kbdSurf || g_cache.kbdHalf != g_cfg.keyboardHalf || g_cache.kbdHeldMask != heldMask)
      {
        if (!g_cache.kbdSurf)
          g_cache.kbdSurf = createTransparentSurface(g.kbdBounds.w, g.kbdBounds.h);
        else
          SDL_FillRect(g_cache.kbdSurf, nullptr, SDL_MapRGBA(g_cache.kbdSurf->format, 0, 0, 0, 0));

        if (g_cache.kbdSurf)
        {
          SDL_Rect localBounds = {0, 0, g.kbdBounds.w, g.kbdBounds.h};
          SDL_Rect localHalfBtn = {g.kbdHalfBtnRect.x - g.kbdBounds.x, g.kbdHalfBtnRect.y - g.kbdBounds.y,
                                   g.kbdHalfBtnRect.w, g.kbdHalfBtnRect.h};
          SDL_Rect localImgRect = {g.kbdImageRect.x - g.kbdBounds.x, g.kbdImageRect.y - g.kbdBounds.y,
                                   g.kbdImageRect.w, g.kbdImageRect.h};
          fillAlphaRect(g_cache.kbdSurf, localBounds, 16, 24, 38, 175);
          drawRectOutline(g_cache.kbdSurf, localBounds, 1, 130, 160, 200, 200);
          fillAlphaRect(g_cache.kbdSurf, localHalfBtn, 35, 65, 105, 205);
          drawScaledLabel(g_cache.kbdSurf,
                          localHalfBtn.x + localHalfBtn.w / 2,
                          localHalfBtn.y + localHalfBtn.h / 2,
                          std::max(12, localHalfBtn.h - 4),
                          g_cfg.keyboardHalf == 0 ? "HALF: LEFT  (TAP R)" : "HALF: RIGHT (TAP L)",
                          localHalfBtn.w - 8);

          if (g_cfg.keyboardHalf == 0 && !g_leftKbdBmp)
          {
            static bool triedLoad = false;
            if (!triedLoad)
            {
              triedLoad = true;
              SDL_Surface *loaded = SDL_LoadBMP("assets/cv_left_kbd.bmp");
              if (loaded)
              {
                g_leftKbdBmp = SDL_ConvertSurfaceFormat(loaded, SDL_PIXELFORMAT_ARGB8888, 0);
                SDL_FreeSurface(loaded);
                if (g_leftKbdBmp)
                  SDL_SetSurfaceBlendMode(g_leftKbdBmp, SDL_BLENDMODE_NONE);
              }
            }
          }
          bool useBmp = (g_cfg.keyboardHalf == 0 && g_leftKbdBmp != nullptr);
          if (useBmp)
            SDL_BlitScaled(g_leftKbdBmp, nullptr, g_cache.kbdSurf, &localImgRect);

          int gx = g.kbdGridX - g.kbdBounds.x;
          int gy = g.kbdGridY - g.kbdBounds.y;
          for (int r = 0; r < 4; ++r)
          {
            for (int c = 0; c < 6; ++c)
            {
              const KeyDef &kd = keys[r][c];
              if (kd.sdlKey == 0)
                continue;
              SDL_Rect kr = {
                  gx + c * (g.kbdKeyW + g.kbdGap),
                  gy + r * (g.kbdKeyH + g.kbdGap),
                  g.kbdKeyW,
                  g.kbdKeyH};
              bool held = ((heldMask & (1u << (r * 6 + c))) != 0);
              if (useBmp)
              {
                if (held)
                {
                  fillAlphaRect(g_cache.kbdSurf, kr, 255, 190, 60, 110);
                  drawRectOutline(g_cache.kbdSurf, kr, 2, 255, 220, 100, 230);
                }
              }
              else
              {
                fillAlphaRect(g_cache.kbdSurf, kr,
                              held ? 140 : 48, held ? 180 : 62, held ? 80 : 86, 190);
                drawRectOutline(g_cache.kbdSurf, kr, 1, 140, 165, 195, 160);
                drawScaledLabel(g_cache.kbdSurf, kr.x + kr.w / 2, kr.y + kr.h / 2,
                                std::max(12, g.kbdKeyH / 2), kd.label, kr.w - 4);
              }
            }
          }
          g_cache.kbdHalf = g_cfg.keyboardHalf;
          g_cache.kbdHeldMask = heldMask;
        }
      }
      if (g_cache.kbdSurf)
      {
        SDL_Rect kd = g.kbdBounds;
        SDL_BlitSurface(g_cache.kbdSurf, nullptr, dst, &kd);
      }
    }

    // 4. Vertical utility pills (re-render only when KBD toggle or START pressed state changes)
    bool startHeld = isKeyHeldByAnyFinger(SDLK_b);
    if (!g_cache.pillsSurf || g_cache.pillsShowKbd != g_cfg.showKeyboard || g_cache.pillsStartHeld != startHeld)
    {
      g_cache.pillsLeft = g.menuBtnRect.x;
      g_cache.pillsTop = g.menuBtnRect.y;
      g_cache.pillsTotalW = g.menuBtnRect.w + 8;
      g_cache.pillsTotalH = (g.resetBtnRect.y + g.resetBtnRect.h) - g.menuBtnRect.y + 8;
      if (!g_cache.pillsSurf)
        g_cache.pillsSurf = createTransparentSurface(g_cache.pillsTotalW, g_cache.pillsTotalH);
      else
        SDL_FillRect(g_cache.pillsSurf, nullptr, SDL_MapRGBA(g_cache.pillsSurf->format, 0, 0, 0, 0));

      if (g_cache.pillsSurf)
      {
        auto toLocal = [&](const SDL_Rect &r) -> SDL_Rect {
          return {r.x - g_cache.pillsLeft, r.y - g_cache.pillsTop, r.w, r.h};
        };
        drawModernPill(g_cache.pillsSurf, toLocal(g.menuBtnRect), "MENU",
                       24, 34, 52, 205, 120, 170, 235, false);
        drawModernPill(g_cache.pillsSurf, toLocal(g.kbdToggleRect), "KBD",
                       g_cfg.showKeyboard ? 26 : 24,
                       g_cfg.showKeyboard ? 58 : 34,
                       g_cfg.showKeyboard ? 84 : 52, 205,
                       g_cfg.showKeyboard ? 65 : 105,
                       g_cfg.showKeyboard ? 210 : 130,
                       g_cfg.showKeyboard ? 235 : 165,
                       g_cfg.showKeyboard);
        drawModernPill(g_cache.pillsSurf, toLocal(g.startBtnRect), "START",
                       startHeld ? 38 : 22, startHeld ? 118 : 52, startHeld ? 74 : 42, 210,
                       65, 220, 130, startHeld);
        drawModernPill(g_cache.pillsSurf, toLocal(g.resetBtnRect), "F5 RST",
                       68, 28, 28, 210, 240, 95, 78, false);
        g_cache.pillsShowKbd = g_cfg.showKeyboard;
        g_cache.pillsStartHeld = startHeld;
      }
    }
    if (g_cache.pillsSurf)
    {
      SDL_Rect pr = {g_cache.pillsLeft, g_cache.pillsTop, g_cache.pillsSurf->w, g_cache.pillsSurf->h};
      SDL_BlitSurface(g_cache.pillsSurf, nullptr, dst, &pr);
    }
    return;
  }

  // Edit mode direct rendering (interactive layout editor only)
  // 1. Joystick (modern layered circular gate + thumb cap)
  bool joyHighlight = (editMode && selectedGroup == 0);
  // Subtle outer shadow and dark glass base
  drawAlphaCircle(dst, g.joyCx + 2, g.joyCy + 4, g.joyRadius + 4, 4, 8, 14, 105);
  drawAlphaCircle(dst, g.joyCx, g.joyCy, g.joyRadius,
                  joyHighlight ? 40 : 18, joyHighlight ? 85 : 26, joyHighlight ? 145 : 42, 165);
  drawAlphaRing(dst, g.joyCx, g.joyCy, g.joyRadius, std::max(3, g.joyRadius / 36),
                joyHighlight ? 140 : 105, joyHighlight ? 210 : 138, joyHighlight ? 255 : 185, 175);
  drawAlphaRing(dst, g.joyCx, g.joyCy, (g.joyRadius * 58) / 100, 2, 120, 150, 190, 65);

  // Subtle crosshairs + 8-direction perimeter pips inside joystick
  fillAlphaRect(dst, {g.joyCx - g.joyRadius + 16, g.joyCy - 1, (g.joyRadius - 16) * 2, 2}, 145, 175, 215, 50);
  fillAlphaRect(dst, {g.joyCx - 1, g.joyCy - g.joyRadius + 16, 2, (g.joyRadius - 16) * 2}, 145, 175, 215, 50);
  for (int d = 0; d < 8; ++d)
  {
    double ang = d * (2.0 * M_PI / 8.0);
    int tx = g.joyCx + static_cast<int>(std::sin(ang) * (g.joyRadius - 14));
    int ty = g.joyCy + static_cast<int>(std::cos(ang) * (g.joyRadius - 14));
    int pr = (d % 2 == 0) ? std::max(4, g.joyRadius / 34) : std::max(3, g.joyRadius / 46);
    bool active = (g_activeJoyDir == d);
    drawAlphaCircle(dst, tx, ty, active ? pr + 2 : pr,
                    active ? 90 : 150, active ? 225 : 175, active ? 255 : 210, active ? 240 : 120);
  }

  // Modern layered thumbstick cap
  int knobR = std::max(22, static_cast<int>(g.joyRadius * 0.37f));
  int knobX = g.joyCx + static_cast<int>(g_joyKnobDx * (g.joyRadius - knobR));
  int knobY = g.joyCy + static_cast<int>(g_joyKnobDy * (g.joyRadius - knobR));
  bool joyActive = (g_appliedJoyLowBits != 0);
  drawAlphaCircle(dst, knobX + 2, knobY + 5, knobR + 2, 4, 8, 14, 130);
  drawAlphaCircle(dst, knobX, knobY, knobR,
                  joyActive ? 48 : 52, joyActive ? 155 : 74, joyActive ? 225 : 108, 220);
  drawAlphaRing(dst, knobX, knobY, knobR, std::max(3, knobR / 14),
                joyActive ? 140 : 155, joyActive ? 230 : 185, 255, 210);
  drawAlphaCircle(dst, knobX, knobY - (knobR * 28) / 100, std::max(6, (knobR * 38) / 100),
                  255, 255, 255, joyActive ? 50 : 32);

  if (editMode)
  {
    drawRectOutline(dst, g.joyBounds, 2, joyHighlight ? 255 : 100, 220, 80, 220);
    drawScaledLabel(dst, g.joyCx, g.joyBounds.y - 12, 18, "JOYSTICK");
  }

  // 2. Fire Buttons (B1 = CNTL/Fire1, B2 = SHIFT/Fire2)
  bool b1Held = isKeyHeldByAnyFinger(SDLK_LCTRL);
  bool b2Held = isKeyHeldByAnyFinger(SDLK_LSHIFT);
  bool btnHighlight = (editMode && selectedGroup == 1);

  drawModernRoundButton(dst, g.b1Cx, g.b1Cy, g.btnRadius, "B1",
                        182, 46, 62, 238, 86, 98, b1Held);
  drawModernRoundButton(dst, g.b2Cx, g.b2Cy, g.btnRadius, "B2",
                        38, 118, 198, 82, 182, 248, b2Held);

  if (editMode)
  {
    drawRectOutline(dst, g.btnBounds, 2, btnHighlight ? 255 : 100, 220, 80, 220);
    drawScaledLabel(dst, (g.btnBounds.x + g.btnBounds.w / 2), g.btnBounds.y - 12, 18, "BUTTONS");
  }

  // 3. Half-Keyboard
  if (g_cfg.showKeyboard || editMode)
  {
    bool kbdHighlight = (editMode && selectedGroup == 2);
    fillAlphaRect(dst, g.kbdBounds, 16, 24, 38, 165);
    drawRectOutline(dst, g.kbdBounds, editMode ? 2 : 1,
                    kbdHighlight ? 255 : 130, kbdHighlight ? 220 : 160, kbdHighlight ? 80 : 200, 200);

    // Header L/R half switch
    fillAlphaRect(dst, g.kbdHalfBtnRect, 35, 65, 105, 195);
    drawScaledLabel(dst,
                    g.kbdHalfBtnRect.x + g.kbdHalfBtnRect.w / 2,
                    g.kbdHalfBtnRect.y + g.kbdHalfBtnRect.h / 2,
                    std::max(12, g.kbdHalfBtnRect.h - 4),
                    g_cfg.keyboardHalf == 0 ? "HALF: LEFT  (TAP R)" : "HALF: RIGHT (TAP L)");

    const KeyDef(&keys)[4][6] = (g_cfg.keyboardHalf == 0) ? kLeftHalfKeys : kRightHalfKeys;
    if (g_cfg.keyboardHalf == 0 && !g_leftKbdBmp)
    {
      static bool triedLoad = false;
      if (!triedLoad)
      {
        triedLoad = true;
        SDL_Surface *loaded = SDL_LoadBMP("assets/cv_left_kbd.bmp");
        if (loaded)
        {
          g_leftKbdBmp = SDL_ConvertSurfaceFormat(loaded, dst->format->format, 0);
          SDL_FreeSurface(loaded);
          if (g_leftKbdBmp)
            SDL_SetSurfaceBlendMode(g_leftKbdBmp, SDL_BLENDMODE_NONE);
        }
      }
    }
    bool useBmp = (g_cfg.keyboardHalf == 0 && g_leftKbdBmp != nullptr);
    if (useBmp)
    {
      SDL_Rect imgRect = g.kbdImageRect;
      SDL_BlitScaled(g_leftKbdBmp, nullptr, dst, &imgRect);
    }

    for (int r = 0; r < 4; ++r)
    {
      for (int c = 0; c < 6; ++c)
      {
        const KeyDef &kd = keys[r][c];
        if (kd.sdlKey == 0)
          continue;
        SDL_Rect kr = {
            g.kbdGridX + c * (g.kbdKeyW + g.kbdGap),
            g.kbdGridY + r * (g.kbdKeyH + g.kbdGap),
            g.kbdKeyW,
            g.kbdKeyH};
        bool held = isKeyHeldByAnyFinger(kd.sdlKey);
        if (useBmp)
        {
          if (held)
          {
            fillAlphaRect(dst, kr, 255, 190, 60, 110);
            drawRectOutline(dst, kr, 2, 255, 220, 100, 230);
          }
        }
        else
        {
          fillAlphaRect(dst, kr,
                        held ? 140 : 48,
                        held ? 180 : 62,
                        held ? 80 : 86,
                        190);
          drawRectOutline(dst, kr, 1, 140, 165, 195, 160);
          drawScaledLabel(dst, kr.x + kr.w / 2, kr.y + kr.h / 2,
                          std::max(12, g.kbdKeyH / 2), kd.label);
        }
      }
    }

    if (editMode)
    {
      drawScaledLabel(dst, g.kbdBounds.x + g.kbdBounds.w / 2, g.kbdBounds.y - 12, 18, "HALF-KEYBOARD");
    }
  }

  // 4. Top-left vertical utility buttons (hidden in edit mode because edit mode has its own toolbar)
  if (!editMode)
  {
    bool startHeld = isKeyHeldByAnyFinger(SDLK_b);
    drawModernPill(dst, g.menuBtnRect, "MENU",
                   24, 34, 52, 205,
                   120, 170, 235, false);
    drawModernPill(dst, g.kbdToggleRect, "KBD",
                   g_cfg.showKeyboard ? 26 : 24,
                   g_cfg.showKeyboard ? 58 : 34,
                   g_cfg.showKeyboard ? 84 : 52, 205,
                   g_cfg.showKeyboard ? 65 : 105,
                   g_cfg.showKeyboard ? 210 : 130,
                   g_cfg.showKeyboard ? 235 : 165,
                   g_cfg.showKeyboard);
    drawModernPill(dst, g.startBtnRect, "START",
                   startHeld ? 38 : 22,
                   startHeld ? 118 : 52,
                   startHeld ? 74 : 42, 210,
                   65, 220, 130, startHeld);
    drawModernPill(dst, g.resetBtnRect, "F5 RST",
                   68, 28, 28, 210,
                   240, 95, 78, false);
  }
}

} // namespace

void TouchControls_Init(const char *rootDir)
{
  g_suppressed = false;
  g_inLayoutEditor = false;
  if (rootDir && *rootDir)
    g_configPath = std::string(rootDir) + "/touch_layout.cfg";
  else
    g_configPath = "touch_layout.cfg";

  if (!g_touchFont)
    g_touchFont = initFont(1, 1, 1, 20);

  if (!g_leftKbdBmp)
  {
    std::string bmpPath = (rootDir && *rootDir)
                              ? (std::string(rootDir) + "/assets/cv_left_kbd.bmp")
                              : "assets/cv_left_kbd.bmp";
    SDL_Surface *loaded = SDL_LoadBMP(bmpPath.c_str());
    if (!loaded)
      loaded = SDL_LoadBMP("assets/cv_left_kbd.bmp");
    if (loaded)
    {
      g_leftKbdBmp = SDL_ConvertSurfaceFormat(loaded, SDL_PIXELFORMAT_ARGB8888, 0);
      SDL_FreeSurface(loaded);
      if (g_leftKbdBmp)
        SDL_SetSurfaceBlendMode(g_leftKbdBmp, SDL_BLENDMODE_NONE);
    }
  }

  loadConfig();
}

void TouchControls_Shutdown(void)
{
  g_suppressed = false;
  g_inLayoutEditor = false;
  TouchControls_ReleaseAll();
  invalidateOverlayCache();
  if (g_leftKbdBmp)
  {
    SDL_FreeSurface(g_leftKbdBmp);
    g_leftKbdBmp = nullptr;
  }
  if (g_blendPixel)
  {
    SDL_FreeSurface(g_blendPixel);
    g_blendPixel = nullptr;
  }
  if (g_touchFont)
  {
    freeFont(g_touchFont);
    g_touchFont = nullptr;
  }
}

bool TouchControls_IsEnabled(void)
{
  return g_cfg.enabled;
}

void TouchControls_SetEnabled(bool enabled)
{
  if (isTvPlatform())
    enabled = false;
  g_cfg.enabled = enabled;
  if (!enabled)
    TouchControls_ReleaseAll();
  saveConfig();
}

bool TouchControls_IsKeyboardVisible(void)
{
  return g_cfg.showKeyboard;
}

void TouchControls_SetKeyboardVisible(bool visible)
{
  g_cfg.showKeyboard = visible;
  if (!visible)
    TouchControls_ReleaseAll();
  saveConfig();
}

int TouchControls_GetKeyboardHalf(void)
{
  return g_cfg.keyboardHalf;
}

void TouchControls_SetKeyboardHalf(int half)
{
  g_cfg.keyboardHalf = (half == 1) ? 1 : 0;
  TouchControls_ReleaseAll();
  saveConfig();
}

void TouchControls_SetSuppressed(bool suppressed)
{
  g_suppressed = suppressed;
  if (suppressed)
    TouchControls_ReleaseAll();
}

void TouchControls_ReleaseAll(void)
{
  for (int i = 0; i < kMaxFingers; ++i)
  {
    if (g_fingers[i].active)
    {
      if (g_fingers[i].kind == TOUCH_KEY)
        releaseTouchKey(g_fingers[i]);
      g_fingers[i].active = false;
      g_fingers[i].kind = TOUCH_NONE;
      g_fingers[i].joyMask = -1;
    }
  }
  g_joyKnobDx = 0.0f;
  g_joyKnobDy = 0.0f;
  applyCombinedJoyMask();
}

bool TouchControls_HandleEvent(const SDL_Event &ev)
{
  if (!g_cfg.enabled || g_inLayoutEditor || !Screen)
    return false;

  int rw = 0, rh = 0;
  SDL_GetWindowSize(Screen, &rw, &rh);
  if (rw <= 0 || rh <= 0)
    return false;

  ControlGeometry g = computeGeometry(rw, rh);

  if (ev.type == SDL_FINGERDOWN)
  {
    int px = static_cast<int>(ev.tfinger.x * rw);
    int py = static_cast<int>(ev.tfinger.y * rh);

    if (pointInRect(px, py, g.menuBtnRect))
    {
      TouchControls_ReleaseAll();
      sMenu = !sMenu;
      ShowMenu();
      return true;
    }
    if (pointInRect(px, py, g.kbdToggleRect))
    {
      TouchControls_SetKeyboardVisible(!g_cfg.showKeyboard);
      return true;
    }
    if (pointInRect(px, py, g.startBtnRect))
    {
      ActiveFinger *f = allocFinger(ev.tfinger.fingerId);
      if (f)
      {
        f->kind = TOUCH_KEY;
        pressTouchKey(*f, SDLK_b);
      }
      return true;
    }
    if (pointInRect(px, py, g.resetBtnRect))
    {
      TouchControls_ReleaseAll();
      nmi6502();
      return true;
    }
    if (g_cfg.showKeyboard && pointInRect(px, py, g.kbdHalfBtnRect))
    {
      TouchControls_SetKeyboardHalf(g_cfg.keyboardHalf == 0 ? 1 : 0);
      return true;
    }

    ActiveFinger *f = allocFinger(ev.tfinger.fingerId);
    if (!f)
      return false;

    if (pointInCircle(px, py, g.joyCx, g.joyCy, static_cast<int>(g.joyRadius * 1.25f)))
    {
      f->kind = TOUCH_JOY;
      f->joyMask = computeJoyMaskFromOffset(px - g.joyCx, py - g.joyCy, g.joyRadius, g_joyKnobDx, g_joyKnobDy);
      applyCombinedJoyMask();
      return true;
    }
    if (pointInCircle(px, py, g.b1Cx, g.b1Cy, static_cast<int>(g.btnRadius * 1.2f)))
    {
      f->kind = TOUCH_KEY;
      pressTouchKey(*f, SDLK_LCTRL);
      return true;
    }
    if (pointInCircle(px, py, g.b2Cx, g.b2Cy, static_cast<int>(g.btnRadius * 1.2f)))
    {
      f->kind = TOUCH_KEY;
      pressTouchKey(*f, SDLK_LSHIFT);
      return true;
    }

    int kbdKey = hitTestKeyboardKey(g, px, py);
    if (kbdKey != 0)
    {
      f->kind = TOUCH_KEY;
      pressTouchKey(*f, kbdKey);
      return true;
    }

    f->active = false;
    return false;
  }
  else if (ev.type == SDL_FINGERMOTION)
  {
    ActiveFinger *f = findFinger(ev.tfinger.fingerId);
    if (!f)
      return false;

    int px = static_cast<int>(ev.tfinger.x * rw);
    int py = static_cast<int>(ev.tfinger.y * rh);

    if (f->kind == TOUCH_JOY)
    {
      f->joyMask = computeJoyMaskFromOffset(px - g.joyCx, py - g.joyCy, g.joyRadius, g_joyKnobDx, g_joyKnobDy);
      applyCombinedJoyMask();
      return true;
    }
    else if (f->kind == TOUCH_KEY)
    {
      // Allow sliding between keys on the half-keyboard
      int kbdKey = hitTestKeyboardKey(g, px, py);
      if (kbdKey != 0)
        pressTouchKey(*f, kbdKey);
      return true;
    }
  }
  else if (ev.type == SDL_FINGERUP)
  {
    ActiveFinger *f = findFinger(ev.tfinger.fingerId);
    if (!f)
      return false;

    TouchKind oldKind = f->kind;
    f->active = false;
    f->kind = TOUCH_NONE;
    f->joyMask = -1;

    if (oldKind == TOUCH_JOY)
    {
      g_joyKnobDx = 0.0f;
      g_joyKnobDy = 0.0f;
      applyCombinedJoyMask();
    }
    else if (oldKind == TOUCH_KEY)
    {
      releaseTouchKey(*f);
    }
    return true;
  }

  return false;
}

void TouchControls_Render(SDL_Surface *surface)
{
  if (!g_cfg.enabled || g_inLayoutEditor || g_suppressed || !surface)
    return;

  ControlGeometry g = computeGeometry(surface->w, surface->h);
  drawControlsOverlay(surface, g, false, -1);
}

void TouchControls_RunLayoutEditor(void)
{
  if (!Screen || !WindowSurface)
    return;

  TouchControls_ReleaseAll();
  g_cfg.enabled = true;
  g_inLayoutEditor = true;

  bool editing = true;
  int dragGroup = -1; // 0 = joy, 1 = buttons, 2 = keyboard
  int dragOffsetX = 0;
  int dragOffsetY = 0;
  bool pointerDown = false;

  while (editing && !done)
  {
    int rw = 0, rh = 0;
    SDL_GetWindowSize(Screen, &rw, &rh);
    ControlGeometry g = computeGeometry(rw, rh);

    // Top toolbar buttons
    int minDim = std::min(rw, rh);
    int tbH = std::max(40, static_cast<int>(minDim * 0.075f));
    int tbW = std::max(96, static_cast<int>(minDim * 0.14f));
    int tbGap = std::max(10, minDim / 72);
    int totalTbW = tbW * 5 + tbGap * 4;
    int tbX = (rw - totalTbW) / 2;
    int tbY = tbGap;

    SDL_Rect sizeMinusRect = {tbX, tbY, tbW, tbH};
    SDL_Rect sizePlusRect = {tbX + (tbW + tbGap) * 1, tbY, tbW, tbH};
    SDL_Rect swapRect = {tbX + (tbW + tbGap) * 2, tbY, tbW, tbH};
    SDL_Rect resetRect = {tbX + (tbW + tbGap) * 3, tbY, tbW, tbH};
    SDL_Rect doneRect = {tbX + (tbW + tbGap) * 4, tbY, tbW, tbH};

    // Draw background game frame + dimmed overlay + editor controls
    if (CvScreen)
      SDL_UpperBlit(CvScreen, nullptr, WindowSurface, &CvRect);

    RealWindowSurface = SDL_GetWindowSurface(Screen);
    if (RealWindowSurface)
    {
#ifdef __ANDROID__
      if (rw > 0 && rh > 0 && (RealWindowSurface->w != rw || RealWindowSurface->h != rh))
      {
        SDL_DestroyWindowSurface(Screen);
        RealWindowSurface = SDL_GetWindowSurface(Screen);
      }
#endif
      if (RealWindowSurface)
      {
        SDL_Rect dest;
        int srw = RealWindowSurface->w;
        int srh = RealWindowSurface->h;
        if (srw * 3 > srh * 4)
        {
          dest.h = srh;
          dest.w = srh * 4 / 3;
          dest.x = (srw - dest.w) / 2;
          dest.y = 0;
        }
        else
        {
          dest.w = srw;
          dest.h = srw * 3 / 4;
          dest.x = 0;
          dest.y = (srh - dest.h) / 2;
        }
        SDL_FillRect(RealWindowSurface, nullptr, SDL_MapRGB(RealWindowSurface->format, 0, 0, 0));
        SDL_BlitScaled(WindowSurface, nullptr, RealWindowSurface, &dest);
        fillAlphaRect(RealWindowSurface, {0, 0, srw, srh}, 0, 0, 0, 110);

        drawControlsOverlay(RealWindowSurface, g, true, dragGroup);

        // Toolbar
        auto drawToolBtn = [&](const SDL_Rect &r, const char *label, Uint8 br, Uint8 bg, Uint8 bb,
                               Uint8 ar, Uint8 ag, Uint8 ab) {
          drawModernPill(RealWindowSurface, r, label, br, bg, bb, 225, ar, ag, ab, false);
        };
        drawToolBtn(sizeMinusRect, "SIZE -", 28, 42, 68, 120, 175, 235);
        drawToolBtn(sizePlusRect, "SIZE +", 28, 42, 68, 120, 175, 235);
        drawToolBtn(swapRect, "SWAP L/R", 28, 42, 68, 90, 200, 230);
        drawToolBtn(resetRect, "RESET", 74, 38, 28, 240, 120, 80);
        drawToolBtn(doneRect, "DONE", 24, 72, 46, 70, 220, 130);

        SDL_UpdateWindowSurface(Screen);
      }
    }

    SDL_Event ev;
    while (SDL_PollEvent(&ev))
    {
      if (ev.type == SDL_QUIT)
      {
        done = true;
        editing = false;
      }
      else if (ev.type == SDL_KEYDOWN &&
               (ev.key.keysym.sym == SDLK_ESCAPE ||
                ev.key.keysym.sym == SDLK_AC_BACK ||
                ev.key.keysym.sym == SDLK_RETURN))
      {
        editing = false;
      }
      else if (ev.type == SDL_FINGERDOWN || (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.which != SDL_TOUCH_MOUSEID))
      {
        int px = (ev.type == SDL_FINGERDOWN) ? static_cast<int>(ev.tfinger.x * rw) : ev.button.x;
        int py = (ev.type == SDL_FINGERDOWN) ? static_cast<int>(ev.tfinger.y * rh) : ev.button.y;

        if (pointInRect(px, py, sizeMinusRect))
        {
          g_cfg.scale = clampf(g_cfg.scale - 0.1f, 0.6f, 1.5f);
        }
        else if (pointInRect(px, py, sizePlusRect))
        {
          g_cfg.scale = clampf(g_cfg.scale + 0.1f, 0.6f, 1.5f);
        }
        else if (pointInRect(px, py, swapRect))
        {
          g_cfg.joyX = 1.0f - g_cfg.joyX;
          g_cfg.btnX = 1.0f - g_cfg.btnX;
        }
        else if (pointInRect(px, py, resetRect))
        {
          setDefaultLayout(g_cfg);
          g_cfg.enabled = true;
        }
        else if (pointInRect(px, py, doneRect))
        {
          editing = false;
        }
        else if (pointInRect(px, py, g.joyBounds))
        {
          dragGroup = 0;
          dragOffsetX = px - g.joyCx;
          dragOffsetY = py - g.joyCy;
          pointerDown = true;
        }
        else if (pointInRect(px, py, g.btnBounds))
        {
          dragGroup = 1;
          dragOffsetX = px - static_cast<int>(g_cfg.btnX * rw);
          dragOffsetY = py - static_cast<int>(g_cfg.btnY * rh);
          pointerDown = true;
        }
        else if (pointInRect(px, py, g.kbdBounds))
        {
          dragGroup = 2;
          dragOffsetX = px - static_cast<int>(g_cfg.kbdX * rw);
          dragOffsetY = py - static_cast<int>(g_cfg.kbdY * rh);
          pointerDown = true;
        }
      }
      else if (ev.type == SDL_FINGERMOTION || (ev.type == SDL_MOUSEMOTION && pointerDown))
      {
        if (pointerDown && dragGroup >= 0 && rw > 0 && rh > 0)
        {
          int px = (ev.type == SDL_FINGERMOTION) ? static_cast<int>(ev.tfinger.x * rw) : ev.motion.x;
          int py = (ev.type == SDL_FINGERMOTION) ? static_cast<int>(ev.tfinger.y * rh) : ev.motion.y;
          float nx = clampf(static_cast<float>(px - dragOffsetX) / rw, 0.04f, 0.96f);
          float ny = clampf(static_cast<float>(py - dragOffsetY) / rh, 0.12f, 0.94f);
          if (dragGroup == 0)
          {
            g_cfg.joyX = nx;
            g_cfg.joyY = ny;
          }
          else if (dragGroup == 1)
          {
            g_cfg.btnX = nx;
            g_cfg.btnY = ny;
          }
          else if (dragGroup == 2)
          {
            g_cfg.kbdX = nx;
            g_cfg.kbdY = ny;
          }
        }
      }
      else if (ev.type == SDL_FINGERUP || (ev.type == SDL_MOUSEBUTTONUP && ev.button.which != SDL_TOUCH_MOUSEID))
      {
        pointerDown = false;
      }
    }

    SDL_Delay(16);
  }

  g_inLayoutEditor = false;
  saveConfig();
}
