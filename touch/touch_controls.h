#ifndef __TOUCH_CONTROLS__
#define __TOUCH_CONTROLS__

#include <SDL2/SDL.h>

struct TouchLayoutConfig
{
  bool enabled;
  bool showKeyboard;
  int keyboardHalf; // 0 = Left half-keyboard, 1 = Right half-keyboard
  float scale;
  float joyX;
  float joyY;
  float btnX;
  float btnY;
  float kbdX;
  float kbdY;
};

void TouchControls_Init(const char *rootDir);
void TouchControls_Shutdown(void);

bool TouchControls_IsEnabled(void);
void TouchControls_SetEnabled(bool enabled);

bool TouchControls_IsKeyboardVisible(void);
void TouchControls_SetKeyboardVisible(bool visible);

int TouchControls_GetKeyboardHalf(void);
void TouchControls_SetKeyboardHalf(int half);

void TouchControls_SetSuppressed(bool suppressed);

// Handle SDL touch/mouse events during normal emulation.
// Returns true if the event was consumed by an on-screen control.
bool TouchControls_HandleEvent(const SDL_Event &ev);

// Release all currently held virtual joystick/button/keyboard inputs.
void TouchControls_ReleaseAll(void);

// Render the virtual joystick, buttons, half-keyboard, and top utility pills
// onto RealWindowSurface (rw x rh).
void TouchControls_Render(SDL_Surface *surface);

// Interactive drag-to-position layout configurator.
void TouchControls_RunLayoutEditor(void);

#endif
