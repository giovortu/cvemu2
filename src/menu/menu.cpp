//****************************************************************************************
//
// CvEmu2 versione 0.3.0-beta
//
// Ideato progettato e relizzato da Giovanni Ortu
//
// Il programma utilizza le seguenti librerie e porzioni di codice:
//
// Cpu 6502    : Basato sul codice scritto da Neil Bradley.
// Vdp 9929    : EMULib Emulation Library, Copyright (C) Marat Fayzullin 1996-2002
// Pia 6821    : Emulatore ricavato dal MAME
// Audio 76489 : EMULib Emulation Library, Copyright (C) Marat Fayzullin 1996-2002
//
//
//
// Librerie    : SDL
// Compilatore : DEV-C++ 4.9.7.9 gcc
//
//****************************************************************************************

//******************************************************
//
// Funzioni per la gestione del menu interno
//
//******************************************************

#include <time.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <algorithm>
#include <string>
#include <vector>
#ifdef WINDOWS
#include <windows.h>
#include <direct.h>
#include <io.h>
#define MKDIR(path) _mkdir(path)
#else
#include <libgen.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#define MKDIR(path) mkdir(path, 0755)
#endif
#include "menu.h"
#include "../include/version.h"
#include "../savestate/savestate.h"
#include "../mem/cvmemory.h"
#include "../cpu/cpu6502.h"
#include "../keyboard/keyboard.h"
#include "../joystick/joystick.h"
#include "../touch/touch_controls.h"

extern char RomName[255];
extern char BiosName[255];
extern BYTE *cvMemory;

bool IsAndroidTvMode(void)
{
#if defined(CVEMU_ANDROID_TV)
  return true;
#elif defined(__ANDROID__)
  return SDL_IsAndroidTV() == SDL_TRUE;
#else
  return false;
#endif
}

namespace
{

int s_pulsedSdlKey = 0;
int s_pulsedFramesRemaining = 0;

void queueVirtualKeyPulse(int sdlKey)
{
  if (s_pulsedSdlKey != 0)
  {
    CheckCvKeysUp(s_pulsedSdlKey);
    s_pulsedSdlKey = 0;
    s_pulsedFramesRemaining = 0;
  }
  if (sdlKey != 0)
  {
    CheckCvKeysDown(sdlKey);
    s_pulsedSdlKey = sdlKey;
    s_pulsedFramesRemaining = 6; // ~120 ms at 50 Hz PAL
  }
}

enum UiNavCmd
{
  UI_NAV_NONE = 0,
  UI_NAV_UP,
  UI_NAV_DOWN,
  UI_NAV_LEFT,
  UI_NAV_RIGHT,
  UI_NAV_PAGE_UP,
  UI_NAV_PAGE_DOWN,
  UI_NAV_CONFIRM,
  UI_NAV_BACK,
  UI_NAV_MENU
};

struct UiNavHelper
{
  static constexpr int kAxisEnter = 16000;
  static constexpr int kAxisExit = 10000;
  static constexpr Uint32 kRepeatInitialMs = 350;
  static constexpr Uint32 kRepeatStepMs = 110;

  UiNavCmd heldDir = UI_NAV_NONE;
  Uint32 nextRepeatMs = 0;
  int stickDirX = 0; // -1, 0, +1
  int stickDirY = 0; // -1, 0, +1
  Uint8 lastHat = SDL_HAT_CENTERED;

  void startHold(UiNavCmd dir)
  {
    heldDir = dir;
    nextRepeatMs = SDL_GetTicks() + kRepeatInitialMs;
  }

  void clearHoldIf(UiNavCmd dir)
  {
    if (heldDir == dir)
      heldDir = UI_NAV_NONE;
  }

  UiNavCmd pollRepeat()
  {
    if (heldDir == UI_NAV_NONE)
      return UI_NAV_NONE;
    Uint32 now = SDL_GetTicks();
    if (static_cast<Sint32>(now - nextRepeatMs) >= 0)
    {
      nextRepeatMs = now + kRepeatStepMs;
      return heldDir;
    }
    return UI_NAV_NONE;
  }

  UiNavCmd handleAxis(bool isY, int value)
  {
    int &cur = isY ? stickDirY : stickDirX;
    int next = cur;
    if (value < -kAxisEnter)
      next = -1;
    else if (value > kAxisEnter)
      next = 1;
    else if (value > -kAxisExit && value < kAxisExit)
      next = 0;

    if (next == cur)
      return UI_NAV_NONE;

    UiNavCmd oldCmd = UI_NAV_NONE;
    if (cur < 0)
      oldCmd = isY ? UI_NAV_UP : UI_NAV_LEFT;
    else if (cur > 0)
      oldCmd = isY ? UI_NAV_DOWN : UI_NAV_RIGHT;

    cur = next;
    if (oldCmd != UI_NAV_NONE)
      clearHoldIf(oldCmd);

    if (next < 0)
    {
      UiNavCmd cmd = isY ? UI_NAV_UP : UI_NAV_LEFT;
      startHold(cmd);
      return cmd;
    }
    if (next > 0)
    {
      UiNavCmd cmd = isY ? UI_NAV_DOWN : UI_NAV_RIGHT;
      startHold(cmd);
      return cmd;
    }
    return UI_NAV_NONE;
  }

  UiNavCmd translate(const SDL_Event &ev)
  {
    switch (ev.type)
    {
    case SDL_CONTROLLERDEVICEADDED:
    case SDL_CONTROLLERDEVICEREMOVED:
    case SDL_JOYDEVICEADDED:
    case SDL_JOYDEVICEREMOVED:
      Gamepad_HandleEvent(ev);
      return UI_NAV_NONE;

    case SDL_KEYDOWN:
      switch (ev.key.keysym.sym)
      {
      case SDLK_UP:
        return UI_NAV_UP;
      case SDLK_DOWN:
        return UI_NAV_DOWN;
      case SDLK_LEFT:
        return UI_NAV_LEFT;
      case SDLK_RIGHT:
        return UI_NAV_RIGHT;
      case SDLK_PAGEUP:
        return UI_NAV_PAGE_UP;
      case SDLK_PAGEDOWN:
        return UI_NAV_PAGE_DOWN;
      case SDLK_RETURN:
      case SDLK_KP_ENTER:
      case SDLK_SELECT:
        return UI_NAV_CONFIRM;
      case SDLK_ESCAPE:
      case SDLK_AC_BACK:
      case SDLK_BACKSPACE:
        return UI_NAV_BACK;
      case SDLK_TAB:
      case SDLK_MENU:
        return UI_NAV_MENU;
      default:
        return UI_NAV_NONE;
      }

    case SDL_CONTROLLERBUTTONDOWN:
      switch (ev.cbutton.button)
      {
      case SDL_CONTROLLER_BUTTON_DPAD_UP:
        startHold(UI_NAV_UP);
        return UI_NAV_UP;
      case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
        startHold(UI_NAV_DOWN);
        return UI_NAV_DOWN;
      case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
        startHold(UI_NAV_LEFT);
        return UI_NAV_LEFT;
      case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
        startHold(UI_NAV_RIGHT);
        return UI_NAV_RIGHT;
      case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
        return UI_NAV_PAGE_UP;
      case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
        return UI_NAV_PAGE_DOWN;
      case SDL_CONTROLLER_BUTTON_A:
        return UI_NAV_CONFIRM;
      case SDL_CONTROLLER_BUTTON_B:
      case SDL_CONTROLLER_BUTTON_BACK:
        return UI_NAV_BACK;
      case SDL_CONTROLLER_BUTTON_START:
        return UI_NAV_MENU;
      default:
        return UI_NAV_NONE;
      }

    case SDL_CONTROLLERBUTTONUP:
      switch (ev.cbutton.button)
      {
      case SDL_CONTROLLER_BUTTON_DPAD_UP:
        clearHoldIf(UI_NAV_UP);
        break;
      case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
        clearHoldIf(UI_NAV_DOWN);
        break;
      case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
        clearHoldIf(UI_NAV_LEFT);
        break;
      case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
        clearHoldIf(UI_NAV_RIGHT);
        break;
      default:
        break;
      }
      return UI_NAV_NONE;

    case SDL_CONTROLLERAXISMOTION:
      if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX)
        return handleAxis(false, ev.caxis.value);
      if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY)
        return handleAxis(true, ev.caxis.value);
      return UI_NAV_NONE;

