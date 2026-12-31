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
// Compilatore
//     Windows : DEV-C++ 4.9.7.0 gcc
//       Linux : g++
//
//****************************************************************************************


#include "include/version.h"
#define PROGRAMRELEASE CVEMU_VERSION

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>

#include "include/memory.h"
#include "include/defs.h"
#include "font/font.h"

#include "cpu/cpu6502.h"
#include "video/tms9918.h"
#include "mem/cvmemory.h"
#include "pia/6821pia.h"
#include "audio/sn76496.h"
#include "menu/menu.h"
#include "savestate/savestate.h"
#include "keyboard/keyboard.h"
#include "joystick/joystick.h"
#include "touch/touch_controls.h"

// ==========================================
// --- TUNING PARAMETERS ---
// ==========================================

// Tunes the overall speed/tempo of the game.
// 1.0 = normal (50Hz PAL speed)
// 1.2 = 20% faster (simulates NTSC 60Hz timing)
// 0.8 = 20% slower
const double EMU_TEMPO_MULTIPLIER = 1.00;

// Tunes the physical pitch/frequency of the audio notes.
// 1.0 = normal (FunnyMu reference clock: VDP_CLOCK/15 ~= 3.546MHz)
// 1.1 = 10% higher pitch
// 0.9 = 10% lower pitch
const double EMU_PITCH_MULTIPLIER = 1.0;
const int EMU_PSG_BASE_CLOCK = 3546667;
[[maybe_unused]] const int EMU_HBLANK_CYCLES = 128;

// ==========================================

#include "main.h"

#ifdef WINDOWS
#include <windows.h>
#endif

#ifdef __ANDROID__
#include <unistd.h>
#endif

static bool s_audioDeviceOpen = false;
static volatile Uint32 s_lastAudioCbTicks = 0;

static int AudioRingQueuedLocked(void)
{
  int q = audio_write_pos - audio_read_pos;
  if (q < 0)
    q += AUDIO_BUFFER_SIZE;
  return q;
}

static int AudioRingQueued(void)
{
  if (!s_audioDeviceOpen)
    return 0;
  SDL_LockAudio();
  int q = AudioRingQueuedLocked();
  SDL_UnlockAudio();
  return q;
}

static int AudioSamplesPerFrame(void)
{
  int rate = (audio_output_rate > 0) ? audio_output_rate : 22050;
  int n = static_cast<int>((static_cast<double>(rate) / (50.0 * EMU_TEMPO_MULTIPLIER)) + 0.5);
  if (n < 64)
    n = 64;
  if (n > 2048)
    n = 2048;
  return n;
}

void ResetAudioBuffer(void)
{
  if (s_audioDeviceOpen)
    SDL_LockAudio();
  audio_read_pos = 0;
  /* Pre-buffer 2 frames (40 ms) of silence so AudioCallback never immediately
     underruns on startup or resume before the first emulation frames finish. */
  int prefill = AudioSamplesPerFrame() * 2;
  if (prefill > AUDIO_BUFFER_SIZE / 2)
    prefill = AUDIO_BUFFER_SIZE / 2;
  memset(audio_buffer, 0, static_cast<size_t>(prefill) * sizeof(int16_t));
  audio_write_pos = prefill;
  if (s_audioDeviceOpen)
    SDL_UnlockAudio();
}

void ProduceFrameAudio(void)
{
  if (!s_audioDeviceOpen)
    return;

  int samples = AudioSamplesPerFrame();
#ifdef __EMSCRIPTEN__
  /* WebAudio runs on its own DAC clock while requestAnimationFrame runs on the display clock.
     Gently nudge +/-4 samples (+/-0.9%) when ring depth drifts so Web audio stays locked. */
  int q_now = AudioRingQueued();
  if (q_now < samples * 2)
    samples += 4;
  else if (q_now > samples * 5)
    samples -= 4;
#endif

  int16_t frame_pcm[2048];
  if (audio_enabled)
    sn76496Update(0, frame_pcm, samples);
  else
    memset(frame_pcm, 0, static_cast<size_t>(samples) * sizeof(int16_t));

  SDL_LockAudio();
  int queued = AudioRingQueuedLocked();
  const int max_backlog = samples * 8;
  if (queued + samples >= AUDIO_BUFFER_SIZE || queued > max_backlog)
  {
    int keep = samples * 3;
    int r = audio_write_pos - keep;
    if (r < 0)
      r += AUDIO_BUFFER_SIZE;
    audio_read_pos = r;
  }

  int w = audio_write_pos;
  for (int i = 0; i < samples; ++i)
  {
    audio_buffer[w] = frame_pcm[i];
    if (++w >= AUDIO_BUFFER_SIZE)
      w = 0;
  }
  audio_write_pos = w;
  SDL_UnlockAudio();
}

#ifndef __EMSCRIPTEN__
static char s_screenshotPath[512] = {0};
static int s_screenshotFrames = 260;
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
static bool s_webRomLoaded = false;

