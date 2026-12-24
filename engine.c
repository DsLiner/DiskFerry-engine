/*
 * NTFS engine: a separate program that owns the USB transport and the
 * libntfs-3g volume, and serves the app over a local (Unix) socket.
 *
 * The app starts it as a child process and talks to it only through the
 * request/response protocol below, so the GPL engine and the app (which
 * contains closed-source ad and billing libraries) stay separate programs.
 *
 * Protocol, all integers big-endian:
 *   request  = u32 length, u32 opcode, arguments...
 *   response = u32 length, i32 errno (0 = ok), cstr message, payload...
 *   wstr     = i32 count (-1 = null), then count UTF-16 code units
 *   cstr     = i32 count (-1 = null), then count bytes (UTF-8)
 * A file descriptor (the USB device) travels as SCM_RIGHTS ancillary data
 * with the request that needs it.
 *
 * Handles are registry entries (type, generation, slot), never pointers:
 * a stale or forged handle gets EBADF instead of crashing the engine.
 * All volume and device work is serialized by one lock (libntfs-3g is not
 * thread safe and the USB transport is request/response); trace, notes,
 * abort and ping are lock free so the app can use them while a long USB
 * command runs.
 *
 * Usage: libntfs_engine.so --socket <@abstract-name | /path> [--parent PID]
 *        [--uid UID]
 * Prints "READY <pid>" on stdout once it accepts connections.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <linux/usbdevice_fs.h>

#include "usb_bot.h"
#include "blockdev.h"
#include "partition.h"
#include "ntfs_bridge.h"
#include "trace.h"

#ifdef NB_HOST_TEST
#include "mock_usb.h"
#endif

#define PROTO_VERSION	1
#define MAX_MSG		(32u << 20)	/* longest request accepted */
#define MAX_IO		(16 << 20)	/* longest single read or write */
#define MAX_FDS		4
#define MAX_LUNS	8
#define CACHE_LINES	256		/* 16 MiB of 64 KiB lines */
#define NSLOTS		1024

enum {
	OP_OPEN_DEVICE = 1, OP_OPEN_UAS, OP_KERNEL_DRIVER, OP_OPEN_MOCK,
	OP_DEVICE_INFO, OP_LIST_PARTITIONS, OP_MOUNT, OP_LOG, OP_VOLUME_INFO,
	OP_VOLUME_LABEL, OP_LIST, OP_STAT, OP_FIND_CI, OP_MKDIR, OP_DELETE,
	OP_RENAME, OP_CREATE, OP_OPEN_FILE, OP_FILE_SIZE, OP_READ, OP_WRITE,
	OP_CLOSE_FILE, OP_UNMOUNT, OP_DEVICE_STATS, OP_CLOSE_DEVICE, OP_TRACE,
	OP_TRACE_NOTE, OP_ABORT, OP_PING, OP_SHUTDOWN, OP_SET_FLAGS,
	OP_TEST_FD = 99,	/* host tests only */
};

/* ------------------------------------------------------------------ */
/* devices */

struct nb_lun {
	int present, ready, err;
	scsi_inquiry_data inq;
	uint32_t bs;
	uint64_t nblocks;
	blkdev bd;
	int bd_ok;
};

struct nb_device {
	int fd;
	void *mock;
	bot_dev bot;
	int nluns;
	struct nb_lun luns[MAX_LUNS];
	nb_volume *vol;
};

/* ------------------------------------------------------------------ */
/* handle registry (guarded by g_lock) */

enum { T_FREE = 0, T_DEV = 1, T_VOL = 2, T_FILE = 3 };

