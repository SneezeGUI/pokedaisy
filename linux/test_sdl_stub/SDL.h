/* Test-only SDL declarations for `gcc -fsyntax-only`; never linked or used as a native SDL substitute. */
#ifndef PD_TEST_SDL_STUB_H
#define PD_TEST_SDL_STUB_H
#include <stdint.h>
#include <stddef.h>
typedef uint8_t Uint8;
typedef int16_t Sint16;
typedef int32_t Sint32;
typedef uint16_t Uint16;
typedef uint32_t Uint32;
typedef uint64_t Uint64;
typedef int SDL_Keycode;
typedef int SDL_JoystickID;
typedef Uint32 SDL_AudioDeviceID;
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture SDL_Texture;
typedef struct SDL_GameController SDL_GameController;
typedef struct SDL_Joystick SDL_Joystick;
typedef struct { Uint8 data[16]; } SDL_JoystickGUID;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { float x, y, w, h; } SDL_FRect;
typedef enum { SDL_ScaleModeNearest, SDL_ScaleModeLinear } SDL_ScaleMode;
typedef struct { Uint32 format; int w, h, refresh_rate; void *driverdata; } SDL_DisplayMode;
typedef struct { const char *name; Uint32 flags; } SDL_RendererInfo;
typedef struct { int freq; Uint16 format; Uint8 channels, silence; Uint16 samples; Uint32 size; void *callback; void *userdata; } SDL_AudioSpec;
typedef union SDL_Event {
  Uint32 type;
  struct { Uint32 type; Uint8 state, repeat; struct { Sint32 sym; Uint16 mod; } keysym; } key;
  struct { Uint32 type; Uint8 button, state; Uint32 which; } cbutton;
  struct { Uint32 type; Uint8 axis; Sint16 value; Uint32 which; } caxis;
  struct { Uint32 type; Uint32 which; } jdevice, cdevice;
  struct { Uint32 type; Uint32 which; Uint8 iscapture; } adevice;
  struct { Uint32 type; Uint8 button; } jbutton;
  struct { Uint32 type; Uint8 value; } jhat;
  struct { Uint32 type; Uint8 axis; Sint16 value; } jaxis;
  struct { Uint32 type; int x, y; Uint8 button; Uint32 which; } button;
  struct { Uint32 type; int x, y; Uint32 which; } motion;
  struct { Uint32 type; int y; Uint32 direction; } wheel;
  struct { Uint32 type; Uint8 event; } window;
  struct { Uint32 type; char text[32]; } text;
} SDL_Event;
#define SDL_BYTEORDER 1234
#define SDL_BIG_ENDIAN 4321
#define SDL_VERSION_ATLEAST(a,b,c) 1
#define SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS "joy"
#define SDL_HINT_RENDER_SCALE_QUALITY "quality"
#define SDL_TOUCH_MOUSEID ((Uint32)-1)
#define AUDIO_S16SYS 0x8010
enum {
  SDL_AUDIODEVICEREMOVED = 1, SDL_AUDIO_STOPPED, SDL_BLENDMODE_BLEND, SDL_BLENDMODE_MOD, SDL_BLENDMODE_NONE,
  SDL_BUTTON_LEFT, SDL_CONTROLLERAXISMOTION, SDL_CONTROLLERBUTTONDOWN, SDL_CONTROLLERBUTTONUP,
  SDL_CONTROLLERDEVICEADDED, SDL_CONTROLLERDEVICEREMOVED, SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY,
  SDL_CONTROLLER_AXIS_TRIGGERLEFT, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B,
  SDL_CONTROLLER_BUTTON_BACK, SDL_CONTROLLER_BUTTON_MAX = 15, SDL_CONTROLLER_BUTTON_START, SDL_DISABLE,
  SDL_DISPLAYEVENT, SDL_ENABLE, SDL_HAT_DOWN = 4, SDL_HAT_LEFT = 8, SDL_HAT_RIGHT = 2, SDL_HAT_UP = 1,
  SDL_INIT_AUDIO = 16, SDL_INIT_GAMECONTROLLER = 32, SDL_INIT_JOYSTICK = 64, SDL_INIT_VIDEO = 128,
  SDL_JOYAXISMOTION, SDL_JOYBUTTONDOWN, SDL_JOYBUTTONUP, SDL_JOYDEVICEADDED, SDL_JOYHATMOTION, SDL_KEYDOWN, SDL_KEYUP,
  SDL_MOUSEBUTTONDOWN, SDL_MOUSEBUTTONUP, SDL_MOUSEMOTION, SDL_MOUSEWHEEL, SDL_MOUSEWHEEL_FLIPPED,
  SDL_PIXELFORMAT_ABGR8888, SDL_PIXELFORMAT_ARGB1555, SDL_PIXELFORMAT_ARGB8888, SDL_PIXELFORMAT_RGB565,
  SDL_PIXELFORMAT_RGBA8888, SDL_PRESSED, SDL_QUIT, SDL_RELEASED, SDL_RENDERER_PRESENTVSYNC, SDL_TEXTINPUT,
  SDL_TEXTUREACCESS_STATIC, SDL_TEXTUREACCESS_STREAMING, SDL_WINDOWEVENT, SDL_WINDOWEVENT_DISPLAY_CHANGED,
  SDL_WINDOWEVENT_FOCUS_LOST, SDL_WINDOWEVENT_MOVED, SDL_WINDOWEVENT_SIZE_CHANGED, SDL_WINDOWPOS_CENTERED,
  SDL_WINDOW_FULLSCREEN, SDL_WINDOW_RESIZABLE, KMOD_CTRL = 0x40,
  SDLK_1 = '1', SDLK_2 = '2', SDLK_3 = '3', SDLK_4 = '4', SDLK_BACKSPACE = 8, SDLK_DELETE = 127,
  SDLK_DOWN = 1001, SDLK_ESCAPE = 27, SDLK_F2, SDLK_F3, SDLK_F4, SDLK_F6, SDLK_KP_ENTER, SDLK_LEFT,
  SDLK_LEFTBRACKET = '[', SDLK_RETURN = 13, SDLK_RIGHT = 1008, SDLK_RIGHTBRACKET = ']', SDLK_SPACE = ' ',
  SDLK_TAB = 9, SDLK_UNKNOWN = 0, SDLK_UP = 1009, SDLK_z = 'z', SDLK_x = 'x', SDLK_f = 'f', SDLK_q = 'q',
  SDLK_e = 'e', SDLK_r = 'r'
};
SDL_Window *SDL_CreateWindow();
SDL_Renderer *SDL_CreateRenderer();
SDL_Texture *SDL_CreateTexture();
SDL_GameController *SDL_GameControllerOpen();
SDL_Joystick *SDL_JoystickOpen(), *SDL_GameControllerGetJoystick();
SDL_JoystickGUID SDL_JoystickGetDeviceGUID();
SDL_DisplayMode *SDL_GetClosestDisplayMode();
const char *SDL_GetKeyName(), *SDL_GameControllerName(), *SDL_JoystickNameForIndex(), *SDL_GetError();
Uint32 SDL_GetTicks(), SDL_GetQueuedAudioSize(), SDL_OpenAudioDevice();
Uint64 SDL_GetPerformanceCounter(), SDL_GetPerformanceFrequency();
int SDL_ClearQueuedAudio(), SDL_CloseAudioDevice(), SDL_Delay(), SDL_DestroyRenderer(), SDL_DestroyTexture();
int SDL_DestroyWindow(), SDL_GameControllerAddMappingsFromFile(), SDL_GameControllerClose();
int SDL_GetAudioDeviceStatus(), SDL_GetCurrentDisplayMode(), SDL_GetDesktopDisplayMode(), SDL_GetRendererInfo();
int SDL_GetRendererOutputSize(), SDL_GetWindowDisplayIndex(), SDL_GetWindowSize(), SDL_Init(), SDL_IsGameController();
int SDL_JoystickClose(), SDL_JoystickGetGUIDString(), SDL_JoystickInstanceID(), SDL_NumJoysticks();
int SDL_PauseAudioDevice(), SDL_PollEvent(), SDL_PushEvent(), SDL_QueueAudio(), SDL_Quit(), SDL_RenderClear();
int SDL_RenderCopy(), SDL_RenderCopyF(), SDL_RenderFillRect(), SDL_RenderPresent(), SDL_RenderReadPixels();
int SDL_RenderSetClipRect(), SDL_RenderSetVSync(), SDL_SetHint(), SDL_SetRenderDrawBlendMode();
int SDL_SetRenderDrawColor(), SDL_SetTextureBlendMode(), SDL_SetTextureScaleMode(), SDL_SetWindowDisplayMode();
int SDL_SetWindowFullscreen(), SDL_SetWindowSize(), SDL_ShowCursor(), SDL_StartTextInput(), SDL_StopTextInput();
int SDL_UpdateTexture();
#endif
