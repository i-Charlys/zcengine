/*
 * zc_city_window.h — Zero-SDK Dynamic SDL2 Window Presenter via dlopen
 *
 * Strictly ISO C11, ZERO link-time SDL headers/libs required:
 *   - Dynamically loads `libSDL2-2.0.so.0` (Linux/CachyOS), `libSDL2-2.0.0.dylib` (macOS),
 *     or `SDL2.dll` (Windows) at runtime
 *   - Keyboard codes:
 *       * LEFT/RIGHT (or A/D): select city plot 0..4 inside the wall
 *       * 1..5: build/upgrade Farm, Lumbermill, Quarry, Barracks, Forge
 *       * 6: recruit Soldier (melee front line)
 *       * 7: recruit Archer (perched on wall battlements)
 *       * 8: reinforce/repair Wall (Stone + Wood)
 *       * T: toggle Auto-Recruit ON/OFF
 *       * S: toggle HD-2D <-> VOXEL (Minecraft style)
 *       * Q: cycle quality tier (ultra -> potato)
 *       * R: Time-Travel rewind
 *       * SPACE: pause, ESC: quit
 */

#ifndef ZC_CITY_WINDOW_H
#define ZC_CITY_WINDOW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  include <dlfcn.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define ZC_WIN_KEY_NONE 0
#define ZC_WIN_KEY_QUIT 1
#define ZC_WIN_KEY_1 2
#define ZC_WIN_KEY_2 3
#define ZC_WIN_KEY_3 4
#define ZC_WIN_KEY_4 5
#define ZC_WIN_KEY_Q 6
#define ZC_WIN_KEY_R 7
#define ZC_WIN_KEY_SPACE 8
#define ZC_WIN_KEY_S 9
#define ZC_WIN_KEY_5 10
#define ZC_WIN_KEY_6 11
#define ZC_WIN_KEY_7 12
#define ZC_WIN_KEY_8 13
#define ZC_WIN_KEY_LEFT 14
#define ZC_WIN_KEY_RIGHT 15
#define ZC_WIN_KEY_T 16

/* Minimal SDL2 ABI constants */
#define ZC_SDL_INIT_VIDEO 0x00000020u
#define ZC_SDL_WINDOWPOS_CENTERED 0x2FFF0000
#define ZC_SDL_WINDOW_SHOWN 0x00000004u
#define ZC_SDL_WINDOW_RESIZABLE 0x00000020u
#define ZC_SDL_RENDERER_ACCELERATED 0x00000002u
#define ZC_SDL_PIXELFORMAT_RGB24 0x17101803u
#define ZC_SDL_TEXTUREACCESS_STREAMING 1
#define ZC_SDL_QUIT 0x100u
#define ZC_SDL_KEYDOWN 0x300u
#define ZC_SDLK_RIGHT 1073741903
#define ZC_SDLK_LEFT 1073741904

typedef struct ZcSdlWindow ZcSdlWindow;
typedef struct ZcSdlRenderer ZcSdlRenderer;
typedef struct ZcSdlTexture ZcSdlTexture;

typedef struct ZcSdlEventRaw {
    uint32_t type;
    uint8_t pad[52];
} ZcSdlEventRaw;

typedef int (*PFN_SDL_Init)(uint32_t flags);
typedef void (*PFN_SDL_Quit)(void);
typedef ZcSdlWindow *(*PFN_SDL_CreateWindow)(const char *title, int x, int y, int w, int h, uint32_t flags);
typedef void (*PFN_SDL_DestroyWindow)(ZcSdlWindow *w);
typedef ZcSdlRenderer *(*PFN_SDL_CreateRenderer)(ZcSdlWindow *w, int index, uint32_t flags);
typedef void (*PFN_SDL_DestroyRenderer)(ZcSdlRenderer *r);
typedef ZcSdlTexture *(*PFN_SDL_CreateTexture)(ZcSdlRenderer *r, uint32_t fmt, int access, int w, int h);
typedef void (*PFN_SDL_DestroyTexture)(ZcSdlTexture *t);
typedef int (*PFN_SDL_UpdateTexture)(ZcSdlTexture *t, const void *rect, const void *pixels, int pitch);
typedef int (*PFN_SDL_RenderClear)(ZcSdlRenderer *r);
typedef int (*PFN_SDL_RenderCopy)(ZcSdlRenderer *r, ZcSdlTexture *t, const void *src, const void *dst);
typedef void (*PFN_SDL_RenderPresent)(ZcSdlRenderer *r);
typedef int (*PFN_SDL_PollEvent)(ZcSdlEventRaw *ev);
typedef void (*PFN_SDL_Delay)(uint32_t ms);

