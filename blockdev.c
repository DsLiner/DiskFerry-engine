/*
 * Byte-addressable block device with a write-through read cache.
 *
 * Reads smaller than a cache line go through 64 KiB aligned lines, which
 * gives read-ahead for MFT records, index blocks and bitmaps. Large aligned
 * reads and all writes go straight to the device; writes also update any
 * cached copy, so the cache never holds data the disk does not.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "blockdev.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

struct bd_line {
	uint64_t idx;		/* line number (offset / BD_LINE_SIZE) */
	uint64_t lru;
	uint32_t valid_bytes;
	int valid;
	uint8_t *data;
};

int bd_init(blkdev *bd, bot_dev *bot, uint8_t lun, uint32_t bs,
		uint64_t nblocks, int nlines)
{
	int i;

	memset(bd, 0, sizeof(*bd));
	if (!bs || (BD_LINE_SIZE % bs) || (BD_MAX_CMD % bs))
		return -EINVAL;
	bd->bot = bot;
	bd->lun = lun;
	bd->bs = bs;
	bd->nblocks = nblocks;
	bd->size = nblocks * bs;
	bd->bounce = malloc(bs);
	if (!bd->bounce)
		return -ENOMEM;
	if (nlines < 4)
		nlines = 4;
	bd->lines = calloc(nlines, sizeof(*bd->lines));
	if (!bd->lines) {
		free(bd->bounce);
		bd->bounce = NULL;
		return -ENOMEM;
	}
	for (i = 0; i < nlines; i++) {
		bd->lines[i].data = malloc(BD_LINE_SIZE);
		if (!bd->lines[i].data)
			break;
	}
	bd->nlines = i;
	if (bd->nlines < 2) {
		bd_free(bd);
		return -ENOMEM;
	}
	return 0;
}

void bd_free(blkdev *bd)
{
	int i;

	if (bd->lines) {
		for (i = 0; i < bd->nlines; i++)
			free(bd->lines[i].data);
		free(bd->lines);
	}
	free(bd->bounce);
	bd->lines = NULL;
	bd->bounce = NULL;
	bd->nlines = 0;
}

void bd_invalidate(blkdev *bd)
{
	int i;

	for (i = 0; i < bd->nlines; i++)
		bd->lines[i].valid = 0;
}

static void cache_apply(blkdev *bd, uint64_t off, uint64_t len,
		const uint8_t *src, int invalidate)
{
	int i;

	for (i = 0; i < bd->nlines; i++) {
		struct bd_line *l = &bd->lines[i];
		uint64_t ls, le, os, oe;

		if (!l->valid)
			continue;
		ls = l->idx * BD_LINE_SIZE;
		le = ls + l->valid_bytes;
		os = off > ls ? off : ls;
		oe = (off + len) < le ? (off + len) : le;
		if (os >= oe)
			continue;
		if (invalidate)
			l->valid = 0;
		else
			memcpy(l->data + (os - ls), src + (os - off), oe - os);
	}
}

int bd_read_blocks(blkdev *bd, uint64_t lba, uint64_t n, void *buf)
{
	uint32_t max = BD_MAX_CMD / bd->bs;
	uint8_t *p = buf;
	int r;

	if (lba > bd->nblocks || n > bd->nblocks - lba)
		return -EINVAL;
	while (n) {
		uint32_t c = n > max ? max : (uint32_t)n;

		r = scsi_read(bd->bot, bd->lun, lba, c, bd->bs, p);
		if (r)
			return r;
		bd->cmd_reads++;
		bd->bytes_read += (uint64_t)c * bd->bs;
		lba += c;
		n -= c;
		p += (uint64_t)c * bd->bs;
	}
	return 0;
}

int bd_write_blocks(blkdev *bd, uint64_t lba, uint64_t n, const void *buf)
{
	uint32_t max = BD_MAX_CMD / bd->bs;
	const uint8_t *p = buf;
	int r;

	if (bd->write_protect)
		return -EROFS;
	if (lba > bd->nblocks || n > bd->nblocks - lba)
		return -EINVAL;
	while (n) {
		uint32_t c = n > max ? max : (uint32_t)n;
		uint64_t bytes = (uint64_t)c * bd->bs;

		r = scsi_write(bd->bot, bd->lun, lba, c, bd->bs, p);
		if (r) {
			/* the device content of this range is now unknown */
			cache_apply(bd, lba * bd->bs, n * bd->bs, NULL, 1);
			if (r == -EROFS)
				bd->write_protect = 1;
			return r;
		}
		cache_apply(bd, lba * bd->bs, bytes, p, 0);
		bd->cmd_writes++;
		bd->bytes_written += bytes;
		lba += c;
		n -= c;
		p += bytes;
	}
	return 0;
}

