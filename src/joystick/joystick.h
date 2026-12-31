//******************************************/
// Gestione del Joystick della Creativision /
//******************************************/

#ifndef JOYSTICK_H
#define JOYSTICK_H

#include <SDL2/SDL.h>

// Native 16-direction CreatiVision joystick active-high switch masks (bits 0..6),
// matching Biosdsw.rom $FBB2..$FBC1 (table entry = mask << 1):
//   0:SSW(0x42)  1:S(0x02)    2:SSE(0x03)  3:SE(0x07)
//   4:ESE(0x05)  5:E(0x04)    6:ENE(0x44)  7:NE(0x4C)
//   8:NNE(0x48)  9:N(0x08)   10:NNW(0x18) 11:NW(0x38)
//  12:WNW(0x30) 13:W(0x20)   14:WSW(0x60) 15:SW(0x62)
extern const int kCvJoy16LowBits[16];

// Convert a 2D analog/touch offset (x=+Right, y=+Down) into a CreatiVision
// 16-way direction index 0..15 (or 4-way cardinal 1,5,9,13 when fourWay==true).
// Returns -1 when inside deadzone.
int CvJoy_DirFromVector(float x, float y, float deadzone, bool fourWay);

enum GamepadAction
{
  GAMEPAD_ACTION_NONE = 0,
  GAMEPAD_ACTION_MENU,
  GAMEPAD_ACTION_KEYPAD,
  GAMEPAD_ACTION_SOFT_RESET
};

void Gamepad_Init(void);
void Gamepad_Shutdown(void);
void Gamepad_ReleaseAll(void);
void Gamepad_SwapPorts(void);
bool Gamepad_ArePortsSwapped(void);
void Gamepad_SetFourWayMode(bool enabled);
bool Gamepad_IsFourWayMode(void);
int Gamepad_ConnectedCount(void);
bool Gamepad_HandleEvent(const SDL_Event &ev, GamepadAction *outAction = nullptr);

#endif