static void EmulateOneFrame(void)
{
  const int cycles_this_slice = 256;
  for (int guard = 0; guard < 400; ++guard)
  {
    exec6502(cycles_this_slice);
    VdpIrq = Loop9918(Vdp);
    if (VdpIrq)
      irq6502();
    if (Vdp->Line == 0)
    {
      Menu_StepVirtualKeyPulse();
      ProduceFrameAudio();
      RenderScreen();
      break;
    }
  }
}

static void WebMainLoop(void)
{
  static Uint32 last_ticks = 0;
  static double accumulator_ms = 0.0;
  const double frame_ms = 20.0 / EMU_TEMPO_MULTIPLIER;

  CheckEvents();

  Uint32 now = SDL_GetTicks();
  if (last_ticks == 0)
    last_ticks = now;
  double dt = static_cast<double>(now - last_ticks);
  last_ticks = now;
  if (dt > 60.0)
    dt = 60.0;

  if (!Paused && s_webRomLoaded)
  {
    accumulator_ms += dt;
    int steps = 0;
    while (accumulator_ms >= frame_ms && steps < 3)
    {
      EmulateOneFrame();
      accumulator_ms -= frame_ms;
      ++steps;
    }
  }
  else
  {
    accumulator_ms = 0.0;
  }
}

extern "C"
{
  EMSCRIPTEN_KEEPALIVE int cv_web_load_rom(const char *romPath)
  {
    if (!romPath || !*romPath)
      return 0;
    if (!createCvMemory(cvMemory, BiosName, const_cast<char *>(romPath)))
      return 0;

    snprintf(RomName, sizeof(RomName), "%s", romPath);
    LeftKeys = 0xff;
    LeftJoy = 0xff;
    RightKeys = 0xff;
    RightJoy = 0xff;
    InitHardware();
    reset6502();
    s_webRomLoaded = true;
    Paused = false;
    ResetAudioBuffer();
    SDL_PauseAudio(audio_enabled ? 0 : 1);
    RenderScreen();
    return 1;
  }

  EMSCRIPTEN_KEEPALIVE void cv_web_reset(void)
  {
    if (!s_webRomLoaded)
      return;
    ResetAudioBuffer();
    nmi6502();
  }

  EMSCRIPTEN_KEEPALIVE void cv_web_set_paused(int paused)
  {
    Paused = (paused != 0);
    ResetAudioBuffer();
    SDL_PauseAudio((Paused || !audio_enabled || !s_webRomLoaded) ? 1 : 0);
  }

  EMSCRIPTEN_KEEPALIVE int cv_web_is_paused(void)
  {
    return Paused ? 1 : 0;
  }

  EMSCRIPTEN_KEEPALIVE void cv_web_set_audio(int enabled)
  {
    audio_enabled = (enabled != 0);
    ResetAudioBuffer();
    SDL_PauseAudio((Paused || !audio_enabled || !s_webRomLoaded) ? 1 : 0);
  }

  EMSCRIPTEN_KEEPALIVE void cv_web_set_volume(int percent)
  {
    if (percent < 0)
      percent = 0;
    if (percent > 100)
      percent = 100;
    audio_volume = static_cast<float>(percent) / 100.0f;
  }

  EMSCRIPTEN_KEEPALIVE int cv_web_save_state(void)
  {
    if (!s_webRomLoaded)
      return 0;
    SaveState();
    return 1;
  }

  EMSCRIPTEN_KEEPALIVE int cv_web_load_state(void)
  {
    if (!s_webRomLoaded)
      return 0;
    LoadState();
    RenderScreen();
    return 1;
  }

  EMSCRIPTEN_KEEPALIVE void cv_web_key(int sdlKey, int pressed)
  {
    if (pressed)
      CheckCvKeysDown(sdlKey);
    else
      CheckCvKeysUp(sdlKey);
  }
} // extern "C"
#endif

//****************
//*     Main     *
//****************