typedef struct ZcCityWindow {
    void *lib;
    ZcSdlWindow *win;
    ZcSdlRenderer *ren;
    ZcSdlTexture *tex;
    uint32_t tex_w;
    uint32_t tex_h;
    bool open;
    PFN_SDL_Init fn_init;
    PFN_SDL_Quit fn_quit;
    PFN_SDL_CreateWindow fn_create_win;
    PFN_SDL_DestroyWindow fn_destroy_win;
    PFN_SDL_CreateRenderer fn_create_ren;
    PFN_SDL_DestroyRenderer fn_destroy_ren;
    PFN_SDL_CreateTexture fn_create_tex;
    PFN_SDL_DestroyTexture fn_destroy_tex;
    PFN_SDL_UpdateTexture fn_update_tex;
    PFN_SDL_RenderClear fn_clear;
    PFN_SDL_RenderCopy fn_copy;
    PFN_SDL_RenderPresent fn_present;
    PFN_SDL_PollEvent fn_poll;
    PFN_SDL_Delay fn_delay;
} ZcCityWindow;

static inline void *zc_win_sym(void *lib, const char *name) {
#if defined(_WIN32)
    return (void *)(uintptr_t)GetProcAddress((HMODULE)lib, name);
#else
    return dlsym(lib, name);
#endif
}

