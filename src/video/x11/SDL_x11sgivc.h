/*
    SDL - Simple DirectMedia Layer, addition for IRIX

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Lesser General Public
    License as published by the Free Software Foundation; either
    version 2.1 of the License, or (at your option) any later version.
*/
#include "SDL_config.h"

/* Video mode switching with SGI's SGI-VIDEO-CONTROL extension */

#include <X11/Xlib.h>

typedef struct {
    char name[128];
    int width, height;
    float rate;
    int fields;
} SGIVC_Format;

/* 1 if the extension is there and the current format is known */
extern int SGIVC_Check(Display *dpy, int screen);
/* The formats that match the monitor; belongs to this file */
extern const SGIVC_Format *SGIVC_List(Display *dpy, int screen, int *count);
/* The size that the monitor shows now */
extern int SGIVC_GetSize(Display *dpy, int screen, int *w, int *h);
/* Show w x h pixels. 1 if that worked. */
extern int SGIVC_Set(Display *dpy, int screen, int w, int h);
/* Back to the format from before the first SGIVC_Set() */
extern void SGIVC_Restore(Display *dpy, int screen);
