/*
 * USB Attached SCSI (UAS) transport, one command at a time.
 *
 * Many USB 3 SATA bridges are driven by Android's kernel in UAS mode and do
 * not answer Bulk-Only commands after that without a bus reset, which an
 * app cannot do. So when the kernel used UAS, we keep talking UAS.
 *
 * Information units follow T10 "USB Attached SCSI" (as in Linux
 * include/linux/usb/uas.h). SuperSpeed uses bulk streams (stream = tag);
 * high speed uses READ READY / WRITE READY on the status pipe instead.
 *
 * Data-in goes through a bounce buffer owned here: usbfs copies received
 * data into the caller's buffer only when a transfer is reaped, so a
 * transfer that is reaped late can never land in memory that has been
 * reused meanwhile.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "usb_bot.h"
#include "trace.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define IU_COMMAND	0x01
#define IU_SENSE	0x03
#define IU_RESPONSE	0x04
#define IU_TASK_MGMT	0x05
#define IU_READ_READY	0x06
#define IU_WRITE_READY	0x07

#define TMF_LOGICAL_UNIT_RESET	0x08

#define SENSE_IU_LEN	(16 + 96)
#define UAS_TAGS	8		/* tag UAS_TAGS is kept for task management */

#define B_CMD		1
#define B_STATUS	2
#define B_DATA		4

typedef struct uas_ctx {
	usb_urb cmd, status, data;
	int busy;
	uint8_t ciu[32];
	uint8_t siu[SENSE_IU_LEN];
	uint8_t *bounce;
	size_t bounce_cap;
	int wedged;		/* transfers could not be reaped: stop */
} uas_ctx;

static uint64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static uint16_t be16(const uint8_t *p)
{
	return (uint16_t)((p[0] << 8) | p[1]);
}

static void put_be16(uint8_t *p, uint16_t v)
{
	p[0] = v >> 8;
	p[1] = (uint8_t)v;
}

static const char *ename(int r)
{
	return strerror(r < 0 ? -r : r);
}

int uas_attach(bot_dev *d, unsigned ep_cmd, unsigned ep_status,
		unsigned ep_data_in, unsigned ep_data_out, int streams)
{
	uas_ctx *c;

	if (!d->ops->submit || !d->ops->reap || !d->ops->discard)
		return -EOPNOTSUPP;
	c = calloc(1, sizeof(*c));
	if (!c)
		return -ENOMEM;
	c->bounce_cap = 128 * 1024;
	c->bounce = malloc(c->bounce_cap);
	if (!c->bounce) {
		free(c);
		return -ENOMEM;
	}
	d->ep_cmd = ep_cmd;
	d->ep_status = ep_status;
	d->ep_in = ep_data_in;
	d->ep_out = ep_data_out;
	d->uas_streams = streams;
	d->uas_ntags = UAS_TAGS;
	if (streams) {
		unsigned eps[3] = { ep_status, ep_data_in, ep_data_out };
		int r = d->ops->alloc_streams ?
			d->ops->alloc_streams(d->ctx, eps, 3, UAS_TAGS) : -ENOSYS;

		if (r < 1) {
			nb_trace("UAS: could not allocate bulk streams: %s",
					r < 0 ? ename(r) : "none");
			free(c->bounce);
			free(c);
			return r < 0 ? r : -EIO;
		}
		d->uas_ntags = r < UAS_TAGS ? (unsigned)r : UAS_TAGS;
	}
	d->uas_priv = c;
	d->uas = 1;
	d->uas_tag = 0;
	d->sense_cached = 0;
	d->tmf_broken = d->uas_ntags < 2;
	nb_trace("UAS: command 0x%02x, status 0x%02x, data in 0x%02x, data out "
			"0x%02x, %s, %u tags", ep_cmd, ep_status, ep_data_in,
			ep_data_out, streams ? "streams" : "no streams",
			d->uas_ntags);
	return 0;
}

static void submit_or_fail(bot_dev *d, uas_ctx *c, usb_urb *u, int bit,
		unsigned ep, unsigned stream, void *buf, unsigned len, int *err)
{
	int r;

	if (*err)
		return;
	memset(u, 0, sizeof(*u));
	u->ep = ep;
	u->stream = stream;
	u->buf = buf;
	u->len = len;
	r = d->ops->submit(d->ctx, u);
	if (r) {
		nb_trace("UAS: submit on ep 0x%02x (stream %u): %s", ep, stream,
				ename(r));
		*err = r;
		return;
	}
	c->busy |= bit;
}

