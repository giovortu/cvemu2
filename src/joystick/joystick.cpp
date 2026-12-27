//****************************************************************************************
//
// CvEmu2 - USB / Bluetooth Gamepad & Joystick support (SDL_GameController + SDL_Joystick)
//
//****************************************************************************************

#include "joystick.h"
#include "../cpu/cpu6502.h"

#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

extern int LeftJoy;
extern int RightJoy;

namespace
{

constexpr int kMaxPads = 2;
constexpr float kAnalogDeadzone = 8000.0f;

// 8-direction CreatiVision joystick active-low bitmasks (bits 0..6).
// Index 0 = Down (+90 deg), proceeding counterclockwise in 45-deg steps:
//   0: D (0x02), 1: DR (0x07), 2: R (0x04), 3: UR (0x4c),
//   4: U (0x08), 5: UL (0x38), 6: L (0x20), 7: DL (0x62).
static const int kJoy8LowBits[8] = {
    0x02, 0x07, 0x04, 0x4c,
    0x08, 0x38, 0x20, 0x62};

struct PadState
{
  SDL_GameController *controller = nullptr;
  SDL_Joystick *joystick = nullptr;
  SDL_JoystickID instanceId = -1;
  int axisX = 0;
  int axisY = 0;
  bool dpadUp = false;
  bool dpadDown = false;
  bool dpadLeft = false;
  bool dpadRight = false;
  Uint8 hat = SDL_HAT_CENTERED;
  bool btn1 = false;
  bool btn2B = false;
  bool btn2X = false;
  int appliedBits = 0;
};

PadState g_pads[kMaxPads];

int *joyRegisterForSlot(int slot)
{
  return (slot == 0) ? &LeftJoy : &RightJoy;
}

int findSlotByInstanceId(SDL_JoystickID id)
{
  for (int i = 0; i < kMaxPads; ++i)
  {
    if (g_pads[i].instanceId == id && (g_pads[i].controller != nullptr || g_pads[i].joystick != nullptr))
      return i;
  }
  return -1;
}

void applySlotToJoy(int slot)
{
  if (slot < 0 || slot >= kMaxPads)
    return;

  PadState &p = g_pads[slot];
  int dirLowBits = 0;

  int dx = ((p.dpadRight || (p.hat & SDL_HAT_RIGHT)) ? 1 : 0) -
           ((p.dpadLeft || (p.hat & SDL_HAT_LEFT)) ? 1 : 0);
  int dy = ((p.dpadDown || (p.hat & SDL_HAT_DOWN)) ? 1 : 0) -
           ((p.dpadUp || (p.hat & SDL_HAT_UP)) ? 1 : 0);

  if (dx != 0 || dy != 0)
  {
    static const int kDirLowBits[3][3] = {
        {0x38, 0x08, 0x4c},
        {0x20, 0x00, 0x04},
        {0x62, 0x02, 0x07},
    };
    dirLowBits = kDirLowBits[dy + 1][dx + 1];
  }
  else
  {
    float fx = static_cast<float>(p.axisX);
    float fy = static_cast<float>(p.axisY);
    float dist = std::sqrt(fx * fx + fy * fy);
    if (dist >= kAnalogDeadzone)
    {
      double angle = std::atan2(static_cast<double>(fx), static_cast<double>(fy));
      if (angle < 0.0)
        angle += 2.0 * M_PI;
      const double sector = (2.0 * M_PI) / 8.0;
      int dir = static_cast<int>(std::floor((angle + sector * 0.5) / sector)) & 7;
      dirLowBits = kJoy8LowBits[dir];
    }
  }

  int newBits = dirLowBits;
  if (p.btn2B || p.btn2X)
    newBits |= 0x0c;
  if (p.btn1)
    newBits |= 0x80;

  if (p.appliedBits != newBits)
  {
    int *joyReg = joyRegisterForSlot(slot);
    *joyReg |= p.appliedBits;
    *joyReg &= ~newBits;
    p.appliedBits = newBits;
  }
}

void openDevice(int deviceIndex)
{
  SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(deviceIndex);
  if (id >= 0 && findSlotByInstanceId(id) >= 0)
    return;

  int freeSlot = -1;
  for (int i = 0; i < kMaxPads; ++i)
  {
    if (g_pads[i].controller == nullptr && g_pads[i].joystick == nullptr)
    {
      freeSlot = i;
      break;
    }
  }
  if (freeSlot < 0)
    return;

  PadState &p = g_pads[freeSlot];
  p = PadState{};

  if (SDL_IsGameController(deviceIndex))
  {
    p.controller = SDL_GameControllerOpen(deviceIndex);
    if (p.controller)
    {
      SDL_Joystick *js = SDL_GameControllerGetJoystick(p.controller);
      p.instanceId = js ? SDL_JoystickInstanceID(js) : -1;
    }
  }
  else
  {
    p.joystick = SDL_JoystickOpen(deviceIndex);
    if (p.joystick)
      p.instanceId = SDL_JoystickInstanceID(p.joystick);
  }
}

void closeDeviceById(SDL_JoystickID id)
{
  int slot = findSlotByInstanceId(id);
  if (slot < 0)
    return;

  PadState &p = g_pads[slot];
  if (p.appliedBits != 0)
  {
    int *joyReg = joyRegisterForSlot(slot);
    *joyReg |= p.appliedBits;
  }
  if (p.controller)
    SDL_GameControllerClose(p.controller);
  if (p.joystick)
    SDL_JoystickClose(p.joystick);
  p = PadState{};
}

} // namespace

