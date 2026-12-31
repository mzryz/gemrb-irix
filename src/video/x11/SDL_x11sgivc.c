/*
    SDL - Simple DirectMedia Layer, addition for IRIX

    This library is free software; you can redistribute it and/or
    modify it under the terms of the GNU Lesser General Public
    License as published by the Free Software Foundation; either
    version 2.1 of the License, or (at your option) any later version.
*/
#include "SDL_config.h"

#if SDL_VIDEO_DRIVER_X11_SGIVC

/* The desktop keeps its size. The output shows its top left corner, and it's
   up to the monitor to fill the screen with that.

   Only list formats that match the monitor: asking XSGIvcListVideoFormats for
   all of them has brought down the X server on VPro.

   SDL_VIDEO_X11_SGIVC=0        never change the format
   SDL_VIDEO_X11_SGIVC_RATE=75  insist on this refresh rate
   SDL_VIDEO_X11_SGIVC_DEBUG=1  say what happens on stderr
*/

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "SDL_x11sgivc.h"

#ifdef __sgi
#include <X11/extensions/XSGIvc.h>
#define RESTORE_COMMAND "/usr/gfx/setmon -n"
#else
#define RESTORE_COMMAND "echo restoring"
#endif

#define CHANNEL     0
#define MAX_FORMATS 1000

static char original[128];      /* empty while it's in use */
static FILE *guardian;
static int failed;

static SGIVC_Format *formats;
static int numformats;
static int listed;

#define DEBUG(args) \
    do { if ( getenv("SDL_VIDEO_X11_SGIVC_DEBUG") ) { \
        fprintf(stderr, "SGIVC: "); fprintf args; } } while ( 0 )

static void copy_name(char *to, const char *from)
{
    strncpy(to, from, 127);
    to[127] = '\0';
}

static int on_error(Display *dpy, XErrorEvent *event)
{
    failed = 1;
    return 0;
}

#ifndef __sgi
static char fake[128];      /* pretend, so that the rest can be tested */
#endif

static int query(Display *dpy, int screen, char *name, int *w, int *h)
{
#ifdef __sgi
    XSGIvcChannelInfo *info = NULL;
    int ok;

    if ( !XSGIvcQueryChannelInfo(dpy, screen, CHANNEL, &info) || !info ) {
        return 0;
    }
    ok = info->active && info->vfinfo.name[0];
    if ( ok ) {
        copy_name(name, info->vfinfo.name);
        *w = info->vfinfo.width;
        *h = info->vfinfo.height;
    }
    XFree(info);
    return ok;
#else
    if ( !fake[0] ) {
        if ( !getenv("SDL_FAKE_SGIVC") ) return 0;
        copy_name(fake, getenv("SDL_FAKE_SGIVC"));
    }
    copy_name(name, fake);
    return sscanf(fake, "%dx%d", w, h) == 2;
#endif
}

static int load(Display *dpy, int screen, char *name)
{
    int (*oldhandler)(Display *, XErrorEvent *);
    int status;

    XSync(dpy, False);
    failed = 0;
    oldhandler = XSetErrorHandler(on_error);

    /* nothing else should draw meanwhile */
    XGrabServer(dpy);
#ifdef __sgi
    status = XSGIvcLoadVideoFormatByName(dpy, screen, CHANNEL, name);
#else
    copy_name(fake, name);
    status = 1;
#endif
    XUngrabServer(dpy);
    XSync(dpy, False);
    XSetErrorHandler(oldhandler);
    return status && !failed;
}

int SGIVC_Check(Display *dpy, int screen)
{
    const char *env = getenv("SDL_VIDEO_X11_SGIVC");
    int w, h;

    if ( env && !atoi(env) ) {
        return 0;
    }
#ifdef __sgi
    {
        /* the library complains by itself if the server is another kind */
        int opcode, event, error;
        if ( !XQueryExtension(dpy, "SGI-VIDEO-CONTROL", &opcode, &event, &error) ) {
            return 0;
        }
    }
#endif
    return SGIVC_GetSize(dpy, screen, &w, &h);
}

int SGIVC_GetSize(Display *dpy, int screen, int *w, int *h)
{
    char name[128];

    return query(dpy, screen, name, w, h);
}

