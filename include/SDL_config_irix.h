/* SDL 1.2 for IRIX, with MIPSpro or GCC. Also used for tests on Linux.
   See Makefile.irix. */
#ifndef _SDL_config_irix_h
#define _SDL_config_irix_h

#include "SDL_platform.h"
#include <stdarg.h>
#include <inttypes.h>

#define SDL_HAS_64BIT_TYPE 1

/* SDL_endian.h has a typo (__MISPEB__) and takes MIPS for little-endian */
#ifdef __sgi
#define SDL_BYTEORDER 4321
#endif

#define HAVE_LIBC 1
#define HAVE_ALLOCA_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_STDIO_H 1
#define STDC_HEADERS 1
#define HAVE_STDLIB_H 1
#define HAVE_STDARG_H 1
#define HAVE_MALLOC_H 1
#define HAVE_MEMORY_H 1
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_CTYPE_H 1
#define HAVE_MATH_H 1
#define HAVE_SIGNAL_H 1
#define HAVE_MALLOC 1
#define HAVE_CALLOC 1
#define HAVE_REALLOC 1
#define HAVE_FREE 1
#define HAVE_ALLOCA 1
#define HAVE_GETENV 1
#define HAVE_PUTENV 1
#define HAVE_QSORT 1
#define HAVE_ABS 1
#define HAVE_BCOPY 1
#define HAVE_MEMSET 1
#define HAVE_MEMCPY 1
#define HAVE_MEMMOVE 1
#define HAVE_MEMCMP 1
#define HAVE_STRLEN 1
#define HAVE_STRDUP 1
#define HAVE_STRCHR 1
#define HAVE_STRRCHR 1
#define HAVE_STRSTR 1
#define HAVE_STRTOL 1
#define HAVE_STRTOUL 1
#define HAVE_STRTOLL 1
#define HAVE_STRTOULL 1
#define HAVE_STRTOD 1
#define HAVE_ATOI 1
#define HAVE_ATOF 1
#define HAVE_STRCMP 1
#define HAVE_STRNCMP 1
#define HAVE_STRCASECMP 1
#define HAVE_STRNCASECMP 1
#define HAVE_SSCANF 1
/* snprintf: IRIX's returns -1 or a wrong length for text that doesn't fit, so
   SDL uses its own */
#define HAVE_SIGACTION 1
#define HAVE_SETJMP 1

#define SDL_CDROM_DUMMY 1
#define SDL_JOYSTICK_DUMMY 1
#define SDL_LOADSO_DLOPEN 1
#define SDL_THREAD_PTHREAD 1
#define SDL_THREAD_PTHREAD_RECURSIVE_MUTEX 1
#define SDL_TIMER_UNIX 1

#define SDL_AUDIO_DRIVER_DISK 1
#define SDL_AUDIO_DRIVER_DUMMY 1
#ifdef __sgi
#define SDL_AUDIO_DRIVER_DMEDIA 1
#endif

#define SDL_VIDEO_DRIVER_DUMMY 1
#define SDL_VIDEO_DRIVER_X11 1
/* the PC extensions for full screen (VidMode, RandR, DGA...) don't exist on
   SGI's X server, this one does */
#define SDL_VIDEO_DRIVER_X11_SGIVC 1
/* libGL is only loaded when a program asks for OpenGL */
#define SDL_VIDEO_OPENGL 1
#define SDL_VIDEO_OPENGL_GLX 1
#ifdef __sgi
/* glx.h uses it, glxtokens.h only has it for some settings */
#ifndef GLX_HYPERPIPE_PIPE_NAME_LENGTH_SGIX
#define GLX_HYPERPIPE_PIPE_NAME_LENGTH_SGIX 80
#endif
#endif

#endif
