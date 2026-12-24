/*
 * UTF-16 file API over libntfs-3g. Mirrors what the ntfs-3g FUSE driver and
 * ntfscp do for create / write / mkdir / unlink / rename, so on-disk results
 * match those well tested code paths.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "config.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <linux/fs.h>

#include "types.h"
#include "layout.h"
#include "device.h"
#include "volume.h"
#include "inode.h"
#include "dir.h"
#include "attrib.h"
#include "unistr.h"
#include "logging.h"
#include "ntfstime.h"
#include "misc.h"

#include "ntfs_bridge.h"
#include "trace.h"

#ifdef __ANDROID__
#include <android/log.h>
#endif

/* ------------------------------------------------------------------ */
/* logging: keep the tail of warnings/errors for the UI               */

#define LOG_CAP 6144
static char g_log[LOG_CAP];
static size_t g_log_len;

static void log_append(const char *s, size_t n)
{
	if (n >= LOG_CAP / 2) {
		s += n - LOG_CAP / 2;
		n = LOG_CAP / 2;
	}
	if (g_log_len + n >= LOG_CAP) {
		size_t drop = g_log_len + n - (LOG_CAP - 1);

		memmove(g_log, g_log + drop, g_log_len - drop);
		g_log_len -= drop;
	}
	memcpy(g_log + g_log_len, s, n);
	g_log_len += n;
	g_log[g_log_len] = 0;
}

static int nb_log_handler(const char *function, const char *file, int line,
		u32 level, void *data, const char *format, va_list args)
{
	char msg[512];
	int n;

	(void)function; (void)file; (void)line; (void)data;
	n = vsnprintf(msg, sizeof(msg), format, args);
	if (n < 0)
		return 0;
	if (n >= (int)sizeof(msg))
		n = sizeof(msg) - 1;
	if (level & NTFS_LOG_LEVEL_PERROR) {
		/* ntfs_log_perror() expects ": strerror(errno)" appended */
		int e = errno;
		char tail[128];
		int t;

		if (n > 0 && msg[n - 1] == '\n')
			msg[--n] = 0;
		t = snprintf(tail, sizeof(tail), ": %s\n", strerror(e));
		if (t > 0 && n + t < (int)sizeof(msg)) {
			memcpy(msg + n, tail, t + 1);
			n += t;
		}
	}
	log_append(msg, n);
	nb_trace("ntfs-3g: %s", msg);
#ifdef __ANDROID__
	__android_log_print((level & (NTFS_LOG_LEVEL_ERROR |
			NTFS_LOG_LEVEL_PERROR | NTFS_LOG_LEVEL_CRITICAL)) ?
			ANDROID_LOG_WARN : ANDROID_LOG_INFO, "ntfs-3g",
			"%s", msg);
#else
	if (getenv("NB_VERBOSE"))
		fprintf(stderr, "[ntfs-3g] %s", msg);
#endif
	return n;
}

const char *nb_log_text(void)
{
	return g_log;
}

void nb_log_clear(void)
{
	g_log_len = 0;
	g_log[0] = 0;
}

void nb_global_init(void)
{
	static int done;

	if (done)
		return;
	done = 1;
	ntfs_log_set_handler(nb_log_handler);
	ntfs_log_clear_levels(NTFS_LOG_LEVEL_DEBUG | NTFS_LOG_LEVEL_TRACE |
			NTFS_LOG_LEVEL_ENTER | NTFS_LOG_LEVEL_LEAVE |
			NTFS_LOG_LEVEL_VERBOSE | NTFS_LOG_LEVEL_PROGRESS);
	ntfs_log_set_levels(NTFS_LOG_LEVEL_INFO | NTFS_LOG_LEVEL_QUIET |
			NTFS_LOG_LEVEL_WARNING | NTFS_LOG_LEVEL_ERROR |
			NTFS_LOG_LEVEL_PERROR | NTFS_LOG_LEVEL_CRITICAL);
}

/* ------------------------------------------------------------------ */
/* device operations: a byte window [start, start+size) of a blkdev   */

typedef struct part_dev {
	blkdev *bd;
	uint64_t start, size;
	s64 pos;
	int ro;
} part_dev;

#define PD(dev) ((part_dev *)(dev)->d_private)

static int pd_open(struct ntfs_device *dev, int flags)
{
	part_dev *p = PD(dev);

	if (NDevOpen(dev)) {
		errno = EBUSY;
		return -1;
	}
	if ((flags & O_ACCMODE) != O_RDONLY && (p->ro || p->bd->write_protect)) {
		errno = EROFS;
		return -1;
	}
	if ((flags & O_ACCMODE) == O_RDONLY)
		NDevSetReadOnly(dev);
	else
		NDevClearReadOnly(dev);
	NDevSetBlock(dev);
	p->pos = 0;
	NDevSetOpen(dev);
	return 0;
}

static int pd_sync(struct ntfs_device *dev)
{
	int r;

	if (NDevReadOnly(dev) || !NDevDirty(dev))
		return 0;
	r = bd_sync(PD(dev)->bd);
	if (r) {
		errno = -r;
		ntfs_log_perror("SYNCHRONIZE CACHE failed");
		return -1;
	}
	NDevClearDirty(dev);
	return 0;
}

static int pd_close(struct ntfs_device *dev)
{
	int r = 0;

	if (!NDevOpen(dev)) {
		errno = EBADF;
		return -1;
	}
	if (NDevDirty(dev) && pd_sync(dev))
		r = -1;
	/* closed even if the flush failed (e.g. the drive was unplugged),
	 * otherwise the device can never be freed */
	NDevClearOpen(dev);
	return r;
}