struct slot {
	int type;
	uint32_t gen;
	void *p;
	int owner;		/* slot of the device (volume) or volume (file) */
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct slot g_slot[NSLOTS];
static uid_t g_uid;
static volatile int g_exiting;

static int64_t reg_add(int type, void *p, int owner)
{
	int i;

	for (i = 1; i < NSLOTS; i++) {
		struct slot *s = &g_slot[i];

		if (s->type != T_FREE)
			continue;
		s->type = type;
		s->gen = (s->gen + 1) & 0xFFFFFF;
		if (!s->gen)
			s->gen = 1;
		s->p = p;
		s->owner = owner;
		return ((int64_t)type << 56) | ((int64_t)s->gen << 32) | i;
	}
	return 0;
}

/* slot index of a valid handle of this type, or -1 */
static int reg_find(int64_t h, int type)
{
	uint64_t u = (uint64_t)h;
	int t = (int)(u >> 56), idx = (int)(u & 0xFFFFFFFFu);
	uint32_t gen = (uint32_t)(u >> 32) & 0xFFFFFF;

	if (t != type || idx <= 0 || idx >= NSLOTS)
		return -1;
	if (g_slot[idx].type != type || g_slot[idx].gen != gen)
		return -1;
	return idx;
}

static void reg_free(int idx)
{
	g_slot[idx].type = T_FREE;
	g_slot[idx].p = NULL;
	g_slot[idx].owner = 0;
}

/* Unmounts (nb_umount also closes the volume's open files) and forgets
 * the volume and its file handles. */
static int unmount_slot(int vidx)
{
	nb_volume *v = g_slot[vidx].p;
	int owner = g_slot[vidx].owner, r, i;

	r = nb_umount(v);
	for (i = 1; i < NSLOTS; i++)
		if (g_slot[i].type == T_FILE && g_slot[i].owner == vidx)
			reg_free(i);
	if (owner > 0 && g_slot[owner].type == T_DEV) {
		struct nb_device *d = g_slot[owner].p;

		if (d->vol == v)
			d->vol = NULL;
	}
	reg_free(vidx);
	nb_trace("unmount: %s", r ? strerror(-r) : "ok");
	return r;
}

static void close_device_slot(int didx)
{
	struct nb_device *d = g_slot[didx].p;
	int i;

	nb_trace("close device (%u reset(s) in this session)", d->bot.resets);
	for (i = 1; i < NSLOTS; i++)
		if (g_slot[i].type == T_VOL && g_slot[i].owner == didx)
			unmount_slot(i);
	uas_detach(&d->bot);
	for (i = 0; i < d->nluns; i++)
		if (d->luns[i].bd_ok)
			bd_free(&d->luns[i].bd);
#ifdef NB_HOST_TEST
	if (d->mock)
		mock_usb_close(d->mock);
#endif
	if (d->fd >= 0)
		close(d->fd);
	free(d);
	reg_free(didx);
}

/* Writes back everything and releases the devices (engine shutdown). */
static void cleanup_all_locked(void)
{
	int i;

	for (i = 1; i < NSLOTS; i++)
		if (g_slot[i].type == T_DEV)
			close_device_slot(i);
	for (i = 1; i < NSLOTS; i++)	/* volumes without a device (none) */
		if (g_slot[i].type == T_VOL)
			unmount_slot(i);
}

static void shutdown_engine(const char *why)
{
	g_exiting = 1;
	pthread_mutex_lock(&g_lock);
	nb_trace("engine stopping: %s", why);
	cleanup_all_locked();
	nb_trace("engine stopped");
	_exit(0);
}

/* ------------------------------------------------------------------ */
/* message encoding */

struct mbuf {
	uint8_t *p;
	size_t len, cap;
	int oom;
};

static int mb_reserve(struct mbuf *b, size_t extra)
{
	size_t nc;
	uint8_t *np;

	if (b->oom)
		return -1;
	if (b->len + extra <= b->cap)
		return 0;
	nc = b->cap ? b->cap : 256;
	while (nc < b->len + extra)
		nc *= 2;
	np = realloc(b->p, nc);
	if (!np) {
		b->oom = 1;
		return -1;
	}
	b->p = np;
	b->cap = nc;
	return 0;
}

static void mb_raw(struct mbuf *b, const void *d, size_t n)
{
	if (mb_reserve(b, n))
		return;
	memcpy(b->p + b->len, d, n);
	b->len += n;
}

static void mb_u8(struct mbuf *b, unsigned v)
{
	uint8_t c = (uint8_t)v;

	mb_raw(b, &c, 1);
}

static void mb_i32(struct mbuf *b, int32_t v)
{
	uint8_t c[4];
	uint32_t u = (uint32_t)v;

	c[0] = u >> 24; c[1] = u >> 16; c[2] = u >> 8; c[3] = u;
	mb_raw(b, c, 4);
}

static void mb_i64(struct mbuf *b, int64_t v)
{
	mb_i32(b, (int32_t)((uint64_t)v >> 32));
	mb_i32(b, (int32_t)((uint64_t)v & 0xFFFFFFFFu));
}

static void mb_cstrn(struct mbuf *b, const char *s, size_t n)
{
	if (!s) {
		mb_i32(b, -1);
		return;
	}
	mb_i32(b, (int32_t)n);
	mb_raw(b, s, n);
}

static void mb_cstr(struct mbuf *b, const char *s)
{
	mb_cstrn(b, s, s ? strlen(s) : 0);
}

static void mb_wstr(struct mbuf *b, const uint16_t *s, int n)
{
	int i;

	if (!s || n < 0) {
		mb_i32(b, -1);
		return;
	}
	mb_i32(b, n);
	if (mb_reserve(b, (size_t)n * 2))
		return;
	for (i = 0; i < n; i++) {
		b->p[b->len++] = (uint8_t)(s[i] >> 8);
		b->p[b->len++] = (uint8_t)s[i];
	}
}

struct rd {
	const uint8_t *p;
	size_t len, pos;
	int bad;
};

static const uint8_t *rd_take(struct rd *r, size_t n)
{
	const uint8_t *q;

	if (r->bad || r->len - r->pos < n) {
		r->bad = 1;
		return NULL;
	}
	q = r->p + r->pos;
	r->pos += n;
	return q;
}

static unsigned rd_u8(struct rd *r)
{
	const uint8_t *q = rd_take(r, 1);

	return q ? q[0] : 0;
}

static int32_t rd_i32(struct rd *r)
{
	const uint8_t *q = rd_take(r, 4);

	if (!q)
		return 0;
	return (int32_t)(((uint32_t)q[0] << 24) | ((uint32_t)q[1] << 16) |
			((uint32_t)q[2] << 8) | q[3]);
}

static int64_t rd_i64(struct rd *r)
{
	uint64_t hi = (uint32_t)rd_i32(r), lo = (uint32_t)rd_i32(r);

	return (int64_t)((hi << 32) | lo);
}

/* malloc'ed, NUL terminated UTF-16 copy; *s = NULL for a null string */
static void rd_wstr(struct rd *r, uint16_t **s, int *n)
{
	int32_t k = rd_i32(r), i;
	const uint8_t *q;

	*s = NULL;
	*n = 0;
	if (r->bad || k < 0)
		return;
	if (k > 32768) {
		r->bad = 1;
		return;
	}
	q = rd_take(r, (size_t)k * 2);
	if (!q)
		return;
	*s = malloc(((size_t)k + 1) * sizeof(uint16_t));
	if (!*s) {
		r->bad = 1;
		return;
	}
	for (i = 0; i < k; i++)
		(*s)[i] = (uint16_t)((q[2 * i] << 8) | q[2 * i + 1]);
	(*s)[k] = 0;
	*n = k;
}

/* malloc'ed, NUL terminated; NULL for a null string */
static char *rd_cstr(struct rd *r)
{
	int32_t k = rd_i32(r);
	const uint8_t *q;
	char *s;

	if (r->bad || k < 0)
		return NULL;
	if (k > 65536) {
		r->bad = 1;
		return NULL;
	}
	q = rd_take(r, (size_t)k);
	if (!q)
		return NULL;
	s = malloc((size_t)k + 1);
	if (!s) {
		r->bad = 1;
		return NULL;
	}
	memcpy(s, q, k);
	s[k] = 0;
	return s;
}

/* ------------------------------------------------------------------ */
/* request context */

struct ctx {
	int err;
	char msg[512];
	int fds[MAX_FDS];
	int nfds;
};

static void set_error(struct ctx *x, int e, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));

static void set_error(struct ctx *x, int e, const char *fmt, ...)
{
	va_list ap;

	x->err = e;
	va_start(ap, fmt);
	vsnprintf(x->msg, sizeof(x->msg), fmt, ap);
	va_end(ap);
}

static int take_fd(struct ctx *x)
{
	int fd;

	if (!x->nfds)
		return -1;
	fd = x->fds[0];
	memmove(x->fds, x->fds + 1, (size_t)(x->nfds - 1) * sizeof(int));
	x->nfds--;
	return fd;
}

static void bad_handle(struct ctx *x, const char *what)
{
	set_error(x, EBADF, "invalid %s handle", what);
}

/* ------------------------------------------------------------------ */
/* device probing (same steps the app always did) */

static const char *pdt_name(int pdt)
{
	switch (pdt) {
	case 0x00: return "disk";
	case 0x05: return "CD/DVD";
	case 0x07: return "optical";
	case 0x0D: return "enclosure services";
	case 0x0E: return "simplified disk";
	default: return "other";
	}
}

