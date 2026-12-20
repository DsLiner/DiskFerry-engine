/*
 * USB Mass Storage Bulk-Only Transport (BOT) + SCSI block commands.
 * Follows "USB Mass Storage Class - Bulk-Only Transport" rev 1.0 and SBC-3.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "usb_bot.h"
#include "trace.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/usbdevice_fs.h>

static volatile int g_abort;
static int g_verbose;	/* raw transfers still to be traced */

void bot_set_abort(int on)
{
	g_abort = on;
}

void bot_set_verbose(int n)
{
	g_verbose = n;
}

int bot_verbose_left(void)
{
	return g_verbose;
}

int bot_aborted(void)
{
	return g_abort;
}

static const char *err_name(int r)
{
	return strerror(r < 0 ? -r : r);
}

#define CBW_SIG 0x43425355u	/* "USBC" */
#define CSW_SIG 0x53425355u	/* "USBS" */

/*
 * Timeouts follow Linux (SCSI scan 20 s, sd 30 s): many SATA bridges only
 * answer INQUIRY / READ CAPACITY after the disk behind them has spun up.
 */
#define T_CBW_MS	20000
#define T_INQ_MS	20000
#define T_SENSE_MS	10000
#define T_TUR_MS	20000
#define T_CAP_MS	30000
#define T_START_MS	60000
#define T_DATA_MS	30000
#define T_SYNC_MS	90000

static void put_le32(uint8_t *p, uint32_t v)
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static uint32_t get_le32(const uint8_t *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_be16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = v; }

static void put_be32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static void put_be64(uint8_t *p, uint64_t v)
{
	put_be32(p, v >> 32);
	put_be32(p + 4, (uint32_t)v);
}

static uint32_t get_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}

static uint64_t get_be64(const uint8_t *p)
{
	return ((uint64_t)get_be32(p) << 32) | get_be32(p + 4);
}

static void sleep_ms(unsigned ms)
{
	struct timespec ts;

	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (long)(ms % 1000) * 1000000L;
	while (nanosleep(&ts, &ts) && errno == EINTR)
		;
}

static uint64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void bot_init(bot_dev *d, const usb_ops *ops, void *ctx,
		unsigned ep_in, unsigned ep_out, unsigned iface)
{
	memset(d, 0, sizeof(*d));
	d->ops = ops;
	d->ctx = ctx;
	d->ep_in = ep_in;
	d->ep_out = ep_out;
	d->iface = iface;
	d->tag = 0x4e544653;	/* arbitrary start */
	d->max_bulk = 64 * 1024;
}

int bot_get_max_lun(bot_dev *d)
{
	uint8_t b = 0;
	int r;

	if (d->uas)	/* UAS has no GET MAX LUN; disks have one unit */
		return 0;
	/* GET MAX LUN: class request, device-to-host, interface recipient */
	r = d->ops->control(d->ctx, 0xA1, 0xFE, 0, d->iface, &b, 1, 2000);
	if (r == -ENODEV) {
		d->gone = 1;
		nb_trace("GET MAX LUN: device gone");
		return r;
	}
	/* Devices with a single LUN may stall this request. */
	if (r == 1 && b <= 15) {
		nb_trace("GET MAX LUN: %u (%u logical unit%s)", b, b + 1u,
				b ? "s" : "");
		return b;
	}
	nb_trace("GET MAX LUN: not answered (%s), assuming 1 logical unit",
			r < 0 ? err_name(r) : "bad length");
	return 0;
}

