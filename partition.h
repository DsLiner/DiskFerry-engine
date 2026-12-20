/*
 * MBR / GPT partition table scanning.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PARTITION_H
#define PARTITION_H

#include <stdint.h>
#include "blockdev.h"

#define PART_MAX 64

typedef struct part_info {
	int index;		/* 1-based number as Windows/Linux show it */
	uint64_t start;		/* byte offset on the device */
	uint64_t size;		/* bytes */
	uint8_t mbr_type;	/* 0 for GPT / whole disk */
	char scheme[8];		/* "MBR", "GPT", "NONE" */
	char fs[12];		/* "NTFS", "exFAT", "FAT32", "FAT", "" */
	uint16_t name[37];	/* GPT partition name (UTF-16, 0-terminated) */
	uint64_t ntfs_size;	/* size from the NTFS boot sector, 0 if not NTFS */
} part_info;

/* Returns number of partitions found (>= 0) or -errno. */
int part_scan(blkdev *bd, part_info *out, int max);

/* Detects the file system at a byte offset. Writes a name into fs. */
void part_detect_fs(const uint8_t *sector, char *fs, uint64_t *ntfs_size);

#endif
