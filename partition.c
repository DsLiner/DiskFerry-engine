/*
 * MBR (with extended/logical partitions) and GPT scanning.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "partition.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

static uint32_t le32(const uint8_t *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t le64(const uint8_t *p)
{
	return le32(p) | ((uint64_t)le32(p + 4) << 32);
}

void part_detect_fs(const uint8_t *s, char *fs, uint64_t *ntfs_size)
{
	fs[0] = 0;
	*ntfs_size = 0;
	if (!memcmp(s + 3, "NTFS    ", 8)) {
		uint32_t bps = s[11] | (s[12] << 8);

		strcpy(fs, "NTFS");
		if (bps >= 256 && bps <= 4096 && !(bps & (bps - 1)))
			*ntfs_size = le64(s + 0x28) * bps;
		return;
	}
	if (!memcmp(s + 3, "EXFAT   ", 8)) {
		strcpy(fs, "exFAT");
		return;
	}
	if (!memcmp(s + 3, "-FVE-FS-", 8)) {
		strcpy(fs, "BitLocker");
		return;
	}
	if (s[510] != 0x55 || s[511] != 0xAA)
		return;
	if (!memcmp(s + 82, "FAT32   ", 8)) {
		strcpy(fs, "FAT32");
		return;
	}
	if (!memcmp(s + 54, "FAT12   ", 8) || !memcmp(s + 54, "FAT16   ", 8) ||
			!memcmp(s + 54, "FAT     ", 8))
		strcpy(fs, "FAT");
}

static int probe(blkdev *bd, uint64_t off, char *fs, uint64_t *nsz)
{
	uint8_t s[512];

	if (off >= bd->size || bd_pread(bd, off, sizeof(s), s) != sizeof(s)) {
		fs[0] = 0;
		*nsz = 0;
		return 0;
	}
	part_detect_fs(s, fs, nsz);
	return fs[0] != 0;
}

static void add_part(blkdev *bd, part_info *out, int *count, int max,
		int index, uint64_t lba, uint64_t nsec, uint8_t type,
		const char *scheme, const uint8_t *gpt_name)
{
	part_info *p;
	uint64_t start = lba * bd->bs, size = nsec * bd->bs;
	char fs[12];
	uint64_t nsz;
	int i;

	if (*count >= max || !nsec)
		return;
	if (!probe(bd, start, fs, &nsz) && bd->bs != 512) {
		/* table written with 512-byte units on a 4K-sector bridge */
		char fs2[12];
		uint64_t nsz2;

		if (probe(bd, lba * 512, fs2, &nsz2)) {
			start = lba * 512;
			size = nsec * 512;
			memcpy(fs, fs2, sizeof(fs));
			nsz = nsz2;
		}
	}
	if (start >= bd->size)
		return;
	if (size > bd->size - start)
		size = bd->size - start;
	p = &out[(*count)++];
	memset(p, 0, sizeof(*p));
	p->index = index;
	p->start = start;
	p->size = size;
	p->mbr_type = type;
	strncpy(p->scheme, scheme, sizeof(p->scheme) - 1);
	memcpy(p->fs, fs, sizeof(p->fs));
	p->ntfs_size = nsz;
	if (gpt_name) {
		for (i = 0; i < 36; i++) {
			p->name[i] = gpt_name[2 * i] | (gpt_name[2 * i + 1] << 8);
			if (!p->name[i])
				break;
		}
		p->name[36] = 0;
	}
}