    case SDL_JOYHATMOTION:
      if (SDL_GameControllerFromInstanceID(ev.jhat.which) != nullptr || ev.jhat.hat != 0)
        return UI_NAV_NONE;
      {
        Uint8 h = ev.jhat.value;
        Uint8 prev = lastHat;
        lastHat = h;
        if ((h & SDL_HAT_UP) && !(prev & SDL_HAT_UP))
        {
          startHold(UI_NAV_UP);
          return UI_NAV_UP;
        }
        if ((h & SDL_HAT_DOWN) && !(prev & SDL_HAT_DOWN))
        {
          startHold(UI_NAV_DOWN);
          return UI_NAV_DOWN;
        }
        if ((h & SDL_HAT_LEFT) && !(prev & SDL_HAT_LEFT))
        {
          startHold(UI_NAV_LEFT);
          return UI_NAV_LEFT;
        }
        if ((h & SDL_HAT_RIGHT) && !(prev & SDL_HAT_RIGHT))
        {
          startHold(UI_NAV_RIGHT);
          return UI_NAV_RIGHT;
        }
        if (h == SDL_HAT_CENTERED)
          heldDir = UI_NAV_NONE;
      }
      return UI_NAV_NONE;

    case SDL_JOYAXISMOTION:
      if (SDL_GameControllerFromInstanceID(ev.jaxis.which) != nullptr)
        return UI_NAV_NONE;
      if (ev.jaxis.axis == 0)
        return handleAxis(false, ev.jaxis.value);
      if (ev.jaxis.axis == 1)
        return handleAxis(true, ev.jaxis.value);
      return UI_NAV_NONE;

    case SDL_JOYBUTTONDOWN:
      if (SDL_GameControllerFromInstanceID(ev.jbutton.which) != nullptr)
        return UI_NAV_NONE;
      switch (ev.jbutton.button)
      {
      case 0:
        return UI_NAV_CONFIRM;
      case 1:
      case 6:
      case 8:
        return UI_NAV_BACK;
      case 4:
        return UI_NAV_PAGE_UP;
      case 5:
        return UI_NAV_PAGE_DOWN;
      case 7:
      case 9:
        return UI_NAV_MENU;
      default:
        return UI_NAV_NONE;
      }

    default:
      return UI_NAV_NONE;
    }
  }
};

bool isUiDismissEvent(const SDL_Event &ev)
{
  if (ev.type == SDL_KEYDOWN || ev.type == SDL_FINGERDOWN ||
      ev.type == SDL_MOUSEBUTTONDOWN || ev.type == SDL_CONTROLLERBUTTONDOWN)
    return true;
  if (ev.type == SDL_JOYBUTTONDOWN && SDL_GameControllerFromInstanceID(ev.jbutton.which) == nullptr)
    return true;
  return false;
}

struct MenuItemDef
{
  std::string label;
  void (*func)();
  bool stayOpen;
};

void MenuToggleKeyboard(void)
{
  TouchControls_SetKeyboardVisible(!TouchControls_IsKeyboardVisible());
}

void MenuToggleTouch(void)
{
  TouchControls_SetEnabled(!TouchControls_IsEnabled());
}

void MenuSoftReset(void)
{
  nmi6502();
}

void MenuResetEmu(void)
{
  reset6502();
}

void MenuSwapPorts(void)
{
  Gamepad_SwapPorts();
}

void MenuToggleJoyMode(void)
{
  Gamepad_SetFourWayMode(!Gamepad_IsFourWayMode());
}

void MenuExitApp(void)
{
  done = true;
}

std::vector<MenuItemDef> buildMenuItems()
{
  std::vector<MenuItemDef> items;
  bool tvMode = IsAndroidTvMode();

  items.push_back({"LOAD ROM", LoadRom, false});
  items.push_back({"VIRTUAL KEYPAD", ShowVirtualKeypad, false});
  items.push_back({"SAVE STATE", SaveState, false});
  items.push_back({"LOAD STATE", LoadState, false});
  items.push_back({"SNAPSHOT", Snapshot, false});
  if (!tvMode)
  {
    items.push_back({"TOUCH LAYOUT", TouchControls_RunLayoutEditor, false});
    items.push_back({"TOGGLE KBD", MenuToggleKeyboard, false});
    items.push_back({"TOUCH CTRL", MenuToggleTouch, false});
  }
  items.push_back({"SOFT RESET (NMI)", MenuSoftReset, false});
  items.push_back({"HARD RESET", MenuResetEmu, false});
  items.push_back({Gamepad_ArePortsSwapped() ? "PAD1: RIGHT (P2)" : "PAD1: LEFT (P1)", MenuSwapPorts, true});
  items.push_back({Gamepad_IsFourWayMode() ? "JOYSTICK: 4-WAY" : "JOYSTICK: 16-WAY", MenuToggleJoyMode, true});
  items.push_back({"ABOUT", ShowAbout, true});
  items.push_back({"EXIT APP", MenuExitApp, false});
  items.push_back({"RESUME", NULL, false});
  return items;
}