static s64 pd_pread(struct ntfs_device *dev, void *buf, s64 count, s64 off)
{
	part_dev *p = PD(dev);
	int64_t r;

	if (off < 0 || count < 0) {
		errno = EINVAL;
		return -1;
	}
	if ((uint64_t)off >= p->size)
		return 0;
	if ((uint64_t)count > p->size - off)
		count = p->size - off;
	r = bd_pread(p->bd, p->start + off, count, buf);
	if (r < 0) {
		errno = (int)-r;
		return -1;
	}
	return r;
}

static s64 pd_pwrite(struct ntfs_device *dev, const void *buf, s64 count,
		s64 off)
{
	part_dev *p = PD(dev);
	int64_t r;

	if (NDevReadOnly(dev)) {
		errno = EROFS;
		return -1;
	}
	if (off < 0 || count < 0) {
		errno = EINVAL;
		return -1;
	}
	if ((uint64_t)off > p->size || (uint64_t)count > p->size - off) {
		errno = ENOSPC;
		return -1;
	}
	NDevSetDirty(dev);
	r = bd_pwrite(p->bd, p->start + off, count, buf);
	if (r < 0) {
		errno = (int)-r;
		return -1;
	}
	return r;
}

static s64 pd_seek(struct ntfs_device *dev, s64 offset, int whence)
{
	part_dev *p = PD(dev);
	s64 n;

	switch (whence) {
	case SEEK_SET: n = offset; break;
	case SEEK_CUR: n = p->pos + offset; break;
	case SEEK_END: n = (s64)p->size + offset; break;
	default: errno = EINVAL; return -1;
	}
	if (n < 0) {
		errno = EINVAL;
		return -1;
	}
	p->pos = n;
	return n;
}

static s64 pd_read(struct ntfs_device *dev, void *buf, s64 count)
{
	s64 r = pd_pread(dev, buf, count, PD(dev)->pos);

	if (r > 0)
		PD(dev)->pos += r;
	return r;
}

static s64 pd_write(struct ntfs_device *dev, const void *buf, s64 count)
{
	s64 r = pd_pwrite(dev, buf, count, PD(dev)->pos);

	if (r > 0)
		PD(dev)->pos += r;
	return r;
}

static int pd_stat(struct ntfs_device *dev, struct stat *st)
{
	memset(st, 0, sizeof(*st));
	st->st_mode = S_IFBLK | 0600;
	st->st_size = PD(dev)->size;
	st->st_blksize = PD(dev)->bd->bs;
	return 0;
}

static int pd_ioctl(struct ntfs_device *dev, unsigned long request, void *argp)
{
	part_dev *p = PD(dev);

	switch (request) {
#ifdef BLKGETSIZE64
	case BLKGETSIZE64:
		*(u64 *)argp = p->size;
		return 0;
#endif
#ifdef BLKGETSIZE
	case BLKGETSIZE:
		*(unsigned long *)argp = (unsigned long)(p->size / 512);
		return 0;
#endif
#ifdef BLKSSZGET
	case BLKSSZGET:
		*(int *)argp = (int)p->bd->bs;
		return 0;
#endif
#ifdef BLKBSZSET
	case BLKBSZSET:
		return 0;
#endif
	default:
		errno = ENOTTY;
		return -1;
	}
}

static struct ntfs_device_operations pd_ops = {
	.open = pd_open,
	.close = pd_close,
	.seek = pd_seek,
	.read = pd_read,
	.write = pd_write,
	.pread = pd_pread,
	.pwrite = pd_pwrite,
	.sync = pd_sync,
	.stat = pd_stat,
	.ioctl = pd_ioctl,
};

/* ------------------------------------------------------------------ */

struct nb_file {
	nb_volume *v;
	ntfs_inode *ni;
	ntfs_attr *na;
	int writable;
	s64 pos;
	s64 expected;
	struct nb_file *next;
};

struct nb_volume {
	ntfs_volume *vol;
	part_dev pd;
	int ro_reason;
	struct nb_file *files;
};

#define SLASH const_cpu_to_le16('/')

static s64 ms_to_ntfs_raw(int64_t ms)
{
	return (s64)ms * 10000 + NTFS_TIME_OFFSET;
}

static int64_t ntfs_to_ms(ntfs_time t)
{
	s64 v = sle64_to_cpu(t);

	return (v - NTFS_TIME_OFFSET) / 10000;
}

static int err_or(int dflt)
{
	return errno ? errno : dflt;
}

/*
 * What ntfsfix does for a volume Windows did not close cleanly: empty the
 * $LogFile (Windows treats an all-0xFF journal as empty). The volume is then
 * flagged dirty after mounting, so Windows runs a disk check next time.
 */
static int reset_journal(blkdev *bd, uint64_t start, uint64_t size)
{
	part_dev pd;
	struct ntfs_device *dev;
	ntfs_volume *vol;
	int r = 0;

	memset(&pd, 0, sizeof(pd));
	pd.bd = bd;
	pd.start = start;
	pd.size = size;
	dev = ntfs_device_alloc("usb", 0, &pd_ops, &pd);
	if (!dev)
		return -err_or(ENOMEM);
	errno = 0;
	vol = ntfs_volume_startup(dev, 0);
	if (!vol) {
		r = -err_or(EIO);
		ntfs_device_free(dev);
		return r;
	}
	if (!NVolLogFileEmpty(vol)) {
		ntfs_log_info("Emptying the journal ($LogFile) on request.\n");
		errno = 0;
		if (ntfs_logfile_reset(vol))
			r = -err_or(EIO);
	}
	ntfs_umount(vol, TRUE);	/* also frees dev */
	return r;
}