int main(int argc, char *argv[])
{
  // Reset all session globals so Android warm-process relaunches (where
  // libmain.so stays loaded after SDL_main returns) always start clean.
  done = false;
  sMenu = false;
  Paused = false;
  fullscreen = false;
  RomName[0] = '\0';
  snprintf(BiosName, sizeof(BiosName), "%s", "bios/Biosdsw.rom");
  LeftKeys = 0xff;
  LeftJoy = 0xff;
  RightKeys = 0xff;
  RightJoy = 0xff;
  audio_enabled = true;
  audio_volume = 1.0f;
  s_audioDeviceOpen = false;
  s_lastAudioCbTicks = 0;
  audio_write_pos = 0;
  audio_read_pos = 0;
  Screen = NULL;
  WindowSurface = NULL;
  RealWindowSurface = NULL;
  CvScreen = NULL;
  Menu = NULL;
  font = NULL;
  fontDark = NULL;
  memset(&Vdp_obj, 0, sizeof(Vdp_obj));
  Vdp = &Vdp_obj;
#ifndef __EMSCRIPTEN__
  s_screenshotPath[0] = '\0';
  s_screenshotFrames = 260;
#endif

#ifdef __ANDROID__
  const char *androidStorage = SDL_AndroidGetExternalStoragePath();
  if (androidStorage && *androidStorage)
  {
    chdir(androidStorage);
  }
#endif

  //******************************
  // Check sui parametri da linea
  // di comando
  //******************************
  if (!CheckCmdLine(argc, argv))
  {
    FreeEmu();
    exit(0);
  }

  //******************************
  // Inizializzazione Video (SDL)
  //******************************
  InitScreen();

  //******************************
  // Inizializzazione Audio (SDL)
  //******************************
  InitAudio();

  InitMenu();

#ifdef __ANDROID__
  TouchControls_Init((androidStorage && *androidStorage) ? androidStorage : ".");
#else
  TouchControls_Init(".");
#endif

  // No ROM was given on the command line: RomName is still empty, so we
  // skip loading it here and instead show the ROM selection menu once the
  // hardware is ready (below).
  bool romGivenOnCmdLine = (RomName[0] != '\0');

  //*********************************
  // Inizializzo la memoria della Cv
  //*********************************

  if (romGivenOnCmdLine && !createCvMemory(cvMemory, BiosName, RomName))
  {
    FreeEmu();
    exit(0);
  }

  //*********************************
  // Inizializzazione Hardware (EMU)
  //*********************************

  InitHardware();

#ifdef __EMSCRIPTEN__
  audio_enabled = false;
  if (romGivenOnCmdLine)
  {
    reset6502();
    s_webRomLoaded = true;
  }
  RenderScreen();
  SDL_PauseAudio(1);
  emscripten_set_main_loop(WebMainLoop, 0, 1);
  return 0;
#else
  if (romGivenOnCmdLine)
  {
    //******************************
    // Resetto la Cpu
    //******************************
    reset6502();
  }
  else
  {
    //******************************************************
    // Nessuna rom sulla linea di comando: mostro subito il
    // menu di selezione rom per permettere l'hot-load.
    //******************************************************
    TouchControls_SetSuppressed(true);
    RenderScreen(); // Ensure CvScreen exists before drawing menu overlays.
    LoadRom();
    TouchControls_SetSuppressed(false);
    if (!done && RomName[0] == '\0')
      done = true; // User closed the ROM browser without picking one.
  }

  if (s_screenshotPath[0] != '\0' && romGivenOnCmdLine)
  {
    int frameCount = 0;
    const int maxFrames = s_screenshotFrames + 80;
    while (frameCount < maxFrames)
    {
      exec6502(256);
      VdpIrq = Loop9918(Vdp);
      if (VdpIrq)
        irq6502();
      if (Vdp->Line == 0)
      {
        ++frameCount;
        if (frameCount >= s_screenshotFrames)
        {
          bool nonBlank = false;
          const int totalPixels = CV_VIDEO_WIDTH * CV_VIDEO_HEIGHT;
          const BYTE first = Vdp->XBuf[0];
          for (int i = 1; i < totalPixels; ++i)
          {
            if (Vdp->XBuf[i] != first)
            {
              nonBlank = true;
              break;
            }
          }
          if (nonBlank || frameCount >= maxFrames)
            break;
        }
      }
    }
    RenderScreen();
    if (CvScreen && SDL_SaveBMP(CvScreen, s_screenshotPath) != 0)
    {
      fprintf(stderr, "Failed to save screenshot %s: %s\n", s_screenshotPath, SDL_GetError());
      FreeEmu();
      return 1;
    }
    FreeEmu();
    return 0;
  }

  //**************************************************
  // Avvio l'audio
  //**************************************************
  SDL_PauseAudio(0);

  //******************************
  // Ciclo principale
  //******************************
  int cycles_this_slice = 256;//EMU_HBLANK_CYCLES;
  while (!done)
  {

    if (!Paused)
    {

#ifdef DIAGNOSTICS
      // --- Timing diagnostics ---
      static Uint32 dbg_last = 0;
      Uint32 dbg_now = SDL_GetTicks();
      if (dbg_last > 0 && dbg_now - dbg_last > 200)
        fprintf(stderr, "[STALL] %ums gap before Loop9918\n", dbg_now - dbg_last);
      dbg_last = dbg_now;
      // --------------------------
#endif

      exec6502(cycles_this_slice);

      Syncro(cycles_this_slice);

      VdpIrq = Loop9918(Vdp);
      if (VdpIrq)
        irq6502();

      if (Vdp->Line == 0)
      {
        Menu_StepVirtualKeyPulse();

#ifdef CHECK_FPS
        // --- VBlank FPS counter ---
        static int dbg_frames = 0;
        static Uint32 dbg_fps_timer = 0;
        dbg_frames++;
        if (dbg_now - dbg_fps_timer >= 2000)
        {
          fprintf(stderr, "[FPS] %d VBlanks in %.1f sec (%.1f fps)\n",
                  dbg_frames, (dbg_now - dbg_fps_timer) / 1000.0,
                  dbg_frames * 1000.0 / (dbg_now - dbg_fps_timer + 1));
          dbg_frames = 0;
          dbg_fps_timer = dbg_now;
        }
        // --------------------------
#endif

        ProduceFrameAudio();
        /* Audio-first frameskip safety valve: if audio ring dropped below 1 frame (<20ms)
           due to a host/Android surface upload spike, skip presenting up to 2 frames so
           emulation refills the ring immediately without audio crackling. */
        static int s_audioSkipRun = 0;
        Uint32 now_f = SDL_GetTicks();
        bool audio_low = s_audioDeviceOpen && !Paused &&
                         s_lastAudioCbTicks != 0 && (now_f - s_lastAudioCbTicks) < 150u &&
                         AudioRingQueued() < AudioSamplesPerFrame();
        if (audio_low && s_audioSkipRun < 2)
        {
          ++s_audioSkipRun;
        }
        else
        {
          s_audioSkipRun = 0;
          RenderScreen();
        }
      }

#ifdef AUDIO_TELEMETRY
      // --- Timing telemetry (disabled by default) ---
      {
        static Uint32 tele_start = 0;
        static Uint32 tele_last = 0;
        static int tele_vblank = 0;
        if (tele_start == 0)
          tele_start = SDL_GetTicks();
        if (VdpIrq)
          tele_vblank++;
        Uint32 tele_now = SDL_GetTicks();
        if (tele_now - tele_last >= 1000)
        {
          int elapsed = (int)(tele_now - tele_start);
          if (elapsed <= 16000)
          {
            int buffered = audio_write_pos - audio_read_pos;
            if (buffered < 0)
              buffered += AUDIO_BUFFER_SIZE;
            fprintf(stderr, "[TELE t=%ds] vblank_irq/s=%d  audio_buf=%dms\n",
                    elapsed / 1000, tele_vblank,
                    buffered * 1000 / (audio_output_rate > 0 ? audio_output_rate : 44100));
          }
          tele_vblank = 0;
          tele_last = tele_now;
        }
      }
#endif

    } // Fine Pausa

    CheckEvents();

    //******************************
    // Fine loop emulazione
    //******************************
  } // !Done

  //**************************************************
  // Interrompo l'audio
  //**************************************************

  SDL_PauseAudio(1);

  //******************************
  // Distruggo i buffer allocati
  //******************************
  FreeEmu();

  //******************************
  // Fine del programma
  //******************************

  return 1;
#endif
}

