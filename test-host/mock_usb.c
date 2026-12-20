/*
 * Emulated Bulk-Only Transport mass storage device for the host tests.
 * Implements the device side of the BOT state machine (CBW, data, CSW,
 * stalls, reset recovery) and the SCSI commands a disk bridge supports.
 */
#define _GNU_SOURCE
#include "mock_usb.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

enum { S_CBW, S_DIN, S_DOUT, S_CSW, S_DEAD };

typedef struct mock {
	int fd;
	uint32_t bs;
	uint64_t nblocks;
	int faults;
	int state;
	uint32_t tag, dlen;
	int dir_in;
	uint8_t *buf;
	size_t cap;
	uint32_t data_len, pos;
	uint8_t status;
	uint32_t residue;
	uint8_t sk, asc, ascq;
	int halt_in, halt_out;
	uint64_t wlba;
	int pending_ua, not_ready_left;
	uint64_t cmds, rw16, resets, injected;
	uint32_t rng;
	int unplugged;

	/* UAS emulation */
	int uas, uas_streams;
	usb_urb *pend[16];
	int npend;
	usb_urb *doneq[32];
	int ndone;
	int cmd_active, cmd_phase, cmd_dropped;
	uint16_t cmd_tag;
	uint8_t cmd_cdb[16];
	int tmf_pending;
	uint16_t tmf_tag;
} mock;

