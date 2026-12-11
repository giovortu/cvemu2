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
  int joyMask = -1; // -1 = centered, 0..15 = 16-way CreatiVision direction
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

  // Top-left utility pills
  SDL_Rect menuBtnRect = {0, 0, 0, 0};
  SDL_Rect kbdToggleRect = {0, 0, 0, 0};
  SDL_Rect resetBtnRect = {0, 0, 0, 0};
};

// 16-direction CreatiVision joystick active-low bitmasks (bits 0..6).
// Index 0 = Down (+90 deg), proceeding counterclockwise in 22.5-deg steps:
//   0: D (1), 1: DDR (0+1), 2: DR (0+1+2), 3: RDR (0+2),
//   4: R (2), 5: RUR (2+6), 6: UR (2+3+6), 7: UUR (3+6),
//   8: U (3), 9: UUL (3+4), 10: UL (3+4+5), 11: LUL (4+5),
//  12: L (5), 13: LDL (5+6), 14: DL (1+5+6), 15: DDL (1+6).
static const int kJoy16LowBits[16] = {
    0x02, 0x03, 0x07, 0x05,
    0x04, 0x44, 0x4c, 0x48,
    0x08, 0x18, 0x38, 0x30,
    0x20, 0x60, 0x62, 0x42};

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
int g_activeJoyDir = -1; // -1 = centered, 0..15 = 16-way direction
float g_joyKnobDx = 0.0f;
float g_joyKnobDy = 0.0f;

float clampf(float v, float lo, float hi)
{
  return std::max(lo, std::min(hi, v));
}

void setDefaultLayout(TouchLayoutConfig &cfg)
{
#ifdef __ANDROID__
  cfg.enabled = true;
#else
  cfg.enabled = false;
#endif
  cfg.showKeyboard = true;
  cfg.keyboardHalf = 0;
  cfg.scale = 1.0f;
  cfg.joyX = 0.095f;
  cfg.joyY = 0.70f;
  cfg.btnX = 0.905f;
  cfg.btnY = 0.74f;
  cfg.kbdX = 0.905f;
  cfg.kbdY = 0.25f;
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
}