bool menuMapWindowToVirtual(int px, int py, int winW, int winH, int &vx, int &vy)
{
  if (winW <= 0 || winH <= 0)
    return false;

  int destX = 0, destY = 0, destW = winW, destH = winH;
  if (winW != VIDEO_WIDTH || winH != VIDEO_HEIGHT)
  {
    if (winW * 3 > winH * 4)
    {
      destH = winH;
      destW = winH * 4 / 3;
      destX = (winW - destW) / 2;
      destY = 0;
    }
    else
    {
      destW = winW;
      destH = winW * 3 / 4;
      destX = 0;
      destY = (winH - destH) / 2;
    }
  }

  if (destW <= 0 || destH <= 0)
    return false;

  vx = (px - destX) * VIDEO_WIDTH / destW;
  vy = (py - destY) * VIDEO_HEIGHT / destH;
  return true;
}

void ensureMenuSurface(int width, int height)
{
  if (Menu && (Menu->w != width || Menu->h != height))
  {
    SDL_FreeSurface(Menu);
    Menu = NULL;
  }
  MenuRect.w = width;
  MenuRect.h = height;
  MenuRect.x = (VIDEO_WIDTH - width) / 2;
  MenuRect.y = (VIDEO_HEIGHT - height) / 2;

  if (!Menu)
  {
    Menu = SDL_CreateRGBSurface(0, width, height, 8, 0, 0, 0, 0);
    SDL_SetPaletteColors(Menu->format->palette, SDL_CvPal, 0, 16);
    SDL_SetSurfaceBlendMode(Menu, SDL_BLENDMODE_BLEND);
  }
}

void drawMenuItems(const std::vector<MenuItemDef> &items, int Selected)
{
  const int itemStep = 11;
  const int listStartY = 22;
  const int menuW = 200;
  const int menuH = listStartY + static_cast<int>(items.size()) * itemStep + 18;
  ensureMenuSurface(menuW, menuH);

  SDL_UpperBlit(CvScreen, NULL, WindowSurface, &CvRect);

  color = SDL_MapRGB(Menu->format, 0x00, 0x3f, 0x7f);
  SDL_FillRect(Menu, NULL, color);

  // Subtle white border
  Uint32 border = SDL_MapRGB(Menu->format, 0xe0, 0xe0, 0xe0);
  SDL_Rect top = {0, 0, menuW, 1};
  SDL_Rect bot = {0, menuH - 1, menuW, 1};
  SDL_Rect lft = {0, 0, 1, menuH};
  SDL_Rect rgt = {menuW - 1, 0, 1, menuH};
  SDL_FillRect(Menu, &top, border);
  SDL_FillRect(Menu, &bot, border);
  SDL_FillRect(Menu, &lft, border);
  SDL_FillRect(Menu, &rgt, border);

  const char *title = IsAndroidTvMode() ? "CREATIVEMU TV" : "CREATIVEMU";
  int titleW = stringWidth(font, "%s", title);
  drawString(Menu, font, (menuW - titleW) / 2, 8, "%s", title);

  rect2.w = menuW - 12;
  rect2.h = 10;
  rect2.x = 6;
  rect2.y = listStartY + Selected * itemStep + 3;
  color = SDL_MapRGB(Menu->format, 0x7f, 0x7f, 0x3f);
  SDL_FillRect(Menu, &rect2, color);

  for (int i = 0; i < static_cast<int>(items.size()); i++)
  {
    SDLFont *f = (i == Selected) ? fontDark : font;
    int tw = stringWidth(f, "%s", items[i].label.c_str());
    drawString(Menu, f, (menuW - tw) / 2, listStartY + i * itemStep, "%s", items[i].label.c_str());
  }

  const char *hint = "A:OK  B:RESUME";
  int hintW = stringWidth(font, "%s", hint);
  drawString(Menu, font, (menuW - hintW) / 2, menuH - 14, "%s", hint);

  SDL_SetSurfaceAlphaMod(Menu, 228);
  SDL_UpperBlit(Menu, NULL, WindowSurface, &MenuRect);
  SDL_SetSurfaceAlphaMod(Menu, 255);

  PresentScreen();
}

} // namespace

void Menu_StepVirtualKeyPulse(void)
{
  if (s_pulsedFramesRemaining > 0)
  {
    --s_pulsedFramesRemaining;
    if (s_pulsedFramesRemaining == 0 && s_pulsedSdlKey != 0)
    {
      CheckCvKeysUp(s_pulsedSdlKey);
      s_pulsedSdlKey = 0;
    }
  }
}

void Menu_Shutdown(void)
{
  if (s_pulsedSdlKey != 0)
  {
    CheckCvKeysUp(s_pulsedSdlKey);
    s_pulsedSdlKey = 0;
  }
  s_pulsedFramesRemaining = 0;
}

//******************************************************
// Inizializzazione del Menu
//******************************************************

void InitMenu(void)
{
  ensureMenuSurface(MENU_WIDTH, MENU_HEIGHT);
  if (!font)
    font = initFont(1, 1, 1, 20);
  if (!fontDark)
    fontDark = initFont(0, 0, 0, 20);
}

//******************************************************
// Ritraccia del Menu
//******************************************************

void DrawMenu(int Selected)
{
  std::vector<MenuItemDef> items = buildMenuItems();
  if (Selected < 0 || Selected >= static_cast<int>(items.size()))
    Selected = 0;
  drawMenuItems(items, Selected);
}

//******************************************************
// Mostra il menu e gestisce i tasti (Tastiera, Touch,
// Android TV Remote e Gamepad Bluetooth)
//******************************************************