const SGIVC_Format *SGIVC_List(Display *dpy, int screen, int *count)
{
    if ( !listed ) {
#ifdef __sgi
        XSGIvcVideoFormatInfo pattern, *list;
        int (*oldhandler)(Display *, XErrorEvent *);
        int i, n = 0;

        memset(&pattern, 0, sizeof(pattern));
        XSync(dpy, False);
        oldhandler = XSetErrorHandler(on_error);
        /* True: only those that match the monitor, see above */
        list = XSGIvcListVideoFormats(dpy, screen, CHANNEL, &pattern, 0,
                                      True, MAX_FORMATS, &n);
        XSync(dpy, False);
        XSetErrorHandler(oldhandler);
        if ( list ) {
            if ( n > 0 ) {
                formats = (SGIVC_Format *)malloc(n * sizeof(*formats));
            }
            for ( i = 0; formats && i < n; ++i ) {
                SGIVC_Format *f = &formats[numformats++];

                copy_name(f->name, list[i].name);
                f->width = list[i].width;
                f->height = list[i].height;
                f->rate = list[i].verticalRetraceRate;
                f->fields = list[i].fieldCount;
            }
            XSGIvcFreeVideoFormatInfo(list);
        }
#else
        static SGIVC_Format pretend[] = {
            { "640x480_60", 640, 480, 60.0f, 1 },
            { "1600x1200_60", 1600, 1200, 60.0f, 1 },
            { "1024x768_96s", 1024, 768, 96.0f, 2 },
            { "1024x768_75", 1024, 768, 75.03f, 1 },
            { "1024x768_60", 1024, 768, 59.94f, 1 },
            { "1920x1200_60", 1920, 1200, 60.0f, 1 },
            { "800x600_50", 800, 600, 50.0f, 1 }
        };
        formats = pretend;
        numformats = sizeof(pretend) / sizeof(pretend[0]);
#endif
        listed = 1;
        DEBUG((stderr, "%d video formats match the monitor\n", numformats));
    }
    *count = numformats;
    return formats;
}

/* The best format of this size, or NULL */
static const SGIVC_Format *find(Display *dpy, int screen, int w, int h)
{
    const SGIVC_Format *list, *best = NULL;
    const char *env = getenv("SDL_VIDEO_X11_SGIVC_RATE");
    int wanted = env ? atoi(env) : 0;
    float bestscore = 0;
    int i, n;

    list = SGIVC_List(dpy, screen, &n);
    for ( i = 0; i < n; ++i ) {
        int rate = (int)(list[i].rate + 0.5f);
        float score;

        if ( list[i].width != w || list[i].height != h ) {
            continue;
        }
        if ( wanted > 0 && rate == wanted ) score = -1;
        else if ( rate == 60 ) score = 0;
        else if ( rate == 75 ) score = 1;
        else if ( rate == 72 ) score = 2;
        else if ( rate > 60 ) score = 3 + (list[i].rate - 60);
        else score = 500 + (60 - list[i].rate);
        /* interlaced and stereo ones only if there is nothing else */
        if ( list[i].fields > 1 ) {
            score += 1000;
        }
        if ( !best || score < bestscore ) {
            best = &list[i];
            bestscore = score;
        }
    }
    return best;
}

/* Puts the format back if the program dies without doing so: that closes the
   pipe, which ends the read without an answer. */
static void start_guardian(void)
{
    char command[300];

    sprintf(command, "trap '' 1 2 3 15; read x; [ \"$x\" = done ] || "
            RESTORE_COMMAND " '%s' < /dev/null", original);
    fflush(stdout);
    guardian = popen(command, "w");
    if ( guardian ) {
        fcntl(fileno(guardian), F_SETFD, FD_CLOEXEC);
    }
}

static void stop_guardian(int done)
{
    void (*oldhandler)(int);

    if ( !guardian ) {
        return;
    }
    oldhandler = signal(SIGPIPE, SIG_IGN);
    if ( done ) {
        fputs("done\n", guardian);
    }
    pclose(guardian);
    guardian = NULL;
    signal(SIGPIPE, oldhandler);
}

int SGIVC_Set(Display *dpy, int screen, int w, int h)
{
    char current[128], wanted[128];
    const SGIVC_Format *format;
    int neww, newh, tries, waited, loaded;

    if ( !query(dpy, screen, current, &neww, &newh) ) {
        return 0;
    }
    if ( neww == w && newh == h ) {
        return 1;
    }
    format = find(dpy, screen, w, h);
    if ( !format ) {
        DEBUG((stderr, "no video format for %dx%d\n", w, h));
        return 0;
    }
    copy_name(wanted, format->name);

    if ( !original[0] ) {
        copy_name(original, current);
        start_guardian();
    }

    DEBUG((stderr, "switching from %s to %s\n", current, wanted));
    for ( tries = 0; tries < 3; ++tries ) {
        loaded = load(dpy, screen, wanted);
        /* it may take a moment before it says that it has changed */
        for ( waited = 0; loaded && waited < 10; ++waited ) {
            if ( query(dpy, screen, current, &neww, &newh) &&
                 neww == w && newh == h ) {
                return 1;
            }
            usleep(100000);
        }
        DEBUG((stderr, "try %d failed, still %s\n", tries + 1, current));
        usleep(500000);
    }
    return 0;
}

void SGIVC_Restore(Display *dpy, int screen)
{
    if ( !original[0] ) {
        return;
    }
    DEBUG((stderr, "back to %s\n", original));
    /* if it fails, stopping without an answer makes the guardian have a go */
    stop_guardian(load(dpy, screen, original));
    original[0] = '\0';
}

#endif /* SDL_VIDEO_DRIVER_X11_SGIVC */