static void device_probe(struct nb_device *d)
{
	int max_lun, lun;

	nb_trace("probe (%s): interface %u, data in 0x%02x, data out 0x%02x",
			d->bot.uas ? "UAS" : "Bulk-Only", d->bot.iface,
			d->bot.ep_in, d->bot.ep_out);
	bot_set_verbose(160);
	/* The kernel driver used these endpoints until a moment ago: clearing
	 * the halt resets the data toggles on both sides to a known state.
	 * (UAS: the interface was just selected, which resets them anyway.) */
	if (!d->bot.uas) {
		d->bot.ops->clear_halt(d->bot.ctx, d->bot.ep_in);
		d->bot.ops->clear_halt(d->bot.ctx, d->bot.ep_out);
	}
	max_lun = bot_get_max_lun(&d->bot);
	if (max_lun < 0)
		max_lun = 0;
	if (max_lun >= MAX_LUNS)
		max_lun = MAX_LUNS - 1;
	d->nluns = max_lun + 1;
	for (lun = 0; lun <= max_lun; lun++) {
		struct nb_lun *l = &d->luns[lun];
		int r;

		r = scsi_inquiry(&d->bot, lun, &l->inq);
		if (r) {
			l->err = -r;
			nb_trace("LUN %d INQUIRY failed: %s", lun, strerror(-r));
			if (r == -ENODEV || r == -ECANCELED)
				break;
			continue;
		}
		nb_trace("LUN %d: '%s' '%s' rev '%s', type 0x%02x (%s)%s", lun,
				l->inq.vendor, l->inq.product, l->inq.revision,
				l->inq.pdt, pdt_name(l->inq.pdt),
				l->inq.removable ? ", removable" : "");
		/* 0x00 direct access, 0x0E simplified direct access */
		if (l->inq.pdt != 0x00 && l->inq.pdt != 0x0E) {
			l->err = ENOTBLK;
			nb_trace("LUN %d: not a disk, skipped", lun);
			continue;
		}
		l->present = 1;
		r = scsi_wait_ready(&d->bot, lun, 60000);
		if (r) {
			l->err = -r;
			nb_trace("LUN %d not ready: %s", lun, strerror(-r));
			if (r == -ENODEV || r == -ECANCELED)
				break;
			continue;
		}
		r = scsi_read_capacity(&d->bot, lun, &l->nblocks, &l->bs);
		if (r) {
			l->err = -r;
			nb_trace("LUN %d capacity unknown: %s", lun, strerror(-r));
			if (r == -ENODEV || r == -ECANCELED)
				break;
			continue;
		}
		nb_trace("LUN %d: %llu blocks x %u B = %llu MB", lun,
				(unsigned long long)l->nblocks, l->bs,
				(unsigned long long)(l->nblocks * l->bs >> 20));
		r = bd_init(&l->bd, &d->bot, lun, l->bs, l->nblocks,
				CACHE_LINES);
		if (r) {
			l->err = -r;
			nb_trace("LUN %d: cache setup failed: %s", lun,
					strerror(-r));
			continue;
		}
		l->bd_ok = 1;
		l->ready = 1;
	}
	bot_set_verbose(0);
	nb_trace("probe done: %d logical unit(s), %u reset(s)%s", d->nluns,
			d->bot.resets, d->bot.gone ? ", device gone" : "");
}

/* Probes and registers d; the handle stays valid even if no unit is ready
 * (the app still shows the INQUIRY data). */
static int64_t open_common(struct ctx *x, struct nb_device *d)
{
	int i, any = 0;
	int64_t h;

	device_probe(d);
	for (i = 0; i < d->nluns; i++)
		any |= d->luns[i].ready;
	if (!any) {
		int e = d->bot.gone ? ENODEV : EIO;

		for (i = 0; i < d->nluns; i++)
			if (d->luns[i].err) {
				e = d->luns[i].err;
				break;
			}
		set_error(x, e, "no ready logical unit (%s)", strerror(e));
	}
	h = reg_add(T_DEV, d, 0);
	if (!h) {
		for (i = 0; i < d->nluns; i++)
			if (d->luns[i].bd_ok)
				bd_free(&d->luns[i].bd);
		uas_detach(&d->bot);
		if (d->fd >= 0)
			close(d->fd);
		free(d);
		set_error(x, EMFILE, "too many open handles");
	}
	return h;
}

/* ------------------------------------------------------------------ */
/* request handlers: x = errors, r = arguments, o = payload */

static void h_open_device(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int iface = rd_i32(r), ep_in = rd_i32(r), ep_out = rd_i32(r);
	int fd = take_fd(x);
	struct nb_device *d;

	if (r->bad || fd < 0) {
		if (fd >= 0)
			close(fd);
		set_error(x, EBADF, "no device descriptor");
		mb_i64(o, 0);
		return;
	}
	bot_set_abort(0);
	nb_trace("open USB device: fd %d", fd);
	d = calloc(1, sizeof(*d));
	if (!d) {
		close(fd);
		set_error(x, ENOMEM, "out of memory");
		mb_i64(o, 0);
		return;
	}
	d->fd = fd;
	bot_init(&d->bot, &usbfs_ops, &d->fd, ep_in, ep_out, iface);
	d->bot.reset_delay_ms = 2000;
	mb_i64(o, open_common(x, d));
}

/* USB Attached SCSI: the interface is already set to its UAS alternate. */
static void h_open_uas(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int iface = rd_i32(r), ep_cmd = rd_i32(r), ep_status = rd_i32(r);
	int ep_in = rd_i32(r), ep_out = rd_i32(r), streams = rd_u8(r);
	int fd = take_fd(x), e;
	struct nb_device *d;

	if (r->bad || fd < 0) {
		if (fd >= 0)
			close(fd);
		set_error(x, EBADF, "no device descriptor");
		mb_i64(o, 0);
		return;
	}
	bot_set_abort(0);
	nb_trace("open USB device (UAS): fd %d", fd);
	d = calloc(1, sizeof(*d));
	if (!d) {
		close(fd);
		set_error(x, ENOMEM, "out of memory");
		mb_i64(o, 0);
		return;
	}
	d->fd = fd;
	bot_init(&d->bot, &usbfs_ops, &d->fd, ep_in, ep_out, iface);
	e = uas_attach(&d->bot, ep_cmd, ep_status, ep_in, ep_out, streams);
	if (e) {
		set_error(x, -e, "UAS setup failed: %s", strerror(-e));
		close(fd);
		free(d);
		mb_i64(o, 0);
		return;
	}
	mb_i64(o, open_common(x, d));
}

/* Name of the kernel driver bound to an interface ("" if none). */
static void h_kernel_driver(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int iface = rd_i32(r), fd = take_fd(x);
	struct usbdevfs_getdriver gd;
	char out[300];

	if (fd < 0) {
		set_error(x, EBADF, "no device descriptor");
		mb_cstr(o, "? (no descriptor)");
		return;
	}
	memset(&gd, 0, sizeof(gd));
	gd.interface = (unsigned)iface;
	if (ioctl(fd, USBDEVFS_GETDRIVER, &gd) == 0) {
		gd.driver[sizeof(gd.driver) - 1] = 0;
		snprintf(out, sizeof(out), "%s", gd.driver);
	} else if (errno == ENODATA) {
		out[0] = 0;
	} else {
		snprintf(out, sizeof(out), "? (%s)", strerror(errno));
	}
	close(fd);
	mb_cstr(o, out);
}

