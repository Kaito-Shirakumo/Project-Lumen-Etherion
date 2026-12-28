// Keep the SDK's SDL window creation, flags, GamePad and FPS text intact.
#include <SDL3/SDL.h>
#include <string>
#include <string_view>

static std::string game_title(const char* title) {
    std::string value = title ? title : "";
    for (std::string_view old : {"The Legend of Zelda: The Wind Waker HD", "Wind Waker HD"}) {
        if (value.starts_with(old)) {
            value.replace(0,old.size(),"Paper Mario: Color Splash");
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

#ifdef PMCS_CNFP01
#include "../pmcs_boot.h"
#ifndef _WIN32
void pmcs::draw_warmup(SDL_Window* window, int percent) {
    if (!window) return;
    std::string title = "Paper Mario: Color Splash";
    if (percent >= 0) title += " - " + std::to_string(percent) + "%";
    SDL_SetWindowTitle(window, title.c_str());
}
#else
#include <windows.h>
#include <cstdio>
#include <algorithm>

// During startup the Vulkan swapchain does not exist yet. Paint the same
// native window, in one blit, until Vulkan takes over. Negative clears it.
void pmcs::draw_warmup(SDL_Window* window, int percent) {
    if (!window || (SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN)) return;
    auto hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                                        SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    RECT area{};
    if (!hwnd || !GetClientRect(hwnd, &area) || !area.right || !area.bottom) return;
    HDC screen = GetDC(hwnd);
    if (!screen) return;
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP buffer = CreateCompatibleBitmap(screen, area.right, area.bottom);
    if (dc && buffer) {
        auto old = SelectObject(dc, buffer);
        FillRect(dc, &area, (HBRUSH)GetStockObject(BLACK_BRUSH));
        if (percent >= 0) {
            int w = std::min(area.right * 2 / 3, 480L);
            int x = (area.right - w) / 2, y = area.bottom / 2;
            auto font = CreateFontW(-std::clamp(w / 20, 12, 24), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
            auto prev = SelectObject(dc, font);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(245,248,255));
            char label[64];
            std::snprintf(label, sizeof label, "Compiling Shaders... %d%%", percent);
            RECT text{0, 0, area.right, y - 10};
            DrawTextA(dc, label, -1, &text, DT_CENTER | DT_BOTTOM | DT_SINGLELINE);
            SelectObject(dc, prev);
            DeleteObject(font);
            RECT bar{x, y + 6, x + w, y + 14};
            auto brush = (HBRUSH)GetStockObject(DC_BRUSH);
            SetDCBrushColor(dc, RGB(45,50,59));
            FillRect(dc, &bar, brush);
            bar.right = x + w * percent / 100;
            SetDCBrushColor(dc, RGB(58,191,241));
            FillRect(dc, &bar, brush);
        }
        BitBlt(screen, 0, 0, area.right, area.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
    }
    if (buffer) DeleteObject(buffer);
    if (dc) DeleteDC(dc);
    ReleaseDC(hwnd, screen);
}
#endif
#endif