static uint32_t le32(const uint8_t *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wle32(uint8_t *p, uint32_t v)
{
	p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static uint32_t be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}

static uint64_t be64(const uint8_t *p)
{
	return ((uint64_t)be32(p) << 32) | be32(p + 4);
}

static void wbe32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static void wbe64(uint8_t *p, uint64_t v)
{
	wbe32(p, v >> 32);
	wbe32(p + 4, (uint32_t)v);
}

static uint32_t rnd(mock *m)
{
	m->rng = m->rng * 1103515245u + 12345u;
	return (m->rng >> 16) & 0x7fff;
}

static int ensure(mock *m, size_t n)
{
	if (m->cap >= n)
		return 0;
	m->buf = realloc(m->buf, n);
	if (!m->buf)
		return -1;
	m->cap = n;
	return 0;
}

static void sense(mock *m, uint8_t sk, uint8_t asc, uint8_t ascq)
{
	m->sk = sk;
	m->asc = asc;
	m->ascq = ascq;
}

/* command failed: terminate any data phase with a stall */
static void fail(mock *m, uint8_t sk, uint8_t asc, uint8_t ascq)
{
	sense(m, sk, asc, ascq);
	m->status = 1;
	m->residue = m->dlen;
	if (m->dlen) {
		if (m->dir_in)
			m->halt_in = 1;
		else
			m->halt_out = 1;
	}
	m->state = S_CSW;
}

static void phase_error(mock *m)
{
	m->status = 2;
	m->residue = m->dlen;
	if (m->dlen) {
		if (m->dir_in)
			m->halt_in = 1;
		else
			m->halt_out = 1;
	}
	m->state = S_CSW;
}

static void no_data(mock *m)
{
	if (m->dlen) {	/* host expected data, device has none */
		m->residue = m->dlen;
		if (m->dir_in)
			m->halt_in = 1;
		else
			m->halt_out = 1;
	}
	m->state = S_CSW;
}

static void respond(mock *m, uint32_t len)
{
	if (!m->dlen) {
		m->state = S_CSW;	/* host does not want it */
		return;
	}
	if (!m->dir_in) {
		phase_error(m);
		return;
	}
	m->data_len = len < m->dlen ? len : m->dlen;
	m->residue = m->dlen - m->data_len;
	m->pos = 0;
	if (!m->data_len) {
		m->halt_in = 1;
		m->state = S_CSW;
		return;
	}
	m->state = S_DIN;
}

static void do_cbw(mock *m, const uint8_t *cbw)
{
	const uint8_t *cdb = cbw + 15;
	uint8_t op = cdb[0];
	uint64_t lba = 0;
	uint32_t n = 0, alloc;

	m->tag = le32(cbw + 4);
	m->dlen = le32(cbw + 8);
	m->dir_in = (cbw[12] & 0x80) != 0;
	m->status = 0;
	m->residue = 0;
	m->pos = 0;
	m->data_len = 0;
	m->cmds++;
	ensure(m, m->dlen > 64 ? m->dlen : 64);

	if ((cbw[13] & 0x0F) != 0) {
		fail(m, 0x05, 0x25, 0x00);
		return;
	}
	if (m->pending_ua && op != 0x03 && op != 0x12) {
		m->pending_ua = 0;
		fail(m, 0x06, 0x29, 0x00);
		return;
	}
	switch (op) {
	case 0x00:	/* TEST UNIT READY */
		if (m->not_ready_left > 0) {
			m->not_ready_left--;
			fail(m, 0x02, 0x04, 0x01);
			return;
		}
		no_data(m);
		return;
	case 0x03:	/* REQUEST SENSE */
		alloc = cdb[4];
		memset(m->buf, 0, 18);
		if (m->faults & MF_DESC_SENSE) {
			m->buf[0] = 0x72;
			m->buf[1] = m->sk;
			m->buf[2] = m->asc;
			m->buf[3] = m->ascq;
			respond(m, alloc < 8 ? alloc : 8);
		} else {
			m->buf[0] = 0x70;
			m->buf[2] = m->sk;
			m->buf[7] = 10;
			m->buf[12] = m->asc;
			m->buf[13] = m->ascq;
			respond(m, alloc < 18 ? alloc : 18);
		}
		sense(m, 0, 0, 0);
		return;
	case 0x12:	/* INQUIRY */
		alloc = (cdb[3] << 8) | cdb[4];
		memset(m->buf, 0, 36);
		m->buf[0] = 0x00;
		m->buf[2] = 0x06;
		m->buf[3] = 0x02;
		m->buf[4] = 31;
		memcpy(m->buf + 8, "MockVend", 8);
		memcpy(m->buf + 16, "Mock USB Disk   ", 16);
		memcpy(m->buf + 32, "1.00", 4);
		respond(m, alloc < 36 ? alloc : 36);
		return;
	case 0x1A:	/* MODE SENSE(6) */
		alloc = cdb[4];
		memset(m->buf, 0, 4);
		m->buf[0] = 3;
		respond(m, alloc < 4 ? alloc : 4);
		return;
	case 0x1B:	/* START STOP UNIT */
	case 0x1E:	/* PREVENT ALLOW MEDIUM REMOVAL */
		no_data(m);
		return;
	case 0x25:	/* READ CAPACITY(10) */
		wbe32(m->buf, m->nblocks - 1 > 0xFFFFFFFFull ? 0xFFFFFFFFu :
				(uint32_t)(m->nblocks - 1));
		wbe32(m->buf + 4, m->bs);
		respond(m, 8);
		return;
	case 0x9E:	/* SERVICE ACTION IN(16) */
		if ((cdb[1] & 0x1F) != 0x10) {
			fail(m, 0x05, 0x20, 0x00);
			return;
		}
		alloc = be32(cdb + 10);
		memset(m->buf, 0, 32);
		wbe64(m->buf, m->nblocks - 1);
		wbe32(m->buf + 8, m->bs);
		respond(m, alloc < 32 ? alloc : 32);
		return;
	case 0x28: case 0x88: case 0x2A: case 0x8A: {
		int write = (op == 0x2A || op == 0x8A);
		uint64_t bytes;

		if (op == 0x28 || op == 0x2A) {
			lba = be32(cdb + 2);
			n = (cdb[7] << 8) | cdb[8];
		} else {
			lba = be64(cdb + 2);
			n = be32(cdb + 10);
			m->rw16++;
		}
		if (lba > m->nblocks || n > m->nblocks - lba) {
			fail(m, 0x05, 0x21, 0x00);
			return;
		}
		bytes = (uint64_t)n * m->bs;
		if (bytes != m->dlen || (n && (write == m->dir_in))) {
			phase_error(m);
			return;
		}
		if (!write) {
			if ((m->faults & MF_READ_STALL) && rnd(m) % 150 == 0) {
				m->injected++;
				fail(m, 0x0B, 0x00, 0x00);
				return;
			}
			if (pread(m->fd, m->buf, bytes, lba * m->bs) != (ssize_t)bytes) {
				fail(m, 0x03, 0x11, 0x00);
				return;
			}
			respond(m, (uint32_t)bytes);
			return;
		}
		if ((m->faults & MF_WRITE_UA) && rnd(m) % 150 == 0) {
			m->injected++;
			fail(m, 0x06, 0x29, 0x00);
			return;
		}
		if (!n) {
			no_data(m);
			return;
		}
		m->wlba = lba;
		m->data_len = (uint32_t)bytes;
		m->pos = 0;
		m->state = S_DOUT;
		return;
	}
	case 0x35:	/* SYNCHRONIZE CACHE(10) */
		if (m->faults & MF_NO_SYNC) {
			fail(m, 0x05, 0x20, 0x00);
			return;
		}
		fsync(m->fd);
		no_data(m);
		return;
	default:
		fail(m, 0x05, 0x20, 0x00);
		return;
	}
}

static int m_bulk(void *ctx, unsigned ep, void *buf, unsigned len,
		unsigned timeout_ms)
{
	mock *m = ctx;
	uint32_t n;

	(void)timeout_ms;
	if (m->unplugged)
		return -ENODEV;
	if (ep & 0x80) {
		if (m->halt_in)
			return -EPIPE;
		if (m->state == S_DIN) {
			n = m->data_len - m->pos;
			if (n > len)
				n = len;
			memcpy(buf, m->buf + m->pos, n);
			m->pos += n;
			if (m->pos == m->data_len) {
				/* fewer bytes than the host asked for, ending on a
				 * packet boundary: a stall terminates the phase */
				if (m->data_len < m->dlen && n == len &&
						m->data_len % 512 == 0)
					m->halt_in = 1;
				m->state = S_CSW;
			}
			return n;
		}
		if (m->state == S_CSW) {
			uint8_t *c = buf;

			if (len < 13)
				return -EOVERFLOW;
			if ((m->faults & MF_CSW_STALL) && rnd(m) % 120 == 0) {
				m->injected++;
				m->halt_in = 1;
				return -EPIPE;
			}
			wle32(c, (m->faults & MF_ODD_CSW_SIG) ? 0x55534253u : 0x53425355u);
			wle32(c + 4, m->tag);
			wle32(c + 8, m->residue);
			c[12] = m->status;
			m->state = S_CBW;
			return 13;
		}
		return -ETIMEDOUT;	/* nothing to send: NAK until timeout */
	}

	if (m->halt_out)
		return -EPIPE;
	if (m->state == S_CBW) {
		if (len != 31 || le32(buf) != 0x43425355u) {
			m->halt_in = m->halt_out = 1;
			m->state = S_DEAD;
			return -EPIPE;
		}
		if ((m->faults & MF_CBW_TIMEOUT) && rnd(m) % 200 == 0) {
			m->injected++;
			return -ETIMEDOUT;
		}
		do_cbw(m, buf);
		return 31;
	}
	if (m->state == S_DOUT) {
		n = m->data_len - m->pos;
		if (n > len)
			n = len;
		memcpy(m->buf + m->pos, buf, n);
		m->pos += n;
		if (m->pos == m->data_len) {
			if (pwrite(m->fd, m->buf, m->data_len,
					m->wlba * m->bs) != (ssize_t)m->data_len)
				sense(m, 0x03, 0x0C, 0x00), m->status = 1,
				m->residue = 0;
			m->state = S_CSW;
		}
		return n;
	}
	return -ETIMEDOUT;
}

static int m_control(void *ctx, uint8_t rt, uint8_t req, uint16_t value,
		uint16_t index, void *data, uint16_t len, unsigned timeout_ms)
{
	mock *m = ctx;

	(void)value; (void)timeout_ms;
	if (m->unplugged)
		return -ENODEV;
	if (rt == 0xA1 && req == 0xFE) {
		if (m->faults & MF_MAXLUN_STALL)
			return -EPIPE;
		if (len < 1)
			return -EINVAL;
		*(uint8_t *)data = 0;
		return 1;
	}
	if (rt == 0x21 && req == 0xFF) {
		m->state = S_CBW;
		m->resets++;
		return 0;
	}
	if (rt == 0x02 && req == 0x01) {
		if (index & 0x80)
			m->halt_in = 0;
		else
			m->halt_out = 0;
		return 0;
	}
	return -EPIPE;
}

static int m_clear_halt(void *ctx, unsigned ep)
{
	mock *m = ctx;

	if (m->unplugged)
		return -ENODEV;
	if (ep & 0x80)
		m->halt_in = 0;
	else
		m->halt_out = 0;
	return 0;
}

/* ------------------------------------------------------------------ */
/* UAS: command IUs on 0x01, status IUs on 0x82, data on 0x83 / 0x04   */

static void urb_done(mock *m, usb_urb *u, int status, unsigned actual)
{
	int i;

	for (i = 0; i < m->npend; i++)
		if (m->pend[i] == u) {
			memmove(m->pend + i, m->pend + i + 1,
					(m->npend - i - 1) * sizeof(*m->pend));
			m->npend--;
			break;
		}
	u->status = status;
	u->actual = actual;
	if (m->ndone < 32)
		m->doneq[m->ndone++] = u;
}

static usb_urb *find_pend(mock *m, unsigned ep, int stream)
{
	int i;

	for (i = 0; i < m->npend; i++)
		if (m->pend[i]->ep == ep &&
				(stream < 0 || m->pend[i]->stream == (unsigned)stream))
			return m->pend[i];
	return NULL;
}

/* transfer length and direction implied by the CDB (UAS has no CBW) */
static uint32_t cdb_len_dir(mock *m, const uint8_t *cdb, int *dir_in)
{
	*dir_in = 1;
	switch (cdb[0]) {
	case 0x03: return cdb[4];
	case 0x12: return (cdb[3] << 8) | cdb[4];
	case 0x1A: return cdb[4];
	case 0x25: return 8;
	case 0x9E: return be32(cdb + 10);
	case 0x28: return ((cdb[7] << 8) | cdb[8]) * m->bs;
	case 0x88: return be32(cdb + 10) * m->bs;
	case 0x2A: *dir_in = 0; return ((cdb[7] << 8) | cdb[8]) * m->bs;
	case 0x8A: *dir_in = 0; return be32(cdb + 10) * m->bs;
	default: *dir_in = 0; return 0;
	}
}

static void uas_execute(mock *m, uint32_t len, int dir_in)
{
	uint8_t cbw[31];

	memset(cbw, 0, sizeof(cbw));
	wle32(cbw, 0x43425355u);
	wle32(cbw + 4, m->cmd_tag);
	wle32(cbw + 8, len);
	cbw[12] = dir_in ? 0x80 : 0;
	cbw[14] = 16;
	memcpy(cbw + 15, m->cmd_cdb, 16);
	do_cbw(m, cbw);
	m->halt_in = m->halt_out = 0;	/* UAS reports errors in the IU */
}

static void uas_status(mock *m, usb_urb *st)
{
	uint8_t *b = st->buf;
	unsigned slen = 0;

	memset(b, 0, 16);
	b[0] = 0x03;
	b[2] = m->cmd_tag >> 8;
	b[3] = (uint8_t)m->cmd_tag;
	if (m->status) {
		uint8_t *s = b + 16;

		b[6] = 0x02;		/* CHECK CONDITION */
		if (m->faults & MF_DESC_SENSE) {
			memset(s, 0, 8);
			s[0] = 0x72;
			s[1] = m->sk;
			s[2] = m->asc;
			s[3] = m->ascq;
			slen = 8;
		} else {
			memset(s, 0, 18);
			s[0] = 0x70;
			s[2] = m->sk;
			s[7] = 10;
			s[12] = m->asc;
			s[13] = m->ascq;
			slen = 18;
		}
		sense(m, 0, 0, 0);	/* delivered with the status */
	}
	b[14] = slen >> 8;
	b[15] = (uint8_t)slen;
	urb_done(m, st, 0, 16 + slen);
	m->cmd_active = 0;
	m->state = S_CBW;
}

/* data phase of the current command into / out of a posted transfer */
static void uas_data(mock *m, usb_urb *du)
{
	uint32_t n;

	if (m->state == S_DIN) {
		n = m->data_len < du->len ? m->data_len : du->len;
		memcpy(du->buf, m->buf, n);
		urb_done(m, du, 0, n);
	} else if (m->state == S_DOUT) {
		n = m->data_len < du->len ? m->data_len : du->len;
		memcpy(m->buf, du->buf, n);
		if (pwrite(m->fd, m->buf, m->data_len, m->wlba * m->bs) !=
				(ssize_t)m->data_len)
			sense(m, 0x03, 0x0C, 0x00), m->status = 1;
		urb_done(m, du, 0, n);
	}
	/* otherwise the command failed: the data transfer stays open until
	 * the host cancels it */
}

static void uas_progress(mock *m)
{
	if (m->tmf_pending) {
		usb_urb *st = find_pend(m, 0x82, m->uas_streams ? m->tmf_tag : -1);

		if (st) {
			uint8_t *b = st->buf;

			memset(b, 0, 8);
			b[0] = 0x04;	/* RESPONSE IU */
			b[2] = m->tmf_tag >> 8;
			b[3] = (uint8_t)m->tmf_tag;
			b[7] = 0x00;	/* TMF complete */
			urb_done(m, st, 0, 8);
			m->tmf_pending = 0;
			m->cmd_active = 0;
			m->state = S_CBW;
			m->resets++;
		}
		return;
	}
	if (!m->cmd_active || m->cmd_dropped)
		return;
	{
		int dir_in;
		uint32_t len = cdb_len_dir(m, m->cmd_cdb, &dir_in);
		unsigned dep = dir_in ? 0x83 : 0x04;
		usb_urb *st, *du = NULL;

		if (m->uas_streams) {
			st = find_pend(m, 0x82, m->cmd_tag);
			if (!st)
				return;
			if (len) {
				du = find_pend(m, dep, m->cmd_tag);
				if (!du)
					return;
			}
			m->cmds--;	/* do_cbw counts it */
			uas_execute(m, len, dir_in);
			if (du)
				uas_data(m, du);
			uas_status(m, st);
			return;
		}
		if (m->cmd_phase == 0) {
			st = find_pend(m, 0x82, -1);
			if (!st)
				return;
			m->cmds--;
			uas_execute(m, len, dir_in);
			if (m->state == S_DIN || m->state == S_DOUT) {
				uint8_t *b = st->buf;

				b[0] = m->state == S_DIN ? 0x06 : 0x07;
				b[1] = 0;
				b[2] = m->cmd_tag >> 8;
				b[3] = (uint8_t)m->cmd_tag;
				urb_done(m, st, 0, 4);
				m->cmd_phase = 1;
				return;
			}
			uas_status(m, st);
			return;
		}
		du = find_pend(m, dep, -1);
		st = find_pend(m, 0x82, -1);
		if (!du || !st)
			return;
		uas_data(m, du);
		uas_status(m, st);
	}
}

static int m_submit(void *ctx, usb_urb *u)
{
	mock *m = ctx;

	if (m->unplugged)
		return -ENODEV;
	if (!m->uas || m->npend >= 16)
		return -EINVAL;
	u->done = 0;
	u->status = 0;
	u->actual = 0;
	m->pend[m->npend++] = u;
	if (u->ep == 0x01) {
		const uint8_t *b = u->buf;

		if (u->len >= 32 && b[0] == 0x01) {
			m->cmd_active = 1;
			m->cmd_phase = 0;
			m->cmd_tag = (uint16_t)((b[2] << 8) | b[3]);
			memcpy(m->cmd_cdb, b + 16, 16);
			m->cmd_dropped = (m->faults & MF_UAS_DROP) &&
				rnd(m) % 150 == 0;
			if (m->cmd_dropped)
				m->injected++;
			m->cmds++;
		} else if (u->len >= 16 && b[0] == 0x05) {
			m->tmf_pending = 1;
			m->tmf_tag = (uint16_t)((b[2] << 8) | b[3]);
		}
		urb_done(m, u, 0, u->len);
	}
	return 0;
}

static usb_urb *m_reap(void *ctx, unsigned timeout_ms, int *err)
{
	mock *m = ctx;
	usb_urb *u;

	if (m->unplugged) {
		*err = -ENODEV;
		return NULL;
	}
	uas_progress(m);
	if (!m->ndone) {
		usleep((timeout_ms < 5 ? timeout_ms : 5) * 1000);
		*err = -ETIMEDOUT;
		return NULL;
	}
	u = m->doneq[0];
	memmove(m->doneq, m->doneq + 1, (m->ndone - 1) * sizeof(*m->doneq));
	m->ndone--;
	u->done = 1;
	return u;
}

static int m_discard(void *ctx, usb_urb *u)
{
	mock *m = ctx;
	int i;

	for (i = 0; i < m->npend; i++)
		if (m->pend[i] == u) {
			urb_done(m, u, -ENOENT, 0);
			return 0;
		}
	return -EINVAL;
}

static int m_alloc_streams(void *ctx, const unsigned *eps, unsigned n_eps,
		unsigned n_streams)
{
	mock *m = ctx;

	(void)eps; (void)n_eps;
	if (!m->uas || !m->uas_streams)
		return -EINVAL;
	return n_streams > 32 ? 32 : (int)n_streams;
}

static int m_free_streams(void *ctx, const unsigned *eps, unsigned n_eps)
{
	(void)ctx; (void)eps; (void)n_eps;
	return 0;
}

static const usb_ops mock_ops = {
	.bulk = m_bulk,
	.control = m_control,
	.clear_halt = m_clear_halt,
	.submit = m_submit,
	.reap = m_reap,
	.discard = m_discard,
	.alloc_streams = m_alloc_streams,
	.free_streams = m_free_streams,
};

void *mock_usb_open(const char *image, uint32_t block_size, int faults,
		const usb_ops **ops)
{
	struct stat st;
	mock *m = calloc(1, sizeof(*m));

	if (!m)
		return NULL;
	m->fd = open(image, O_RDWR);
	if (m->fd < 0 || fstat(m->fd, &st)) {
		free(m);
		return NULL;
	}
	m->bs = block_size;
	m->nblocks = st.st_size / block_size;
	m->faults = faults;
	m->rng = 12345;
	m->pending_ua = (faults & MF_UNIT_ATTENTION) != 0;
	m->not_ready_left = (faults & MF_NOT_READY) ? 3 : 0;
	m->uas = (faults & (MF_UAS | MF_UAS_HS)) != 0;
	m->uas_streams = m->uas && !(faults & MF_UAS_HS);
	m->state = S_CBW;
	*ops = &mock_ops;
	return m;
}

void mock_usb_close(void *ctx)
{
	mock *m = ctx;

	close(m->fd);
	free(m->buf);
	free(m);
}

void mock_usb_counters(void *ctx, uint64_t *cmds, uint64_t *rw16,
		uint64_t *resets, uint64_t *faults_injected)
{
	mock *m = ctx;

	*cmds = m->cmds;
	*rw16 = m->rw16;
	*resets = m->resets;
	*faults_injected = m->injected;
}

void mock_usb_unplug(void *ctx)
{
	((mock *)ctx)->unplugged = 1;
}