//**************************************************************************
//************************* Definizione funzioni ***************************
//**************************************************************************

//*******************************************
// FreeEmu :
//*******************************************
// Liber la memoria allocata dall'emulatore
//*******************************************

void FreeEmu(void)
{
  Menu_Shutdown();
  TouchControls_Shutdown();
  Keyboard_ReleaseAll();
  Gamepad_Shutdown();

  if (s_audioDeviceOpen)
  {
    SDL_CloseAudio();
    s_audioDeviceOpen = false;
  }
  s_lastAudioCbTicks = 0;

  //******************************
  // Distruggo le superfici SDL
  //******************************

  if (WindowSurface)
  {
    SDL_FreeSurface(WindowSurface);
    WindowSurface = NULL;
  }
  if (CvScreen)
  {
    SDL_FreeSurface(CvScreen);
    CvScreen = NULL;
  }
  if (Menu)
  {
    SDL_FreeSurface(Menu);
    Menu = NULL;
  }
  RealWindowSurface = NULL;
  if (Screen)
  {
    SDL_DestroyWindow(Screen);
    Screen = NULL;
  }

  //******************************
  // Elimino il font usato
  //******************************

  if (font)
  {
    freeFont(font);
    font = NULL;
  }
  if (fontDark)
  {
    freeFont(fontDark);
    fontDark = NULL;
  }

  if (Vdp)
  {
    Trash9918(Vdp);
    memset(&Vdp_obj, 0, sizeof(Vdp_obj));
  }
  // Vdp, VdpRam, cvMemory are static/stack-allocated — no delete needed.

  SDL_Quit();

} // Fine Free Emu

//*******************************************
// InitScreen :
//*******************************************
// Inizializza le SDL ed il layout del video
//*******************************************

void InitScreen(void)
{

  //************************************
  // Initializzo SDL
  //************************************
#ifdef __ANDROID__
  // Disable Android accelerometer-as-joystick so tilting a phone never scrolls
  // menus or moves the CreatiVision joystick, and keep Android TV remotes as
  // keyboard input (DPAD/SELECT/BACK/MENU) so Bluetooth gamepads claim Player 1.
  SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");
  SDL_SetHint(SDL_HINT_TV_REMOTE_AS_JOYSTICK, "0");
  SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
#endif
  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER | SDL_INIT_GAMECONTROLLER) < 0)
  {
    sprintf(msg, "Couldn't initialize SDL video and timer: %s\n", SDL_GetError());
#ifdef WINDOWS
    MessageBox(0, msg, "Error", MB_ICONHAND);
#else
    printf("%s", msg);
#endif
    exit(1);
  }

  Gamepad_Init();

  // SDL_WM_SetIcon(SDL_LoadBMP("cvemu2.bmp"), NULL);
  //***************************************************
  //  Create window
  //***************************************************

#ifdef __EMSCRIPTEN__
  SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