nb_volume *nb_mount(blkdev *bd, uint64_t start, uint64_t size, int mode,
		int *err)
{
	struct ntfs_device *dev;
	nb_volume *v;
	unsigned long flags;
	int read_only = (mode == NB_MOUNT_RO);

	nb_global_init();
	*err = 0;
	if (start > bd->size || size > bd->size - start || size < 8192) {
		*err = EINVAL;
		return NULL;
	}
	v = calloc(1, sizeof(*v));
	if (!v) {
		*err = ENOMEM;
		return NULL;
	}
	v->pd.bd = bd;
	v->pd.start = start;
	v->pd.size = size;
	v->pd.ro = read_only || bd->write_protect;
	dev = ntfs_device_alloc("usb", 0, &pd_ops, &v->pd);
	if (!dev) {
		*err = err_or(ENOMEM);
		free(v);
		return NULL;
	}
	flags = NTFS_MNT_RECOVER;
	flags |= read_only ? NTFS_MNT_RDONLY : NTFS_MNT_MAY_RDONLY;
	nb_log_clear();
	if (mode == NB_MOUNT_RW_RESET_JOURNAL && !v->pd.ro) {
		int r = reset_journal(bd, start, size);

		if (r) {
			*err = -r;
			ntfs_device_free(dev);
			free(v);
			return NULL;
		}
	}
	errno = 0;
	v->vol = ntfs_device_mount(dev, flags);
	if (!v->vol) {
		*err = err_or(EIO);
		ntfs_device_free(dev);
		free(v);
		return NULL;
	}
	NVolSetCompression(v->vol);
	ntfs_set_shown_files(v->vol, FALSE, TRUE, FALSE);
	if (ntfs_volume_get_free_space(v->vol))
		ntfs_log_error("Could not read the free space bitmap\n");

	if (!NVolReadOnly(v->vol))
		v->ro_reason = 0;
	else if (read_only)
		v->ro_reason = NB_RO_REQUESTED;
	else if (bd->write_protect)
		v->ro_reason = NB_RO_WRITE_PROTECTED;
	else if (strstr(g_log, "Windows is hibernated") ||
			strstr(g_log, "Hibernated non-system"))
		v->ro_reason = NB_RO_HIBERNATED;
	else if (strstr(g_log, "unclean file system") ||
			strstr(g_log, "Windows cache") ||
			strstr(g_log, "safely closed"))
		v->ro_reason = NB_RO_UNCLEAN;
	else
		v->ro_reason = NB_RO_OTHER;

	if (mode == NB_MOUNT_RW_RESET_JOURNAL && !NVolReadOnly(v->vol) &&
			!(v->vol->flags & VOLUME_IS_DIRTY)) {
		/* let Windows check the volume, as ntfsfix does */
		if (ntfs_volume_write_flags(v->vol,
				v->vol->flags | VOLUME_IS_DIRTY))
			ntfs_log_error("Could not set the volume dirty flag\n");
	}
	return v;
}

int nb_umount(nb_volume *v)
{
	int r = 0;

	if (!v)
		return -EINVAL;
	while (v->files) {
		int c = nb_close(v->files, -1);

		if (c && !r)
			r = c;
	}
	errno = 0;
	if (ntfs_umount(v->vol, FALSE) && !r)
		r = -err_or(EIO);
	free(v);
	return r;
}

int nb_readonly_reason(nb_volume *v)
{
	return v->ro_reason;
}

void nb_stats(nb_volume *v, int64_t *total, int64_t *free_bytes,
		int32_t *cluster_size, int32_t *version)
{
	ntfs_volume *vol = v->vol;
	s64 fc = vol->free_clusters;

	*total = (int64_t)vol->nr_clusters * vol->cluster_size;
	*free_bytes = (NVolFreeSpaceKnown(vol) && fc >= 0) ?
			(int64_t)fc * vol->cluster_size : -1;
	*cluster_size = vol->cluster_size;
	*version = vol->major_ver * 10 + vol->minor_ver;
}

/* UTF-8 (as produced by ntfs_ucstombs) to UTF-16 */
int nb_label(nb_volume *v, uint16_t *buf, int max)
{
	const unsigned char *s = (const unsigned char *)v->vol->vol_name;
	int n = 0;

	if (!s)
		return 0;
	while (*s && n < max) {
		uint32_t c = *s++;
		int extra = 0;

		if (c >= 0xF0) { c &= 0x07; extra = 3; }
		else if (c >= 0xE0) { c &= 0x0F; extra = 2; }
		else if (c >= 0xC0) { c &= 0x1F; extra = 1; }
		while (extra-- && (*s & 0xC0) == 0x80)
			c = (c << 6) | (*s++ & 0x3F);
		if (c >= 0x10000) {
			if (n + 2 > max)
				break;
			c -= 0x10000;
			buf[n++] = 0xD800 | (c >> 10);
			buf[n++] = 0xDC00 | (c & 0x3FF);
		} else {
			buf[n++] = (uint16_t)c;
		}
	}
	return n;
}

/* ------------------------------------------------------------------ */
/* path helpers                                                       */

static int is_dir(ntfs_inode *ni)
{
	return (ni->mrec->flags & MFT_RECORD_IS_DIRECTORY) != 0;
}