int bot_reset_recovery(bot_dev *d)
{
	int r;

	if (d->uas)
		return uas_recover(d);
	d->resets++;
	/* Bulk-Only Mass Storage Reset: class request, host-to-device */
	r = d->ops->control(d->ctx, 0x21, 0xFF, 0, d->iface, NULL, 0, 5000);
	if (r == -ENODEV) {
		d->gone = 1;
		nb_trace("reset recovery #%u: device gone", d->resets);
		return r;
	}
	/* Linux usb-storage gives the device time to recover before the
	 * clear halts; clearing right away can leave the pipes unusable */
	if (d->reset_delay_ms)
		sleep_ms(d->reset_delay_ms);
	d->ops->clear_halt(d->ctx, d->ep_in);
	d->ops->clear_halt(d->ctx, d->ep_out);
	nb_trace("reset recovery #%u: %s", d->resets, r < 0 ? err_name(r) : "ok");
	return r < 0 ? r : 0;
}

static int csw_ok(const uint8_t *csw, uint32_t tag)
{
	return get_le32(csw) == CSW_SIG && get_le32(csw + 4) == tag;
}

/*
 * Like Linux usb-storage: some bridges send a non-standard CSW signature.
 * Learn the first one that comes with our tag and a sane status, then
 * insist on it.
 */
static int csw_accept(bot_dev *d, const uint8_t *csw, uint32_t tag)
{
	uint32_t sig = get_le32(csw);

	if (get_le32(csw + 4) != tag || csw[12] > 2)
		return 0;
	if (sig == CSW_SIG)
		return 1;
	if (!d->csw_sig) {
		d->csw_sig = sig;
		nb_trace("device uses CSW signature %08x instead of USBS", sig);
		return 1;
	}
	return sig == d->csw_sig;
}

int bot_command(bot_dev *d, uint8_t lun, const uint8_t *cdb, uint8_t cdb_len,
		int dir, void *buf, uint32_t len, uint32_t *actual,
		unsigned timeout_ms)
{
	uint8_t cbw[31];
	uint8_t csw[13];
	uint32_t tag, done = 0, residue;
	int r, have_csw = 0;

	if (d->uas)
		return uas_command(d, lun, cdb, cdb_len, dir, buf, len, actual,
				timeout_ms);
	if (actual)
		*actual = 0;
	if (d->gone)
		return -ENODEV;
	if (g_abort)
		return -ECANCELED;
	if (cdb_len < 1 || cdb_len > 16)
		return -EINVAL;
	if (dir == BOT_DIR_NONE)
		len = 0;

	tag = ++d->tag;
	memset(cbw, 0, sizeof(cbw));
	put_le32(cbw, CBW_SIG);
	put_le32(cbw + 4, tag);
	put_le32(cbw + 8, len);
	cbw[12] = (dir == BOT_DIR_IN) ? 0x80 : 0x00;
	cbw[13] = lun & 0x0F;
	cbw[14] = cdb_len;
	memcpy(cbw + 15, cdb, cdb_len);

	r = d->ops->bulk(d->ctx, d->ep_out, cbw, sizeof(cbw), T_CBW_MS);
	if (r != (int)sizeof(cbw)) {
		if (r == -ENODEV) {
			d->gone = 1;
			nb_trace("cmd 0x%02x: device gone", cdb[0]);
			return r;
		}
		nb_trace("cmd 0x%02x: sending CBW to ep 0x%02x failed: %s",
				cdb[0], d->ep_out, r < 0 ? err_name(r) : "short");
		bot_reset_recovery(d);
		return r < 0 ? r : -EIO;
	}

	/* Data phase. A stall ends it early; the CSW then tells what happened. */
	if (len) {
		unsigned ep = (dir == BOT_DIR_IN) ? d->ep_in : d->ep_out;

		while (done < len) {
			unsigned chunk = len - done;

			if (chunk > d->max_bulk)
				chunk = d->max_bulk;
			r = d->ops->bulk(d->ctx, ep, (uint8_t *)buf + done,
					chunk, timeout_ms);
			if (r < 0) {
				if (r == -ENODEV) {
					d->gone = 1;
					nb_trace("cmd 0x%02x: device gone", cdb[0]);
					return r;
				}
				if (r == -EPIPE) {
					d->ops->clear_halt(d->ctx, ep);
					break;
				}
				nb_trace("cmd 0x%02x: data %s %u/%u B on ep 0x%02x: %s",
						cdb[0], dir == BOT_DIR_IN ? "in" : "out",
						done, len, ep, err_name(r));
				bot_reset_recovery(d);
				return r;
			}
			done += r;
			if ((unsigned)r < chunk)
				break;	/* short packet: device has no more */
		}
		/*
		 * Some devices skip the data phase and send the CSW right away.
		 * A 13 byte short read carrying our tag is that CSW.
		 */
		if (dir == BOT_DIR_IN && done == 13 && len > 13 &&
				csw_ok((uint8_t *)buf, tag)) {
			memcpy(csw, buf, 13);
			done = 0;
			have_csw = 1;
		}
	}

	if (!have_csw) {
		r = d->ops->bulk(d->ctx, d->ep_in, csw, sizeof(csw),
				timeout_ms);
		if (r == -EPIPE) {
			d->ops->clear_halt(d->ctx, d->ep_in);
			r = d->ops->bulk(d->ctx, d->ep_in, csw, sizeof(csw),
					timeout_ms);
		}
		if (r == -ENODEV) {
			d->gone = 1;
			nb_trace("cmd 0x%02x: device gone", cdb[0]);
			return r;
		}
		if (r != (int)sizeof(csw) || !csw_accept(d, csw, tag)) {
			if (r < 0)
				nb_trace("cmd 0x%02x: status (CSW) on ep 0x%02x: %s",
						cdb[0], d->ep_in, err_name(r));
			else
				nb_trace("cmd 0x%02x: bad status block (%d B, sig "
						"%08x, tag %08x want %08x, status %u)",
						cdb[0], r, r >= 4 ? get_le32(csw) : 0,
						r >= 8 ? get_le32(csw + 4) : 0, tag,
						r >= 13 ? csw[12] : 0);
			bot_reset_recovery(d);
			return r < 0 ? r : -EIO;
		}
	}

	residue = get_le32(csw + 8);
	if (actual) {
		*actual = done;
		if (residue <= len && len - residue < done)
			*actual = len - residue;
	}
	switch (csw[12]) {
	case 0:
		return 0;
	case 1:
		return 1;
	default:	/* 2 = phase error, others are invalid */
		nb_trace("cmd 0x%02x: phase error (status %u)", cdb[0], csw[12]);
		bot_reset_recovery(d);
		return -EIO;
	}
}