#endif
  Screen = SDL_CreateWindow("CreatiVemu2 for Linux", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, VIDEO_WIDTH, VIDEO_HEIGHT, 0);

  if (Screen == NULL)
  {
    sprintf(msg, "Couldn't create window: %s\n", SDL_GetError());
#ifdef WINDOWS
    MessageBox(0, msg, "Error", MB_ICONHAND);
#else
    printf("%s", msg);
#endif
    exit(2);
  }

  // Keep the real (hardware) surface separately.
  // WindowSurface is always a fixed 320x240 virtual surface.
  RealWindowSurface = SDL_GetWindowSurface(Screen);
  WindowSurface = SDL_CreateRGBSurface(0, VIDEO_WIDTH, VIDEO_HEIGHT,
                                       RealWindowSurface->format->BitsPerPixel,
                                       RealWindowSurface->format->Rmask,
                                       RealWindowSurface->format->Gmask,
                                       RealWindowSurface->format->Bmask,
                                       RealWindowSurface->format->Amask);

// Setta la caption della finestra
#ifdef WINDOWS
  SDL_SetWindowTitle(Screen, "CreatiVemu2 v" CVEMU_VERSION " for Windows");
#elif defined(__EMSCRIPTEN__)
  SDL_SetWindowTitle(Screen, "CreatiVemu2 Web v" CVEMU_VERSION);
#else
  SDL_SetWindowTitle(Screen, "CreatiVemu2 v" CVEMU_VERSION " for Linux");
#endif

  SetupScreen();
}

void SetupScreen()
{

  // Colora di "Blu Creativision" la finestra
  color = SDL_MapRGB(WindowSurface->format, 0x00, 0x00, 0x00);
  SDL_FillRect(WindowSurface, NULL, color);

  // Mostra il riquadro video della Cv
  color = SDL_MapRGB(WindowSurface->format, 0x00, 0x00, 0x00); // 0x3f);
  CvRect.w = CV_VIDEO_WIDTH;
  CvRect.h = CV_VIDEO_HEIGHT;
  CvRect.x = (VIDEO_WIDTH / 2) - (CvRect.w / 2);
  CvRect.y = (VIDEO_HEIGHT / 2) - (CvRect.h / 2);
  SDL_FillRect(WindowSurface, &CvRect, color);

  SDL_UpdateWindowSurface(Screen);
  // Fine inizializzazione video
}

//*******************************************
// AudioCallback function
//*******************************************
// Runs in SDL's audio thread. Reads frame-synchronized samples produced by
// ProduceFrameAudio() on the emulation thread so PSG timing stays locked to
// 50 Hz frames with no cross-thread SN76496 state contention.
//*******************************************
void AudioCallback(void *udata, Uint8 *stream, int len)
{
  (void)udata;
  s_lastAudioCbTicks = SDL_GetTicks();

  int channels = (audio_output_channels > 0) ? audio_output_channels : 1;
  int frames = len / static_cast<int>(sizeof(int16_t) * channels);
  int16_t *out = reinterpret_cast<int16_t *>(stream);

  if (frames <= 0)
    return;

  if (Paused || audio_volume <= 0.0f)
  {
    memset(stream, 0, static_cast<size_t>(len));
    audio_read_pos = audio_write_pos;
    return;
  }

  int r = audio_read_pos;
  int w = audio_write_pos;
  int avail = w - r;
  if (avail < 0)
    avail += AUDIO_BUFFER_SIZE;

  const bool scale = (audio_volume < 0.999f);
  int copy_n = (avail < frames) ? avail : frames;

  for (int i = 0; i < copy_n; ++i)
  {
    int16_t sample = audio_buffer[r];
    if (++r >= AUDIO_BUFFER_SIZE)
      r = 0;
    if (scale)
      sample = static_cast<int16_t>(sample * audio_volume);
    if (channels == 1)
    {
      out[i] = sample;
    }
    else
    {
      for (int ch = 0; ch < channels; ++ch)
        out[i * channels + ch] = sample;
    }
  }
  audio_read_pos = r;

  if (copy_n < frames)
  {
    memset(out + copy_n * channels, 0,
           static_cast<size_t>(frames - copy_n) * static_cast<size_t>(channels) * sizeof(int16_t));
  }
}

// ... (in InitAudio) ...

void InitAudio(void)
{
  // Use stack-allocated specs — no heap allocation needed.
  SDL_AudioSpec desired{};

  desired.freq     = 22050;
  desired.format   = AUDIO_S16SYS;
#ifdef __EMSCRIPTEN__
  desired.samples  = 1024;
#elif defined(__ANDROID__)
  desired.samples  = 512;
#else
  desired.samples  = 256;
#endif
  desired.channels = 1;
  desired.callback = AudioCallback;
  desired.userdata = NULL;

  // Passing NULL for `obtained` tells SDL to open the device in whatever
  // native format it needs (e.g. WASAPI's float32 stereo on Windows) and
  // transparently convert to/from our requested format under the hood.
  // If we pass a non-NULL `obtained` instead, SDL skips that conversion and
  // the callback must produce audio in the *obtained* format — which on
  // Windows/WASAPI differs from S16 mono and silently breaks playback.
  if (SDL_OpenAudio(&desired, NULL) < 0)
  {
    printf("Couldn't open audio: %s\n", SDL_GetError());
    s_audioDeviceOpen = false;
#ifdef __EMSCRIPTEN__
    audio_enabled = false;
    return;
#else
    exit(2);
#endif
  }

  s_audioDeviceOpen     = true;
  audio_output_rate     = desired.freq;
  audio_output_channels = desired.channels;
  ResetAudioBuffer();

  // Store a pointer to the desired spec for legacy references (non-owning).
  static SDL_AudioSpec s_audio_spec = desired;
  Audio_spec = &s_audio_spec;

  // Keep audio paused until hardware is initialized.
  SDL_PauseAudio(1);
}