#ifdef NB_HOST_TEST
static void h_open_mock(struct ctx *x, struct rd *r, struct mbuf *o)
{
	char *path = rd_cstr(r);
	int bs = rd_i32(r), faults = rd_i32(r);
	const usb_ops *ops;
	struct nb_device *d;
	void *mctx;

	if (r->bad || !path) {
		free(path);
		set_error(x, EINVAL, "bad request");
		mb_i64(o, 0);
		return;
	}
	bot_set_abort(0);
	mctx = mock_usb_open(path, bs, faults, &ops);
	free(path);
	if (!mctx) {
		set_error(x, EIO, "mock open failed");
		mb_i64(o, 0);
		return;
	}
	d = calloc(1, sizeof(*d));
	if (!d) {
		mock_usb_close(mctx);
		set_error(x, ENOMEM, "out of memory");
		mb_i64(o, 0);
		return;
	}
	d->fd = -1;
	d->mock = mctx;
	if (faults & (MF_UAS | MF_UAS_HS)) {
		bot_init(&d->bot, ops, mctx, 0x83, 0x04, 0);
		d->bot.timeout_cap_ms = 300;
		uas_attach(&d->bot, 0x01, 0x82, 0x83, 0x04,
				!(faults & MF_UAS_HS));
	} else {
		bot_init(&d->bot, ops, mctx, 0x81, 0x02, 0);
	}
	mb_i64(o, open_common(x, d));
}

static void h_test_fd(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int fd = take_fd(x);
	struct stat st;

	(void)r;
	if (fd < 0) {
		set_error(x, EBADF, "no descriptor");
		mb_i64(o, -1);
		return;
	}
	if (fstat(fd, &st)) {
		set_error(x, errno, "fstat failed");
		mb_i64(o, -1);
	} else {
		mb_i64(o, (int64_t)st.st_size);
	}
	close(fd);
}
#endif

static struct nb_device *get_dev(struct ctx *x, int64_t h, int *idx)
{
	int i = reg_find(h, T_DEV);

	if (i < 0) {
		bad_handle(x, "device");
		return NULL;
	}
	if (idx)
		*idx = i;
	return g_slot[i].p;
}

static nb_volume *get_vol(struct ctx *x, int64_t h, int *idx)
{
	int i = reg_find(h, T_VOL);

	if (i < 0) {
		bad_handle(x, "volume");
		return NULL;
	}
	if (idx)
		*idx = i;
	return g_slot[i].p;
}

static nb_file *get_file(struct ctx *x, int64_t h, int *idx)
{
	int i = reg_find(h, T_FILE);

	if (i < 0) {
		bad_handle(x, "file");
		return NULL;
	}
	if (idx)
		*idx = i;
	return g_slot[i].p;
}

/* tabs and control characters would break the app's tab separated rows */
static void clean_field(char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s < 0x20)
			*s = ' ';
}

static void h_device_info(struct ctx *x, struct rd *r, struct mbuf *o)
{
	struct nb_device *d = get_dev(x, rd_i64(r), NULL);
	char line[256], ven[sizeof(d->luns[0].inq.vendor) + 1];
	char prod[sizeof(d->luns[0].inq.product) + 1];
	char rev[sizeof(d->luns[0].inq.revision) + 1];
	int i;

	if (!d) {
		mb_i32(o, -1);
		return;
	}
	mb_i32(o, d->nluns);
	for (i = 0; i < d->nluns; i++) {
		struct nb_lun *l = &d->luns[i];

		snprintf(ven, sizeof(ven), "%s", l->inq.vendor);
		snprintf(prod, sizeof(prod), "%s", l->inq.product);
		snprintf(rev, sizeof(rev), "%s", l->inq.revision);
		clean_field(ven);
		clean_field(prod);
		clean_field(rev);
		snprintf(line, sizeof(line),
			"%d\t%d\t%d\t%d\t%s\t%s\t%s\t%u\t%llu\t%d", i,
			l->present, l->ready, l->err, ven, prod, rev, l->bs,
			(unsigned long long)l->nblocks, l->inq.removable);
		mb_cstr(o, line);
	}
}

static void h_list_partitions(struct ctx *x, struct rd *r, struct mbuf *o)
{
	struct nb_device *d = get_dev(x, rd_i64(r), NULL);
	part_info *parts;
	int lun_of[PART_MAX];
	int total = 0, i, k;

	if (!d) {
		mb_i32(o, -1);
		return;
	}
	parts = calloc(PART_MAX, sizeof(*parts));
	if (!parts) {
		set_error(x, ENOMEM, "out of memory");
		mb_i32(o, -1);
		return;
	}
	for (i = 0; i < d->nluns && total < PART_MAX; i++) {
		int n;

		if (!d->luns[i].ready)
			continue;
		n = part_scan(&d->luns[i].bd, parts + total, PART_MAX - total);
		if (n < 0) {
			set_error(x, -n, "partition scan failed on LUN %d", i);
			nb_trace("LUN %d: partition scan failed: %s", i,
					strerror(-n));
			continue;
		}
		nb_trace("LUN %d: %d partition(s)", i, n);
		for (k = 0; k < n; k++) {
			part_info *p = &parts[total + k];

			nb_trace("  #%d %s type 0x%02x, %s, start %llu, %llu MB",
					p->index, p->scheme, p->mbr_type,
					p->fs[0] ? p->fs : "unknown fs",
					(unsigned long long)p->start,
					(unsigned long long)(p->size >> 20));
		}
		for (k = 0; k < n; k++)
			lun_of[total + k] = i;
		total += n;
	}
	mb_i32(o, total);
	for (i = 0; i < total; i++) {
		part_info *p = &parts[i];
		char head[200];
		uint16_t buf[256];
		int n, j, nl = 0;

		while (nl < 36 && p->name[nl])
			nl++;
		n = snprintf(head, sizeof(head),
			"%d\t%d\t%s\t%s\t%llu\t%llu\t%u\t%llu\t", lun_of[i],
			p->index, p->scheme, p->fs,
			(unsigned long long)p->start,
			(unsigned long long)p->size, p->mbr_type,
			(unsigned long long)p->ntfs_size);
		if (n < 0)
			n = 0;
		if (n > (int)sizeof(head) - 1)
			n = sizeof(head) - 1;
		for (j = 0; j < n; j++)
			buf[j] = (unsigned char)head[j];
		for (k = 0; k < nl; k++)	/* tabs would break the record */
			buf[n + k] = (p->name[k] == '\t' || p->name[k] < 0x20) ?
					' ' : p->name[k];
		mb_wstr(o, buf, n + nl);
	}
	free(parts);
}