void Gamepad_Init(void)
{
  SDL_GameControllerEventState(SDL_ENABLE);
  SDL_JoystickEventState(SDL_ENABLE);

  int count = SDL_NumJoysticks();
  for (int i = 0; i < count; ++i)
    openDevice(i);
}

void Gamepad_Shutdown(void)
{
  for (int i = 0; i < kMaxPads; ++i)
  {
    if (g_pads[i].appliedBits != 0)
    {
      int *joyReg = joyRegisterForSlot(i);
      *joyReg |= g_pads[i].appliedBits;
    }
    if (g_pads[i].controller)
      SDL_GameControllerClose(g_pads[i].controller);
    if (g_pads[i].joystick)
      SDL_JoystickClose(g_pads[i].joystick);
    g_pads[i] = PadState{};
  }
}

bool Gamepad_HandleEvent(const SDL_Event &ev)
{
  switch (ev.type)
  {
  case SDL_CONTROLLERDEVICEADDED:
    openDevice(ev.cdevice.which);
    return true;

  case SDL_CONTROLLERDEVICEREMOVED:
    closeDeviceById(ev.cdevice.which);
    return true;

  case SDL_CONTROLLERAXISMOTION:
  {
    int slot = findSlotByInstanceId(ev.caxis.which);
    if (slot < 0)
      return false;
    if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX)
      g_pads[slot].axisX = ev.caxis.value;
    else if (ev.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY)
      g_pads[slot].axisY = ev.caxis.value;
    else
      return false;
    applySlotToJoy(slot);
    return true;
  }

  case SDL_CONTROLLERBUTTONDOWN:
  case SDL_CONTROLLERBUTTONUP:
  {
    int slot = findSlotByInstanceId(ev.cbutton.which);
    if (slot < 0)
      return false;
    bool pressed = (ev.type == SDL_CONTROLLERBUTTONDOWN);
    PadState &p = g_pads[slot];
    switch (ev.cbutton.button)
    {
    case SDL_CONTROLLER_BUTTON_DPAD_UP:
      p.dpadUp = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
      p.dpadDown = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
      p.dpadLeft = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
      p.dpadRight = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_A:
      p.btn1 = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_B:
      p.btn2B = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_X:
      p.btn2X = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_BACK:
      if (pressed)
        nmi6502();
      return true;
    default:
      return false;
    }
    applySlotToJoy(slot);
    return true;
  }

  case SDL_JOYDEVICEADDED:
    openDevice(ev.jdevice.which);
    return true;

  case SDL_JOYDEVICEREMOVED:
    closeDeviceById(ev.jdevice.which);
    return true;

  case SDL_JOYAXISMOTION:
  {
    int slot = findSlotByInstanceId(ev.jaxis.which);
    if (slot < 0 || g_pads[slot].controller != nullptr)
      return false;
    if (ev.jaxis.axis == 0)
      g_pads[slot].axisX = ev.jaxis.value;
    else if (ev.jaxis.axis == 1)
      g_pads[slot].axisY = ev.jaxis.value;
    else
      return false;
    applySlotToJoy(slot);
    return true;
  }

  case SDL_JOYHATMOTION:
  {
    int slot = findSlotByInstanceId(ev.jhat.which);
    if (slot < 0 || g_pads[slot].controller != nullptr)
      return false;
    if (ev.jhat.hat != 0)
      return false;
    g_pads[slot].hat = ev.jhat.value;
    applySlotToJoy(slot);
    return true;
  }

  case SDL_JOYBUTTONDOWN:
  case SDL_JOYBUTTONUP:
  {
    int slot = findSlotByInstanceId(ev.jbutton.which);
    if (slot < 0 || g_pads[slot].controller != nullptr)
      return false;
    bool pressed = (ev.type == SDL_JOYBUTTONDOWN);
    PadState &p = g_pads[slot];
    if (ev.jbutton.button == 0)
      p.btn1 = pressed;
    else if (ev.jbutton.button == 1)
      p.btn2B = pressed;
    else if (ev.jbutton.button == 2)
      p.btn2X = pressed;
    else
      return false;
    applySlotToJoy(slot);
    return true;
  }

  default:
    return false;
  }
}
