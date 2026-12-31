//****************************************************************************************
//
// CvEmu2 - Full 16-way CreatiVision USB / Bluetooth Gamepad & Joystick emulation
//          (SDL_GameController + SDL_Joystick, with optional 4-way mode for strict
//           4-way ROMs such as Planet Defender and Deep Sea Adventure)
//
//****************************************************************************************

#include "joystick.h"

#include <cmath>
#include <cstring>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

extern int LeftKeys;
extern int LeftJoy;
extern int RightJoy;

// Native 16-direction CreatiVision joystick active-high switch masks (bits 0..6),
// directly matching Biosdsw.rom $FBB2..$FBC1 (entry = mask << 1).
const int kCvJoy16LowBits[16] = {
    0x42, //  0: SSW
    0x02, //  1: S
    0x03, //  2: SSE
    0x07, //  3: SE
    0x05, //  4: ESE
    0x04, //  5: E
    0x44, //  6: ENE
    0x4c, //  7: NE
    0x48, //  8: NNE
    0x08, //  9: N
    0x18, // 10: NNW
    0x38, // 11: NW
    0x30, // 12: WNW
    0x20, // 13: W
    0x60, // 14: WSW
    0x62  // 15: SW
};

int CvJoy_DirFromVector(float x, float y, float deadzone, bool fourWay)
{
  float dist = std::sqrt(x * x + y * y);
  if (dist < deadzone)
    return -1;

  // Screen/gamepad coords: +x = Right, +y = Down.
  // atan2(x, y) gives 0 at South (Down), +pi/2 at East (Right),
  // +/-pi at North (Up), -pi/2 at West (Left).
  double angle = std::atan2(static_cast<double>(x), static_cast<double>(y));
  if (angle < 0.0)
    angle += 2.0 * M_PI;

  if (fourWay)
  {
    const double sector4 = (2.0 * M_PI) / 4.0;
    int q = static_cast<int>(std::floor((angle + sector4 * 0.5) / sector4)) & 3;
    return (q * 4 + 1) & 15; // 1=S, 5=E, 9=N, 13=W
  }

  const double sector16 = (2.0 * M_PI) / 16.0;
  int step = static_cast<int>(std::floor((angle + sector16 * 0.5) / sector16)) & 15;
  return (step + 1) & 15; // 1=S, 2=SSE, 3=SE, ..., 0=SSW
}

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
  int lastDpadAxis = 0; // 0 = horizontal last pressed, 1 = vertical last pressed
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
bool g_fourWayMode = false;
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
    if (g_fourWayMode && dx != 0 && dy != 0)
    {
      if (p.lastDpadAxis == 1)
        dx = 0;
      else
        dy = 0;
    }

    static const int kDirLowBits[3][3] = {
        {0x38, 0x08, 0x4c},
        {0x20, 0x00, 0x04},
        {0x62, 0x02, 0x07},
    };
    dirLowBits = kDirLowBits[dy + 1][dx + 1];
  }
  else
  {
    int dir16 = CvJoy_DirFromVector(static_cast<float>(p.axisX),
                                    static_cast<float>(p.axisY),
                                    kAnalogDeadzone,
                                    g_fourWayMode);
    if (dir16 >= 0)
      dirLowBits = kCvJoy16LowBits[dir16];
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
  p.lastDpadAxis = 0;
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
  const char *devName = SDL_JoystickNameForIndex(deviceIndex);
  if (devName && std::strcmp(devName, "Android Accelerometer") == 0)
    return;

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

  // Promote slot 1 to slot 0 if slot 0 disconnected (e.g. a Bluetooth gamepad
  // such as Stadia reconnecting under a new Android deviceId before SDL removes
  // the stale deviceId), so a lone controller never gets stranded on RightJoy (P2).
  if (slot == 0 && (g_pads[1].controller != nullptr || g_pads[1].joystick != nullptr))
  {
    g_pads[0] = g_pads[1];
    g_pads[1] = PadState{};
    SDL_Log("Gamepad slot 1 promoted to slot 0 (id=%d)", static_cast<int>(g_pads[0].instanceId));
  }

  applyAllPads();
  SDL_Log("Gamepad slot %d closed (id=%d)", slot, static_cast<int>(id));
}

} // namespace

void Gamepad_Init(void)
{
  g_portsSwapped = false;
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

void Gamepad_SetFourWayMode(bool enabled)
{
  g_fourWayMode = enabled;
  applyAllPads();
}

bool Gamepad_IsFourWayMode(void)
{
  return g_fourWayMode;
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
      if (pressed)
        p.lastDpadAxis = 1;
      break;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
      p.dpadDown = pressed;
      if (pressed)
        p.lastDpadAxis = 1;
      break;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
      p.dpadLeft = pressed;
      if (pressed)
        p.lastDpadAxis = 0;
      break;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
      p.dpadRight = pressed;
      if (pressed)
        p.lastDpadAxis = 0;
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
    Uint8 prev = g_pads[slot].hat;
    Uint8 next = ev.jhat.value;
    if (((next & (SDL_HAT_UP | SDL_HAT_DOWN)) != 0) && ((prev & (SDL_HAT_UP | SDL_HAT_DOWN)) == 0))
      g_pads[slot].lastDpadAxis = 1;
    else if (((next & (SDL_HAT_LEFT | SDL_HAT_RIGHT)) != 0) && ((prev & (SDL_HAT_LEFT | SDL_HAT_RIGHT)) == 0))
      g_pads[slot].lastDpadAxis = 0;
    g_pads[slot].hat = next;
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