static void h_mount(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int didx = 0;
	struct nb_device *d = get_dev(x, rd_i64(r), &didx);
	int lun = rd_i32(r), mode, err = 0;
	int64_t start = rd_i64(r), size = rd_i64(r), h;
	nb_volume *v;

	mode = rd_i32(r);
	if (!d) {
		mb_i64(o, 0);
		return;
	}
	if (r->bad || lun < 0 || lun >= d->nluns || !d->luns[lun].ready) {
		set_error(x, ENODEV, "logical unit not ready");
		mb_i64(o, 0);
		return;
	}
	if (d->vol) {
		set_error(x, EBUSY, "a volume is already mounted");
		mb_i64(o, 0);
		return;
	}
	nb_trace("mount LUN %d at %lld (%lld MB), mode %d", lun,
			(long long)start, (long long)(size >> 20), mode);
	v = nb_mount(&d->luns[lun].bd, (uint64_t)start, (uint64_t)size, mode,
			&err);
	if (!v) {
		set_error(x, err, "mount failed: %s", strerror(err));
		nb_trace("mount failed: %s", strerror(err));
		mb_i64(o, 0);
		return;
	}
	h = reg_add(T_VOL, v, didx);
	if (!h) {
		nb_umount(v);
		set_error(x, EMFILE, "too many open handles");
		mb_i64(o, 0);
		return;
	}
	nb_trace("mounted, read-only reason %d", nb_readonly_reason(v));
	d->vol = v;
	mb_i64(o, h);
}

static void h_log(struct ctx *x, struct rd *r, struct mbuf *o)
{
	(void)x; (void)r;
	mb_cstr(o, nb_log_text());
}

static void h_volume_info(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_volume *v = get_vol(x, rd_i64(r), NULL);
	int64_t total, freeb;
	int32_t cl, ver;

	if (!v) {
		/* unknown: never report a dead volume as writable */
		mb_i64(o, 0); mb_i64(o, -1); mb_i64(o, 0); mb_i64(o, 0);
		mb_i64(o, NB_RO_OTHER);
		return;
	}
	nb_stats(v, &total, &freeb, &cl, &ver);
	mb_i64(o, total);
	mb_i64(o, freeb);
	mb_i64(o, cl);
	mb_i64(o, ver);
	mb_i64(o, nb_readonly_reason(v));
}

static void h_volume_label(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_volume *v = get_vol(x, rd_i64(r), NULL);
	uint16_t buf[256];
	int n;

	if (!v) {
		mb_wstr(o, NULL, -1);
		return;
	}
	n = nb_label(v, buf, 256);
	mb_wstr(o, buf, n);
}

struct list_acc {
	struct mbuf *o;
	int count;
};

static int list_cb(void *ud, const uint16_t *name, int name_len,
		uint32_t flags, int64_t size, int64_t mtime)
{
	struct list_acc *a = ud;

	mb_wstr(a->o, name, name_len);
	mb_i32(a->o, (int32_t)flags);
	mb_i64(a->o, size);
	mb_i64(a->o, mtime);
	a->count++;
	return a->o->oom ? 1 : 0;
}

static void h_list(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_volume *v = get_vol(x, rd_i64(r), NULL);
	struct list_acc a;
	uint16_t *path;
	int plen, e;
	size_t count_at;

	rd_wstr(r, &path, &plen);
	if (!v || r->bad || !path) {
		if (v)
			set_error(x, EINVAL, "bad request");
		free(path);
		mb_i32(o, -1);
		return;
	}
	count_at = o->len;
	mb_i32(o, 0);		/* patched below */
	a.o = o;
	a.count = 0;
	e = nb_list(v, path, plen, list_cb, &a);
	free(path);
	if (e || o->oom) {
		set_error(x, e ? -e : ENOMEM, "list failed");
		o->oom = 0;
		o->len = count_at;
		mb_i32(o, -1);
		return;
	}
	o->p[count_at] = (uint8_t)((uint32_t)a.count >> 24);
	o->p[count_at + 1] = (uint8_t)((uint32_t)a.count >> 16);
	o->p[count_at + 2] = (uint8_t)((uint32_t)a.count >> 8);
	o->p[count_at + 3] = (uint8_t)a.count;
}

static void h_stat(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_volume *v = get_vol(x, rd_i64(r), NULL);
	uint16_t *path;
	int plen, e;
	uint32_t flags;
	int64_t size, mtime;

	rd_wstr(r, &path, &plen);
	if (!v || r->bad || !path) {
		if (v)
			set_error(x, EINVAL, "bad request");
		free(path);
		mb_u8(o, 0);
		return;
	}
	e = nb_stat(v, path, plen, &flags, &size, &mtime);
	free(path);
	if (e) {
		set_error(x, -e, "stat failed");
		mb_u8(o, 0);
		return;
	}
	mb_u8(o, 1);
	mb_i64(o, flags);
	mb_i64(o, size);
	mb_i64(o, mtime);
}

static void h_find_ci(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_volume *v = get_vol(x, rd_i64(r), NULL);
	uint16_t *dir, *name, found[256];
	int dlen, nlen, flen = 0, e;

	rd_wstr(r, &dir, &dlen);
	rd_wstr(r, &name, &nlen);
	if (!v || r->bad || !dir || !name) {
		if (v)
			set_error(x, EINVAL, "bad request");
		free(dir);
		free(name);
		mb_wstr(o, NULL, -1);
		return;
	}
	e = nb_find_ci(v, dir, dlen, name, nlen, found, &flen);
	free(dir);
	free(name);
	if (e < 0) {
		set_error(x, -e, "lookup failed");
		mb_wstr(o, NULL, -1);
	} else if (e > 0) {
		mb_wstr(o, found, flen);
	} else {
		mb_wstr(o, NULL, -1);
	}
}

static void h_mkdir(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_volume *v = get_vol(x, rd_i64(r), NULL);
	uint16_t *dir, *name;
	int dlen, nlen, e;

	rd_wstr(r, &dir, &dlen);
	rd_wstr(r, &name, &nlen);
	if (!v || r->bad || !dir || !name) {
		e = v ? -EINVAL : -EBADF;
		if (v)
			set_error(x, EINVAL, "bad request");
	} else {
		e = nb_mkdir(v, dir, dlen, name, nlen);
		if (e)
			set_error(x, -e, "mkdir failed");
	}
	free(dir);
	free(name);
	mb_i32(o, e);
}

static void h_delete(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_volume *v = get_vol(x, rd_i64(r), NULL);
	uint16_t *path;
	int plen, e;

	rd_wstr(r, &path, &plen);
	if (!v || r->bad || !path) {
		e = v ? -EINVAL : -EBADF;
		if (v)
			set_error(x, EINVAL, "bad request");
	} else {
		e = nb_delete(v, path, plen);
		if (e)
			set_error(x, -e, "delete failed");
	}
	free(path);
	mb_i32(o, e);
}