/* Cancels whatever is still in flight and reaps it, so buffers are free. */
static void kill_pending(bot_dev *d, uas_ctx *c)
{
	uint64_t t0;

	if (!c->busy)
		return;
	if (c->busy & B_CMD)
		d->ops->discard(d->ctx, &c->cmd);
	if (c->busy & B_STATUS)
		d->ops->discard(d->ctx, &c->status);
	if (c->busy & B_DATA)
		d->ops->discard(d->ctx, &c->data);
	t0 = now_ms();
	while (c->busy && now_ms() - t0 < 3000) {
		int e = 0;
		usb_urb *u = d->ops->reap(d->ctx, 500, &e);

		if (!u) {
			if (e == -ENODEV) {
				d->gone = 1;
				break;
			}
			continue;
		}
		if (u == &c->cmd)
			c->busy &= ~B_CMD;
		else if (u == &c->status)
			c->busy &= ~B_STATUS;
		else if (u == &c->data)
			c->busy &= ~B_DATA;
	}
	if (c->busy && !d->gone) {
		nb_trace("UAS: transfers did not finish after cancel; giving up "
				"on this connection");
		c->wedged = 1;
	}
}

void uas_detach(bot_dev *d)
{
	uas_ctx *c = d->uas_priv;

	if (!d->uas)
		return;
	if (c) {
		if (!d->gone)
			kill_pending(d, c);
		if (!c->busy) {
			free(c->bounce);
			free(c);
		}
		/* else leaked on purpose: a late reap would write into it */
	}
	if (d->uas_streams && d->ops->free_streams && !d->gone) {
		unsigned eps[3] = { d->ep_status, d->ep_in, d->ep_out };

		d->ops->free_streams(d->ctx, eps, 3);
	}
	d->uas_priv = NULL;
	d->uas = 0;
}

static uint16_t next_tag(bot_dev *d)
{
	unsigned n = d->uas_ntags > 1 ? d->uas_ntags - 1 : 1;

	d->uas_tag = d->uas_tag % n + 1;
	return (uint16_t)d->uas_tag;
}

static void parse_sense(bot_dev *d, const uint8_t *s, unsigned n)
{
	d->sense_key = 0xFF;
	d->asc = d->ascq = 0;
	if (n >= 4 && ((s[0] & 0x7F) == 0x72 || (s[0] & 0x7F) == 0x73)) {
		d->sense_key = s[1] & 0x0F;
		d->asc = s[2];
		d->ascq = s[3];
	} else if (n >= 14) {
		d->sense_key = s[2] & 0x0F;
		d->asc = s[12];
		d->ascq = s[13];
	} else if (n >= 3) {
		d->sense_key = s[2] & 0x0F;
	}
}

