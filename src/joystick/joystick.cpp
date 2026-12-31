//****************************************************************************************
//
// CvEmu2 - USB / Bluetooth Gamepad & Joystick support (SDL_GameController + SDL_Joystick)
//
//****************************************************************************************

#include "joystick.h"

#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

extern int LeftKeys;
extern int LeftJoy;
extern int RightJoy;

namespace
{

constexpr int kMaxPads = 2;
constexpr float kAnalogDeadzone = 8000.0f;
constexpr int kTriggerThreshold = 16000;

// Active-low bitmasks for quick keyboard shortcuts on gamepad:
// Left keyboard 'B' -> LeftKeys &= 0xF9 (clear bits 0x06)
// Right joy Fire 2 / SPACE -> RightJoy &= 0xF3 (clear bits 0x0C)
constexpr int kLeftKeyBBits = 0x06;
constexpr int kRightJoySpaceBits = 0x0c;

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
  bool btn1A = false;
  bool btn1R1 = false;
  bool btn2B = false;
  bool btn2X = false;
  bool btn2L1 = false;
  bool btnKeyB = false;
  bool btnKeySpace = false;
  bool l2Held = false;
};

PadState g_pads[kMaxPads];
bool g_portsSwapped = false;
int g_appliedLeftJoy = 0;
int g_appliedRightJoy = 0;
int g_appliedLeftKeys = 0;

int findSlotByInstanceId(SDL_JoystickID id)
{
  for (int i = 0; i < kMaxPads; ++i)
  {
    if (g_pads[i].instanceId == id && (g_pads[i].controller != nullptr || g_pads[i].joystick != nullptr))
      return i;
  }
  return -1;
}

int computePadJoyBits(const PadState &p)
{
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

  int bits = dirLowBits;
  if (p.btn2B || p.btn2X || p.btn2L1)
    bits |= 0x0c;
  if (p.btn1A || p.btn1R1)
    bits |= 0x80;
  return bits;
}

void applyAllPads(void)
{
  int newLeftJoy = 0;
  int newRightJoy = 0;
  int newLeftKeys = 0;

  for (int i = 0; i < kMaxPads; ++i)
  {
    const PadState &p = g_pads[i];
    if (p.controller == nullptr && p.joystick == nullptr)
      continue;

    int joyBits = computePadJoyBits(p);
    bool targetRight = (i == 0) ? g_portsSwapped : !g_portsSwapped;
    if (targetRight)
      newRightJoy |= joyBits;
    else
      newLeftJoy |= joyBits;

    if (p.btnKeyB)
      newLeftKeys |= kLeftKeyBBits;
    if (p.btnKeySpace)
      newRightJoy |= kRightJoySpaceBits;
  }

  if (g_appliedLeftJoy != newLeftJoy)
  {
    LeftJoy |= g_appliedLeftJoy;
    LeftJoy &= ~newLeftJoy;
    g_appliedLeftJoy = newLeftJoy;
  }
  if (g_appliedRightJoy != newRightJoy)
  {
    RightJoy |= g_appliedRightJoy;
    RightJoy &= ~newRightJoy;
    g_appliedRightJoy = newRightJoy;
  }
  if (g_appliedLeftKeys != newLeftKeys)
  {
    LeftKeys |= g_appliedLeftKeys;
    LeftKeys &= ~newLeftKeys;
    g_appliedLeftKeys = newLeftKeys;
  }
}

void clearPadInputs(PadState &p)
{
  p.axisX = 0;
  p.axisY = 0;
  p.dpadUp = false;
  p.dpadDown = false;
  p.dpadLeft = false;
  p.dpadRight = false;
  p.hat = SDL_HAT_CENTERED;
  p.btn1A = false;
  p.btn1R1 = false;
  p.btn2B = false;
  p.btn2X = false;
  p.btn2L1 = false;
  p.btnKeyB = false;
  p.btnKeySpace = false;
  p.l2Held = false;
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

  bool isGC = (SDL_IsGameController(deviceIndex) == SDL_TRUE);
  SDL_Joystick *js = nullptr;

  if (isGC)
  {
    p.controller = SDL_GameControllerOpen(deviceIndex);
    if (p.controller)
    {
      js = SDL_GameControllerGetJoystick(p.controller);
      p.instanceId = js ? SDL_JoystickInstanceID(js) : -1;
    }
  }
  else
  {
    p.joystick = SDL_JoystickOpen(deviceIndex);
    if (p.joystick)
    {
      js = p.joystick;
      p.instanceId = SDL_JoystickInstanceID(p.joystick);
    }
  }

  if (js)
  {
    char guidStr[64] = {0};
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(js), guidStr, sizeof(guidStr));
    SDL_Log("Gamepad slot %d opened: name='%s' guid=%s gc=%d axes=%d buttons=%d hats=%d",
            freeSlot,
            SDL_JoystickName(js) ? SDL_JoystickName(js) : "(null)",
            guidStr,
            isGC ? 1 : 0,
            SDL_JoystickNumAxes(js),
            SDL_JoystickNumButtons(js),
            SDL_JoystickNumHats(js));
  }
}