int scsi_request_sense(bot_dev *d, uint8_t lun)
{
	uint8_t cdb[6] = { 0x03, 0, 0, 0, 18, 0 };
	uint8_t s[18];
	uint32_t act = 0;
	int r;

	/* UAS delivers the sense data with the status */
	if (d->uas && d->sense_cached) {
		d->sense_cached = 0;
		return 0;
	}
	memset(s, 0, sizeof(s));
	d->sense_key = 0xFF;
	d->asc = d->ascq = 0;
	r = bot_command(d, lun, cdb, sizeof(cdb), BOT_DIR_IN, s, sizeof(s),
			&act, T_SENSE_MS);
	if (r)
		return r < 0 ? r : -EIO;
	if ((s[0] & 0x7F) == 0x72 || (s[0] & 0x7F) == 0x73) {
		/* descriptor format */
		d->sense_key = s[1] & 0x0F;
		d->asc = s[2];
		d->ascq = s[3];
	} else if (act >= 14) {
		/* fixed format */
		d->sense_key = s[2] & 0x0F;
		d->asc = s[12];
		d->ascq = s[13];
	} else if (act >= 3) {
		d->sense_key = s[2] & 0x0F;
	}
	return 0;
}

static void trim_copy(char *dst, const uint8_t *src, int n)
{
	int i;

	for (i = 0; i < n; i++)
		dst[i] = (src[i] >= 0x20 && src[i] < 0x7F) ? (char)src[i] : ' ';
	dst[n] = 0;
	while (n > 0 && dst[n - 1] == ' ')
		dst[--n] = 0;
}

