/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include "libuser.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <SDL_image.h>
#include <SDL_ttf.h>
#include <SDL_rotozoom.h>

static const unsigned char test_png[] = {
    137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 2, 0, 0, 0, 2, 8, 2, 0, 0, 0, 253, 212, 154, 115, 0, 0, 0, 18, 73, 68, 65, 84, 120, 156, 99, 248, 207, 192, 192, 0, 194, 12, 255, 129, 0, 0, 31, 238, 5, 251, 11, 217, 104, 139, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130
};

static int test_image(void) {
    const SDL_version *version = IMG_Linked_Version();
    int version_ok = version && version->major == 1 && version->minor == 2 &&
                     version->patch == 12;
    if (!(IMG_Init(IMG_INIT_PNG) & IMG_INIT_PNG)) {
        return 0;
    }
    SDL_RWops *rw = SDL_RWFromConstMem(test_png, (int)sizeof(test_png));
    SDL_Surface *image = rw ? IMG_LoadPNG_RW(rw) : NULL;
    int ok = version_ok && image && image->w == 2 && image->h == 2;
    if (image) {
        SDL_FreeSurface(image);
    }
    if (rw) {
        SDL_FreeRW(rw);
    }
    IMG_Quit();
    return ok;
}

static int test_ttf(void) {
    if (TTF_Init() != 0) {
        return 0;
    }
    const SDL_version *version = TTF_Linked_Version();
    int ok = version && version->major == 2 && version->minor == 0 &&
             version->patch == 11;
    TTF_Quit();
    return ok;
}

static int test_gfx(void) {
    SDL_Surface *src = SDL_CreateRGBSurface(
        SDL_SWSURFACE, 2, 2, 32, 0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
    if (!src) {
        return 0;
    }
    SDL_Surface *zoomed = zoomSurface(src, 2.0, 2.0, 1);
    int ok = zoomed && zoomed->w == 4 && zoomed->h == 4;
    if (zoomed) {
        SDL_FreeSurface(zoomed);
    }
    SDL_FreeSurface(src);
    return ok;
}

int main(void) {
    oa_puts("[sdl-test] start\n");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        oa_puts("[sdl-test] init failed\n");
        return 1;
    }
    const SDL_version *version = SDL_Linked_Version();
    char line[96];
    oa_snprintf(line, sizeof(line), "[sdl-test] version %d.%d.%d\n",
                version ? (int)version->major : 0,
                version ? (int)version->minor : 0,
                version ? (int)version->patch : 0);
    oa_puts(line);
    int version_ok = version && version->major == 1 && version->minor == 2 &&
                     version->patch == 15;

    SDL_Surface *surface =
        SDL_SetVideoMode(320, 180, 32, SDL_SWSURFACE);
    int video_ok = surface && surface->w == 320 && surface->h == 180 &&
                   surface->pixels != NULL;
    if (video_ok) {
        Uint32 expected = SDL_MapRGB(surface->format, 255, 0, 0);
        SDL_FillRect(surface, NULL, expected);
        SDL_UpdateRect(surface, 0, 0, 0, 0);
        video_ok = *(Uint32 *)surface->pixels == expected;
    }
    if (video_ok) {
        oa_snprintf(line, sizeof(line), "[sdl-test] video %dx%d\n",
                    surface->w, surface->h);
        oa_puts(line);
    } else {
        oa_puts("[sdl-test] video failed\n");
    }
    int image_ok = test_image();
    int ttf_ok = test_ttf();
    int gfx_ok = test_gfx();
    oa_snprintf(line, sizeof(line), "[sdl-test] image %s\n",
                image_ok ? "ok" : "fail");
    oa_puts(line);
    oa_snprintf(line, sizeof(line), "[sdl-test] ttf %s\n",
                ttf_ok ? "ok" : "fail");
    oa_puts(line);
    oa_snprintf(line, sizeof(line), "[sdl-test] gfx %s\n",
                gfx_ok ? "ok" : "fail");
    oa_puts(line);
    SDL_Quit();
    int all = version_ok && video_ok && image_ok && ttf_ok && gfx_ok;
    oa_puts(all ? "[sdl-test] ok\n" : "[sdl-test] fail\n");
    return all ? 0 : 1;
}