static void h_rename(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_volume *v = get_vol(x, rd_i64(r), NULL);
	uint16_t *src, *dst, *name;
	int slen, dlen, nlen, e;

	rd_wstr(r, &src, &slen);
	rd_wstr(r, &dst, &dlen);
	rd_wstr(r, &name, &nlen);
	if (!v || r->bad || !src || !dst || !name) {
		e = v ? -EINVAL : -EBADF;
		if (v)
			set_error(x, EINVAL, "bad request");
	} else {
		e = nb_rename(v, src, slen, dst, dlen, name, nlen);
		if (e)
			set_error(x, -e, "rename failed");
	}
	free(src);
	free(dst);
	free(name);
	mb_i32(o, e);
}

static void h_set_flags(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_volume *v = get_vol(x, rd_i64(r), NULL);
	uint16_t *path;
	uint32_t flags;
	int plen, e;

	rd_wstr(r, &path, &plen);
	flags = (uint32_t)rd_i32(r);
	if (!v || r->bad || !path) {
		e = v ? -EINVAL : -EBADF;
		if (v)
			set_error(x, EINVAL, "bad request");
	} else {
		e = nb_set_flags(v, path, plen, flags);
		if (e)
			set_error(x, -e, "setting the flags failed");
	}
	free(path);
	mb_i32(o, e);
}

static void put_file_handle(struct ctx *x, struct mbuf *o, nb_file *f,
		int vidx)
{
	int64_t h = reg_add(T_FILE, f, vidx);

	if (!h) {
		nb_close(f, -1);
		set_error(x, EMFILE, "too many open files");
	}
	mb_i64(o, h);
}

static void h_create(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int vidx = 0;
	nb_volume *v = get_vol(x, rd_i64(r), &vidx);
	uint16_t *dir, *name;
	int dlen, nlen, err = 0;
	int64_t expected;
	nb_file *f;

	rd_wstr(r, &dir, &dlen);
	rd_wstr(r, &name, &nlen);
	expected = rd_i64(r);
	if (!v || r->bad || !dir || !name) {
		if (v)
			set_error(x, EINVAL, "bad request");
		free(dir);
		free(name);
		mb_i64(o, 0);
		return;
	}
	f = nb_create(v, dir, dlen, name, nlen, expected, &err);
	free(dir);
	free(name);
	if (!f) {
		set_error(x, err ? err : EIO, "create failed");
		mb_i64(o, 0);
		return;
	}
	put_file_handle(x, o, f, vidx);
}

static void h_open_file(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int vidx = 0;
	nb_volume *v = get_vol(x, rd_i64(r), &vidx);
	uint16_t *path;
	int plen, err = 0;
	nb_file *f;

	rd_wstr(r, &path, &plen);
	if (!v || r->bad || !path) {
		if (v)
			set_error(x, EINVAL, "bad request");
		free(path);
		mb_i64(o, 0);
		return;
	}
	f = nb_open(v, path, plen, &err);
	free(path);
	if (!f) {
		set_error(x, err ? err : EIO, "open failed");
		mb_i64(o, 0);
		return;
	}
	put_file_handle(x, o, f, vidx);
}

static void h_file_size(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_file *f = get_file(x, rd_i64(r), NULL);

	mb_i64(o, f ? nb_file_size(f) : 0);
}

static void h_read(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_file *f = get_file(x, rd_i64(r), NULL);
	int64_t pos = rd_i64(r), n;
	int32_t len = rd_i32(r);
	size_t at;

	if (!f) {
		mb_i32(o, -EBADF);
		return;
	}
	if (r->bad || len < 0 || len > MAX_IO || pos < 0) {
		set_error(x, EINVAL, "bad request");
		mb_i32(o, -EINVAL);
		return;
	}
	at = o->len;
	if (mb_reserve(o, 4 + (size_t)len)) {
		o->oom = 0;
		set_error(x, ENOMEM, "out of memory");
		mb_i32(o, -ENOMEM);
		return;
	}
	n = len ? nb_read(f, pos, o->p + at + 4, len) : 0;
	if (n < 0)
		set_error(x, (int)-n, "read failed");
	mb_i32(o, (int32_t)n);	/* lands at 'at': nothing was appended */
	if (n > 0)
		o->len += (size_t)n;
}

static void h_write(struct ctx *x, struct rd *r, struct mbuf *o)
{
	nb_file *f = get_file(x, rd_i64(r), NULL);
	int32_t len = rd_i32(r);
	const uint8_t *data;
	int e;

	if (!f) {
		mb_i32(o, -EBADF);
		return;
	}
	data = (len >= 0 && len <= MAX_IO) ? rd_take(r, (size_t)len) : NULL;
	if (r->bad || !data) {
		set_error(x, EINVAL, "bad request");
		mb_i32(o, -EINVAL);
		return;
	}
	e = len ? nb_write(f, data, len) : 0;
	if (e)
		set_error(x, -e, "write failed");
	mb_i32(o, e);
}

static void h_close_file(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int idx = 0;
	nb_file *f = get_file(x, rd_i64(r), &idx);
	int64_t mtime = rd_i64(r);
	int e;

	if (!f) {
		mb_i32(o, -EBADF);
		return;
	}
	e = nb_close(f, mtime);
	reg_free(idx);
	if (e)
		set_error(x, -e, "close failed");
	mb_i32(o, e);
}

static void h_unmount(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int64_t hd = rd_i64(r), hv = rd_i64(r);
	int vidx = reg_find(hv, T_VOL), e;

	(void)hd;	/* the volume knows its device */
	if (vidx < 0) {
		bad_handle(x, "volume");
		mb_i32(o, -EBADF);
		return;
	}
	e = unmount_slot(vidx);
	if (e)
		set_error(x, -e, "unmount reported an error");
	mb_i32(o, e);
}

static void h_device_stats(struct ctx *x, struct rd *r, struct mbuf *o)
{
	struct nb_device *d = get_dev(x, rd_i64(r), NULL);
	int64_t vals[8];
	int i;

	memset(vals, 0, sizeof(vals));
	if (d) {
		for (i = 0; i < d->nluns; i++) {
			blkdev *bd = &d->luns[i].bd;

			if (!d->luns[i].bd_ok)
				continue;
			vals[0] += bd->cmd_reads;
			vals[1] += bd->cmd_writes;
			vals[2] += bd->bytes_read;
			vals[3] += bd->bytes_written;
			vals[5] += bd->cache_hits;
			vals[6] += bd->cache_misses;
		}
		vals[4] = d->bot.resets;
		vals[7] = d->bot.gone;
	} else {
		vals[7] = 1;	/* unknown device: treat as gone */
	}
	for (i = 0; i < 8; i++)
		mb_i64(o, vals[i]);
}

static void h_close_device(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int idx = 0;

	(void)o;
	if (get_dev(x, rd_i64(r), &idx))
		close_device_slot(idx);
}