int uas_command(bot_dev *d, uint8_t lun, const uint8_t *cdb, uint8_t cdb_len,
		int dir, void *buf, uint32_t len, uint32_t *actual,
		unsigned timeout_ms)
{
	uas_ctx *c = d->uas_priv;
	uint64_t deadline, grace = 0;
	unsigned data_actual = 0, sense_len = 0;
	int err = 0, data_err = 0, got_status = 0, status = 0;
	int verbose = bot_verbose_left() > 0;
	uint64_t t0 = now_ms();
	uint16_t tag;

	if (actual)
		*actual = 0;
	if (d->gone)
		return -ENODEV;
	if (bot_aborted())
		return -ECANCELED;
	if (!c || c->wedged)
		return -EIO;
	if (cdb_len < 1 || cdb_len > 16)
		return -EINVAL;
	if (d->timeout_cap_ms && timeout_ms > d->timeout_cap_ms)
		timeout_ms = d->timeout_cap_ms;
	if (dir == BOT_DIR_NONE)
		len = 0;
	if (dir == BOT_DIR_IN && len > c->bounce_cap) {
		uint8_t *nb = realloc(c->bounce, len);

		if (!nb)
			return -ENOMEM;
		c->bounce = nb;
		c->bounce_cap = len;
	}
	d->sense_cached = 0;

	tag = next_tag(d);
	memset(c->ciu, 0, sizeof(c->ciu));
	c->ciu[0] = IU_COMMAND;
	put_be16(c->ciu + 2, tag);
	c->ciu[4] = 0;			/* simple task attribute */
	c->ciu[9] = lun;		/* single level LUN */
	memcpy(c->ciu + 16, cdb, cdb_len);

	/* With streams the status and data transfers are queued first, so
	 * they are waiting when the device answers. */
	submit_or_fail(d, c, &c->status, B_STATUS, d->ep_status,
			d->uas_streams ? tag : 0, c->siu, sizeof(c->siu), &err);
	if (len && d->uas_streams)
		submit_or_fail(d, c, &c->data, B_DATA,
				dir == BOT_DIR_IN ? d->ep_in : d->ep_out, tag,
				dir == BOT_DIR_IN ? (void *)c->bounce : buf,
				len, &err);
	submit_or_fail(d, c, &c->cmd, B_CMD, d->ep_cmd, 0, c->ciu,
			sizeof(c->ciu), &err);

	deadline = t0 + timeout_ms;
	for (;;) {
		uint64_t now, until;
		usb_urb *u;
		int e = 0;

		if (err || (got_status && !c->busy))
			break;
		if (!c->busy) {		/* nothing in flight, no status: lost */
			err = -EIO;
			break;
		}
		now = now_ms();
		if (grace && now >= grace) {
			/* status is in, but the data transfer does not end by
			 * itself (nothing, or a multiple of the packet size,
			 * came): cancel it and keep what arrived */
			grace = 0;
			if (c->busy & B_DATA)
				d->ops->discard(d->ctx, &c->data);
			continue;
		}
		if (now >= deadline) {
			err = -ETIMEDOUT;
			break;
		}
		until = (grace && grace < deadline) ? grace : deadline;
		u = d->ops->reap(d->ctx, (unsigned)(until - now), &e);
		if (!u) {
			if (e != -ETIMEDOUT)
				err = e;
			continue;
		}
		if (u == &c->cmd) {
			c->busy &= ~B_CMD;
			if (u->status) {
				nb_trace("UAS cmd 0x%02x: command IU: %s", cdb[0],
						ename(u->status));
				err = u->status;
			}
		} else if (u == &c->data) {
			c->busy &= ~B_DATA;
			data_actual = u->actual;
			if (u->status && u->status != -ENOENT &&
					u->status != -ECONNRESET)
				data_err = u->status;
		} else if (u == &c->status) {
			c->busy &= ~B_STATUS;
			if (u->status) {
				nb_trace("UAS cmd 0x%02x: status pipe: %s", cdb[0],
						ename(u->status));
				err = u->status;
				continue;
			}
			if (u->actual < 4) {
				err = -EIO;
				continue;
			}
			if (be16(c->siu + 2) != tag) {
				/* left over from an earlier command */
				nb_trace("UAS: IU 0x%02x for tag %u while waiting "
						"for %u, ignored", c->siu[0],
						be16(c->siu + 2), tag);
				submit_or_fail(d, c, &c->status, B_STATUS,
						d->ep_status,
						d->uas_streams ? tag : 0, c->siu,
						sizeof(c->siu), &err);
				continue;
			}
			switch (c->siu[0]) {
			case IU_READ_READY:
			case IU_WRITE_READY:
				if (d->uas_streams || !len || (c->busy & B_DATA) ||
						(c->siu[0] == IU_READ_READY) !=
						(dir == BOT_DIR_IN)) {
					nb_trace("UAS cmd 0x%02x: unexpected IU "
							"0x%02x", cdb[0], c->siu[0]);
					err = -EIO;
					break;
				}
				submit_or_fail(d, c, &c->data, B_DATA,
						dir == BOT_DIR_IN ? d->ep_in :
						d->ep_out, 0,
						dir == BOT_DIR_IN ?
						(void *)c->bounce : buf, len, &err);
				submit_or_fail(d, c, &c->status, B_STATUS,
						d->ep_status, 0, c->siu,
						sizeof(c->siu), &err);
				break;
			case IU_SENSE:
				if (u->actual < 16) {
					err = -EIO;
					break;
				}
				got_status = 1;
				status = c->siu[6];
				sense_len = be16(c->siu + 14);
				if (sense_len > u->actual - 16)
					sense_len = u->actual - 16;
				if (c->busy & B_DATA)
					grace = now_ms() + 300;
				break;
			case IU_RESPONSE:
				nb_trace("UAS cmd 0x%02x: response IU, code 0x%02x",
						cdb[0], c->siu[7]);
				err = -EIO;
				break;
			default:
				nb_trace("UAS cmd 0x%02x: unknown IU 0x%02x", cdb[0],
						c->siu[0]);
				err = -EIO;
				break;
			}
		}
	}
	if (!err && !got_status)
		err = -EIO;

	if (verbose) {
		bot_set_verbose(bot_verbose_left() - 1);
		nb_trace("  UAS cmd 0x%02x tag %u len %u -> %s, status 0x%02x, "
				"%u B (%llu ms)", cdb[0], tag, len,
				err ? ename(err) : "ok", status, data_actual,
				(unsigned long long)(now_ms() - t0));
	}

	if (err || c->busy) {
		kill_pending(d, c);
		if (err == -ENODEV || err == -ESHUTDOWN || d->gone) {
			d->gone = 1;
			nb_trace("UAS cmd 0x%02x: device gone", cdb[0]);
			return -ENODEV;
		}
		nb_trace("UAS cmd 0x%02x failed: %s", cdb[0],
				ename(err ? err : -EIO));
		if (err == -ETIMEDOUT)
			uas_recover(d);
		return err ? err : -EIO;
	}

	if (dir == BOT_DIR_IN && data_actual)
		memcpy(buf, c->bounce, data_actual);
	if (actual)
		*actual = data_actual;
	if (data_err && status == 0)
		nb_trace("UAS cmd 0x%02x: data pipe %s", cdb[0], ename(data_err));

	switch (status) {
	case 0x00:			/* GOOD */
		return data_err == -EPIPE ? -EIO : 0;
	case 0x02:			/* CHECK CONDITION */
		if (sense_len >= 3) {
			parse_sense(d, c->siu + 16, sense_len);
			d->sense_cached = 1;
		}
		return 1;
	case 0x08:			/* BUSY */
	case 0x28:			/* TASK SET FULL */
		d->sense_key = SK_NOT_READY;
		d->asc = 0x04;
		d->ascq = 0x00;
		d->sense_cached = 1;
		return 1;
	default:
		nb_trace("UAS cmd 0x%02x: SCSI status 0x%02x", cdb[0], status);
		return -EIO;
	}
}

