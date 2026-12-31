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

#include <SDL2/SDL.h>
#include "../joystick/joystick.h"

extern int  LeftKeys,LeftJoy,RightKeys,RightJoy;

namespace
{
bool s_joyUp = false;
bool s_joyDown = false;
bool s_joyLeft = false;
bool s_joyRight = false;
int s_lastJoyAxis = 0; // 0 = horizontal last pressed, 1 = vertical last pressed
bool s_joyBtn1 = false;
bool s_joyBtn2 = false;
int s_appliedJoyBits = 0;

void updateLeftJoyFromKeyboard()
{
  int dx = (s_joyRight ? 1 : 0) - (s_joyLeft ? 1 : 0);
  int dy = (s_joyDown ? 1 : 0) - (s_joyUp ? 1 : 0);

  if (Gamepad_IsFourWayMode() && dx != 0 && dy != 0)
  {
    if (s_lastJoyAxis == 1)
      dx = 0;
    else
      dy = 0;
  }

  // 3x3 lookup table indexed by [dy + 1][dx + 1], matching CreatiVision
  // active-low direction bitmasks (bits 0..6):
  //   UL (0x38) | U (0x08) | UR (0x4c)
  //   L  (0x20) | C (0x00) | R  (0x04)
  //   DL (0x62) | D (0x02) | DR (0x07)
  static const int kDirLowBits[3][3] = {
      {0x38, 0x08, 0x4c},
      {0x20, 0x00, 0x04},
      {0x62, 0x02, 0x07},
  };

  int newBits = kDirLowBits[dy + 1][dx + 1];
  if (s_joyBtn2)
    newBits |= 0x0c;
  if (s_joyBtn1)
    newBits |= 0x80;

  if (s_appliedJoyBits != newBits)
  {
    LeftJoy |= s_appliedJoyBits;
    LeftJoy &= ~newBits;
    s_appliedJoyBits = newBits;
  }
}
} // namespace


void CheckCvKeysDown( int KeySymbol )
{
     switch ( KeySymbol )
	 {
        case SDLK_z:         LeftKeys&=0xf5; break;
        case SDLK_a:         LeftKeys&=0xee; break;
        case SDLK_q:         LeftKeys&=0xe7; break;
        case SDLK_2:         LeftKeys&=0xcf; break;
        case SDLK_x:         LeftKeys&=0xed; break;
        case SDLK_s:         LeftKeys&=0xde; break;
        case SDLK_w:         LeftKeys&=0xf3; break;
        case SDLK_3:         LeftKeys&=0x9f; break;
        case SDLK_c:         LeftKeys&=0xdd; break;
        case SDLK_d:         LeftKeys&=0xbe; break;
        case SDLK_e:         LeftKeys&=0xeb; break;
        case SDLK_4:         LeftKeys&=0xd7; break;
        case SDLK_v:         LeftKeys&=0xbd; break;
        case SDLK_f:         LeftKeys&=0xfc; break;
        case SDLK_r:         LeftKeys&=0xdb; break;
        case SDLK_5:         LeftKeys&=0xb7; break;
        case SDLK_b:         LeftKeys&=0xf9; break;
        case SDLK_g:         LeftKeys&=0xfa; break;
        case SDLK_t:         LeftKeys&=0xbb; break;
        case SDLK_6:         LeftKeys&=0xaf; break;

        case SDLK_LSHIFT:    LeftKeys&=0x7f; break;
        case SDLK_RSHIFT:    LeftKeys&=0x7f; break;

        case SDLK_BACKSPACE: LeftKeys&=0xf6; break; // tasto <-

        case SDLK_LCTRL:
        case SDLK_SELECT:    s_joyBtn1 = true; updateLeftJoyFromKeyboard(); break;

        case SDLK_1:         s_joyBtn2 = true; updateLeftJoyFromKeyboard(); break;

        case SDLK_DOWN:      s_joyDown = true; s_lastJoyAxis = 1; updateLeftJoyFromKeyboard(); break;
        case SDLK_UP:        s_joyUp = true; s_lastJoyAxis = 1; updateLeftJoyFromKeyboard(); break;
        case SDLK_LEFT:      s_joyLeft = true; s_lastJoyAxis = 0; updateLeftJoyFromKeyboard(); break;
        case SDLK_RIGHT:     s_joyRight = true; s_lastJoyAxis = 0; updateLeftJoyFromKeyboard(); break;


        //case SDLK_LEFTBRACKET:     RightKeys&=0xcf; break;

        //case SDLK_EQUALS:    RightKeys&=0xe7; break;

        case SDLK_QUOTE:     RightKeys&=0xf5; break;
        case SDLK_p:         RightKeys&=0xee; break;
        case SDLK_SEMICOLON: RightKeys&=0xe7; break;
        case SDLK_SLASH:     RightKeys&=0xcf; break;//
        case SDLK_0:         RightKeys&=0xed; break;
        case SDLK_o:         RightKeys&=0xde; break;
        case SDLK_l:         RightKeys&=0xf3; break;
        case SDLK_PERIOD:    RightKeys&=0x9f; break;// .
        case SDLK_9:         RightKeys&=0xdd; break;
        case SDLK_i:         RightKeys&=0xbe; break;
        case SDLK_k:         RightKeys&=0xeb; break;
        case SDLK_COMMA:     RightKeys&=0xd7; break;// ,
        case SDLK_8:         RightKeys&=0xbd; break;
        case SDLK_u:         RightKeys&=0xfc; break;
        case SDLK_j:         RightKeys&=0xdb; break;
        case SDLK_m:         RightKeys&=0xb7; break;
        case SDLK_7:         RightKeys&=0xf9; break;
        case SDLK_y:         RightKeys&=0xfa; break;
        case SDLK_h:         RightKeys&=0xbb; break;
        case SDLK_n:         RightKeys&=0xaf; break;
        case SDLK_RETURN:    RightKeys&=0xf6; break;

        case SDLK_SPACE:     RightJoy &=0xf3; break;
        //case SDLK_TAB:       RightJoy &=0x7f; break;

       default: break;
	  }

}

