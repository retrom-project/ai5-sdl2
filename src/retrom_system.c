/* Copyright (C) 2026 Retrom Project
 *
 * Emscripten replacement for nulib/src/system.c so sys_exit / sys_error
 * notify the host shell cleanly and exit the worker pthread without trapping.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nulib.h"
#include "retrom_host.h"

bool sys_silent;

void (*sys_error_handler)(const char *msg) = NULL;

void *_xmalloc(size_t size, const char *func)
{
	void *ptr = malloc(size);
	if (!ptr) {
		sys_error("*ERROR*(%s): Out of memory\n", func);
	}
	return ptr;
}

void *_xcalloc(size_t nmemb, size_t size, const char *func)
{
	void *ptr = calloc(nmemb, size);
	if (!ptr) {
		sys_error("*ERROR*(%s): Out of memory\n", func);
	}
	return ptr;
}

void *_xrealloc(void *ptr, size_t size, const char *func)
{
	ptr = realloc(ptr, size);
	if (!ptr) {
		sys_error("*ERROR*(%s): Out of memory\n", func);
	}
	return ptr;
}

char *_xstrdup(const char *in, const char *func)
{
	char *out = strdup(in);
	if (!out) {
		sys_error("*ERROR*(%s): Out of memory\n", func);
	}
	return out;
}

_Noreturn void sys_verror(const char *fmt, va_list ap)
{
	char msg[4096];
	va_list ap_copy;
	va_copy(ap_copy, ap);
	(void)vsnprintf(msg, sizeof(msg), fmt, ap_copy);
	va_end(ap_copy);

	if (sys_error_handler) {
		sys_error_handler(msg);
	}
	fprintf(stderr, "%s", msg);
	fflush(stderr);

	if (retrom_is_shutting_down()) {
		retrom_notify_exit(0);
	} else {
		retrom_notify_error(msg);
	}
	pthread_exit(NULL);
}

_Noreturn void sys_error(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	sys_verror(fmt, ap);
	va_end(ap);
}

void sys_vwarning(const char *fmt, va_list ap)
{
	vfprintf(stderr, fmt, ap);
}

void sys_warning(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	sys_vwarning(fmt, ap);
	va_end(ap);
}

void sys_vmessage(const char *fmt, va_list ap)
{
	if (sys_silent)
		return;
	vprintf(fmt, ap);
	fflush(stdout);
}

void sys_message(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	sys_vmessage(fmt, ap);
	va_end(ap);
}

_Noreturn void sys_exit(int code)
{
	retrom_notify_exit(code);
	pthread_exit(NULL);
}