/*
 * After a command timed out: LOGICAL UNIT RESET by task management. Many
 * bridges handle it; if one does not, it is not tried again.
 */
int uas_recover(bot_dev *d)
{
	uas_ctx *c = d->uas_priv;
	uint8_t tmf[16];
	uint16_t tag;
	uint64_t t0;
	int err = 0, ok = 0;

	d->resets++;
	if (!c || c->wedged || d->gone)
		return -EIO;
	if (d->tmf_broken) {
		nb_trace("UAS reset #%u: skipped (not supported)", d->resets);
		return -EIO;
	}
	tag = (uint16_t)d->uas_ntags;
	memset(tmf, 0, sizeof(tmf));
	tmf[0] = IU_TASK_MGMT;
	put_be16(tmf + 2, tag);
	tmf[4] = TMF_LOGICAL_UNIT_RESET;
	memcpy(c->ciu, tmf, sizeof(tmf));
	submit_or_fail(d, c, &c->status, B_STATUS, d->ep_status,
			d->uas_streams ? tag : 0, c->siu, sizeof(c->siu), &err);
	submit_or_fail(d, c, &c->cmd, B_CMD, d->ep_cmd, 0, c->ciu,
			sizeof(tmf), &err);
	t0 = now_ms();
	while (!err && (c->busy & B_STATUS) &&
			now_ms() - t0 < (d->timeout_cap_ms ? d->timeout_cap_ms : 5000)) {
		int e = 0;
		usb_urb *u = d->ops->reap(d->ctx, 500, &e);

		if (!u) {
			if (e != -ETIMEDOUT)
				err = e;
			continue;
		}
		if (u == &c->cmd) {
			c->busy &= ~B_CMD;
		} else if (u == &c->status) {
			c->busy &= ~B_STATUS;
			if (!u->status && u->actual >= 8 &&
					c->siu[0] == IU_RESPONSE &&
					be16(c->siu + 2) == tag)
				ok = c->siu[7] == 0x00 || c->siu[7] == 0x08;
			nb_trace("UAS reset #%u: response 0x%02x code 0x%02x",
					d->resets, c->siu[0], c->siu[7]);
		} else if (u == &c->data) {
			c->busy &= ~B_DATA;
		}
	}
	kill_pending(d, c);
	if (!ok) {
		d->tmf_broken = 1;
		nb_trace("UAS reset #%u: no usable answer%s%s", d->resets,
				err ? ": " : "", err ? ename(err) : "");
		return -EIO;
	}
	return 0;
}