static int fetch_line(blkdev *bd, uint64_t idx, struct bd_line **out)
{
	struct bd_line *l, *victim = NULL;
	uint64_t start, n;
	int i, r;

	for (i = 0; i < bd->nlines; i++) {
		l = &bd->lines[i];
		if (l->valid && l->idx == idx) {
			l->lru = ++bd->tick;
			bd->cache_hits++;
			*out = l;
			return 0;
		}
		if (!victim || (!l->valid && victim->valid) ||
				(l->valid == victim->valid && l->lru < victim->lru))
			victim = l;
	}
	bd->cache_misses++;
	start = idx * BD_LINE_SIZE;
	if (start >= bd->size)
		return -EINVAL;
	n = BD_LINE_SIZE;
	if (n > bd->size - start)
		n = bd->size - start;
	victim->valid = 0;
	r = bd_read_blocks(bd, start / bd->bs, n / bd->bs, victim->data);
	if (r)
		return r;
	if (n < BD_LINE_SIZE)
		memset(victim->data + n, 0, BD_LINE_SIZE - n);
	victim->idx = idx;
	victim->valid_bytes = (uint32_t)n;
	victim->valid = 1;
	victim->lru = ++bd->tick;
	*out = victim;
	return 0;
}

int64_t bd_pread(blkdev *bd, uint64_t off, uint64_t len, void *buf)
{
	uint8_t *dst = buf;
	uint64_t done = 0;
	int r;

	if (off >= bd->size)
		return 0;
	if (len > bd->size - off)
		len = bd->size - off;
	while (done < len) {
		uint64_t pos = off + done, rem = len - done;
		uint64_t in = pos % BD_LINE_SIZE, n;
		struct bd_line *l;

		if (in == 0 && rem >= BD_LINE_SIZE) {
			/* whole lines: read directly, keep the cache for metadata */
			uint64_t full = rem - rem % BD_LINE_SIZE;

			r = bd_read_blocks(bd, pos / bd->bs, full / bd->bs,
					dst + done);
			if (r)
				return done ? (int64_t)done : r;
			done += full;
			continue;
		}
		r = fetch_line(bd, pos / BD_LINE_SIZE, &l);
		if (r)
			return done ? (int64_t)done : r;
		n = BD_LINE_SIZE - in;
		if (n > rem)
			n = rem;
		memcpy(dst + done, l->data + in, n);
		done += n;
	}
	return (int64_t)done;
}

int64_t bd_pwrite(blkdev *bd, uint64_t off, uint64_t len, const void *buf)
{
	const uint8_t *src = buf;
	uint32_t bs = bd->bs;
	uint64_t done = 0, rem, full;
	int64_t rr;
	int r;

	if (bd->write_protect)
		return -EROFS;
	if (off > bd->size || len > bd->size - off)
		return -ENOSPC;
	if (!len)
		return 0;

	if (off % bs) {
		/* partial first block: read, merge, write back */
		uint64_t blk = off / bs, in = off % bs, n = bs - in;

		if (n > len)
			n = len;
		rr = bd_pread(bd, blk * bs, bs, bd->bounce);
		if (rr != bs)
			return rr < 0 ? rr : -EIO;
		memcpy(bd->bounce + in, src, n);
		r = bd_write_blocks(bd, blk, 1, bd->bounce);
		if (r)
			return r;
		done = n;
	}
	rem = len - done;
	full = rem - rem % bs;
	if (full) {
		r = bd_write_blocks(bd, (off + done) / bs, full / bs,
				src + done);
		if (r)
			return r;
		done += full;
	}
	rem = len - done;
	if (rem) {
		/* partial last block */
		uint64_t pos = off + done;

		rr = bd_pread(bd, pos, bs, bd->bounce);
		if (rr != bs)
			return rr < 0 ? rr : -EIO;
		memcpy(bd->bounce, src + done, rem);
		r = bd_write_blocks(bd, pos / bs, 1, bd->bounce);
		if (r)
			return r;
		done += rem;
	}
	return (int64_t)done;
}

int bd_sync(blkdev *bd)
{
	return scsi_sync_cache(bd->bot, bd->lun);
}