ControlGeometry computeGeometry(int rw, int rh)
{
  ControlGeometry g;
  g.rw = rw;
  g.rh = rh;
  if (rw <= 0 || rh <= 0)
    return g;

  int minDim = std::min(rw, rh);
  g.baseUnit = std::max(40, static_cast<int>(minDim * 0.135f * g_cfg.scale));

  // Joystick
  g.joyRadius = g.baseUnit;
  g.joyCx = static_cast<int>(g_cfg.joyX * rw);
  g.joyCy = static_cast<int>(g_cfg.joyY * rh);
  g.joyCx = std::max(g.joyRadius + 8, std::min(rw - g.joyRadius - 8, g.joyCx));
  g.joyCy = std::max(g.joyRadius + 8, std::min(rh - g.joyRadius - 8, g.joyCy));
  g.joyBounds = {g.joyCx - g.joyRadius, g.joyCy - g.joyRadius, g.joyRadius * 2, g.joyRadius * 2};

  // Fire Buttons (B1 & B2)
  g.btnRadius = std::max(22, static_cast<int>(g.baseUnit * 0.44f));
  int btnCx = static_cast<int>(g_cfg.btnX * rw);
  int btnCy = static_cast<int>(g_cfg.btnY * rh);
  int offsetX = static_cast<int>(g.btnRadius * 1.15f);
  int offsetY = static_cast<int>(g.btnRadius * 0.65f);
  btnCx = std::max(offsetX + g.btnRadius + 8, std::min(rw - offsetX - g.btnRadius - 8, btnCx));
  btnCy = std::max(offsetY + g.btnRadius + 8, std::min(rh - offsetY - g.btnRadius - 8, btnCy));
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
  int kbdW = std::max(210, static_cast<int>(minDim * 0.36f * g_cfg.scale));
  kbdW = std::min(kbdW, rw - 16);
  int imgH = (kbdW * 2) / 3;
  int headerH = std::max(20, imgH / 10);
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

  // Top-left utility pills (MENU, KBD, F5 RST)
  int pillW = std::max(54, static_cast<int>(minDim * 0.085f));
  int pillH = std::max(24, static_cast<int>(minDim * 0.045f));
  int margin = std::max(8, minDim / 60);
  g.menuBtnRect = {margin, margin, pillW, pillH};
  g.kbdToggleRect = {margin * 2 + pillW, margin, pillW, pillH};
  g.resetBtnRect = {margin * 3 + pillW * 2, margin, pillW + 10, pillH};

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

void drawScaledLabel(SDL_Surface *dst, int cx, int cy, int targetH, const char *text)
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
      combinedLowBits |= kJoy16LowBits[activeDir & 15];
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

  float deadzone = maxR * 0.20f;
  if (dist < deadzone)
    return -1;

  // Screen coords: +x is Right (0 deg), +y is Down (+90 deg).
  // Angle from Down (+y) going counterclockwise towards Right (+x):
  // atan2(dx, dy) gives 0 at Down, +pi/2 at Right, +-pi at Up, -pi/2 at Left.
  double angle = std::atan2(static_cast<double>(dx), static_cast<double>(dy));
  if (angle < 0.0)
    angle += 2.0 * M_PI;

  const double sector = (2.0 * M_PI) / 16.0;
  int dir = static_cast<int>(std::floor((angle + sector * 0.5) / sector)) & 15;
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
  // 1. Joystick
  bool joyHighlight = (editMode && selectedGroup == 0);
  drawAlphaCircle(dst, g.joyCx, g.joyCy, g.joyRadius,
                  joyHighlight ? 60 : 30, joyHighlight ? 110 : 40, joyHighlight ? 180 : 60, 120);
  drawAlphaCircle(dst, g.joyCx, g.joyCy, std::max(8, g.joyRadius - 4), 20, 28, 42, 110);

  // Subtle crosshairs + 16-direction perimeter ticks inside joystick
  fillAlphaRect(dst, {g.joyCx - g.joyRadius + 8, g.joyCy - 1, (g.joyRadius - 8) * 2, 2}, 150, 170, 200, 60);
  fillAlphaRect(dst, {g.joyCx - 1, g.joyCy - g.joyRadius + 8, 2, (g.joyRadius - 8) * 2}, 150, 170, 200, 60);
  for (int d = 0; d < 16; ++d)
  {
    double ang = d * (2.0 * M_PI / 16.0);
    int tx = g.joyCx + static_cast<int>(std::sin(ang) * (g.joyRadius - 10));
    int ty = g.joyCy + static_cast<int>(std::cos(ang) * (g.joyRadius - 10));
    int sz = (d % 4 == 0) ? 5 : ((d % 2 == 0) ? 4 : 3);
    bool active = (g_activeJoyDir == d);
    fillAlphaRect(dst, {tx - sz / 2, ty - sz / 2, sz, sz},
                  active ? 255 : 170, active ? 210 : 185, active ? 90 : 210, active ? 230 : 110);
  }

  // Thumbstick knob
  int knobR = std::max(14, static_cast<int>(g.joyRadius * 0.36f));
  int knobX = g.joyCx + static_cast<int>(g_joyKnobDx * (g.joyRadius - knobR));
  int knobY = g.joyCy + static_cast<int>(g_joyKnobDy * (g.joyRadius - knobR));
  drawAlphaCircle(dst, knobX, knobY, knobR,
                  g_appliedJoyLowBits ? 100 : 180, g_appliedJoyLowBits ? 200 : 195, 220, 185);

  if (editMode)
  {
    drawRectOutline(dst, g.joyBounds, 2, joyHighlight ? 255 : 100, 220, 80, 220);
    drawScaledLabel(dst, g.joyCx, g.joyBounds.y - 12, 18, "JOYSTICK");
  }

  // 2. Fire Buttons (B1 = CNTL/Fire1, B2 = SHIFT/Fire2)
  bool b1Held = isKeyHeldByAnyFinger(SDLK_LCTRL);
  bool b2Held = isKeyHeldByAnyFinger(SDLK_LSHIFT);
  bool btnHighlight = (editMode && selectedGroup == 1);

  drawAlphaCircle(dst, g.b1Cx, g.b1Cy, g.btnRadius,
                  b1Held ? 220 : 165, b1Held ? 80 : 45, 55, 175);
  drawScaledLabel(dst, g.b1Cx, g.b1Cy, std::max(14, g.btnRadius / 2), "B1");

  drawAlphaCircle(dst, g.b2Cx, g.b2Cy, g.btnRadius,
                  b2Held ? 90 : 45, b2Held ? 190 : 120, b2Held ? 230 : 185, 175);
  drawScaledLabel(dst, g.b2Cx, g.b2Cy, std::max(14, g.btnRadius / 2), "B2");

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

  // 4. Top-left utility pills (hidden in edit mode because edit mode has its own toolbar)
  if (!editMode)
  {
    fillAlphaRect(dst, g.menuBtnRect, 30, 50, 80, 175);
    drawRectOutline(dst, g.menuBtnRect, 1, 160, 185, 215, 190);
    drawScaledLabel(dst, g.menuBtnRect.x + g.menuBtnRect.w / 2,
                    g.menuBtnRect.y + g.menuBtnRect.h / 2,
                    std::max(12, g.menuBtnRect.h / 2), "MENU");

    fillAlphaRect(dst, g.kbdToggleRect,
                  g_cfg.showKeyboard ? 45 : 30,
                  g_cfg.showKeyboard ? 95 : 50,
                  g_cfg.showKeyboard ? 140 : 80, 175);
    drawRectOutline(dst, g.kbdToggleRect, 1, 160, 185, 215, 190);
    drawScaledLabel(dst, g.kbdToggleRect.x + g.kbdToggleRect.w / 2,
                    g.kbdToggleRect.y + g.kbdToggleRect.h / 2,
                    std::max(12, g.kbdToggleRect.h / 2), "KBD");

    fillAlphaRect(dst, g.resetBtnRect, 175, 55, 35, 185);
    drawRectOutline(dst, g.resetBtnRect, 1, 240, 150, 120, 200);
    drawScaledLabel(dst, g.resetBtnRect.x + g.resetBtnRect.w / 2,
                    g.resetBtnRect.y + g.resetBtnRect.h / 2,
                    std::max(12, g.resetBtnRect.h / 2), "F5 RST");
  }
}

} // namespace

void TouchControls_Init(const char *rootDir)
{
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
  TouchControls_ReleaseAll();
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
    int tbH = std::max(30, static_cast<int>(minDim * 0.055f));
    int tbW = std::max(72, static_cast<int>(minDim * 0.11f));
    int tbGap = std::max(8, minDim / 80);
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
        auto drawToolBtn = [&](const SDL_Rect &r, const char *label, Uint8 br, Uint8 bg, Uint8 bb) {
          fillAlphaRect(RealWindowSurface, r, br, bg, bb, 220);
          drawRectOutline(RealWindowSurface, r, 1, 220, 230, 245, 220);
          drawScaledLabel(RealWindowSurface, r.x + r.w / 2, r.y + r.h / 2,
                          std::max(12, r.h / 2), label);
        };
        drawToolBtn(sizeMinusRect, "SIZE -", 40, 60, 95);
        drawToolBtn(sizePlusRect, "SIZE +", 40, 60, 95);
        drawToolBtn(swapRect, "SWAP L/R", 40, 60, 95);
        drawToolBtn(resetRect, "RESET", 110, 60, 40);
        drawToolBtn(doneRect, "DONE", 40, 130, 70);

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