void ShowMenu(void)
{
  int Selected = 0, OldSel;

  if (sMenu)
  {
    Paused = true;
    SDL_PauseAudio(1);
    ResetAudioBuffer();
    Gamepad_ReleaseAll();
    TouchControls_SetSuppressed(true);

    InitMenu();
    GrayVideo();

    std::vector<MenuItemDef> items = buildMenuItems();
    drawMenuItems(items, Selected);

    UiNavHelper nav;

    while (sMenu && !done)
    {
      OldSel = Selected;
      bool needRedraw = false;

      auto applyNav = [&](UiNavCmd cmd) {
        int count = static_cast<int>(items.size());
        if (count <= 0)
          return;
        switch (cmd)
        {
        case UI_NAV_BACK:
        case UI_NAV_MENU:
          sMenu = false;
          break;
        case UI_NAV_DOWN:
          Selected = (Selected + 1) % count;
          break;
        case UI_NAV_UP:
          Selected = (Selected + count - 1) % count;
          break;
        case UI_NAV_CONFIRM:
          if (items[Selected].func != NULL)
            items[Selected].func();
          if (items[Selected].stayOpen)
          {
            items = buildMenuItems();
            if (Selected >= static_cast<int>(items.size()))
              Selected = static_cast<int>(items.size()) - 1;
            needRedraw = true;
          }
          else
          {
            sMenu = false;
          }
          break;
        default:
          break;
        }
      };

      while (sMenu && !done && SDL_PollEvent(&event))
      {
        if (event.type == SDL_QUIT)
        {
          done = true;
          sMenu = false;
          break;
        }
        if (event.type == SDL_APP_WILLENTERBACKGROUND)
        {
          Gamepad_ReleaseAll();
          SDL_PauseAudio(1);
          continue;
        }
        if (event.type == SDL_WINDOWEVENT &&
            (event.window.event == SDL_WINDOWEVENT_RESIZED ||
             event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED))
        {
          needRedraw = true;
          continue;
        }

        if (event.type == SDL_FINGERDOWN ||
            (event.type == SDL_MOUSEBUTTONDOWN &&
             event.button.which != SDL_TOUCH_MOUSEID &&
             event.button.button == SDL_BUTTON_LEFT))
        {
          int rw = 0, rh = 0;
          SDL_GetWindowSize(Screen, &rw, &rh);
          int px = (event.type == SDL_FINGERDOWN) ? static_cast<int>(event.tfinger.x * rw) : event.button.x;
          int py = (event.type == SDL_FINGERDOWN) ? static_cast<int>(event.tfinger.y * rh) : event.button.y;
          int vx = 0, vy = 0;
          if (menuMapWindowToVirtual(px, py, rw, rh, vx, vy))
          {
            if (vx >= MenuRect.x && vx < (MenuRect.x + MenuRect.w) &&
                vy >= MenuRect.y && vy < (MenuRect.y + MenuRect.h))
            {
              int relY = vy - (MenuRect.y + 22);
              int count = static_cast<int>(items.size());
              if (relY >= 0 && relY < count * 11)
              {
                Selected = relY / 11;
                if (items[Selected].func != NULL)
                  items[Selected].func();
                if (items[Selected].stayOpen)
                {
                  items = buildMenuItems();
                  needRedraw = true;
                }
                else
                {
                  sMenu = false;
                }
              }
            }
            else
            {
              sMenu = false;
            }
          }
          continue;
        }

        UiNavCmd cmd = nav.translate(event);
        if (cmd != UI_NAV_NONE)
          applyNav(cmd);
      }

      if (sMenu && !done)
      {
        UiNavCmd rep = nav.pollRepeat();
        if (rep != UI_NAV_NONE)
          applyNav(rep);
      }

      if (sMenu && !done && (OldSel != Selected || needRedraw))
        drawMenuItems(items, Selected);

      SDL_Delay(16);
    }

    TouchControls_SetSuppressed(false);
  }

  if (!sMenu && !done)
  {
    Paused = false;
    ResetAudioBuffer();
    SDL_PauseAudio(0);
  }
}

//******************************************************
// Schermata About (versione, autore e sito web)
//******************************************************

void ShowAbout(void)
{
  InitMenu();

  auto drawAbout = [&]() {
    if (CvScreen)
      SDL_UpperBlit(CvScreen, NULL, WindowSurface, &CvRect);

    SDL_Rect outerRect = {24, 52, 272, 136};
    SDL_Rect innerRect = {26, 54, 268, 132};
    SDL_FillRect(WindowSurface, &outerRect, SDL_MapRGB(WindowSurface->format, 255, 255, 255));
    SDL_FillRect(WindowSurface, &innerRect, SDL_MapRGB(WindowSurface->format, 0, 31, 63));

    const char *title = IsAndroidTvMode() ? "CREATIVEMU2 TV" : "CREATIVEMU2";
    auto toUpper = [](const char *s) {
      std::string out(s ? s : "");
      for (char &c : out)
        c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
      return out;
    };

    std::string verLine = "VERSION " + toUpper(CVEMU_VERSION);
    std::string authorLine = toUpper(CVEMU_AUTHOR);
    std::string webLine = toUpper(CVEMU_WEBSITE);

    int tw = stringWidth(font, "%s", title);
    drawString(WindowSurface, font, (VIDEO_WIDTH - tw) / 2, 66, "%s", title);

    int vw = stringWidth(font, "%s", verLine.c_str());
    drawString(WindowSurface, font, (VIDEO_WIDTH - vw) / 2, 84, "%s", verLine.c_str());

    int aw = stringWidth(font, "%s", authorLine.c_str());
    drawString(WindowSurface, font, (VIDEO_WIDTH - aw) / 2, 108, "%s", authorLine.c_str());

    int ww = stringWidth(font, "%s", webLine.c_str());
    drawString(WindowSurface, font, (VIDEO_WIDTH - ww) / 2, 126, "%s", webLine.c_str());

    const char *hint = "PRESS ANY BUTTON";
    int hw = stringWidth(font, "%s", hint);
    drawString(WindowSurface, font, (VIDEO_WIDTH - hw) / 2, 158, "%s", hint);

    PresentScreen();
  };

  drawAbout();

  bool dismissed = false;
  while (!dismissed && !done)
  {
    SDL_Event ev;
    while (!dismissed && !done && SDL_PollEvent(&ev))
    {
      if (ev.type == SDL_QUIT)
      {
        done = true;
        dismissed = true;
      }
      else if (ev.type == SDL_APP_WILLENTERBACKGROUND)
      {
        Gamepad_ReleaseAll();
        SDL_PauseAudio(1);
      }
      else if (ev.type == SDL_CONTROLLERDEVICEADDED || ev.type == SDL_CONTROLLERDEVICEREMOVED ||
               ev.type == SDL_JOYDEVICEADDED || ev.type == SDL_JOYDEVICEREMOVED)
      {
        Gamepad_HandleEvent(ev);
      }
      else if (ev.type == SDL_WINDOWEVENT &&
               (ev.window.event == SDL_WINDOWEVENT_RESIZED ||
                ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED))
      {
        drawAbout();
      }
      else if (isUiDismissEvent(ev))
      {
        dismissed = true;
      }
    }
    SDL_Delay(16);
  }
}

//******************************************************
// Tastierino virtuale CreatiVision navigabile da Gamepad
// e Telecomando Android TV (4x10 matrice)
//******************************************************