static void h_trace(struct ctx *x, struct rd *r, struct mbuf *o)
{
	char *c = nb_trace_copy();

	(void)r;
	if (!c)
		set_error(x, ENOMEM, "out of memory");
	mb_cstr(o, c);
	free(c);
}

static void h_trace_note(struct ctx *x, struct rd *r, struct mbuf *o)
{
	char *m = rd_cstr(r);

	(void)x; (void)o;
	if (m)
		nb_trace("%s", m);
	free(m);
}

static void h_abort(struct ctx *x, struct rd *r, struct mbuf *o)
{
	int on = rd_u8(r);

	(void)x; (void)o;
	if (on)
		nb_trace("cancel requested");
	bot_set_abort(on ? 1 : 0);
}

static void h_ping(struct ctx *x, struct rd *r, struct mbuf *o)
{
	(void)x; (void)r;
	mb_i32(o, PROTO_VERSION);
	mb_i32(o, (int32_t)getpid());
}

/* the connection loop stops the engine after this answer went out */
static void h_shutdown(struct ctx *x, struct rd *r, struct mbuf *o)
{
	(void)x; (void)r; (void)o;
}

typedef void (*handler)(struct ctx *, struct rd *, struct mbuf *);

static handler find_handler(int op, int *locked)
{
	*locked = 1;
	switch (op) {
	case OP_OPEN_DEVICE: return h_open_device;
	case OP_OPEN_UAS: return h_open_uas;
#ifdef NB_HOST_TEST
	case OP_OPEN_MOCK: return h_open_mock;
#endif
	case OP_DEVICE_INFO: return h_device_info;
	case OP_LIST_PARTITIONS: return h_list_partitions;
	case OP_MOUNT: return h_mount;
	case OP_LOG: return h_log;
	case OP_VOLUME_INFO: return h_volume_info;
	case OP_VOLUME_LABEL: return h_volume_label;
	case OP_LIST: return h_list;
	case OP_STAT: return h_stat;
	case OP_FIND_CI: return h_find_ci;
	case OP_MKDIR: return h_mkdir;
	case OP_DELETE: return h_delete;
	case OP_RENAME: return h_rename;
	case OP_SET_FLAGS: return h_set_flags;
	case OP_CREATE: return h_create;
	case OP_OPEN_FILE: return h_open_file;
	case OP_FILE_SIZE: return h_file_size;
	case OP_READ: return h_read;
	case OP_WRITE: return h_write;
	case OP_CLOSE_FILE: return h_close_file;
	case OP_UNMOUNT: return h_unmount;
	case OP_DEVICE_STATS: return h_device_stats;
	case OP_CLOSE_DEVICE: return h_close_device;
	}
	*locked = 0;
	switch (op) {
	case OP_KERNEL_DRIVER: return h_kernel_driver;
	case OP_TRACE: return h_trace;
	case OP_TRACE_NOTE: return h_trace_note;
	case OP_ABORT: return h_abort;
	case OP_PING: return h_ping;
	case OP_SHUTDOWN: return h_shutdown;
#ifdef NB_HOST_TEST
	case OP_TEST_FD: return h_test_fd;
#endif
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* connections */

struct conn {
	int sock;
	uint8_t *in;
	size_t incap;
	struct mbuf hdr, pay;
	int fds[MAX_FDS];
	int nfds;
};

static int recv_some(struct conn *c, void *buf, size_t len)
{
	union {
		char b[CMSG_SPACE(sizeof(int) * MAX_FDS)];
		struct cmsghdr align;
	} cb;
	struct msghdr m;
	struct iovec iv;
	struct cmsghdr *h;
	ssize_t n;

	memset(&m, 0, sizeof(m));
	iv.iov_base = buf;
	iv.iov_len = len;
	m.msg_iov = &iv;
	m.msg_iovlen = 1;
	m.msg_control = cb.b;
	m.msg_controllen = sizeof(cb.b);
	do {
		n = recvmsg(c->sock, &m, MSG_CMSG_CLOEXEC);
	} while (n < 0 && errno == EINTR);
	if (n <= 0)
		return -1;
	for (h = CMSG_FIRSTHDR(&m); h; h = CMSG_NXTHDR(&m, h)) {
		size_t k, i;

		if (h->cmsg_level != SOL_SOCKET || h->cmsg_type != SCM_RIGHTS)
			continue;
		k = (h->cmsg_len - CMSG_LEN(0)) / sizeof(int);
		for (i = 0; i < k; i++) {
			int fd;

			memcpy(&fd, CMSG_DATA(h) + i * sizeof(int), sizeof(int));
			if (c->nfds < MAX_FDS)
				c->fds[c->nfds++] = fd;
			else
				close(fd);
		}
	}
	if (m.msg_flags & MSG_CTRUNC)
		nb_trace("engine: descriptor list truncated");
	return (int)n;
}

static int recv_full(struct conn *c, void *buf, size_t len)
{
	size_t got = 0;

	while (got < len) {
		int n = recv_some(c, (uint8_t *)buf + got, len - got);

		if (n <= 0)
			return -1;
		got += (size_t)n;
	}
	return 0;
}

static int send_full(int sock, const void *buf, size_t len)
{
	const uint8_t *p = buf;

	while (len) {
		ssize_t n = send(sock, p, len, MSG_NOSIGNAL);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return -1;
		p += n;
		len -= (size_t)n;
	}
	return 0;
}

static void close_fds(int *fds, int *n)
{
	int i;

	for (i = 0; i < *n; i++)
		close(fds[i]);
	*n = 0;
}

/* Answers one request (into c->hdr and c->pay); returns its opcode. */
static int handle_request(struct conn *c, uint32_t len)
{
	struct ctx x;
	struct rd r;
	handler h;
	int op, locked;
	uint32_t total;

	memset(&x, 0, sizeof(x));
	memcpy(x.fds, c->fds, sizeof(c->fds));
	x.nfds = c->nfds;
	c->nfds = 0;
	r.p = c->in;
	r.len = len;
	r.pos = 0;
	r.bad = 0;
	op = rd_i32(&r);
	c->pay.len = 0;
	c->pay.oom = 0;
	h = find_handler(op, &locked);
	if (!h) {
		set_error(&x, ENOSYS, "unknown request %d", op);
	} else if (locked) {
		pthread_mutex_lock(&g_lock);
		if (g_exiting) {
			pthread_mutex_unlock(&g_lock);
			set_error(&x, ESHUTDOWN, "engine is stopping");
		} else {
			h(&x, &r, &c->pay);
			pthread_mutex_unlock(&g_lock);
		}
	} else {
		h(&x, &r, &c->pay);
	}
	if (c->pay.oom) {
		c->pay.oom = 0;
		c->pay.len = 0;
		set_error(&x, ENOMEM, "out of memory");
	}
	close_fds(x.fds, &x.nfds);	/* descriptors nobody took */

	c->hdr.len = 0;
	c->hdr.oom = 0;
	mb_i32(&c->hdr, 0);		/* length, patched below */
	mb_i32(&c->hdr, x.err);
	mb_cstr(&c->hdr, x.msg);
	total = (uint32_t)(c->hdr.len - 4 + c->pay.len);
	if (!c->hdr.oom) {
		c->hdr.p[0] = (uint8_t)(total >> 24);
		c->hdr.p[1] = (uint8_t)(total >> 16);
		c->hdr.p[2] = (uint8_t)(total >> 8);
		c->hdr.p[3] = (uint8_t)total;
	}
	return op;
}

static void *conn_main(void *arg)
{
	struct conn *c = arg;

	for (;;) {
		uint8_t lb[4];
		uint32_t len;
		int op;

		if (recv_full(c, lb, 4))
			break;
		len = ((uint32_t)lb[0] << 24) | ((uint32_t)lb[1] << 16) |
			((uint32_t)lb[2] << 8) | lb[3];
		if (len < 4 || len > MAX_MSG) {
			nb_trace("engine: bad request length %u", len);
			break;
		}
		if (c->incap < len) {
			uint8_t *n = realloc(c->in, len);

			if (!n)
				break;
			c->in = n;
			c->incap = len;
		}
		if (recv_full(c, c->in, len))
			break;
		op = handle_request(c, len);
		if (c->hdr.oom)
			break;
		if (send_full(c->sock, c->hdr.p, c->hdr.len) ||
				send_full(c->sock, c->pay.p, c->pay.len))
			break;
		if (op == OP_SHUTDOWN)
			shutdown_engine("requested by the app");
		/* do not keep huge buffers around between transfers */
		if (c->incap > (8u << 20)) {
			free(c->in);
			c->in = NULL;
			c->incap = 0;
		}
		if (c->pay.cap > (8u << 20)) {
			free(c->pay.p);
			c->pay.p = NULL;
			c->pay.cap = 0;
		}
	}
	close_fds(c->fds, &c->nfds);
	close(c->sock);
	free(c->in);
	free(c->hdr.p);
	free(c->pay.p);
	free(c);
	return NULL;
}

/* ------------------------------------------------------------------ */
/* process life */

static pid_t g_parent;

static void *watch_parent(void *arg)
{
	(void)arg;
	for (;;) {
		usleep(500 * 1000);
		if (getppid() != g_parent)
			shutdown_engine("the app process ended");
	}
	return NULL;
}

static void *watch_signals(void *arg)
{
	sigset_t *set = arg;
	int sig = 0;

	if (sigwait(set, &sig) == 0) {
		char why[40];

		snprintf(why, sizeof(why), "signal %d", sig);
		shutdown_engine(why);
	}
	return NULL;
}

static int listen_on(const char *name)
{
	struct sockaddr_un a;
	socklen_t alen;
	size_t n = strlen(name);
	int s;

	memset(&a, 0, sizeof(a));
	a.sun_family = AF_UNIX;
	if (name[0] == '@') {
		/* abstract namespace, as android.net.LocalSocketAddress */
		if (n > sizeof(a.sun_path))
			return -1;
		memcpy(a.sun_path + 1, name + 1, n - 1);
		alen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n);
	} else {
		if (n >= sizeof(a.sun_path))
			return -1;
		memcpy(a.sun_path, name, n);
		unlink(name);
		alen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n + 1);
	}
	s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (s < 0)
		return -1;
	if (bind(s, (struct sockaddr *)&a, alen) || listen(s, 16)) {
		close(s);
		return -1;
	}
	return s;
}