static ntfs_inode *walk(ntfs_volume *vol, const ntfschar *path, int len,
		int *err)
{
	ntfs_inode *ni, *next;
	int i = 0;

	errno = 0;
	ni = ntfs_inode_open(vol, FILE_root);
	if (!ni) {
		*err = err_or(EIO);
		return NULL;
	}
	while (i < len) {
		int s, clen;
		u64 mref;

		while (i < len && path[i] == SLASH)
			i++;
		s = i;
		while (i < len && path[i] != SLASH)
			i++;
		clen = i - s;
		if (!clen)
			break;
		if (!is_dir(ni)) {
			ntfs_inode_close(ni);
			*err = ENOTDIR;
			return NULL;
		}
		errno = 0;
		mref = ntfs_inode_lookup_by_name(ni, path + s, clen);
		if (mref == (u64)-1) {
			*err = err_or(ENOENT);
			ntfs_inode_close(ni);
			return NULL;
		}
		errno = 0;
		next = ntfs_inode_open(vol, MREF(mref));
		*err = err_or(EIO);
		ntfs_inode_close(ni);
		if (!next)
			return NULL;
		ni = next;
	}
	*err = 0;
	return ni;
}

/* Splits "a/b/c" into parent "a/b" and name "c". Returns 0 or -EINVAL. */
static int split_path(const ntfschar *path, int len, int *parent_len,
		const ntfschar **name, int *name_len)
{
	int e = len, s;

	while (e > 0 && path[e - 1] == SLASH)
		e--;
	s = e;
	while (s > 0 && path[s - 1] != SLASH)
		s--;
	if (s == e)
		return -EINVAL;
	*name = path + s;
	*name_len = e - s;
	*parent_len = s;
	return 0;
}

static int check_name(ntfs_volume *vol, const ntfschar *name, int len)
{
	if (len <= 0)
		return -EINVAL;
	if (len > NTFS_MAX_NAME_LEN)
		return -ENAMETOOLONG;
	if ((len == 1 && name[0] == const_cpu_to_le16('.')) ||
			(len == 2 && name[0] == const_cpu_to_le16('.') &&
			 name[1] == const_cpu_to_le16('.')))
		return -EINVAL;
	if (ntfs_forbidden_names(vol, name, len, TRUE))
		return -EINVAL;
	return 0;
}

/* collect directory entries first; inodes are opened after ntfs_readdir */
struct dent {
	MFT_REF mref;
	unsigned dt_type;
	int name_len;
	int name_off;
};

struct dcollect {
	struct dent *ents;
	int count, cap;
	ntfschar *names;
	size_t names_len, names_cap;
	int oom;
};

static int collect_filldir(void *dirent, const ntfschar *name,
		const int name_len, const int name_type, const s64 pos,
		const MFT_REF mref, const unsigned dt_type)
{
	struct dcollect *c = dirent;
	struct dent *d;

	(void)pos;
	if (name_type == FILE_NAME_DOS)
		return 0;
	if ((name_len == 1 && name[0] == const_cpu_to_le16('.')) ||
			(name_len == 2 && name[0] == const_cpu_to_le16('.') &&
			 name[1] == const_cpu_to_le16('.')))
		return 0;
	if (MREF(mref) < FILE_first_user)
		return 0;
	if (c->count == c->cap) {
		int nc = c->cap ? c->cap * 2 : 64;
		struct dent *ne = realloc(c->ents, nc * sizeof(*ne));

		if (!ne) {
			c->oom = 1;
			return -1;
		}
		c->ents = ne;
		c->cap = nc;
	}
	if (c->names_len + name_len > c->names_cap) {
		size_t nc = c->names_cap ? c->names_cap * 2 : 4096;
		ntfschar *nn;

		while (nc < c->names_len + name_len)
			nc *= 2;
		nn = realloc(c->names, nc * sizeof(ntfschar));
		if (!nn) {
			c->oom = 1;
			return -1;
		}
		c->names = nn;
		c->names_cap = nc;
	}
	d = &c->ents[c->count++];
	d->mref = mref;
	d->dt_type = dt_type;
	d->name_len = name_len;
	d->name_off = (int)c->names_len;
	memcpy(c->names + c->names_len, name, name_len * sizeof(ntfschar));
	c->names_len += name_len;
	return 0;
}

static int read_dir(ntfs_inode *dir_ni, struct dcollect *c)
{
	s64 pos = 0;

	memset(c, 0, sizeof(*c));
	errno = 0;
	if (ntfs_readdir(dir_ni, &pos, c, collect_filldir) || c->oom) {
		int e = c->oom ? ENOMEM : err_or(EIO);

		free(c->ents);
		free(c->names);
		memset(c, 0, sizeof(*c));
		return -e;
	}
	return 0;
}

static void free_dir(struct dcollect *c)
{
	free(c->ents);
	free(c->names);
}

/*
 * A symbolic link or a junction. Other reparse points (cloud files and
 * folders, WOF, dedup) mark the file itself.
 */
static int is_link(ntfs_inode *ni)
{
	REPARSE_POINT *rp;
	s64 size = 0;
	int r;

	if (!(ni->flags & FILE_ATTR_REPARSE_POINT))
		return 0;
	rp = ntfs_attr_readall(ni, AT_REPARSE_POINT, AT_UNNAMED, 0, &size);
	r = rp && size >= (s64)sizeof(rp->reparse_tag) &&
		(rp->reparse_tag & IO_REPARSE_TAG_IS_ALIAS);
	free(rp);
	return r;
}

static uint32_t inode_flags(ntfs_inode *ni)
{
	uint32_t f = 0;

	if (is_dir(ni))
		f |= NB_F_DIR;
	if (ni->flags & FILE_ATTR_HIDDEN)
		f |= NB_F_HIDDEN;
	if (ni->flags & FILE_ATTR_SYSTEM)
		f |= NB_F_SYSTEM;
	if (ni->flags & FILE_ATTR_REPARSE_POINT)
		f |= NB_F_REPARSE;
	if (is_link(ni))
		f |= NB_F_LINK;
	if (ni->flags & FILE_ATTR_READONLY)
		f |= NB_F_READONLY;
	return f;
}