int scsi_inquiry(bot_dev *d, uint8_t lun, scsi_inquiry_data *out)
{
	uint8_t cdb[6] = { 0x12, 0, 0, 0, 36, 0 };
	uint8_t b[36];
	uint32_t act;
	uint64_t t0 = now_ms();
	int r, i, last = -EIO;

	for (i = 0; i < 4; i++) {
		memset(b, 0, sizeof(b));
		act = 0;
		r = bot_command(d, lun, cdb, sizeof(cdb), BOT_DIR_IN, b,
				sizeof(b), &act, T_INQ_MS);
		if (r == -ENODEV || r == -ECANCELED)
			return r;
		if (r == 1) {
			scsi_request_sense(d, lun);
			nb_trace("LUN %u INQUIRY: check condition, sense %X/%02X/%02X",
					lun, d->sense_key, d->asc, d->ascq);
			last = -EIO;
		} else if (r == 0 && act >= 5) {
			out->pdt = b[0] & 0x1F;
			out->removable = (b[1] & 0x80) != 0;
			trim_copy(out->vendor, b + 8, 8);
			trim_copy(out->product, b + 16, 16);
			trim_copy(out->revision, b + 32, 4);
			return 0;
		} else if (r == 0) {
			nb_trace("LUN %u INQUIRY: only %u bytes", lun, act);
			last = -EIO;
		} else {
			nb_trace("LUN %u INQUIRY attempt %d: %s", lun, i + 1,
					err_name(r));
			last = r;
		}
		if (now_ms() - t0 > 60000)
			break;
		sleep_ms(300);
	}
	return last;
}

int scsi_wait_ready(bot_dev *d, uint8_t lun, unsigned max_ms)
{
	uint8_t tur[6] = { 0x00, 0, 0, 0, 0, 0 };
	uint8_t start[6] = { 0x1B, 0, 0, 0, 0x01, 0 };
	uint64_t t0 = now_ms();
	int r, started = 0, illegal = 0, last = -1, tries = 0;

	for (;;) {
		/* checked first: a bridge that reports UNIT ATTENTION forever
		 * must not keep us here */
		if (g_abort)
			return -ECANCELED;
		if (now_ms() - t0 > max_ms) {
			nb_trace("LUN %u: not ready after %u s (%d tries)", lun,
					max_ms / 1000, tries);
			return -ETIMEDOUT;
		}
		tries++;
		r = bot_command(d, lun, tur, sizeof(tur), BOT_DIR_NONE, NULL,
				0, NULL, T_TUR_MS);
		if (r == 0) {
			if (tries > 1)
				nb_trace("LUN %u: ready after %llu ms", lun,
						(unsigned long long)(now_ms() - t0));
			return 0;
		}
		if (r == -ENODEV || r == -ECANCELED)
			return r;
		if (r == 1 && scsi_request_sense(d, lun) == 0) {
			int code = (d->sense_key << 16) | (d->asc << 8) | d->ascq;

			if (code != last) {
				nb_trace("LUN %u TEST UNIT READY: sense %X/%02X/%02X",
						lun, d->sense_key, d->asc, d->ascq);
				last = code;
			}
			if (d->sense_key == SK_UNIT_ATTENTION)
				continue;
			if (d->sense_key == SK_NOT_READY && d->asc == 0x3A)
				return -ENOMEDIUM;
			if (d->sense_key == SK_NOT_READY && d->asc == 0x04 &&
					d->ascq == 0x02 && !started) {
				/* "initializing command required": spin up */
				started = 1;
				nb_trace("LUN %u: sending START UNIT (spin up)", lun);
				bot_command(d, lun, start, sizeof(start),
						BOT_DIR_NONE, NULL, 0, NULL,
						T_START_MS);
				continue;
			}
			/* Some bridges reject TEST UNIT READY outright. */
			if (d->sense_key == SK_ILLEGAL_REQUEST && ++illegal >= 2) {
				nb_trace("LUN %u: TEST UNIT READY unsupported, "
						"going on", lun);
				return 0;
			}
		} else if (r < 0 && r != last) {
			nb_trace("LUN %u TEST UNIT READY: %s", lun, err_name(r));
			last = r;
		}
		sleep_ms(250);
	}
}

