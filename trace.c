/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "trace.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>

#ifdef __ANDROID__
#include <android/log.h>
#endif

#define TRACE_CAP (48 * 1024)

static pthread_mutex_t t_lock = PTHREAD_MUTEX_INITIALIZER;
static char t_buf[TRACE_CAP];
static size_t t_len;
static volatile int t_mirror = -1;

void nb_trace_mirror_fd(int fd)
{
	t_mirror = fd;
}

static void append_locked(const char *s, size_t n)
{
	if (n >= TRACE_CAP / 2) {
		s += n - TRACE_CAP / 2;
		n = TRACE_CAP / 2;
	}
	if (t_len + n >= TRACE_CAP) {
		/* drop whole lines from the front */
		size_t drop = t_len + n - (TRACE_CAP - 1);
		char *nl = memchr(t_buf + drop, '\n', t_len - drop);

		if (nl)
			drop = (size_t)(nl - t_buf) + 1;
		memmove(t_buf, t_buf + drop, t_len - drop);
		t_len -= drop;
	}
	memcpy(t_buf + t_len, s, n);
	t_len += n;
	t_buf[t_len] = 0;
}

void nb_trace(const char *fmt, ...)
{
	char line[640];
	struct timespec ts;
	struct tm tm;
	va_list ap;
	int n, h, i;

	clock_gettime(CLOCK_REALTIME, &ts);
	localtime_r(&ts.tv_sec, &tm);
	h = snprintf(line, sizeof(line), "%02d:%02d:%02d.%03ld ", tm.tm_hour,
			tm.tm_min, tm.tm_sec, ts.tv_nsec / 1000000L);
	va_start(ap, fmt);
	n = vsnprintf(line + h, sizeof(line) - h - 1, fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	n += h;
	if (n > (int)sizeof(line) - 2)
		n = sizeof(line) - 2;
	while (n > h && (line[n - 1] == '\n' || line[n - 1] == '\r'))
		n--;
	/* one line per entry, printable ASCII only */
	for (i = h; i < n; i++) {
		unsigned char c = line[i];

		if (c < 0x20 || c >= 0x7F)
			line[i] = (c == '\t') ? ' ' : '?';
	}
	line[n++] = '\n';
	line[n] = 0;

	pthread_mutex_lock(&t_lock);
	append_locked(line, n);
	if (t_mirror >= 0) {
		/* The fd is non-blocking: if the reader falls behind, wait a
		 * little, then drop the line rather than stall the engine.
		 * Lines are shorter than PIPE_BUF, so writes are all or nothing. */
		int tries = 0;

		for (;;) {
			ssize_t w = write(t_mirror, line, n);

			if (w >= 0 || (errno != EINTR && errno != EAGAIN))
				break;
			if (errno == EAGAIN) {
				struct pollfd pf;

				if (++tries > 25)
					break;
				pf.fd = t_mirror;
				pf.events = POLLOUT;
				pf.revents = 0;
				poll(&pf, 1, 2);
			}
		}
	}
	pthread_mutex_unlock(&t_lock);
#ifdef __ANDROID__
	__android_log_print(ANDROID_LOG_INFO, "NtfsWriter", "%s", line + h);
#else
	if (t_mirror != 2 && getenv("NB_TRACE"))
		fputs(line, stderr);
#endif
}

char *nb_trace_copy(void)
{
	char *c;

	pthread_mutex_lock(&t_lock);
	c = malloc(t_len + 1);
	if (c)
		memcpy(c, t_buf, t_len + 1);
	pthread_mutex_unlock(&t_lock);
	return c;
}

void nb_trace_clear(void)
{
	pthread_mutex_lock(&t_lock);
	t_len = 0;
	t_buf[0] = 0;
	pthread_mutex_unlock(&t_lock);
}
