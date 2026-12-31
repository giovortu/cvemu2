//******************************************/
// Gestione del Joystick della Creativision /
//******************************************/

#ifndef JOYSTICK_H
#define JOYSTICK_H

#include <SDL2/SDL.h>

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
int Gamepad_ConnectedCount(void);
bool Gamepad_HandleEvent(const SDL_Event &ev, GamepadAction *outAction = nullptr);

#endif