int nb_list(nb_volume *v, const uint16_t *path, int plen, nb_list_cb cb,
		void *ud)
{
	struct dcollect c;
	ntfs_inode *dir_ni;
	int err, i, r;

	dir_ni = walk(v->vol, path, plen, &err);
	if (!dir_ni)
		return -err;
	if (!is_dir(dir_ni)) {
		ntfs_inode_close(dir_ni);
		return -ENOTDIR;
	}
	r = read_dir(dir_ni, &c);
	ntfs_inode_close(dir_ni);
	if (r)
		return r;
	for (i = 0; i < c.count; i++) {
		struct dent *d = &c.ents[i];
		ntfs_inode *ni = ntfs_inode_open(v->vol, MREF(d->mref));
		uint32_t flags;
		int64_t size = 0, mtime = 0;

		if (ni) {
			flags = inode_flags(ni);
			if (!(flags & NB_F_DIR))
				size = ni->data_size;
			mtime = ntfs_to_ms(ni->last_data_change_time);
			ntfs_inode_close(ni);
		} else {
			flags = NB_F_UNKNOWN |
				(d->dt_type == NTFS_DT_DIR ? NB_F_DIR : 0);
		}
		if (cb(ud, c.names + d->name_off, d->name_len, flags, size,
				mtime))
			break;
	}
	free_dir(&c);
	return 0;
}

int nb_stat(nb_volume *v, const uint16_t *path, int plen, uint32_t *flags,
		int64_t *size, int64_t *mtime_ms)
{
	ntfs_inode *ni;
	int err;

	ni = walk(v->vol, path, plen, &err);
	if (!ni)
		return -err;
	*flags = inode_flags(ni);
	*size = (*flags & NB_F_DIR) ? 0 : ni->data_size;
	*mtime_ms = ntfs_to_ms(ni->last_data_change_time);
	ntfs_inode_close(ni);
	return 0;
}

/* Looks for a name equal ignoring case. Returns 1 (found) / 0 / -errno. */
static int find_ci_in(ntfs_volume *vol, ntfs_inode *dir_ni,
		const ntfschar *name, int nlen, MFT_REF *mref,
		ntfschar *found, int *found_len)
{
	struct dcollect c;
	int i, r, hit = 0;

	r = read_dir(dir_ni, &c);
	if (r)
		return r;
	for (i = 0; i < c.count; i++) {
		struct dent *d = &c.ents[i];

		if (ntfs_names_are_equal(c.names + d->name_off, d->name_len,
				name, nlen, IGNORE_CASE, vol->upcase,
				vol->upcase_len)) {
			if (mref)
				*mref = d->mref;
			if (found && found_len) {
				memcpy(found, c.names + d->name_off,
					d->name_len * sizeof(ntfschar));
				*found_len = d->name_len;
			}
			hit = 1;
			break;
		}
	}
	free_dir(&c);
	return hit;
}

int nb_find_ci(nb_volume *v, const uint16_t *dir, int dlen,
		const uint16_t *name, int nlen, uint16_t *found, int *found_len)
{
	ntfs_inode *dir_ni;
	int err, r;

	dir_ni = walk(v->vol, dir, dlen, &err);
	if (!dir_ni)
		return -err;
	if (!is_dir(dir_ni)) {
		ntfs_inode_close(dir_ni);
		return -ENOTDIR;
	}
	r = find_ci_in(v->vol, dir_ni, name, nlen, NULL, found, found_len);
	ntfs_inode_close(dir_ni);
	return r;
}

static ntfs_inode *open_parent_for_create(nb_volume *v, const uint16_t *dir,
		int dlen, const uint16_t *name, int nlen, int *err)
{
	ntfs_inode *dir_ni;
	int r;

	if (NVolReadOnly(v->vol)) {
		*err = EROFS;
		return NULL;
	}
	r = check_name(v->vol, name, nlen);
	if (r) {
		*err = -r;
		return NULL;
	}
	dir_ni = walk(v->vol, dir, dlen, err);
	if (!dir_ni)
		return NULL;
	/* Windows would never show what is put into a link itself. */
	if (!is_dir(dir_ni) || is_link(dir_ni)) {
		ntfs_inode_close(dir_ni);
		*err = ENOTDIR;
		return NULL;
	}
	if (dir_ni->mft_no == FILE_Extend) {
		ntfs_inode_close(dir_ni);
		*err = EPERM;
		return NULL;
	}
	r = find_ci_in(v->vol, dir_ni, name, nlen, NULL, NULL, NULL);
	if (r) {
		ntfs_inode_close(dir_ni);
		*err = r > 0 ? EEXIST : -r;
		return NULL;
	}
	*err = 0;
	return dir_ni;
}

int nb_mkdir(nb_volume *v, const uint16_t *dir, int dlen,
		const uint16_t *name, int nlen)
{
	ntfs_inode *dir_ni, *ni;
	int err = 0;

	dir_ni = open_parent_for_create(v, dir, dlen, name, nlen, &err);
	if (!dir_ni)
		return -err;
	errno = 0;
	ni = ntfs_create(dir_ni, const_cpu_to_le32(0), (const ntfschar *)name,
			(u8)nlen, S_IFDIR);
	if (!ni) {
		err = err_or(EIO);
		ntfs_inode_close(dir_ni);
		return -err;
	}
	NInoSetDirty(ni);
	if (ntfs_inode_close_in_dir(ni, dir_ni))
		err = err_or(EIO);
	ntfs_inode_update_times(dir_ni, NTFS_UPDATE_MCTIME);
	if (ntfs_inode_close(dir_ni) && !err)
		err = err_or(EIO);
	return -err;
}

