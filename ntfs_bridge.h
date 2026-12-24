/*
 * Thin, UTF-16 based file API on top of libntfs-3g.
 *
 * Paths are UTF-16 code units (same as Java strings and NTFS on disk),
 * '/' separated, relative to the volume root. No "." or ".." components.
 * Not thread safe: callers serialize all calls.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef NTFS_BRIDGE_H
#define NTFS_BRIDGE_H

#include <stdint.h>
#include "blockdev.h"

typedef struct nb_volume nb_volume;
typedef struct nb_file nb_file;

#define NB_F_DIR	0x01
#define NB_F_HIDDEN	0x02
#define NB_F_SYSTEM	0x04
#define NB_F_REPARSE	0x08
#define NB_F_READONLY	0x10
#define NB_F_UNKNOWN	0x20	/* inode could not be opened */
#define NB_F_LINK	0x40	/* stands for another file or folder (symbolic link,
				 * junction): the content is there, not here */

/* why a read-write mount fell back to read-only */
#define NB_RO_REQUESTED		1
#define NB_RO_HIBERNATED	2
#define NB_RO_UNCLEAN		3
#define NB_RO_WRITE_PROTECTED	4
#define NB_RO_OTHER		5

typedef int (*nb_list_cb)(void *ud, const uint16_t *name, int name_len,
		uint32_t flags, int64_t size, int64_t mtime_ms);

void nb_global_init(void);

#define NB_MOUNT_RW			0	/* falls back to read-only if unsafe */
#define NB_MOUNT_RO			1
#define NB_MOUNT_RW_RESET_JOURNAL	2	/* ntfsfix: empty $LogFile first */

nb_volume *nb_mount(blkdev *bd, uint64_t start, uint64_t size, int mode,
		int *err);
int nb_umount(nb_volume *v);

/* 0 = read-write, otherwise one of NB_RO_* */
int nb_readonly_reason(nb_volume *v);
void nb_stats(nb_volume *v, int64_t *total, int64_t *free_bytes,
		int32_t *cluster_size, int32_t *version);
/* Volume label as UTF-16; returns length (may be 0). */
int nb_label(nb_volume *v, uint16_t *buf, int max);

int nb_list(nb_volume *v, const uint16_t *path, int plen, nb_list_cb cb,
		void *ud);
int nb_stat(nb_volume *v, const uint16_t *path, int plen, uint32_t *flags,
		int64_t *size, int64_t *mtime_ms);
/* Returns 1 and the stored name if an entry matches ignoring case, else 0. */
int nb_find_ci(nb_volume *v, const uint16_t *dir, int dlen,
		const uint16_t *name, int nlen, uint16_t *found, int *found_len);

int nb_mkdir(nb_volume *v, const uint16_t *dir, int dlen,
		const uint16_t *name, int nlen);
/* Deleting, renaming and setting flags fail with EBUSY for a file that is
 * still being written (nb_create ... nb_close). */
int nb_delete(nb_volume *v, const uint16_t *path, int plen);
int nb_rename(nb_volume *v, const uint16_t *src, int slen,
		const uint16_t *dst_dir, int dlen, const uint16_t *name,
		int nlen);

/* Sets hidden, system and read-only (NB_F_*) as given, for a copy that is to
 * look like its original; other bits are ignored. */
int nb_set_flags(nb_volume *v, const uint16_t *path, int plen, uint32_t flags);

/* expected_size < 0 when unknown. The file must not exist yet. */
nb_file *nb_create(nb_volume *v, const uint16_t *dir, int dlen,
		const uint16_t *name, int nlen, int64_t expected_size, int *err);
/* For reading. ENODATA: the content is not on the volume (a cloud file that was
 * not downloaded, a link) or stored in a way only Windows can read. */
nb_file *nb_open(nb_volume *v, const uint16_t *path, int plen, int *err);
int64_t nb_file_size(nb_file *f);
int64_t nb_read(nb_file *f, int64_t off, void *buf, int64_t len);
int nb_write(nb_file *f, const void *buf, int64_t len);
/* mtime_ms < 0 keeps the current time. Returns 0 or -errno. */
int nb_close(nb_file *f, int64_t mtime_ms);

/* recent libntfs-3g messages (warnings and errors) */
const char *nb_log_text(void);
void nb_log_clear(void);

#endif