void ShowVirtualKeypad(void)
{
  struct VKeyDef
  {
    const char *label;
    int sdlKey;
  };

  static const VKeyDef kKeys[4][10] = {
      {{"1", SDLK_1}, {"2", SDLK_2}, {"3", SDLK_3}, {"4", SDLK_4}, {"5", SDLK_5},
       {"6", SDLK_6}, {"7", SDLK_7}, {"8", SDLK_8}, {"9", SDLK_9}, {"0", SDLK_0}},
      {{"Q", SDLK_q}, {"W", SDLK_w}, {"E", SDLK_e}, {"R", SDLK_r}, {"T", SDLK_t},
       {"Y", SDLK_y}, {"U", SDLK_u}, {"I", SDLK_i}, {"O", SDLK_o}, {"P", SDLK_p}},
      {{"A", SDLK_a}, {"S", SDLK_s}, {"D", SDLK_d}, {"F", SDLK_f}, {"G", SDLK_g},
       {"H", SDLK_h}, {"J", SDLK_j}, {"K", SDLK_k}, {"L", SDLK_l}, {"CR", SDLK_RETURN}},
      {{"Z", SDLK_z}, {"X", SDLK_x}, {"C", SDLK_c}, {"V", SDLK_v}, {"B", SDLK_b},
       {"N", SDLK_n}, {"M", SDLK_m}, {"SP", SDLK_SPACE}, {"BS", SDLK_BACKSPACE}, {"SH", SDLK_LSHIFT}},
  };

  static int curRow = 0;
  static int curCol = 0;

  bool wasPaused = Paused;
  Paused = true;
  SDL_PauseAudio(1);
  ResetAudioBuffer();
  Gamepad_ReleaseAll();
  TouchControls_SetSuppressed(true);

  InitMenu();
  GrayVideo();

  auto drawKeypad = [&]() {
    SDL_UpperBlit(CvScreen, NULL, WindowSurface, &CvRect);

    SDL_Rect outerRect = {10, 40, 300, 158};
    SDL_Rect innerRect = {12, 42, 296, 154};
    SDL_FillRect(WindowSurface, &outerRect, SDL_MapRGB(WindowSurface->format, 255, 255, 255));
    SDL_FillRect(WindowSurface, &innerRect, SDL_MapRGB(WindowSurface->format, 0, 31, 63));

    const char *title = "CREATIVISION KEYPAD";
    int tw = stringWidth(font, "%s", title);
    drawString(WindowSurface, font, (VIDEO_WIDTH - tw) / 2, 48, "%s", title);

    const int startX = 20;
    const int startY = 72;
    const int cellW = 28;
    const int cellH = 24;

    for (int r = 0; r < 4; ++r)
    {
      for (int c = 0; c < 10; ++c)
      {
        bool sel = (r == curRow && c == curCol);
        SDL_Rect cell = {startX + c * cellW, startY + r * cellH, cellW - 3, cellH - 4};
        Uint32 bg = sel
                        ? SDL_MapRGB(WindowSurface->format, 0xc0, 0xc0, 0x30)
                        : SDL_MapRGB(WindowSurface->format, 0x18, 0x38, 0x60);
        SDL_FillRect(WindowSurface, &cell, bg);

        SDLFont *f = sel ? fontDark : font;
        const char *lbl = kKeys[r][c].label;
        int lw = stringWidth(f, "%s", lbl);
        int tx = cell.x + (cell.w - lw) / 2;
        int ty = cell.y + 3;
        drawString(WindowSurface, f, tx, ty, "%s", lbl);
      }
    }

    const char *hint = "A:SEND KEY   B:CLOSE";
    int hw = stringWidth(font, "%s", hint);
    drawString(WindowSurface, font, (VIDEO_WIDTH - hw) / 2, 174, "%s", hint);

    PresentScreen();
  };

  drawKeypad();

  UiNavHelper nav;
  bool kpDone = false;

  while (!kpDone && !done)
  {
    int oldR = curRow;
    int oldC = curCol;
    bool needRedraw = false;

    auto applyNav = [&](UiNavCmd cmd) {
      switch (cmd)
      {
      case UI_NAV_UP:
        curRow = (curRow + 3) % 4;
        break;
      case UI_NAV_DOWN:
        curRow = (curRow + 1) % 4;
        break;
      case UI_NAV_LEFT:
        curCol = (curCol + 9) % 10;
        break;
      case UI_NAV_RIGHT:
        curCol = (curCol + 1) % 10;
        break;
      case UI_NAV_CONFIRM:
        queueVirtualKeyPulse(kKeys[curRow][curCol].sdlKey);
        kpDone = true;
        break;
      case UI_NAV_BACK:
      case UI_NAV_MENU:
        kpDone = true;
        break;
      default:
        break;
      }
    };

    SDL_Event ev;
    while (!kpDone && !done && SDL_PollEvent(&ev))
    {
      if (ev.type == SDL_QUIT)
      {
        done = true;
        kpDone = true;
        break;
      }
      if (ev.type == SDL_APP_WILLENTERBACKGROUND)
      {
        Gamepad_ReleaseAll();
        SDL_PauseAudio(1);
        continue;
      }
      if (ev.type == SDL_WINDOWEVENT &&
          (ev.window.event == SDL_WINDOWEVENT_RESIZED ||
           ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED))
      {
        needRedraw = true;
        continue;
      }

      UiNavCmd cmd = nav.translate(ev);
      if (cmd != UI_NAV_NONE)
        applyNav(cmd);
    }

    if (!kpDone && !done)
    {
      UiNavCmd rep = nav.pollRepeat();
      if (rep != UI_NAV_NONE)
        applyNav(rep);
    }

    if (!kpDone && !done && (oldR != curRow || oldC != curCol || needRedraw))
      drawKeypad();

    SDL_Delay(16);
  }

  TouchControls_SetSuppressed(false);
  if (!wasPaused && !sMenu && !done)
  {
    Paused = false;
    ResetAudioBuffer();
    SDL_PauseAudio(0);
  }
}

//******************************************************
// Cambia la palette dello schermo in toni di grigio
//******************************************************

void GrayVideo(void)
{
  SDL_SetPaletteColors(CvScreen->format->palette, SDL_CvPalBw, 0, 16);
  SDL_UpperBlit(CvScreen, NULL, WindowSurface, &CvRect);
  PresentScreen();
}

//******************************************************
// Mette in pausa l'emulazione
//******************************************************

void PauseCv(void)
{
  // Se sono in pausa...
  if (Paused)
  {
    // Disativa il timer video
    if (sMenu)
    {
      sMenu = false;
      ShowMenu();
    }
    GrayVideo();
    font = initFont(0, 0, 1, 20);
    rect2.w = 50;
    rect2.h = 16;
    rect2.x = VIDEO_WIDTH / 2 - 25;
    rect2.y = VIDEO_HEIGHT / 2;
    color = SDL_MapRGB(WindowSurface->format, 0x90, 0x9f, 0xdf);
    SDL_FillRect(WindowSurface, &rect2, color);
    drawString(WindowSurface, font, VIDEO_WIDTH / 2 - 20, VIDEO_HEIGHT / 2, "PAUSE");
    PresentScreen();
  }
}

//******************************************************
// Salva una foto dell'emulatore
//******************************************************

void Snapshot(void)
{
  char name[255];

  if (MKDIR("snapshots") != 0 && errno != EEXIST)
  {
    printf("Impossibile creare la cartella snapshots\n");
    return;
  }

  snprintf(name, sizeof(name), "snapshots/shot_%lld.bmp", static_cast<long long>(time(NULL)));

  SDL_SetPaletteColors(CvScreen->format->palette, SDL_CvPal, 0, 16);

  SDL_SaveBMP(CvScreen, name);
  SDL_SetPaletteColors(CvScreen->format->palette, SDL_CvPalBw, 0, 16);
}