/*
 * A file that is being written has its inode in memory until it is closed.
 * What is changed through a second one meanwhile would be lost then, or worse,
 * the old entry would be written back over the new one.
 */
static int being_written(nb_volume *v, const ntfs_inode *ni)
{
	const nb_file *f;

	for (f = v->files; f; f = f->next)
		if (f->writable && f->ni->mft_no == ni->mft_no)
			return 1;
	return 0;
}

int nb_set_flags(nb_volume *v, const uint16_t *path, int plen, uint32_t flags)
{
	FILE_ATTR_FLAGS f;
	ntfs_inode *ni;
	int err;

	if (NVolReadOnly(v->vol))
		return -EROFS;
	ni = walk(v->vol, path, plen, &err);
	if (!ni)
		return -err;
	if (ni->mft_no < FILE_first_user || being_written(v, ni)) {
		err = ni->mft_no < FILE_first_user ? EPERM : EBUSY;
		ntfs_inode_close(ni);
		return -err;
	}
	f = ni->flags & ~(FILE_ATTR_HIDDEN | FILE_ATTR_SYSTEM |
			FILE_ATTR_READONLY);
	if (flags & NB_F_HIDDEN)
		f |= FILE_ATTR_HIDDEN;
	if (flags & NB_F_SYSTEM)
		f |= FILE_ATTR_SYSTEM;
	if (flags & NB_F_READONLY)
		f |= FILE_ATTR_READONLY;
	if (f != ni->flags) {
		ni->flags = f;
		ntfs_inode_update_times(ni, NTFS_UPDATE_CTIME);
		NInoSetDirty(ni);
		NInoFileNameSetDirty(ni);	/* the folder's index has them too */
	}
	errno = 0;
	return ntfs_inode_close(ni) ? -err_or(EIO) : 0;
}

static void link_file(nb_volume *v, nb_file *f)
{
	f->v = v;
	f->next = v->files;
	v->files = f;
}

static void unlink_file(nb_file *f)
{
	nb_file **pp = &f->v->files;

	while (*pp && *pp != f)
		pp = &(*pp)->next;
	if (*pp)
		*pp = f->next;
}

/*
 * Allocates the clusters of a file up front. A request to the allocator takes
 * the largest free range out of every 128 MiB of the volume (4 KiB of its
 * bitmap) and then gives up, although smaller ones are left. Where the free
 * space is scattered a large file would be refused that way, so ask for less
 * at a time then: each request goes over the volume again.
 */
static int reserve(ntfs_volume *vol, ntfs_attr *na, s64 size)
{
	s64 done = 0, step = size;

	while (done < size) {
		s64 to = size - done > step ? done + step : size;

		errno = 0;
		if (!ntfs_attr_truncate_solid(na, to)) {
			done = to;
			continue;
		}
		if (errno != ENOSPC || step <= (1 << 20) ||
				vol->free_clusters << vol->cluster_size_bits <
				size - done)
			return -1;
		step = (step >> 1) | 0xFFFF;
		step++;
		vol->full_zones = 0;
	}
	/* The zones it has been through count as full now: look again. */
	if (size >= (16 << 20))
		vol->full_zones = 0;
	return 0;
}

nb_file *nb_create(nb_volume *v, const uint16_t *dir, int dlen,
		const uint16_t *name, int nlen, int64_t expected_size, int *err)
{
	ntfs_inode *dir_ni, *ni;
	nb_file *f;
	MFT_REF mref;

	dir_ni = open_parent_for_create(v, dir, dlen, name, nlen, err);
	if (!dir_ni)
		return NULL;
	errno = 0;
	ni = ntfs_create(dir_ni, const_cpu_to_le32(0), (const ntfschar *)name,
			(u8)nlen, S_IFREG);
	if (!ni) {
		*err = err_or(EIO);
		ntfs_inode_close(dir_ni);
		return NULL;
	}
	mref = MK_MREF(ni->mft_no, le16_to_cpu(ni->mrec->sequence_number));
	ni->flags |= FILE_ATTR_ARCHIVE;
	NInoSetDirty(ni);
	*err = 0;
	if (ntfs_inode_close_in_dir(ni, dir_ni))
		*err = err_or(EIO);
	ntfs_inode_update_times(dir_ni, NTFS_UPDATE_MCTIME);
	if (ntfs_inode_close(dir_ni) && !*err)
		*err = err_or(EIO);
	if (*err)
		return NULL;

	f = calloc(1, sizeof(*f));
	if (!f) {
		*err = ENOMEM;
		return NULL;
	}
	errno = 0;
	f->ni = ntfs_inode_open(v->vol, MREF(mref));
	if (!f->ni) {
		*err = err_or(EIO);
		free(f);
		return NULL;
	}
	f->na = ntfs_attr_open(f->ni, AT_DATA, AT_UNNAMED, 0);
	if (!f->na) {
		*err = err_or(EIO);
		ntfs_inode_close(f->ni);
		free(f);
		return NULL;
	}
	f->writable = 1;
	f->expected = expected_size;
	if (expected_size > 0) {
		/* allocate the clusters up front, like ntfscp: less fragmentation
		 * and an early ENOSPC instead of a half written file.
		 * (Files in compressed folders stay sparse: they fail later.) */
		if (reserve(v->vol, f->na, expected_size)) {
			uint16_t *path;
			int e = err_or(EIO);

			ntfs_attr_truncate(f->na, 0);
			ntfs_attr_close(f->na);
			ntfs_inode_close(f->ni);
			free(f);
			/* do not leave an empty file behind */
			path = malloc((dlen + 1 + nlen) * sizeof(uint16_t));
			if (path) {
				memcpy(path, dir, dlen * sizeof(uint16_t));
				path[dlen] = SLASH;
				memcpy(path + dlen + 1, name, nlen * sizeof(uint16_t));
				nb_delete(v, path, dlen + 1 + nlen);
				free(path);
			}
			*err = e;
			return NULL;
		}
	}
	link_file(v, f);
	return f;
}

