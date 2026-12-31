/* fstest W H SECONDS [crash]: colour bars in full screen, then back */
#include <stdio.h>
#include <stdlib.h>
#include "SDL.h"
int main(int argc, char **argv)
{
    int w = atoi(argv[1]), h = atoi(argv[2]), secs = atoi(argv[3]), i;
    SDL_Surface *s; SDL_Rect **m, r; Uint32 end;
    if (SDL_Init(SDL_INIT_VIDEO) < 0) { printf("init: %s\n", SDL_GetError()); return 1; }
    m = SDL_ListModes(NULL, SDL_FULLSCREEN);
    for (i = 0; m && m != (SDL_Rect **)-1 && m[i]; ++i) printf("mode %dx%d\n", m[i]->w, m[i]->h);
    s = SDL_SetVideoMode(w, h, 32, SDL_SWSURFACE | SDL_FULLSCREEN);
    if (!s) { printf("mode: %s\n", SDL_GetError()); return 1; }
    printf("got %dx%d %d bits flags %x masks %x %x %x\n", s->w, s->h, s->format->BitsPerPixel, (unsigned)s->flags, (unsigned)s->format->Rmask, (unsigned)s->format->Gmask, (unsigned)s->format->Bmask);
    for (i = 0; i < 8; ++i) {
        r.x = i * w / 8; r.y = 0; r.w = w / 8; r.h = h;
        SDL_FillRect(s, &r, SDL_MapRGB(s->format, i & 1 ? 255 : 0, i & 2 ? 255 : 0, i & 4 ? 255 : 0));
    }
    r.x = r.y = 0; r.w = w; r.h = 4; SDL_FillRect(s, &r, 0xffffffff);
    r.y = h - 4; SDL_FillRect(s, &r, 0xffffffff);
    SDL_Flip(s); fflush(stdout);
    end = SDL_GetTicks() + secs * 1000;
    while (SDL_GetTicks() < end) { SDL_Event e; while (SDL_PollEvent(&e)) if (e.type == SDL_KEYDOWN) end = 0; SDL_Delay(20); }
    if (argc > 4) { fflush(stdout); _exit(9); }
    /* full screen off and on again in one run, as from a menu */
    s = SDL_SetVideoMode(w, h, 32, SDL_SWSURFACE); SDL_Delay(500);
    s = SDL_SetVideoMode(w, h, 32, SDL_SWSURFACE | SDL_FULLSCREEN); SDL_Delay(1000);
    SDL_Quit(); printf("quit fine\n"); return 0;
}
