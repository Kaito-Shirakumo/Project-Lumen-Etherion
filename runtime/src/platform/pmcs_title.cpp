// Keep the SDK's SDL window creation, flags, GamePad and FPS text intact.
#include <SDL3/SDL.h>
#include <string>
#include <string_view>

static std::string game_title(const char* title) {
    std::string value = title ? title : "";
    for (std::string_view old : {"The Legend of Zelda: The Wind Waker HD", "Wind Waker HD"}) {
        if (value.starts_with(old)) {
            value.replace(0,old.size(),"Paper Mario Color Splash Recompiled");
            break;
        }
    }
    return value;
}
extern "C" SDL_Window* __real_SDL_CreateWindow(const char*,int,int,SDL_WindowFlags);
extern "C" SDL_Window* __wrap_SDL_CreateWindow(const char* title,int w,int h,SDL_WindowFlags flags) {
    return __real_SDL_CreateWindow(game_title(title).c_str(),w,h,flags);
}
extern "C" bool __real_SDL_SetWindowTitle(SDL_Window*,const char*);
extern "C" bool __wrap_SDL_SetWindowTitle(SDL_Window* window,const char* title) {
    return __real_SDL_SetWindowTitle(window,game_title(title).c_str());
}