/*
 * Some files with a reparse point have their content elsewhere: cloud files
 * that were never downloaded, links, files that Windows compressed or
 * deduplicated in its newer ways. What their data attribute holds (zeros or
 * nothing) must not be taken for the content.
 */
static int content_elsewhere(ntfs_inode *ni, ntfs_attr *na)
{
	if (!(ni->flags & FILE_ATTR_REPARSE_POINT))
		return 0;
	return (ni->flags & FILE_ATTR_OFFLINE) ||
		(na->data_flags & ATTR_IS_SPARSE) || is_link(ni);
}

nb_file *nb_open(nb_volume *v, const uint16_t *path, int plen, int *err)
{
	nb_file *f;
	ntfs_inode *ni;

	ni = walk(v->vol, path, plen, err);
	if (!ni)
		return NULL;
	if (is_dir(ni)) {
		ntfs_inode_close(ni);
		*err = EISDIR;
		return NULL;
	}
	f = calloc(1, sizeof(*f));
	if (!f) {
		ntfs_inode_close(ni);
		*err = ENOMEM;
		return NULL;
	}
	f->ni = ni;
	errno = 0;
	f->na = ntfs_attr_open(ni, AT_DATA, AT_UNNAMED, 0);
	if (!f->na) {
		*err = err_or(EIO);
		ntfs_inode_close(ni);
		free(f);
		return NULL;
	}
	if (content_elsewhere(ni, f->na)) {
		ntfs_attr_close(f->na);
		ntfs_inode_close(ni);
		free(f);
		*err = ENODATA;
		return NULL;
	}
	link_file(v, f);
	*err = 0;
	return f;
}

int64_t nb_file_size(nb_file *f)
{
	return f->na ? f->na->data_size : 0;
}

int64_t nb_read(nb_file *f, int64_t off, void *buf, int64_t len)
{
	s64 r;

	errno = 0;
	r = ntfs_attr_pread(f->na, off, len, buf);
	if (r < 0)
		return -err_or(EIO);
	return r;
}

int nb_write(nb_file *f, const void *buf, int64_t len)
{
	const u8 *p = buf;

	if (!f->writable)
		return -EBADF;
	while (len > 0) {
		s64 w;

		errno = 0;
		w = ntfs_attr_pwrite(f->na, f->pos, len, p);
		if (w <= 0)
			return -err_or(EIO);
		f->pos += w;
		p += w;
		len -= w;
	}
	return 0;
}

int nb_close(nb_file *f, int64_t mtime_ms)
{
	int err = 0, tries;

	unlink_file(f);
	if (f->writable) {
		errno = 0;
		if (f->na->data_size > f->pos &&
				ntfs_attr_truncate(f->na, f->pos))
			err = err_or(EIO);
		if ((f->na->data_flags & ATTR_COMPRESSION_MASK) &&
				ntfs_attr_pclose(f->na) && !err)
			err = err_or(EIO);
		ntfs_attr_close(f->na);
		f->ni->flags |= FILE_ATTR_ARCHIVE;
		if (mtime_ms >= 0)
			f->ni->last_data_change_time =
				cpu_to_sle64(ms_to_ntfs_raw(mtime_ms));
		else
			f->ni->last_data_change_time = ntfs_current_time();
		f->ni->last_mft_change_time = ntfs_current_time();
		NInoSetDirty(f->ni);
		NInoFileNameSetDirty(f->ni);
	} else {
		ntfs_attr_close(f->na);
	}
	for (tries = 0; tries < 3; tries++) {
		errno = 0;
		if (!ntfs_inode_close(f->ni))
			break;
		if (errno != EBUSY) {
			if (!err)
				err = err_or(EIO);
			if (f->v->pd.bd->bot->gone) {
				/* the drive is gone: nothing can be written any
				 * more, so drop the changes and free the inode */
				NInoClearDirty(f->ni);
				NInoFileNameClearDirty(f->ni);
				NInoAttrListClearDirty(f->ni);
				ntfs_inode_close(f->ni);
			}
			break;
		}
	}
	free(f);
	return -err;
}

/* check_empty: refuse non-empty directories up front (user deletes).
 * Renames unlink the old name of a directory that has a second link. */
static int delete_name(nb_volume *v, const uint16_t *path, int plen,
		int check_empty)
{
	const ntfschar *name;
	ntfs_inode *ni, *dir_ni;
	int parent_len, name_len, err;

	if (NVolReadOnly(v->vol))
		return -EROFS;
	if (split_path(path, plen, &parent_len, &name, &name_len))
		return -EINVAL;
	ni = walk(v->vol, path, plen, &err);
	if (!ni)
		return -err;
	if (ni->mft_no < FILE_first_user || being_written(v, ni)) {
		err = ni->mft_no < FILE_first_user ? EPERM : EBUSY;
		ntfs_inode_close(ni);
		return -err;
	}
	if (check_empty && is_dir(ni)) {
		errno = 0;
		if (ntfs_check_empty_dir(ni)) {
			err = err_or(ENOTEMPTY);
			ntfs_inode_close(ni);
			return -err;
		}
	}
	dir_ni = walk(v->vol, path, parent_len, &err);
	if (!dir_ni) {
		ntfs_inode_close(ni);
		return -err;
	}
	if (dir_ni->mft_no == FILE_Extend) {
		ntfs_inode_close(dir_ni);
		ntfs_inode_close(ni);
		return -EPERM;
	}
	errno = 0;
	/* ntfs_delete() always closes ni and dir_ni */
	if (ntfs_delete(v->vol, NULL, ni, dir_ni, (const ntfschar *)name,
			(u8)name_len))
		return -err_or(EIO);
	return 0;
}