static inline bool zc_city_window_open(ZcCityWindow *w, const char *title, uint32_t width, uint32_t height) {
    memset(w, 0, sizeof(*w));
#if defined(_WIN32)
    w->lib = (void *)LoadLibraryA("SDL2.dll");
#elif defined(__APPLE__)
    w->lib = dlopen("libSDL2-2.0.0.dylib", RTLD_NOW | RTLD_LOCAL);
#else
    w->lib = dlopen("libSDL2-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
    if (w->lib == NULL) w->lib = dlopen("libSDL2.so", RTLD_NOW | RTLD_LOCAL);
#endif
    if (w->lib == NULL) return false;

    void *p;
    p = zc_win_sym(w->lib, "SDL_Init"); memcpy(&w->fn_init, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_Quit"); memcpy(&w->fn_quit, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_CreateWindow"); memcpy(&w->fn_create_win, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_DestroyWindow"); memcpy(&w->fn_destroy_win, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_CreateRenderer"); memcpy(&w->fn_create_ren, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_DestroyRenderer"); memcpy(&w->fn_destroy_ren, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_CreateTexture"); memcpy(&w->fn_create_tex, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_DestroyTexture"); memcpy(&w->fn_destroy_tex, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_UpdateTexture"); memcpy(&w->fn_update_tex, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_RenderClear"); memcpy(&w->fn_clear, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_RenderCopy"); memcpy(&w->fn_copy, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_RenderPresent"); memcpy(&w->fn_present, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_PollEvent"); memcpy(&w->fn_poll, &p, sizeof(p));
    p = zc_win_sym(w->lib, "SDL_Delay"); memcpy(&w->fn_delay, &p, sizeof(p));

    if (w->fn_init == NULL || w->fn_create_win == NULL || w->fn_create_ren == NULL ||
        w->fn_create_tex == NULL || w->fn_update_tex == NULL || w->fn_copy == NULL ||
        w->fn_present == NULL || w->fn_poll == NULL) {
        return false;
    }

    if (w->fn_init(ZC_SDL_INIT_VIDEO) != 0) return false;
    w->win = w->fn_create_win(title, ZC_SDL_WINDOWPOS_CENTERED, ZC_SDL_WINDOWPOS_CENTERED,
                              (int)width, (int)height, ZC_SDL_WINDOW_SHOWN | ZC_SDL_WINDOW_RESIZABLE);
    if (w->win == NULL) {
        w->fn_quit();
        return false;
    }
    w->ren = w->fn_create_ren(w->win, -1, ZC_SDL_RENDERER_ACCELERATED);
    if (w->ren == NULL) w->ren = w->fn_create_ren(w->win, -1, 0u);
    if (w->ren == NULL) {
        w->fn_destroy_win(w->win);
        w->fn_quit();
        return false;
    }
    w->open = true;
    return true;
}

static inline void zc_city_window_present(ZcCityWindow *w, const uint8_t *rgb, uint32_t width, uint32_t height) {
    if (w == NULL || !w->open) return;
    if (w->tex == NULL || w->tex_w != width || w->tex_h != height) {
        if (w->tex != NULL && w->fn_destroy_tex != NULL) w->fn_destroy_tex(w->tex);
        w->tex = w->fn_create_tex(w->ren, ZC_SDL_PIXELFORMAT_RGB24,
                                  ZC_SDL_TEXTUREACCESS_STREAMING, (int)width, (int)height);
        w->tex_w = width;
        w->tex_h = height;
    }
    if (w->tex == NULL) return;
    (void)w->fn_update_tex(w->tex, NULL, rgb, (int)(width * 3u));
    (void)w->fn_clear(w->ren);
    (void)w->fn_copy(w->ren, w->tex, NULL, NULL);
    w->fn_present(w->ren);
    if (w->fn_delay != NULL) w->fn_delay(16u);
}

static inline int32_t zc_city_window_poll_key(ZcCityWindow *w) {
    if (w == NULL || !w->open) return ZC_WIN_KEY_QUIT;
    ZcSdlEventRaw ev;
    while (w->fn_poll(&ev) != 0) {
        if (ev.type == ZC_SDL_QUIT) return ZC_WIN_KEY_QUIT;
        if (ev.type == ZC_SDL_KEYDOWN) {
            int32_t sym = 0;
            memcpy(&sym, ((const uint8_t *)&ev) + 20u, sizeof(sym));
            if (sym == 27) return ZC_WIN_KEY_QUIT;
            if (sym == '1') return ZC_WIN_KEY_1;
            if (sym == '2') return ZC_WIN_KEY_2;
            if (sym == '3') return ZC_WIN_KEY_3;
            if (sym == '4') return ZC_WIN_KEY_4;
            if (sym == '5') return ZC_WIN_KEY_5;
            if (sym == '6') return ZC_WIN_KEY_6;
            if (sym == '7') return ZC_WIN_KEY_7;
            if (sym == '8') return ZC_WIN_KEY_8;
            if (sym == 'q' || sym == 'Q') return ZC_WIN_KEY_Q;
            if (sym == 'r' || sym == 'R') return ZC_WIN_KEY_R;
            if (sym == 's' || sym == 'S') return ZC_WIN_KEY_S;
            if (sym == 't' || sym == 'T') return ZC_WIN_KEY_T;
            if (sym == 'a' || sym == 'A' || sym == ZC_SDLK_LEFT) return ZC_WIN_KEY_LEFT;
            if (sym == 'd' || sym == 'D' || sym == ZC_SDLK_RIGHT) return ZC_WIN_KEY_RIGHT;
            if (sym == ' ') return ZC_WIN_KEY_SPACE;
        }
    }
    return ZC_WIN_KEY_NONE;
}

static inline void zc_city_window_close(ZcCityWindow *w) {
    if (w == NULL) return;
    if (w->tex != NULL && w->fn_destroy_tex != NULL) w->fn_destroy_tex(w->tex);
    if (w->ren != NULL && w->fn_destroy_ren != NULL) w->fn_destroy_ren(w->ren);
    if (w->win != NULL && w->fn_destroy_win != NULL) w->fn_destroy_win(w->win);
    if (w->open && w->fn_quit != NULL) w->fn_quit();
    if (w->lib != NULL) {
#if defined(_WIN32)
        FreeLibrary((HMODULE)w->lib);
#else
        dlclose(w->lib);
#endif
    }
    memset(w, 0, sizeof(*w));
}

#ifdef __cplusplus
}
#endif

#endif /* ZC_CITY_WINDOW_H */