//*******************************************
// InitHardware :
// Inizializza l'hardware dell'emulatore
//*******************************************

void InitHardware(void)
{
  //**********************************
  // Inizializzo l'emulazione del PIA
  //**********************************
  pia_config(0, PIA_STANDARD_ORDERING, &PiaInterface);
  pia_reset();
  pia_set_input_ca1(0, 1);
  pia_set_input_ca2(0, 1);

  //************************************
  // Inizializzo l'emulazione del suono
  // Inizializzo l'emulazione del chip audio
  // Reset76489(&SoundChip,0);
  // Sync76489(&SoundChip,SN76489_SYNC);

  sn76496Init(0, (int)(EMU_PSG_BASE_CLOCK * EMU_PITCH_MULTIPLIER), 150, audio_output_rate);
  ResetAudioBuffer();

  //******************************************
  // Inizializzo l'emulazione del chip video
  // e la palette dei colori
  //******************************************
  New9918(Vdp, VdpRam, CV_VIDEO_WIDTH, CV_VIDEO_HEIGHT);
  SetPalette(Vdp);

  //******************************
  // Inizializzo la Cpu
  //******************************
  init6502();
}

//*******************************************
// RefreshVideo :
//*******************************************
// Scrivo il buffer video sullo schermo
// 50 volte al secondo
//*******************************************

void RenderScreen(void)
{
  if (!CvScreen)
  {
    CvScreen = SDL_CreateRGBSurfaceFrom((BYTE *)Vdp->XBuf, CV_VIDEO_WIDTH, CV_VIDEO_HEIGHT, 8, CV_VIDEO_WIDTH, 0, 0, 0, 0);
  }
  SDL_SetPaletteColors(CvScreen->format->palette, SDL_CvPal, 0, 16);
  SDL_UpperBlit(CvScreen, NULL, WindowSurface, &CvRect);
  PresentScreen();
}

//*******************************************
// PresentScreen :
//*******************************************
// Scales the virtual 320x240 WindowSurface onto RealWindowSurface
// with 4:3 aspect-ratio letterboxing, then flushes to the window.
//*******************************************
void PresentScreen(void)
{
  if (!WindowSurface || !Screen)
    return;

  RealWindowSurface = SDL_GetWindowSurface(Screen);
  if (!RealWindowSurface)
    return;

#ifdef __ANDROID__
  {
    int ww = 0, wh = 0;
    SDL_GetWindowSize(Screen, &ww, &wh);
    if (ww > 0 && wh > 0 && (RealWindowSurface->w != ww || RealWindowSurface->h != wh))
    {
      SDL_DestroyWindowSurface(Screen);
      RealWindowSurface = SDL_GetWindowSurface(Screen);
      if (!RealWindowSurface)
        return;
    }
  }
#endif

  if (RealWindowSurface->w == WindowSurface->w &&
      RealWindowSurface->h == WindowSurface->h)
  {
    // Windowed, same size: simple blit, no scaling needed.
    SDL_BlitSurface(WindowSurface, NULL, RealWindowSurface, NULL);
  }
  else
  {
    // Fullscreen or resized: scale with 4:3 aspect ratio.
    SDL_Rect dest;
    int rw = RealWindowSurface->w;
    int rh = RealWindowSurface->h;

    if (rw * 3 > rh * 4)
    {
      // Screen wider than 4:3 -> pillarbox (black left/right bars)
      dest.h = rh;
      dest.w = rh * 4 / 3;
      dest.x = (rw - dest.w) / 2;
      dest.y = 0;
    }
    else
    {
      // Screen taller than 4:3 -> letterbox (black top/bottom bars)
      dest.w = rw;
      dest.h = rw * 3 / 4;
      dest.x = 0;
      dest.y = (rh - dest.h) / 2;
    }

    Uint32 black = SDL_MapRGB(RealWindowSurface->format, 0, 0, 0);
    if (dest.x > 0)
    {
      SDL_Rect leftBar = {0, 0, dest.x, rh};
      SDL_Rect rightBar = {dest.x + dest.w, 0, rw - (dest.x + dest.w), rh};
      SDL_FillRect(RealWindowSurface, &leftBar, black);
      SDL_FillRect(RealWindowSurface, &rightBar, black);
    }
    if (dest.y > 0)
    {
      SDL_Rect topBar = {0, 0, rw, dest.y};
      SDL_Rect botBar = {0, dest.y + dest.h, rw, rh - (dest.y + dest.h)};
      SDL_FillRect(RealWindowSurface, &topBar, black);
      SDL_FillRect(RealWindowSurface, &botBar, black);
    }
    SDL_BlitScaled(WindowSurface, NULL, RealWindowSurface, &dest);
  }

  if (!sMenu && !Paused)
    TouchControls_Render(RealWindowSurface);

  SDL_UpdateWindowSurface(Screen);
}