int nb_delete(nb_volume *v, const uint16_t *path, int plen)
{
	return delete_name(v, path, plen, 1);
}

static int link_name(nb_volume *v, const uint16_t *src, int slen,
		const uint16_t *dir, int dlen, const uint16_t *name, int nlen)
{
	ntfs_inode *ni, *dir_ni;
	int err = 0;

	ni = walk(v->vol, src, slen, &err);
	if (!ni)
		return -err;
	dir_ni = walk(v->vol, dir, dlen, &err);
	if (!dir_ni) {
		ntfs_inode_close(ni);
		return -err;
	}
	errno = 0;
	if (ntfs_link(ni, dir_ni, (const ntfschar *)name, (u8)nlen)) {
		err = err_or(EIO);
	} else {
		ntfs_inode_update_times(ni, NTFS_UPDATE_CTIME);
		ntfs_inode_update_times(dir_ni, NTFS_UPDATE_MCTIME);
	}
	/* close the directory first so the new name is in its index */
	if (ntfs_inode_close(dir_ni) && !err)
		err = err_or(EIO);
	if (ntfs_inode_close(ni) && !err)
		err = err_or(EIO);
	return -err;
}

static int unlink_name(nb_volume *v, const uint16_t *path, int plen)
{
	return delete_name(v, path, plen, 0);
}

static int path_has_prefix(const uint16_t *p, int plen, const uint16_t *pre,
		int prelen)
{
	/* compares normalized component lists: is p == pre or below it? */
	int i = 0, j = 0;

	for (;;) {
		int si, sj, li, lj;

		while (i < plen && p[i] == SLASH)
			i++;
		while (j < prelen && pre[j] == SLASH)
			j++;
		if (j >= prelen)
			return 1;	/* consumed the whole prefix */
		if (i >= plen)
			return 0;
		si = i;
		while (i < plen && p[i] != SLASH)
			i++;
		sj = j;
		while (j < prelen && pre[j] != SLASH)
			j++;
		li = i - si;
		lj = j - sj;
		if (li != lj || memcmp(p + si, pre + sj, li * sizeof(*p)))
			return 0;
	}
}

int nb_rename(nb_volume *v, const uint16_t *src, int slen,
		const uint16_t *dst_dir, int dlen, const uint16_t *name,
		int nlen)
{
	const ntfschar *old_name;
	int parent_len, old_len, err, r;
	ntfs_inode *ni, *dir_ni;
	u64 inum, existing;
	MFT_REF ci_ref;
	uint16_t *newpath;
	int newlen;

	if (NVolReadOnly(v->vol))
		return -EROFS;
	if (split_path(src, slen, &parent_len, &old_name, &old_len))
		return -EINVAL;
	r = check_name(v->vol, name, nlen);
	if (r)
		return r;
	if (path_has_prefix(dst_dir, dlen, src, slen))
		return -EINVAL;	/* into itself or a descendant */

	ni = walk(v->vol, src, slen, &err);
	if (!ni)
		return -err;
	inum = ni->mft_no;
	err = inum < FILE_first_user ? EPERM : being_written(v, ni) ? EBUSY : 0;
	ntfs_inode_close(ni);
	if (err)
		return -err;

	dir_ni = walk(v->vol, dst_dir, dlen, &err);
	if (!dir_ni)
		return -err;
	if (!is_dir(dir_ni) || is_link(dir_ni)) {
		ntfs_inode_close(dir_ni);
		return -ENOTDIR;
	}
	errno = 0;
	existing = ntfs_inode_lookup_by_name(dir_ni, (const ntfschar *)name,
			nlen);
	if (existing != (u64)-1) {
		ntfs_inode_close(dir_ni);
		if (MREF(existing) != inum)
			return -EEXIST;
		/* same inode under exactly this name: nothing to do */
		return 0;
	}
	r = find_ci_in(v->vol, dir_ni, name, nlen, &ci_ref, NULL, NULL);
	ntfs_inode_close(dir_ni);
	if (r < 0)
		return r;
	if (r > 0 && MREF(ci_ref) != inum)
		return -EEXIST;

	/* link under the new name, then remove the old one (as ntfs-3g) */
	r = link_name(v, src, slen, dst_dir, dlen, name, nlen);
	if (r)
		return r;
	r = unlink_name(v, src, slen);
	if (r) {
		/* roll back: remove the new name again */
		newlen = dlen + 1 + nlen;
		newpath = malloc(newlen * sizeof(uint16_t));
		if (newpath) {
			memcpy(newpath, dst_dir, dlen * sizeof(uint16_t));
			newpath[dlen] = SLASH;
			memcpy(newpath + dlen + 1, name, nlen * sizeof(uint16_t));
			if (unlink_name(v, newpath, newlen))
				ntfs_log_error("Rename failed; the item now has "
					"two names\n");
			free(newpath);
		}
		return r;
	}
	return 0;
}
