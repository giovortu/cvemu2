//******************************************/
// Gestione del Joystick della Creativision /
//******************************************/

#ifndef JOYSTICK_H
#define JOYSTICK_H

#include <SDL2/SDL.h>

void Gamepad_Init(void);
void Gamepad_Shutdown(void);
bool Gamepad_HandleEvent(const SDL_Event &ev);

#endif