void CheckCvKeysUp( int KeySymbol )
{

        switch ( KeySymbol )
        {
        case SDLK_z:         LeftKeys|=~0xf5; break;
        case SDLK_a:         LeftKeys|=~0xee; break;
        case SDLK_q:         LeftKeys|=~0xe7; break;
        case SDLK_2:         LeftKeys|=~0xcf; break;
        case SDLK_x:         LeftKeys|=~0xed; break;
        case SDLK_s:         LeftKeys|=~0xde; break;
        case SDLK_w:         LeftKeys|=~0xf3; break;
        case SDLK_3:         LeftKeys|=~0x9f; break;
        case SDLK_c:         LeftKeys|=~0xdd; break;
        case SDLK_d:         LeftKeys|=~0xbe; break;
        case SDLK_e:         LeftKeys|=~0xeb; break;
        case SDLK_4:         LeftKeys|=~0xd7; break;
        case SDLK_v:         LeftKeys|=~0xbd; break;
        case SDLK_f:         LeftKeys|=~0xfc; break;
        case SDLK_r:         LeftKeys|=~0xdb; break;
        case SDLK_5:         LeftKeys|=~0xb7; break;
        case SDLK_b:         LeftKeys|=~0xf9; break;
        case SDLK_g:         LeftKeys|=~0xfa; break;
        case SDLK_t:         LeftKeys|=~0xbb; break;
        case SDLK_6:         LeftKeys|=~0xaf; break;

        case SDLK_LSHIFT:    LeftKeys|=~0x7f; break;
        case SDLK_RSHIFT:    LeftKeys|=~0x7f; break;

        case SDLK_BACKSPACE: LeftKeys|=~0xf6; break; // tasto <-

        case SDLK_LCTRL:
        case SDLK_SELECT:    s_joyBtn1 = false; updateLeftJoyFromKeyboard(); break;

        case SDLK_1:         s_joyBtn2 = false; updateLeftJoyFromKeyboard(); break;

        case SDLK_DOWN:      s_joyDown = false; updateLeftJoyFromKeyboard(); break;
        case SDLK_UP:        s_joyUp = false; updateLeftJoyFromKeyboard(); break;
        case SDLK_LEFT:      s_joyLeft = false; updateLeftJoyFromKeyboard(); break;
        case SDLK_RIGHT:     s_joyRight = false; updateLeftJoyFromKeyboard(); break;


        //case SDLK_LEFTBRACKET:     RightKeys|=~0xcf; break;

        //case SDLK_EQUALS:    RightKeys|=~0xe7; break;

        case SDLK_QUOTE:     RightKeys|=~0xf5; break;
        case SDLK_p:         RightKeys|=~0xee; break;
        case SDLK_SEMICOLON: RightKeys|=~0xe7; break;
        case SDLK_SLASH:     RightKeys|=~0xcf; break;//
        case SDLK_0:         RightKeys|=~0xed; break;
        case SDLK_o:         RightKeys|=~0xde; break;
        case SDLK_l:         RightKeys|=~0xf3; break;
        case SDLK_PERIOD:    RightKeys|=~0x9f; break;// .
        case SDLK_9:         RightKeys|=~0xdd; break;
        case SDLK_i:         RightKeys|=~0xbe; break;
        case SDLK_k:         RightKeys|=~0xeb; break;
        case SDLK_COMMA:     RightKeys|=~0xd7; break;// ,
        case SDLK_8:         RightKeys|=~0xbd; break;
        case SDLK_u:         RightKeys|=~0xfc; break;
        case SDLK_j:         RightKeys|=~0xdb; break;
        case SDLK_m:         RightKeys|=~0xb7; break;
        case SDLK_7:         RightKeys|=~0xf9; break;
        case SDLK_y:         RightKeys|=~0xfa; break;
        case SDLK_h:         RightKeys|=~0xbb; break;
        case SDLK_n:         RightKeys|=~0xaf; break;
        case SDLK_RETURN:    RightKeys|=~0xf6; break;

        case SDLK_SPACE:     RightJoy |=~0xf3; break;
        //case SDLK_TAB:       RightJoy |=~0x7f; break;

       default: break; }
}

void Keyboard_ReleaseAll( void )
{
  s_joyUp = false;
  s_joyDown = false;
  s_joyLeft = false;
  s_joyRight = false;
  s_joyBtn1 = false;
  s_joyBtn2 = false;
  updateLeftJoyFromKeyboard();
}