void closeDeviceById(SDL_JoystickID id)
{
  int slot = findSlotByInstanceId(id);
  if (slot < 0)
    return;

  PadState &p = g_pads[slot];
  if (p.controller)
    SDL_GameControllerClose(p.controller);
  if (p.joystick)
    SDL_JoystickClose(p.joystick);
  p = PadState{};
  applyAllPads();
  SDL_Log("Gamepad slot %d closed (id=%d)", slot, static_cast<int>(id));
}

} // namespace

void Gamepad_Init(void)
{
  g_appliedLeftJoy = 0;
  g_appliedRightJoy = 0;
  g_appliedLeftKeys = 0;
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
    if (g_pads[i].controller)
      SDL_GameControllerClose(g_pads[i].controller);
    if (g_pads[i].joystick)
      SDL_JoystickClose(g_pads[i].joystick);
    g_pads[i] = PadState{};
  }
  applyAllPads();
}

void Gamepad_ReleaseAll(void)
{
  for (int i = 0; i < kMaxPads; ++i)
    clearPadInputs(g_pads[i]);
  applyAllPads();
}

void Gamepad_SwapPorts(void)
{
  g_portsSwapped = !g_portsSwapped;
  applyAllPads();
}

bool Gamepad_ArePortsSwapped(void)
{
  return g_portsSwapped;
}

int Gamepad_ConnectedCount(void)
{
  int n = 0;
  for (int i = 0; i < kMaxPads; ++i)
  {
    if (g_pads[i].controller != nullptr || g_pads[i].joystick != nullptr)
      ++n;
  }
  return n;
}

bool Gamepad_HandleEvent(const SDL_Event &ev, GamepadAction *outAction)
{
  if (outAction)
    *outAction = GAMEPAD_ACTION_NONE;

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
    PadState &p = g_pads[slot];
    switch (ev.caxis.axis)
    {
    case SDL_CONTROLLER_AXIS_LEFTX:
      p.axisX = ev.caxis.value;
      break;
    case SDL_CONTROLLER_AXIS_LEFTY:
      p.axisY = ev.caxis.value;
      break;
    case SDL_CONTROLLER_AXIS_TRIGGERLEFT:
    {
      bool pressed = (ev.caxis.value > kTriggerThreshold);
      if (pressed && !p.l2Held)
      {
        if (outAction)
          *outAction = GAMEPAD_ACTION_KEYPAD;
      }
      p.l2Held = pressed;
      return true;
    }
    case SDL_CONTROLLER_AXIS_TRIGGERRIGHT:
      p.btnKeySpace = (ev.caxis.value > kTriggerThreshold);
      break;
    default:
      return false;
    }
    applyAllPads();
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
      p.btn1A = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
      p.btn1R1 = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_B:
      p.btn2B = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_X:
      p.btn2X = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
      p.btn2L1 = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_Y:
      p.btnKeyB = pressed;
      break;
    case SDL_CONTROLLER_BUTTON_START:
      if (pressed && outAction)
        *outAction = GAMEPAD_ACTION_MENU;
      return true;
    case SDL_CONTROLLER_BUTTON_BACK:
      if (pressed && outAction)
        *outAction = (p.btn2L1 && p.btn1R1) ? GAMEPAD_ACTION_SOFT_RESET : GAMEPAD_ACTION_KEYPAD;
      return true;
    default:
      return false;
    }
    applyAllPads();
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
    applyAllPads();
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
    applyAllPads();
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
    switch (ev.jbutton.button)
    {
    case 0:
      p.btn1A = pressed;
      break;
    case 1:
      p.btn2B = pressed;
      break;
    case 2:
      p.btn2X = pressed;
      break;
    case 3:
      p.btnKeyB = pressed;
      break;
    case 4:
      p.btn2L1 = pressed;
      break;
    case 5:
      p.btn1R1 = pressed;
      break;
    case 6:
    case 8:
      if (pressed && outAction)
        *outAction = (p.btn2L1 && p.btn1R1) ? GAMEPAD_ACTION_SOFT_RESET : GAMEPAD_ACTION_KEYPAD;
      return true;
    case 7:
    case 9:
      if (pressed && outAction)
        *outAction = GAMEPAD_ACTION_MENU;
      return true;
    case 15:
      if (pressed && outAction)
        *outAction = GAMEPAD_ACTION_KEYPAD;
      return true;
    case 16:
      p.btnKeySpace = pressed;
      break;
    default:
      return false;
    }
    applyAllPads();
    return true;
  }

  default:
    return false;
  }
}