//*******************************************
// Syncro :
//*******************************************
// Sincronizzazione dell'eulatore
//*******************************************

void Syncro(int time)
{
  (void)time;
#ifdef __EMSCRIPTEN__
  return;
#else
  static double next_frame_ms = 0.0;
  const double frame_delay_ms = 20.0 / EMU_TEMPO_MULTIPLIER;

  // Throttle once per completed frame.
  if (Vdp->Line != 0)
    return;

  // Audio-clock pacing: when SDL audio is actively draining the ring buffer, lock
  // frame production to the DAC clock with zero drift (4-frame cushion on Android,
  // 3-frame cushion on desktop).
  Uint32 now = SDL_GetTicks();
  if (s_audioDeviceOpen && !Paused &&
      s_lastAudioCbTicks != 0 && (now - s_lastAudioCbTicks) < 150u)
  {
#ifdef __ANDROID__
    const int target_samples = AudioSamplesPerFrame() * 4;
#else
    const int target_samples = AudioSamplesPerFrame() * 3;
#endif
    Uint32 wait_start = now;
    while (AudioRingQueued() > target_samples && !done && !Paused && !sMenu)
    {
      if ((SDL_GetTicks() - wait_start) > 100u)
        break;
      SDL_Delay(1);
    }
    next_frame_ms = 0.0;
    return;
  }

  // Fallback drift-free wall-clock pacing (audio paused, muted, or dummy/stalled driver).
  double cur = static_cast<double>(now);
  if (next_frame_ms == 0.0 || (cur - next_frame_ms) > 100.0)
    next_frame_ms = cur + frame_delay_ms;
  else
    next_frame_ms += frame_delay_ms;

  double remaining = next_frame_ms - cur;
  if (remaining > 1.0)
    SDL_Delay(static_cast<Uint32>(remaining));
#endif
}

//*******************************************
// CheckCmdLine :
//*******************************************
// Verifica le opzioni della linea di comando
//*******************************************
// Versione 2: accetta sulla linea di comando il bios

int CheckCmdLine(int argc, char **argv)
{
  //****************************************
  // Se ho switch sulla linea di comando...
  //****************************************

  if (argc > 1)
  {
    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)
    {
      printf("\nCreatiVemu2 v%s - CreatiVision / Dick Smith Wizard emulator\n", CVEMU_VERSION);
      printf("By %s (%s)\n\n", CVEMU_AUTHOR, CVEMU_WEBSITE);
      printf("Usage:\n");
      printf("  %s romname [biosname]\n\n", argv[0]);
      printf("Arguments:\n");
      printf("  romname            Path to the ROM cartridge file (optional: omit to pick\n");
      printf("                     one from the internal ROM load menu at startup)\n");
      printf("  biosname           Path to the BIOS file (default: bios/Biosdsw.rom)\n\n");
      printf("  --help             This help\n\n");
      printf("  --version          Application version\n\n");
      printf("\n\n");

      printf("Emulator keys:\n");
      printf("  TAB                Open/close in-emulator menu\n");
      printf("  F2                 Pause / unpause\n");
      printf("  F3                 Toggle fullscreen / windowed\n");
      printf("  F5                 Reset (NMI)\n");
      printf("  ESC                Quit\n\n");
      return 0;
    }

    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-v") == 0)
    {
        printf("%s\n", PROGRAMRELEASE );
        return 0;
    }

    int posArg = 0;
    for (int i = 1; i < argc; ++i)
    {
#ifndef __EMSCRIPTEN__
      if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc)
      {
        snprintf(s_screenshotPath, sizeof(s_screenshotPath), "%s", argv[++i]);
        continue;
      }
      if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
      {
        int n = atoi(argv[++i]);
        if (n > 0)
          s_screenshotFrames = n;
        continue;
      }
#endif
      if (posArg == 0)
        snprintf(RomName, sizeof(RomName), "%s", argv[i]);
      else if (posArg == 1)
        snprintf(BiosName, sizeof(BiosName), "%s", argv[i]);
      ++posArg;
    }
    return 1;
  }

  //****************************************
  // Nessun argomento: RomName resta vuoto e
  // l'utente sceglierà una rom dal menu
  // interno all'avvio (hot-load).
  //****************************************

  printf("\nNo ROM specified on the command line: opening the internal ROM load menu...\n\n");

  return 1;
}

//*******************************************
// WaitKey :
//*******************************************
// Attende la pressione di un tasto
//*******************************************

void WaitKey(void)
{
  while (1)
  {
    SDL_PollEvent(&event);
    if (event.type == SDL_KEYDOWN)
      break;
  }
}

//*******************************************
// SwapFullScreen :
//*******************************************
// Cambia Fullscreen / windowed
//*******************************************

