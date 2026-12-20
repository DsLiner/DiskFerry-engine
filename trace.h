/*
 * Diagnostic trace: a small thread-safe ring of timestamped lines that the
 * app shows while connecting and in its "diagnostic log" screen. It has its
 * own lock, so the UI can read it while a long USB command is running.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef NB_TRACE_H
#define NB_TRACE_H

#include <stddef.h>

void nb_trace(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* malloc'ed, NUL terminated copy (7-bit ASCII); NULL when out of memory */
char *nb_trace_copy(void);

void nb_trace_clear(void);

/* Also write every line to fd (the engine: its stderr pipe to the app). */
void nb_trace_mirror_fd(int fd);

#endif