namespace
{

struct RomBrowserEntry
{
  std::string name;
  bool isDir;
  bool isParent;
};

bool hasRomExtension(const std::string &name)
{
  if (name.size() < 4)
    return false;
  std::string ext = name.substr(name.size() - 4);
  for (char &c : ext)
    c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  return (ext == ".rom" || ext == ".bin");
}

std::string toUpperString(const std::string &s)
{
  std::string out = s;
  for (char &c : out)
    c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
  return out;
}

bool caseInsensitiveLess(const std::string &a, const std::string &b)
{
  size_t len = (a.size() < b.size()) ? a.size() : b.size();
  for (size_t i = 0; i < len; ++i)
  {
    int ca = tolower(static_cast<unsigned char>(a[i]));
    int cb = tolower(static_cast<unsigned char>(b[i]));
    if (ca != cb)
      return ca < cb;
  }
  return a.size() < b.size();
}

std::string fitTextToWidth(SDLFont *f, const std::string &text, int maxPx, bool trimLeft = false)
{
  if (!f || stringWidth(f, "%s", text.c_str()) <= maxPx)
    return text;

  const std::string ellipsis = "..";
  if (trimLeft)
  {
    for (size_t start = 1; start < text.size(); ++start)
    {
      std::string candidate = ellipsis + text.substr(start);
      if (stringWidth(f, "%s", candidate.c_str()) <= maxPx)
        return candidate;
    }
  }
  else
  {
    for (size_t len = text.size(); len > 0; --len)
    {
      std::string candidate = text.substr(0, len - 1) + ellipsis;
      if (stringWidth(f, "%s", candidate.c_str()) <= maxPx)
        return candidate;
    }
  }
  return ellipsis;
}

std::string buildDirPath(const std::string &romsRoot, const std::string &subDir)
{
  if (subDir.empty())
    return romsRoot;
  return romsRoot + "/" + subDir;
}

std::string parentSubDir(const std::string &subDir, std::string &exitedFolder)
{
  size_t slash = subDir.rfind('/');
  if (slash == std::string::npos)
  {
    exitedFolder = subDir;
    return "";
  }
  exitedFolder = subDir.substr(slash + 1);
  return subDir.substr(0, slash);
}

bool scanRomDirectory(const std::string &romsRoot, const std::string &subDir, std::vector<RomBrowserEntry> &entries)
{
  entries.clear();
  std::string currentPath = buildDirPath(romsRoot, subDir);

  if (!subDir.empty())
    entries.push_back({"..", true, true});

  std::vector<RomBrowserEntry> found;

#ifdef WINDOWS
  struct _finddata_t c_file;
  std::string searchPath = currentPath + "/*";
  intptr_t hFile = _findfirst(searchPath.c_str(), &c_file);
  if (hFile == -1)
  {
    if (errno != ENOENT)
      return false;
    return true;
  }
  do
  {
    std::string name(c_file.name);
    if (name.empty() || name[0] == '.')
      continue;
    bool isDir = (c_file.attrib & _A_SUBDIR) != 0;
    if (isDir || hasRomExtension(name))
      found.push_back({name, isDir, false});
  } while (_findnext(hFile, &c_file) == 0);
  _findclose(hFile);
#else
  DIR *dir = opendir(currentPath.c_str());
  if (dir == NULL)
  {
    printf("Error: Could not open directory %s: %s\n", currentPath.c_str(), strerror(errno));
    return false;
  }
  struct dirent *ent;
  while ((ent = readdir(dir)) != NULL)
  {
    std::string name(ent->d_name);
    if (name.empty() || name[0] == '.')
      continue;

    std::string fullItemPath = currentPath + "/" + name;
    struct stat st;
    bool isDir = false;
    if (stat(fullItemPath.c_str(), &st) == 0)
      isDir = S_ISDIR(st.st_mode);

    if (isDir || hasRomExtension(name))
      found.push_back({name, isDir, false});
  }
  closedir(dir);
#endif

  std::sort(found.begin(), found.end(), [](const RomBrowserEntry &a, const RomBrowserEntry &b) {
    if (a.isDir != b.isDir)
      return a.isDir > b.isDir; // Directories first
    return caseInsensitiveLess(a.name, b.name);
  });

  entries.insert(entries.end(), found.begin(), found.end());
  return true;
}

bool mapWindowToVirtual(int px, int py, int winW, int winH, int &vx, int &vy)
{
  return menuMapWindowToVirtual(px, py, winW, winH, vx, vy);
}

} // namespace

