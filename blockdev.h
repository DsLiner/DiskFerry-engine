/*
 * Byte-addressable block device on top of SCSI over BOT, with a small
 * write-through read cache (64 KiB lines) for metadata access patterns.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef BLOCKDEV_H
#define BLOCKDEV_H

#include <stdint.h>
#include <stddef.h>
#include "usb_bot.h"

#define BD_LINE_SIZE	(64 * 1024)
#define BD_MAX_CMD	(128 * 1024)	/* bytes per SCSI READ/WRITE */

struct bd_line;

typedef struct blkdev {
	bot_dev *bot;
	uint8_t lun;
	uint32_t bs;		/* logical block size */
	uint64_t nblocks;
	uint64_t size;		/* bytes */
	int write_protect;	/* set after a DATA PROTECT error */
	struct bd_line *lines;
	int nlines;
	uint64_t tick;
	uint8_t *bounce;	/* one block, for read-modify-write */
	/* statistics */
	uint64_t cmd_reads, cmd_writes, bytes_read, bytes_written;
	uint64_t cache_hits, cache_misses;
} blkdev;

/* Returns 0 or -errno. nlines may be 0 to disable the cache. */
int bd_init(blkdev *bd, bot_dev *bot, uint8_t lun, uint32_t bs,
		uint64_t nblocks, int nlines);
void bd_free(blkdev *bd);

/* Raw block I/O (no cache involvement except write coherency). */
int bd_read_blocks(blkdev *bd, uint64_t lba, uint64_t n, void *buf);
int bd_write_blocks(blkdev *bd, uint64_t lba, uint64_t n, const void *buf);

/* Byte granular I/O. Return bytes transferred or -errno. */
int64_t bd_pread(blkdev *bd, uint64_t off, uint64_t len, void *buf);
int64_t bd_pwrite(blkdev *bd, uint64_t off, uint64_t len, const void *buf);

int bd_sync(blkdev *bd);
void bd_invalidate(blkdev *bd);

#endif