static int scan_gpt(blkdev *bd, part_info *out, int max)
{
	uint8_t h[512];
	uint8_t *ents = NULL;
	uint64_t unit = bd->bs, elba;
	uint32_t num, esz, i;
	int count = 0;

	if (bd_pread(bd, unit, sizeof(h), h) != sizeof(h) ||
			memcmp(h, "EFI PART", 8)) {
		if (bd->bs == 512)
			return 0;
		unit = 512;
		if (bd_pread(bd, unit, sizeof(h), h) != sizeof(h) ||
				memcmp(h, "EFI PART", 8))
			return 0;
	}
	elba = le64(h + 72);
	num = le32(h + 80);
	esz = le32(h + 84);
	if (esz < 128 || esz > 4096 || (esz & 7) || !num || num > 1024)
		return 0;
	ents = malloc((size_t)num * esz);
	if (!ents)
		return -ENOMEM;
	if (bd_pread(bd, elba * unit, (uint64_t)num * esz, ents) !=
			(int64_t)num * esz) {
		free(ents);
		return 0;
	}
	for (i = 0; i < num && count < max; i++) {
		const uint8_t *e = ents + (size_t)i * esz;
		uint64_t first = le64(e + 32), last = le64(e + 40);
		static const uint8_t zero[16];

		if (!memcmp(e, zero, 16) || last < first)
			continue;
		if (unit == bd->bs) {
			add_part(bd, out, &count, max, i + 1, first,
					last - first + 1, 0, "GPT", e + 56);
		} else {
			/* 512-byte units on a larger-sector device */
			char fs[12];
			uint64_t nsz;
			part_info *p;
			int k;

			if (first * 512 >= bd->size)
				continue;
			p = &out[count++];
			memset(p, 0, sizeof(*p));
			p->index = i + 1;
			p->start = first * 512;
			p->size = (last - first + 1) * 512;
			if (p->size > bd->size - p->start)
				p->size = bd->size - p->start;
			strcpy(p->scheme, "GPT");
			probe(bd, p->start, fs, &nsz);
			memcpy(p->fs, fs, sizeof(p->fs));
			p->ntfs_size = nsz;
			for (k = 0; k < 36; k++) {
				p->name[k] = e[56 + 2 * k] | (e[57 + 2 * k] << 8);
				if (!p->name[k])
					break;
			}
		}
	}
	free(ents);
	return count;
}

static void scan_ebr(blkdev *bd, uint64_t ext_start, part_info *out,
		int *count, int max)
{
	uint8_t s[512];
	uint64_t cur = ext_start;
	int n = 5, guard;

	for (guard = 0; guard < 128 && *count < max; guard++) {
		const uint8_t *e1 = s + 446, *e2 = s + 462;
		uint64_t next;

		if (bd_pread(bd, cur * bd->bs, sizeof(s), s) != sizeof(s))
			return;
		if (s[510] != 0x55 || s[511] != 0xAA)
			return;
		if (e1[4] && le32(e1 + 12))
			add_part(bd, out, count, max, n++, cur + le32(e1 + 8),
					le32(e1 + 12), e1[4], "MBR", NULL);
		if (!(e2[4] == 0x05 || e2[4] == 0x0F || e2[4] == 0x85) ||
				!le32(e2 + 8))
			return;
		next = ext_start + le32(e2 + 8);
		if (next <= cur)
			return;	/* loops are corrupt tables */
		cur = next;
	}
}

int part_scan(blkdev *bd, part_info *out, int max)
{
	uint8_t s[512];
	char fs[12];
	uint64_t nsz;
	int i, count = 0, gpt = 0;

	if (bd_pread(bd, 0, sizeof(s), s) != sizeof(s))
		return -EIO;

	part_detect_fs(s, fs, &nsz);
	if (fs[0] && strcmp(fs, "FAT")) {
		/* no partition table: file system starts at sector 0 */
		part_info *p = &out[0];

		memset(p, 0, sizeof(*p));
		p->index = 1;
		p->start = 0;
		p->size = bd->size;
		strcpy(p->scheme, "NONE");
		memcpy(p->fs, fs, sizeof(p->fs));
		p->ntfs_size = nsz;
		return 1;
	}
	if (s[510] != 0x55 || s[511] != 0xAA)
		return 0;

	for (i = 0; i < 4; i++)
		if (s[446 + 16 * i + 4] == 0xEE)
			gpt = 1;
	if (gpt) {
		count = scan_gpt(bd, out, max);
		if (count)
			return count;
	}
	for (i = 0; i < 4; i++) {
		const uint8_t *e = s + 446 + 16 * i;
		uint8_t type = e[4];
		uint32_t start = le32(e + 8), num = le32(e + 12);

		if (!type || !num || type == 0xEE)
			continue;
		if (type == 0x05 || type == 0x0F || type == 0x85) {
			scan_ebr(bd, start, out, &count, max);
			continue;
		}
		add_part(bd, out, &count, max, i + 1, start, num, type, "MBR",
				NULL);
	}
	return count;
}