void LoadRom(void)
{
  TouchControls_SetSuppressed(true);
  Gamepad_ReleaseAll();
  static std::string lastSubDir;

  // Get executable path to resolve root directory
  char exePath[1024] = {0};
  char rootDir[1024] = ".";
  #ifdef __ANDROID__
    const char *androidStorage = SDL_AndroidGetExternalStoragePath();
    if (androidStorage && *androidStorage) {
      snprintf(rootDir, sizeof(rootDir), "%s", androidStorage);
    }
  #elif defined(__EMSCRIPTEN__)
    // Emscripten virtual filesystem uses "." as root directory.
  #elif defined(WINDOWS)
    GetModuleFileName(NULL, exePath, sizeof(exePath));
  #else
    ssize_t len = readlink("/proc/self/exe", exePath, sizeof(exePath) - 1);
    if (len != -1) exePath[len] = '\0';
  #endif

  if (strlen(exePath) > 0) {
    char *lastSlash = strrchr(exePath, '/');
    #ifdef WINDOWS
      if (!lastSlash) lastSlash = strrchr(exePath, '\\');
    #endif

    if (lastSlash) {
      size_t dirLen = static_cast<size_t>(lastSlash - exePath);
      if (dirLen >= sizeof(rootDir)) dirLen = sizeof(rootDir) - 1;
      strncpy(rootDir, exePath, dirLen);
      rootDir[dirLen] = '\0';
    }
  }

  std::string romsRoot = std::string(rootDir) + "/roms";
  std::string currentSubDir = lastSubDir;
  std::vector<RomBrowserEntry> entries;

  if (!scanRomDirectory(romsRoot, currentSubDir, entries))
  {
    currentSubDir.clear();
    scanRomDirectory(romsRoot, currentSubDir, entries);
  }

  printf("Searching for ROMs in: %s\n", buildDirPath(romsRoot, currentSubDir).c_str());

  if (entries.empty()) {
    SDL_UpperBlit(CvScreen, NULL, WindowSurface, &CvRect);
    SDL_Rect outerRect = { 10, 90, 300, 70 };
    SDL_Rect innerRect = { 12, 92, 296, 66 };
    SDL_FillRect(WindowSurface, &outerRect, SDL_MapRGB(WindowSurface->format, 255, 0, 0));
    SDL_FillRect(WindowSurface, &innerRect, SDL_MapRGB(WindowSurface->format, 63, 0, 0));

    char errorMsg[1080];
    snprintf(errorMsg, sizeof(errorMsg), "NO ROMS FOUND in %s", romsRoot.c_str());
    drawString(WindowSurface, font, 20, 98, "%s", fitTextToWidth(font, errorMsg, 276).c_str());
    drawString(WindowSurface, font, 20, 118, "Check folder...");
    PresentScreen();
    bool keyPressed = false;
    while (!keyPressed && !done) {
      SDL_Event ev;
      while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) done = true;
        else if (ev.type == SDL_CONTROLLERDEVICEADDED || ev.type == SDL_CONTROLLERDEVICEREMOVED ||
                 ev.type == SDL_JOYDEVICEADDED || ev.type == SDL_JOYDEVICEREMOVED)
          Gamepad_HandleEvent(ev);
        else if (isUiDismissEvent(ev)) keyPressed = true;
      }
      SDL_Delay(16);
    }
    TouchControls_SetSuppressed(false);
    return;
  }

  int selected = 0;
  int scrollOffset = 0;
  bool inputDone = false;
  bool inputCancel = false;
  std::string selectedRomPath;
  const int maxVisible = 9;

  auto navigateUp = [&]() {
    if (currentSubDir.empty())
      return;
    std::string exitedFolder;
    std::string nextSubDir = parentSubDir(currentSubDir, exitedFolder);
    std::vector<RomBrowserEntry> nextEntries;
    if (scanRomDirectory(romsRoot, nextSubDir, nextEntries))
    {
      currentSubDir = nextSubDir;
      entries.swap(nextEntries);
      selected = 0;
      scrollOffset = 0;
      for (int idx = 0; idx < static_cast<int>(entries.size()); ++idx)
      {
        if (entries[idx].isDir && !entries[idx].isParent && entries[idx].name == exitedFolder)
        {
          selected = idx;
          if (selected >= maxVisible)
            scrollOffset = selected - maxVisible + 1;
          break;
        }
      }
    }
  };

  auto enterDirectory = [&](const std::string &dirName) {
    std::string nextSubDir = currentSubDir.empty() ? dirName : (currentSubDir + "/" + dirName);
    std::vector<RomBrowserEntry> nextEntries;
    if (scanRomDirectory(romsRoot, nextSubDir, nextEntries))
    {
      currentSubDir = nextSubDir;
      entries.swap(nextEntries);
      selected = 0;
      scrollOffset = 0;
    }
  };

  auto activateEntry = [&](int idx) {
    int count = static_cast<int>(entries.size());
    if (idx < 0 || idx >= count)
      return;
    const RomBrowserEntry &entry = entries[idx];
    if (entry.isParent)
    {
      navigateUp();
    }
    else if (entry.isDir)
    {
      enterDirectory(entry.name);
    }
    else
    {
      selectedRomPath = buildDirPath(romsRoot, currentSubDir) + "/" + entry.name;
      lastSubDir = currentSubDir;
      inputDone = true;
    }
  };

  auto applyRomNav = [&](UiNavCmd cmd) {
    int count = static_cast<int>(entries.size());
    switch (cmd)
    {
    case UI_NAV_CONFIRM:
    case UI_NAV_MENU:
      activateEntry(selected);
      break;
    case UI_NAV_RIGHT:
      if (selected >= 0 && selected < count &&
          entries[selected].isDir && !entries[selected].isParent)
      {
        enterDirectory(entries[selected].name);
      }
      break;
    case UI_NAV_LEFT:
      navigateUp();
      break;
    case UI_NAV_BACK:
      if (!currentSubDir.empty())
        navigateUp();
      else
        inputCancel = true;
      break;
    case UI_NAV_UP:
      if (selected > 0)
      {
        selected--;
        if (selected < scrollOffset)
          scrollOffset = selected;
      }
      break;
    case UI_NAV_DOWN:
      if (selected < count - 1)
      {
        selected++;
        if (selected >= scrollOffset + maxVisible)
          scrollOffset = selected - maxVisible + 1;
      }
      break;
    case UI_NAV_PAGE_UP:
      if (selected > 0)
      {
        selected -= maxVisible;
        if (selected < 0)
          selected = 0;
        if (selected < scrollOffset)
          scrollOffset = selected;
      }
      break;
    case UI_NAV_PAGE_DOWN:
      if (selected < count - 1)
      {
        selected += maxVisible;
        if (selected >= count)
          selected = count - 1;
        if (selected >= scrollOffset + maxVisible)
          scrollOffset = selected - maxVisible + 1;
      }
      break;
    default:
      break;
    }
  };

  bool touchActive = false;
  SDL_FingerID activeFinger = 0;
  int touchStartVy = 0;
  int touchLastVy = 0;
  bool touchDragging = false;
  int dragAccum = 0;
  int touchDownIdx = -1;

  const int rowHeight = 12;
  const int textStartY = 66;
  // Font glyphs in fontdata.h occupy cell rows 5..11 (7 px tall).
  // Starting the 11 px highlight at +3 px gives 2 px padding above and below the text.
  const int selOffsetY = 3;
  const int listTopY = textStartY + selOffsetY;

  UiNavHelper nav;

  while (!inputDone && !inputCancel && !done)
  {
    SDL_UpperBlit(CvScreen, NULL, WindowSurface, &CvRect);

    SDL_Rect outerRect = { 10, 40, 300, 160 };
    SDL_Rect innerRect = { 12, 42, 296, 156 };
    SDL_FillRect(WindowSurface, &outerRect, SDL_MapRGB(WindowSurface->format, 255, 255, 255));
    SDL_FillRect(WindowSurface, &innerRect, SDL_MapRGB(WindowSurface->format, 0, 31, 63));

    std::string header = currentSubDir.empty()
                             ? "SELECT ROM:"
                             : ("ROM: /" + toUpperString(currentSubDir));
    header = fitTextToWidth(font, header, 276, !currentSubDir.empty());
    drawString(WindowSurface, font, 20, 48, "%s", header.c_str());

    int entryCount = static_cast<int>(entries.size());
    for (int i = 0; i < maxVisible && (i + scrollOffset) < entryCount; i++) {
      int idx = i + scrollOffset;
      const RomBrowserEntry &entry = entries[idx];

      std::string displayName = entry.isDir
                                    ? ("[" + toUpperString(entry.name) + "]")
                                    : toUpperString(entry.name);
      displayName = fitTextToWidth(font, displayName, 276);

      if (idx == selected) {
        SDL_Rect selRect = { 16, listTopY + i * rowHeight, 288, 11 };
        SDL_FillRect(WindowSurface, &selRect, SDL_MapRGB(WindowSurface->format, 0x7f, 0x7f, 0x3f));
      }
      drawString(WindowSurface, font, 20, textStartY + i * rowHeight, "%s", displayName.c_str());
    }

    const char *footer = "A:OPEN  B:BACK  L1/R1:PAGE";
    int footerW = stringWidth(font, "%s", footer);
    drawString(WindowSurface, font, (VIDEO_WIDTH - footerW) / 2, 180, "%s", footer);

    PresentScreen();

    SDL_Event ev;
    while (!inputDone && !inputCancel && !done && SDL_PollEvent(&ev))
    {
      if (ev.type == SDL_QUIT)
      {
        done = true;
        inputCancel = true;
      }
      else if (ev.type == SDL_APP_WILLENTERBACKGROUND)
      {
        Gamepad_ReleaseAll();
        SDL_PauseAudio(1);
      }
      else if (ev.type == SDL_FINGERDOWN)
      {
        int rw = 0, rh = 0;
        SDL_GetWindowSize(Screen, &rw, &rh);
        int px = static_cast<int>(ev.tfinger.x * rw);
        int py = static_cast<int>(ev.tfinger.y * rh);
        int vx = 0, vy = 0;
        if (!touchActive && mapWindowToVirtual(px, py, rw, rh, vx, vy) &&
            vx >= 12 && vx < 308 && vy >= 42 && vy < 198)
        {
          touchActive = true;
          activeFinger = ev.tfinger.fingerId;
          touchStartVy = vy;
          touchLastVy = vy;
          touchDragging = false;
          dragAccum = 0;
          touchDownIdx = -1;

          if (vy >= listTopY && vy < listTopY + maxVisible * rowHeight)
          {
            int row = (vy - listTopY) / rowHeight;
            int idx = scrollOffset + row;
            if (idx >= 0 && idx < static_cast<int>(entries.size()))
            {
              selected = idx;
              touchDownIdx = idx;
            }
          }
        }
      }
      else if (ev.type == SDL_FINGERMOTION)
      {
        if (touchActive && ev.tfinger.fingerId == activeFinger)
        {
          int rw = 0, rh = 0;
          SDL_GetWindowSize(Screen, &rw, &rh);
          int px = static_cast<int>(ev.tfinger.x * rw);
          int py = static_cast<int>(ev.tfinger.y * rh);
          int vx = 0, vy = 0;
          if (mapWindowToVirtual(px, py, rw, rh, vx, vy))
          {
            if (abs(vy - touchStartVy) > 5)
              touchDragging = true;

            dragAccum += (vy - touchLastVy);
            touchLastVy = vy;

            int maxScroll = static_cast<int>(entries.size()) - maxVisible;
            if (maxScroll < 0) maxScroll = 0;

            while (dragAccum <= -12)
            {
              dragAccum += 12;
              if (scrollOffset < maxScroll)
                scrollOffset++;
            }
            while (dragAccum >= 12)
            {
              dragAccum -= 12;
              if (scrollOffset > 0)
                scrollOffset--;
            }
          }
        }
      }
      else if (ev.type == SDL_FINGERUP)
      {
        if (touchActive && ev.tfinger.fingerId == activeFinger)
        {
          touchActive = false;
          if (!touchDragging && touchDownIdx >= 0)
          {
            int rw = 0, rh = 0;
            SDL_GetWindowSize(Screen, &rw, &rh);
            int px = static_cast<int>(ev.tfinger.x * rw);
            int py = static_cast<int>(ev.tfinger.y * rh);
            int vx = 0, vy = 0;
            if (mapWindowToVirtual(px, py, rw, rh, vx, vy) &&
                vx >= 12 && vx < 308 && vy >= listTopY && vy < listTopY + maxVisible * rowHeight)
            {
              int row = (vy - listTopY) / rowHeight;
              int idx = scrollOffset + row;
              if (idx == touchDownIdx)
              {
                activateEntry(idx);
              }
            }
          }
        }
      }
      else if (ev.type == SDL_MOUSEBUTTONDOWN)
      {
        if (ev.button.which != SDL_TOUCH_MOUSEID && ev.button.button == SDL_BUTTON_LEFT)
        {
          int rw = 0, rh = 0;
          SDL_GetWindowSize(Screen, &rw, &rh);
          int vx = 0, vy = 0;
          if (mapWindowToVirtual(ev.button.x, ev.button.y, rw, rh, vx, vy) &&
              vx >= 12 && vx < 308 && vy >= listTopY && vy < listTopY + maxVisible * rowHeight)
          {
            int row = (vy - listTopY) / rowHeight;
            int idx = scrollOffset + row;
            if (idx >= 0 && idx < static_cast<int>(entries.size()))
            {
              selected = idx;
              activateEntry(idx);
            }
          }
        }
      }
      else if (ev.type == SDL_MOUSEWHEEL)
      {
        int maxScroll = static_cast<int>(entries.size()) - maxVisible;
        if (maxScroll < 0) maxScroll = 0;
        scrollOffset -= ev.wheel.y;
        if (scrollOffset < 0) scrollOffset = 0;
        if (scrollOffset > maxScroll) scrollOffset = maxScroll;
      }
      else
      {
        UiNavCmd cmd = nav.translate(ev);
        if (cmd != UI_NAV_NONE)
          applyRomNav(cmd);
      }
    }

    if (!inputDone && !inputCancel && !done)
    {
      UiNavCmd rep = nav.pollRepeat();
      if (rep != UI_NAV_NONE)
        applyRomNav(rep);
    }

    SDL_Delay(16);
  }

  if (inputDone && !done)
  {
    size_t copyLen = selectedRomPath.size();
    if (copyLen >= sizeof(RomName)) copyLen = sizeof(RomName) - 1;
    memcpy(RomName, selectedRomPath.c_str(), copyLen);
    RomName[copyLen] = '\0';
    if (createCvMemory(cvMemory, BiosName, selectedRomPath.c_str()))
    {
      reset6502();
    }
    else
    {
      SDL_UpperBlit(CvScreen, NULL, WindowSurface, &CvRect);
      SDL_Rect outerRect = { 10, 90, 300, 70 };
      SDL_Rect innerRect = { 12, 92, 296, 66 };
      SDL_FillRect(WindowSurface, &outerRect, SDL_MapRGB(WindowSurface->format, 255, 0, 0));
      SDL_FillRect(WindowSurface, &innerRect, SDL_MapRGB(WindowSurface->format, 63, 0, 0));
      drawString(WindowSurface, font, 20, 98, "LOAD ERROR!");
      drawString(WindowSurface, font, 20, 118, "Press any button to return...");
      PresentScreen();
      bool keyPressed = false;
      while (!keyPressed && !done)
      {
        SDL_Event ev;
        while (SDL_PollEvent(&ev))
        {
          if (ev.type == SDL_QUIT) done = true;
          else if (ev.type == SDL_CONTROLLERDEVICEADDED || ev.type == SDL_CONTROLLERDEVICEREMOVED ||
                   ev.type == SDL_JOYDEVICEADDED || ev.type == SDL_JOYDEVICEREMOVED)
            Gamepad_HandleEvent(ev);
          else if (isUiDismissEvent(ev)) keyPressed = true;
        }
        SDL_Delay(16);
      }
    }
  }
  TouchControls_SetSuppressed(false);
}