static int start_thread(void *(*fn)(void *), void *arg)
{
	pthread_attr_t at;
	pthread_t t;
	int r;

	pthread_attr_init(&at);
	pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
	r = pthread_create(&t, &at, fn, arg);
	pthread_attr_destroy(&at);
	return r;
}

int main(int argc, char **argv)
{
	static sigset_t sigs;
	const char *sock_name = NULL;
	int i, ls;

	g_uid = getuid();
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--socket") && i + 1 < argc)
			sock_name = argv[++i];
		else if (!strcmp(argv[i], "--parent") && i + 1 < argc)
			g_parent = (pid_t)atoi(argv[++i]);
		else if (!strcmp(argv[i], "--uid") && i + 1 < argc)
			g_uid = (uid_t)strtoul(argv[++i], NULL, 10);
	}
	if (!sock_name) {
		fprintf(stderr, "usage: %s --socket <@name|path> [--parent PID]"
				" [--uid UID]\n", argv[0]);
		return 2;
	}
	signal(SIGPIPE, SIG_IGN);
	sigemptyset(&sigs);
	sigaddset(&sigs, SIGTERM);
	sigaddset(&sigs, SIGINT);
	sigaddset(&sigs, SIGHUP);
	pthread_sigmask(SIG_BLOCK, &sigs, NULL);	/* inherited by threads */

	if (getenv("NB_TRACE_STDERR")) {
		/* the app reads our stderr: it keeps the trace if we die */
		int fl = fcntl(2, F_GETFL);

		if (fl >= 0)
			fcntl(2, F_SETFL, fl | O_NONBLOCK);
		nb_trace_mirror_fd(2);
	}
	nb_global_init();
	ls = listen_on(sock_name);
	if (ls < 0) {
		fprintf(stderr, "engine: cannot listen on %s: %s\n", sock_name,
				strerror(errno));
		return 1;
	}
	if (g_parent > 0) {
		if (getppid() != g_parent) {
			fprintf(stderr, "engine: parent already gone\n");
			return 1;
		}
		start_thread(watch_parent, NULL);
	}
	start_thread(watch_signals, &sigs);
	nb_trace("engine %d ready (protocol %d)", (int)getpid(), PROTO_VERSION);
	printf("READY %d\n", (int)getpid());
	fflush(stdout);

	for (;;) {
		struct ucred cr;
		socklen_t cl = sizeof(cr);
		struct conn *c;
		int fd = accept4(ls, NULL, NULL, SOCK_CLOEXEC);

		memset(&cr, 0, sizeof(cr));

		if (fd < 0) {
			if (errno == EINTR || errno == ECONNABORTED)
				continue;
			if (errno == EMFILE || errno == ENFILE || errno == ENOMEM) {
				usleep(100 * 1000);
				continue;
			}
			shutdown_engine("accept failed");
		}
		if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cr, &cl) ||
				cr.uid != g_uid) {
			nb_trace("engine: refused a connection from uid %d",
					(int)cr.uid);
			close(fd);
			continue;
		}
		c = calloc(1, sizeof(*c));
		if (!c) {
			close(fd);
			continue;
		}
		c->sock = fd;
		if (start_thread(conn_main, c)) {
			close(fd);
			free(c);
		}
	}
	return 0;
}
