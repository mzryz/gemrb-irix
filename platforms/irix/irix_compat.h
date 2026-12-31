// SPDX-FileCopyrightText: 2026 Contributors to the GemRB project <https://gemrb.org>
//
// SPDX-License-Identifier: GPL-2.0-or-later

// Functions that IRIX 6.5 lacks. The compiler includes this before everything
// else (-include), see platforms/irix/README.

#ifndef IRIX_COMPAT_H
#define IRIX_COMPAT_H

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static inline size_t irix_strnlen(const char* str, size_t max)
{
	size_t len = 0;
	while (len < max && str[len]) len++;
	return len;
}
#define strnlen irix_strnlen

static inline char* irix_strcasestr(const char* haystack, const char* needle)
{
	const size_t len = strlen(needle);
	for (;; haystack++) {
		if (strncasecmp(haystack, needle, len) == 0) return const_cast<char*>(haystack);
		if (!*haystack) return nullptr;
	}
}
#define strcasestr irix_strcasestr

static inline int irix_setenv(const char* name, const char* value, int overwrite)
{
	if (!overwrite && getenv(name)) return 0;
	// putenv keeps the text itself, so it must stay
	char* text = static_cast<char*>(malloc(strlen(name) + strlen(value) + 2));
	if (!text) return -1;
	strcpy(text, name);
	strcat(text, "=");
	strcat(text, value);
	return putenv(text);
}
#define setenv irix_setenv

#endif