void SwapFullScreen()
{
  fullscreen = (fullscreen ? false : true);

  // SDL_WINDOW_FULLSCREEN_DESKTOP keeps the desktop resolution
  // and lets the OS scale; far more compatible than SDL_WINDOW_FULLSCREEN.
  SDL_SetWindowFullscreen(Screen, fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);

  // The window surface is invalidated after a mode change — must re-acquire.
  RealWindowSurface = SDL_GetWindowSurface(Screen);

  if (fullscreen)
    SDL_ShowCursor(SDL_DISABLE);
  else
    SDL_ShowCursor(SDL_ENABLE);

  if (sMenu)
    ShowMenu();
  else if (Paused)
    PauseCv();
  else
    RenderScreen();
}

void CheckEvents(void)
{
  int KeySymbol;

  // Use while (not if) to drain the entire event queue each frame.
  // This prevents stalls when SDL floods the queue (e.g., on fullscreen toggle).
  while (SDL_PollEvent(&event))
  {
    KeySymbol = event.key.keysym.sym;

    switch (event.type)
    {
    case SDL_QUIT:
      done = true;
      break;

    case SDL_KEYDOWN:
      switch (KeySymbol)
      {
      case SDLK_ESCAPE:
#ifdef __EMSCRIPTEN__
        break;
#elif defined(__ANDROID__)
        Keyboard_ReleaseAll();
        Gamepad_ReleaseAll();
        sMenu = !sMenu;
        ShowMenu();
        break;
#else
        done = true;
        break;
#endif

      case SDLK_AC_BACK:
      case SDLK_MENU:
#ifdef __EMSCRIPTEN__
        break;
#elif defined(__ANDROID__)
        Keyboard_ReleaseAll();
        Gamepad_ReleaseAll();
        sMenu = !sMenu;
        ShowMenu();
        break;
#else
        done = true;
        break;
#endif

      case SDLK_TAB:
#ifdef __EMSCRIPTEN__
        break;
#else
        Keyboard_ReleaseAll();
        Gamepad_ReleaseAll();
        sMenu = !sMenu;
        ShowMenu();
        break;
#endif

      case SDLK_F3:
#ifdef __EMSCRIPTEN__
        break;
#else
        SwapFullScreen();
        break;
#endif

      case SDLK_F2:
#ifdef __EMSCRIPTEN__
        Paused = !Paused;
        ResetAudioBuffer();
        SDL_PauseAudio((Paused || !audio_enabled || !s_webRomLoaded) ? 1 : 0);
        break;
#else
        Paused = !Paused;
        ResetAudioBuffer();
        SDL_PauseAudio(Paused ? 1 : 0);
        PauseCv();
        break;
#endif

      case SDLK_F5:
#ifdef __EMSCRIPTEN__
        if (s_webRomLoaded)
          nmi6502();
#else
        nmi6502();
#endif
        break;

      default:
        CheckCvKeysDown(KeySymbol);
        break;
      }
      break;

    case SDL_KEYUP:
      CheckCvKeysUp(KeySymbol);
      break;

    case SDL_FINGERDOWN:
    case SDL_FINGERMOTION:
    case SDL_FINGERUP:
      TouchControls_HandleEvent(event);
      break;

    case SDL_CONTROLLERDEVICEADDED:
    case SDL_CONTROLLERDEVICEREMOVED:
    case SDL_CONTROLLERAXISMOTION:
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP:
    case SDL_JOYDEVICEADDED:
    case SDL_JOYDEVICEREMOVED:
    case SDL_JOYAXISMOTION:
    case SDL_JOYHATMOTION:
    case SDL_JOYBUTTONDOWN:
    case SDL_JOYBUTTONUP:
    {
      GamepadAction action = GAMEPAD_ACTION_NONE;
      Gamepad_HandleEvent(event, &action);
#ifndef __EMSCRIPTEN__
      if (action == GAMEPAD_ACTION_MENU)
      {
        Keyboard_ReleaseAll();
        Gamepad_ReleaseAll();
        sMenu = true;
        ShowMenu();
      }
      else if (action == GAMEPAD_ACTION_KEYPAD)
      {
        Keyboard_ReleaseAll();
        Gamepad_ReleaseAll();
        ShowVirtualKeypad();
      }
      else if (action == GAMEPAD_ACTION_SOFT_RESET)
      {
        ResetAudioBuffer();
        nmi6502();
      }
#endif
      break;
    }

    case SDL_APP_WILLENTERBACKGROUND:
      Keyboard_ReleaseAll();
      Gamepad_ReleaseAll();
      TouchControls_ReleaseAll();
      SDL_PauseAudio(1);
      break;

    case SDL_APP_DIDENTERFOREGROUND:
      ResetAudioBuffer();
      if (!Paused && !sMenu)
        SDL_PauseAudio(0);
      break;

    case SDL_WINDOWEVENT:
      // On any window-size event (e.g., after fullscreen toggle), re-acquire
      // the real window surface so subsequent renders are not stale.
      if (event.window.event == SDL_WINDOWEVENT_RESIZED ||
          event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
      {
        RealWindowSurface = SDL_GetWindowSurface(Screen);
      }
      break;

    default:
      break;
    }
  }
}