static int valid_block_size(uint32_t bs)
{
	return bs == 512 || bs == 1024 || bs == 2048 || bs == 4096;
}

int scsi_read_capacity(bot_dev *d, uint8_t lun, uint64_t *num_blocks,
		uint32_t *block_size)
{
	uint8_t cdb10[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	uint8_t cdb16[16] = { 0x9E, 0x10, 0 };
	uint8_t b[32];
	uint32_t act;
	uint64_t last;
	uint32_t bs;
	int r, i;

	put_be32(cdb16 + 10, sizeof(b));
	for (i = 0; i < 5; i++) {
		memset(b, 0, sizeof(b));
		act = 0;
		r = bot_command(d, lun, cdb10, sizeof(cdb10), BOT_DIR_IN, b, 8,
				&act, T_CAP_MS);
		if (r == -ENODEV || r == -ECANCELED)
			return r;
		if (r == 1) {
			scsi_request_sense(d, lun);
			nb_trace("LUN %u READ CAPACITY: sense %X/%02X/%02X", lun,
					d->sense_key, d->asc, d->ascq);
			sleep_ms(200);
			continue;
		}
		if (r < 0 || act < 8) {
			nb_trace("LUN %u READ CAPACITY: %s", lun,
					r < 0 ? err_name(r) : "short answer");
			sleep_ms(200);
			continue;
		}
		last = get_be32(b);
		bs = get_be32(b + 4);
		if (last == 0xFFFFFFFFu) {
			memset(b, 0, sizeof(b));
			act = 0;
			r = bot_command(d, lun, cdb16, sizeof(cdb16),
					BOT_DIR_IN, b, sizeof(b), &act, T_CAP_MS);
			if (r == 1)
				scsi_request_sense(d, lun);
			if (r || act < 12) {
				nb_trace("LUN %u READ CAPACITY(16): %s", lun,
						r < 0 ? err_name(r) : r ? "check condition" :
						"short answer");
				return (r == -ENODEV || r == -ECANCELED) ? r : -EIO;
			}
			last = get_be64(b);
			bs = get_be32(b + 8);
		}
		if (!valid_block_size(bs)) {
			nb_trace("LUN %u: unsupported block size %u", lun, bs);
			return -EOPNOTSUPP;
		}
		*num_blocks = last + 1;
		*block_size = bs;
		return 0;
	}
	return -EIO;
}

static int scsi_rw(bot_dev *d, uint8_t lun, int write, uint64_t lba,
		uint32_t nblocks, uint32_t bs, void *buf)
{
	uint8_t cdb[16];
	uint8_t cdb_len;
	uint32_t bytes = nblocks * bs, act;
	int attempt, r, err = -EIO;

	memset(cdb, 0, sizeof(cdb));
	if (lba + nblocks > 0x100000000ULL || nblocks > 0xFFFF) {
		cdb[0] = write ? 0x8A : 0x88;	/* WRITE(16) / READ(16) */
		put_be64(cdb + 2, lba);
		put_be32(cdb + 10, nblocks);
		cdb_len = 16;
	} else {
		cdb[0] = write ? 0x2A : 0x28;	/* WRITE(10) / READ(10) */
		put_be32(cdb + 2, (uint32_t)lba);
		put_be16(cdb + 7, (uint16_t)nblocks);
		cdb_len = 10;
	}

	for (attempt = 0; attempt < 6; attempt++) {
		act = 0;
		r = bot_command(d, lun, cdb, cdb_len,
				write ? BOT_DIR_OUT : BOT_DIR_IN, buf, bytes,
				&act, T_DATA_MS);
		if (r == 0) {
			if (act == bytes)
				return 0;
			err = -EIO;	/* short transfer, try again */
			continue;
		}
		if (r == -ENODEV || r == -ECANCELED)
			return r;
		if (r == 1) {
			if (scsi_request_sense(d, lun) == -ENODEV)
				return -ENODEV;
			nb_trace("%s lba %llu x%u: sense %X/%02X/%02X",
					write ? "WRITE" : "READ",
					(unsigned long long)lba, nblocks,
					d->sense_key, d->asc, d->ascq);
			switch (d->sense_key) {
			case SK_RECOVERED_ERROR:
				if (act == bytes)
					return 0;
				continue;
			case SK_UNIT_ATTENTION:
			case SK_NO_SENSE:
			case SK_ABORTED_COMMAND:
				continue;
			case SK_NOT_READY:
				if (d->asc == 0x3A)
					return -ENOMEDIUM;
				sleep_ms(500);
				continue;
			case SK_DATA_PROTECT:
				return -EROFS;
			case SK_ILLEGAL_REQUEST:
				return -EINVAL;
			case SK_MEDIUM_ERROR:
			case SK_HARDWARE_ERROR:
				if (attempt >= 2)
					return -EIO;
				continue;
			default:
				continue;
			}
		}
		/* transport error; reset recovery already done */
		err = r;
		sleep_ms(200 * (attempt + 1));
	}
	nb_trace("%s lba %llu x%u failed after retries: %s",
			write ? "WRITE" : "READ", (unsigned long long)lba,
			nblocks, err_name(err < 0 ? err : -EIO));
	return err < 0 ? err : -EIO;
}

int scsi_read(bot_dev *d, uint8_t lun, uint64_t lba, uint32_t nblocks,
		uint32_t bs, void *buf)
{
	return scsi_rw(d, lun, 0, lba, nblocks, bs, buf);
}

int scsi_write(bot_dev *d, uint8_t lun, uint64_t lba, uint32_t nblocks,
		uint32_t bs, const void *buf)
{
	return scsi_rw(d, lun, 1, lba, nblocks, bs, (void *)buf);
}

int scsi_sync_cache(bot_dev *d, uint8_t lun)
{
	uint8_t cdb[10] = { 0x35, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	int r, i;

	for (i = 0; i < 3; i++) {
		r = bot_command(d, lun, cdb, sizeof(cdb), BOT_DIR_NONE, NULL,
				0, NULL, T_SYNC_MS);
		if (r == 0 || r == -ENODEV)
			return r;
		if (r == 1) {
			scsi_request_sense(d, lun);
			/* not supported by many bridges: nothing to flush */
			if (d->sense_key == SK_ILLEGAL_REQUEST)
				return 0;
			if (d->sense_key != SK_UNIT_ATTENTION &&
					d->sense_key != SK_NOT_READY) {
				nb_trace("SYNCHRONIZE CACHE: sense %X/%02X/%02X",
						d->sense_key, d->asc, d->ascq);
				return -EIO;
			}
		}
		sleep_ms(200);
	}
	nb_trace("SYNCHRONIZE CACHE failed: %s", err_name(r < 0 ? r : -EIO));
	return -EIO;
}

/* ---- Linux usbfs backend ---- */

static void trace_xfer(const char *what, unsigned ep, unsigned len, int r,
		const uint8_t *data, uint64_t t0)
{
	char hex[3 * 16 + 1];
	unsigned i, n = 0;

	g_verbose--;
	hex[0] = 0;
	if (data && r > 0 && (ep & 0x80) && r <= 64) {
		for (i = 0; i < (unsigned)r && i < 16; i++)
			n += snprintf(hex + n, sizeof(hex) - n, " %02x", data[i]);
	}
	if (r < 0)
		nb_trace("  %s ep 0x%02x len %u -> %s (%llu ms)", what, ep, len,
				strerror(-r), (unsigned long long)(now_ms() - t0));
	else
		nb_trace("  %s ep 0x%02x len %u -> %d B (%llu ms)%s%s", what, ep,
				len, r, (unsigned long long)(now_ms() - t0),
				hex[0] ? ":" : "", hex);
}

static int usbfs_bulk(void *ctx, unsigned ep, void *buf, unsigned len,
		unsigned timeout_ms)
{
	struct usbdevfs_bulktransfer b;
	uint64_t t0 = g_verbose > 0 ? now_ms() : 0;
	int r;

	memset(&b, 0, sizeof(b));
	b.ep = ep;
	b.len = len;
	b.timeout = timeout_ms;
	b.data = buf;
	r = ioctl(*(int *)ctx, USBDEVFS_BULK, &b);
	r = r < 0 ? -errno : r;
	if (g_verbose > 0)
		trace_xfer((ep & 0x80) ? "bulk in " : "bulk out", ep, len, r,
				buf, t0);
	return r;
}

static int usbfs_control(void *ctx, uint8_t req_type, uint8_t req,
		uint16_t value, uint16_t index, void *data, uint16_t len,
		unsigned timeout_ms)
{
	struct usbdevfs_ctrltransfer c;
	uint64_t t0 = g_verbose > 0 ? now_ms() : 0;
	int r;

	memset(&c, 0, sizeof(c));
	c.bRequestType = req_type;
	c.bRequest = req;
	c.wValue = value;
	c.wIndex = index;
	c.wLength = len;
	c.timeout = timeout_ms;
	c.data = data;
	r = ioctl(*(int *)ctx, USBDEVFS_CONTROL, &c);
	r = r < 0 ? -errno : r;
	if (g_verbose > 0) {
		g_verbose--;
		if (r < 0)
			nb_trace("  control %02x/%02x idx %u -> %s (%llu ms)",
					req_type, req, index, strerror(-r),
					(unsigned long long)(now_ms() - t0));
		else
			nb_trace("  control %02x/%02x idx %u -> %d B (%llu ms)",
					req_type, req, index, r,
					(unsigned long long)(now_ms() - t0));
	}
	return r;
}

static int usbfs_clear_halt(void *ctx, unsigned ep)
{
	unsigned int e = ep;
	int r = ioctl(*(int *)ctx, USBDEVFS_CLEAR_HALT, &e);

	if (r < 0 && errno != ENODEV) {
		int e1 = errno;

		/*
		 * Fall back to a standard CLEAR_FEATURE(ENDPOINT_HALT). That
		 * resets the toggle in the device only, so reset the host
		 * side too or the two would be out of step.
		 */
		r = usbfs_control(ctx, 0x02, 0x01, 0, ep, NULL, 0, 2000);
		if (r >= 0) {
			e = ep;
			ioctl(*(int *)ctx, USBDEVFS_RESETEP, &e);
		}
		nb_trace("clear halt ep 0x%02x: ioctl %s, CLEAR_FEATURE %s", ep,
				strerror(e1), r < 0 ? err_name(r) : "ok");
		return r < 0 ? r : 0;
	}
	if (g_verbose > 0) {
		g_verbose--;
		nb_trace("  clear halt ep 0x%02x -> %s", ep,
				r < 0 ? strerror(errno) : "ok");
	}
	return r < 0 ? -errno : 0;
}

/* asynchronous transfers for UAS: SUBMITURB / REAPURBNDELAY + poll */

static int usbfs_submit(void *ctx, usb_urb *u)
{
	struct usbdevfs_urb *k = calloc(1, sizeof(*k));
	int r;

	if (!k)
		return -ENOMEM;
	k->type = USBDEVFS_URB_TYPE_BULK;
	k->endpoint = (unsigned char)u->ep;
	k->buffer = u->buf;
	k->buffer_length = (int)u->len;
	k->stream_id = u->stream;
	k->usercontext = u;
	u->done = 0;
	u->status = 0;
	u->actual = 0;
	u->backend = k;
	r = ioctl(*(int *)ctx, USBDEVFS_SUBMITURB, k);
	if (r < 0) {
		r = -errno;
		u->backend = NULL;
		free(k);
		return r;
	}
	return 0;
}

static usb_urb *usbfs_reap(void *ctx, unsigned timeout_ms, int *err)
{
	int fd = *(int *)ctx;
	uint64_t t0 = now_ms();

	for (;;) {
		struct usbdevfs_urb *k = NULL;
		struct pollfd p;
		uint64_t el;
		int r;

		r = ioctl(fd, USBDEVFS_REAPURBNDELAY, &k);
		if (r == 0 && k) {
			usb_urb *u = k->usercontext;

			u->status = k->status;
			u->actual = k->actual_length > 0 ?
				(unsigned)k->actual_length : 0;
			u->done = 1;
			u->backend = NULL;
			free(k);
			return u;
		}
		if (r < 0 && errno != EAGAIN) {
			*err = (errno == ENODEV || errno == ESHUTDOWN) ?
				-ENODEV : -errno;
			return NULL;
		}
		el = now_ms() - t0;
		if (el >= timeout_ms) {
			*err = -ETIMEDOUT;
			return NULL;
		}
		p.fd = fd;
		p.events = POLLOUT;
		p.revents = 0;
		r = poll(&p, 1, (int)(timeout_ms - el));
		if (r < 0 && errno != EINTR) {
			*err = -errno;
			return NULL;
		}
		if (r > 0 && (p.revents & (POLLHUP | POLLERR)) &&
				!(p.revents & POLLOUT)) {
			*err = -ENODEV;
			return NULL;
		}
	}
}

static int usbfs_discard(void *ctx, usb_urb *u)
{
	if (!u->backend)
		return -EINVAL;
	return ioctl(*(int *)ctx, USBDEVFS_DISCARDURB, u->backend) < 0 ?
		-errno : 0;
}

static int usbfs_streams(void *ctx, unsigned long req, const unsigned *eps,
		unsigned n_eps, unsigned n_streams)
{
	/* struct usbdevfs_streams ends in a flexible array of endpoints */
	unsigned int raw[(sizeof(struct usbdevfs_streams) + 16 + 3) / 4];
	struct usbdevfs_streams *st = (struct usbdevfs_streams *)raw;
	unsigned i;
	int r;

	if (n_eps > 16)
		return -EINVAL;
	memset(raw, 0, sizeof(raw));
	st->num_streams = n_streams;
	st->num_eps = n_eps;
	for (i = 0; i < n_eps; i++)
		st->eps[i] = (unsigned char)eps[i];
	r = ioctl(*(int *)ctx, req, st);
	return r < 0 ? -errno : r;
}

static int usbfs_alloc_streams(void *ctx, const unsigned *eps, unsigned n_eps,
		unsigned n_streams)
{
	return usbfs_streams(ctx, USBDEVFS_ALLOC_STREAMS, eps, n_eps, n_streams);
}

static int usbfs_free_streams(void *ctx, const unsigned *eps, unsigned n_eps)
{
	return usbfs_streams(ctx, USBDEVFS_FREE_STREAMS, eps, n_eps, 0);
}

const usb_ops usbfs_ops = {
	.bulk = usbfs_bulk,
	.control = usbfs_control,
	.clear_halt = usbfs_clear_halt,
	.submit = usbfs_submit,
	.reap = usbfs_reap,
	.discard = usbfs_discard,
	.alloc_streams = usbfs_alloc_streams,
	.free_streams = usbfs_free_streams,
};
