/*
 * Host test: drives the full stack (ntfs_bridge -> libntfs-3g -> blockdev
 * -> SCSI/BOT -> emulated USB device -> disk image) through a scripted
 * workload, verifies every file by reading it back, remounts and verifies
 * again, and mirrors the expected final tree into a host directory so that
 * independent NTFS readers (Sleuth Kit, 7-Zip, ntfs-3g tools) can compare.
 *
 * usage: test_main IMAGE BLOCK_SIZE FAULTS EXPECTED_DIR [max_bulk]
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "usb_bot.h"
#include "blockdev.h"
#include "partition.h"
#include "ntfs_bridge.h"
#include "mock_usb.h"

static int failures;
static const char *g_expected;
static char g_prefix[256];
static int g_small;
static int path16(const char *p, uint16_t *o);

#define CHECK(cond, ...) do { if (!(cond)) { failures++; \
	fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
	fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

/* ---- UTF-8 -> UTF-16 ---- */
static int u16(const char *s, uint16_t *out, int max)
{
	const unsigned char *p = (const unsigned char *)s;
	int n = 0;

	while (*p && n < max) {
		uint32_t c = *p++;
		int extra = 0;

		if (c >= 0xF0) { c &= 7; extra = 3; }
		else if (c >= 0xE0) { c &= 15; extra = 2; }
		else if (c >= 0xC0) { c &= 31; extra = 1; }
		while (extra--)
			c = (c << 6) | (*p++ & 0x3F);
		if (c >= 0x10000) {
			c -= 0x10000;
			out[n++] = 0xD800 | (c >> 10);
			out[n++] = 0xDC00 | (c & 0x3FF);
		} else {
			out[n++] = c;
		}
	}
	return n;
}

static void u8(const uint16_t *s, int len, char *out)
{
	int i;
	char *o = out;

	for (i = 0; i < len; i++) {
		uint32_t c = s[i];

		if (c >= 0xD800 && c < 0xDC00 && i + 1 < len) {
			c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00);
		}
		if (c < 0x80) *o++ = c;
		else if (c < 0x800) { *o++ = 0xC0 | (c >> 6); *o++ = 0x80 | (c & 63); }
		else if (c < 0x10000) { *o++ = 0xE0 | (c >> 12); *o++ = 0x80 | ((c >> 6) & 63); *o++ = 0x80 | (c & 63); }
		else { *o++ = 0xF0 | (c >> 18); *o++ = 0x80 | ((c >> 12) & 63); *o++ = 0x80 | ((c >> 6) & 63); *o++ = 0x80 | (c & 63); }
	}
	*o = 0;
}

/* ---- deterministic content ---- */
static void gen(uint64_t seed, uint64_t off, uint8_t *buf, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		uint64_t x = (seed * 0x9E3779B97F4A7C15ull) ^ ((off + i) >> 3) * 0xBF58476D1CE4E5B9ull;

		x ^= x >> 31;
		x *= 0x94D049BB133111EBull;
		x ^= x >> 29;
		buf[i] = (uint8_t)(x >> (((off + i) & 7) * 8));
	}
}

/* ---- model of the expected tree ---- */
#define MAXF 2000
struct mfile { char path[512]; int64_t size; uint64_t seed; int dir; int live; };
static struct mfile model[MAXF];
static int nmodel;

static struct mfile *mfind(const char *path)
{
	int i;

	for (i = 0; i < nmodel; i++)
		if (model[i].live && !strcmp(model[i].path, path))
			return &model[i];
	return NULL;
}

static void madd(const char *path, int dir, int64_t size, uint64_t seed)
{
	struct mfile *f = mfind(path);

	if (!f)
		f = &model[nmodel++];
	snprintf(f->path, sizeof(f->path), "%s", path);
	f->dir = dir;
	f->size = size;
	f->seed = seed;
	f->live = 1;
}

static void mdel(const char *path)
{
	struct mfile *f = mfind(path);

	if (f)
		f->live = 0;
}

static void mrename(const char *from, const char *to)
{
	size_t fl = strlen(from);
	int i;

	for (i = 0; i < nmodel; i++) {
		struct mfile *f = &model[i];
		char tmp[512];

		if (!f->live)
			continue;
		if (!strcmp(f->path, from)) {
			snprintf(f->path, sizeof(f->path), "%s", to);
		} else if (!strncmp(f->path, from, fl) && f->path[fl] == '/') {
			snprintf(tmp, sizeof(tmp), "%s%s", to, f->path + fl);
			snprintf(f->path, sizeof(f->path), "%s", tmp);
		}
	}
}

/* ---- helpers on the volume ---- */
static nb_volume *V;

static void split(const char *path, char *dir, char *name)
{
	const char *s = strrchr(path, '/');

	if (!s) {
		dir[0] = 0;
		strcpy(name, path);
	} else {
		memcpy(dir, path, s - path);
		dir[s - path] = 0;
		strcpy(name, s + 1);
	}
}

static int do_mkdir(const char *path)
{
	char dir[512], name[256];
	uint16_t d16[512], n16[256];
	int dl, nl, r;

	split(path, dir, name);
	dl = path16(dir, d16);
	nl = u16(name, n16, 256);
	r = nb_mkdir(V, d16, dl, n16, nl);
	if (!r)
		madd(path, 1, 0, 0);
	return r;
}

static int write_file(const char *path, int64_t size, uint64_t seed,
		int known_size, size_t chunk_max)
{
	char dir[512], name[256];
	uint16_t d16[512], n16[256];
	int dl, nl, err = 0, r;
	nb_file *f;
	uint8_t *buf = malloc(chunk_max);
	int64_t done = 0;
	uint32_t rs = (uint32_t)seed | 1;

	split(path, dir, name);
	dl = path16(dir, d16);
	nl = u16(name, n16, 256);
	f = nb_create(V, d16, dl, n16, nl, known_size ? size : -1, &err);
	if (!f) {
		free(buf);
		return -err;
	}
	while (done < size) {
		size_t c;

		rs = rs * 1664525u + 1013904223u;
		c = 1 + (rs >> 8) % chunk_max;
		if ((int64_t)c > size - done)
			c = size - done;
		gen(seed, done, buf, c);
		r = nb_write(f, buf, c);
		if (r) {
			/* like the app: drop the partial file */
			uint16_t p16[512];
			int pl = path16(path, p16);

			nb_close(f, -1);
			nb_delete(V, p16, pl);
			free(buf);
			return r;
		}
		done += c;
	}
	r = nb_close(f, 1700000000000LL + (int64_t)(seed % 1000) * 1000);
	free(buf);
	if (!r)
		madd(path, 0, size, seed);
	return r;
}

static int verify_file(const struct mfile *m)
{
	uint16_t p16[512];
	int pl = path16(m->path, p16), err = 0, bad = 0;
	nb_file *f = nb_open(V, p16, pl, &err);
	uint8_t *buf, *exp;
	int64_t off = 0;
	size_t cs = 3 * 1024 * 1024 + 17;

	if (!f) {
		CHECK(0, "open %s: %s", m->path, strerror(err));
		return -1;
	}
	CHECK(nb_file_size(f) == m->size, "size of %s: %lld != %lld", m->path,
			(long long)nb_file_size(f), (long long)m->size);
	buf = malloc(cs);
	exp = malloc(cs);
	while (off < m->size) {
		int64_t n = m->size - off < (int64_t)cs ? m->size - off : (int64_t)cs;
		int64_t r = nb_read(f, off, buf, n);

		if (r != n) {
			CHECK(0, "read %s at %lld: %lld", m->path, (long long)off, (long long)r);
			bad = 1;
			break;
		}
		gen(m->seed, off, exp, n);
		if (memcmp(buf, exp, n)) {
			CHECK(0, "content mismatch in %s near %lld", m->path, (long long)off);
			bad = 1;
			break;
		}
		off += n;
	}
	nb_close(f, -1);
	free(buf);
	free(exp);
	return bad ? -1 : 0;
}

struct lst { char names[MAXF][256]; uint32_t flags[MAXF]; int64_t size[MAXF]; int64_t mtime[MAXF]; int n; };

static int lst_cb(void *ud, const uint16_t *name, int len, uint32_t flags,
		int64_t size, int64_t mtime)
{
	struct lst *l = ud;

	if (l->n >= MAXF)
		return 1;
	u8(name, len, l->names[l->n]);
	l->flags[l->n] = flags;
	l->size[l->n] = size;
	l->mtime[l->n] = mtime;
	l->n++;
	return 0;
}

static struct lst L;

/* compares the listing of every model directory with the model */
static void verify_tree(const char *phase)
{
	int i, j;
	char dirs[MAXF][512];
	int nd = 0;

	strcpy(dirs[nd++], "");
	for (i = 0; i < nmodel; i++)
		if (model[i].live && model[i].dir)
			strcpy(dirs[nd++], model[i].path);
	for (i = 0; i < nd; i++) {
		uint16_t p16[512];
		int pl = path16(dirs[i], p16), expected = 0;
		int r;

		L.n = 0;
		r = nb_list(V, p16, pl, lst_cb, &L);
		CHECK(r == 0, "[%s] list '%s': %d", phase, dirs[i], r);
		for (j = 0; j < nmodel; j++) {
			char d[512], nm[256];
			int k, found = 0;

			if (!model[j].live)
				continue;
			split(model[j].path, d, nm);
			if (strcmp(d, dirs[i]))
				continue;
			expected++;
			for (k = 0; k < L.n; k++) {
				if (!strcmp(L.names[k], nm)) {
					found = 1;
					CHECK(!!(L.flags[k] & NB_F_DIR) == model[j].dir,
						"[%s] type of %s", phase, model[j].path);
					if (!model[j].dir)
						CHECK(L.size[k] == model[j].size,
							"[%s] listed size of %s", phase, model[j].path);
					if (!model[j].dir && model[j].seed)
						CHECK(L.mtime[k] == 1700000000000LL + (int64_t)(model[j].seed % 1000) * 1000,
							"[%s] mtime of %s: %lld", phase, model[j].path, (long long)L.mtime[k]);
				}
			}
			CHECK(found, "[%s] %s missing from listing", phase, model[j].path);
		}
		/* root also holds "System Volume Information" etc. only if Windows
		 * made them; a fresh mkntfs volume has no user-visible entries */
		CHECK(L.n == expected, "[%s] '%s' lists %d entries, expected %d",
				phase, dirs[i], L.n, expected);
	}
	for (i = 0; i < nmodel; i++)
		if (model[i].live && !model[i].dir)
			verify_file(&model[i]);
}

static void write_expected(void)
{
	int i;
	char cmd[1024];

	snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s'", g_expected,
			g_expected);
	if (system(cmd))
		perror("system");
	for (i = 0; i < nmodel; i++) {
		char p[1024];

		if (!model[i].live)
			continue;
		snprintf(p, sizeof(p), "%s/%s", g_expected, model[i].path);
		if (model[i].dir) {
			mkdir(p, 0755);
		}
	}
	for (i = 0; i < nmodel; i++) {
		char p[1024];
		FILE *f;
		uint8_t buf[65536];
		int64_t off = 0;

		if (!model[i].live || model[i].dir)
			continue;
		snprintf(p, sizeof(p), "%s/%s", g_expected, model[i].path);
		f = fopen(p, "wb");
		if (!f) {
			perror(p);
			failures++;
			continue;
		}
		while (off < model[i].size) {
			size_t n = model[i].size - off < (int64_t)sizeof(buf) ?
				(size_t)(model[i].size - off) : sizeof(buf);

			gen(model[i].seed, off, buf, n);
			fwrite(buf, 1, n, f);
			off += n;
		}
		fclose(f);
	}
}

/* volume path of a model path: below g_prefix when testing on a used volume */
static int path16(const char *p, uint16_t *o)
{
	char full[1024];

	if (!g_prefix[0])
		return u16(p, o, 512);
	snprintf(full, sizeof(full), "%s%s%s", g_prefix, p[0] ? "/" : "", p);
	return u16(full, o, 512);
}

/* hidden, system and read-only, as a copy takes them over from its original */
static void check_flags(const char *phase)
{
	static const struct { const char *path; uint32_t flags; int64_t mtime; } want[] = {
		{ "flags/desktop.ini", NB_F_HIDDEN | NB_F_SYSTEM, 1700000021000LL },
		{ "flags/read only.txt", NB_F_READONLY, 1700000022000LL },
		{ "flags/plain again.txt", 0, 1700000023000LL },
		{ "flags/own icon", NB_F_DIR | NB_F_READONLY, -1 },
	};
	uint16_t a[512];
	uint32_t fl;
	int64_t sz, mt;
	int i, k, r;

	L.n = 0;
	r = nb_list(V, a, path16("flags", a), lst_cb, &L);
	CHECK(r == 0 && L.n == 4, "[%s] list flags: %d, %d", phase, r, L.n);
	for (i = 0; i < 4; i++) {
		r = nb_stat(V, a, path16(want[i].path, a), &fl, &sz, &mt);
		CHECK(r == 0 && fl == want[i].flags, "[%s] flags of %s: %d, %x",
			phase, want[i].path, r, fl);
		CHECK(want[i].mtime < 0 || mt == want[i].mtime, "[%s] mtime of %s: %lld",
			phase, want[i].path, (long long)mt);
		for (k = 0; k < L.n; k++)
			if (!strcmp(L.names[k], want[i].path + 6))
				CHECK(L.flags[k] == want[i].flags, "[%s] listed flags of %s: %x",
					phase, want[i].path, L.flags[k]);
	}
}

static int set_flags(const char *path, uint32_t flags)
{
	uint16_t a[512];

	return nb_set_flags(V, a, path16(path, a), flags);
}

static void flags_test(void)
{
	CHECK(do_mkdir("flags") == 0, "mkdir flags");
	CHECK(do_mkdir("flags/own icon") == 0, "mkdir own icon");
	CHECK(write_file("flags/desktop.ini", 95, 21, 1, 100) == 0, "desktop.ini");
	CHECK(write_file("flags/read only.txt", 9000, 22, 1, 4096) == 0, "read only");
	CHECK(write_file("flags/plain again.txt", 10, 23, 1, 100) == 0, "plain");
	CHECK(set_flags("flags/desktop.ini", NB_F_HIDDEN | NB_F_SYSTEM) == 0, "hide");
	CHECK(set_flags("flags/read only.txt", NB_F_READONLY) == 0, "read-only");
	CHECK(set_flags("flags/plain again.txt", NB_F_HIDDEN) == 0, "hide 2");
	CHECK(set_flags("flags/plain again.txt", NB_F_DIR | NB_F_REPARSE) == 0, "show again");
	CHECK(set_flags("flags/own icon", NB_F_READONLY) == 0, "folder");
	CHECK(set_flags("flags/missing", 0) == -ENOENT, "missing");
	check_flags("after setting");
}

static int move(const char *from, const char *dir, const char *name)
{
	uint16_t a[512], d[512], n[256];
	int al = path16(from, a), dl = path16(dir, d);

	return nb_rename(V, a, al, d, dl, n, u16(name, n, 256));
}

/* While a file is written nothing else may change it: closing it would undo
 * that, or worse, write back an entry that is no longer true. */
static void busy_test(void)
{
	uint16_t a[512], d[512], n[32];
	uint8_t buf[5000];
	uint32_t fl;
	int64_t sz, mt;
	int al, dl, err = 0, r;
	nb_file *f;

	al = path16("flags/being written", a);
	dl = path16("flags", d);
	f = nb_create(V, d, dl, n, u16("being written", n, 32), sizeof(buf), &err);
	CHECK(f != NULL, "create: %d", err);
	if (!f)
		return;
	r = set_flags("flags/being written", NB_F_HIDDEN);
	CHECK(r == -EBUSY, "flags of a file that is being written: %d", r);
	r = move("flags/being written", "", "moved");
	CHECK(r == -EBUSY, "moving it: %d", r);
	r = nb_delete(V, a, al);
	CHECK(r == -EBUSY, "deleting it: %d", r);
	gen(24, 0, buf, sizeof(buf));
	CHECK(nb_write(f, buf, sizeof(buf)) == 0, "write");
	CHECK(nb_close(f, 1700000024000LL) == 0, "close");
	madd("flags/being written", 0, sizeof(buf), 24);
	r = set_flags("flags/being written", NB_F_HIDDEN);
	CHECK(r == 0 && !nb_stat(V, a, al, &fl, &sz, &mt) && fl == NB_F_HIDDEN &&
		sz == sizeof(buf), "flags afterwards: %d, %x", r, fl);
	CHECK((r = move("flags/being written", "", "moved")) == 0, "moving it afterwards: %d", r);
	mrename("flags/being written", "moved");
	/* reading does not keep anyone from changing it */
	f = nb_open(V, a, path16("moved", a), &err);
	CHECK(f != NULL, "open: %d", err);
	CHECK((r = set_flags("moved", 0)) == 0, "flags of an open file: %d", r);
	if (f)
		CHECK(nb_close(f, -1) == 0, "close 2");
	CHECK(nb_stat(V, a, path16("moved", a), &fl, &sz, &mt) == 0 && fl == 0, "they last: %x", fl);
}

static void workload(void)
{
	uint16_t a[512], b[512], c[256];
	int al, bl, cl, r, i;
	char p[512];
	uint16_t found[256];
	int flen;

	CHECK(do_mkdir("테스트 폴더") == 0, "mkdir 1");
	CHECK(do_mkdir("테스트 폴더/하위 😀") == 0, "mkdir nested emoji");
	CHECK(do_mkdir("테스트 폴더") == -EEXIST, "mkdir existing");
	CHECK(do_mkdir("big") == 0, "mkdir big");
	CHECK(do_mkdir("BIG") == -EEXIST, "mkdir case-insensitive duplicate");
	CHECK(do_mkdir("a:b") == -EINVAL, "forbidden char");
	CHECK(do_mkdir("CON") == -EINVAL, "reserved name");
	CHECK(do_mkdir("trailing.") == -EINVAL, "trailing dot");
	CHECK(do_mkdir("nope/x") == -ENOENT, "missing parent");

	{
		static const int64_t sizes[] = { 0, 1, 511, 512, 513, 4095, 4096,
			4097, 65535, 65536, 65537, 200000 };
		for (i = 0; i < (int)(sizeof(sizes) / sizeof(sizes[0])); i++) {
			snprintf(p, sizeof(p), "%s/s%lld.bin",
				i < 5 ? "테스트 폴더/하위 😀" : "테스트 폴더",
				(long long)sizes[i]);
			r = write_file(p, sizes[i], 100 + i, i & 1, 70000);
			CHECK(r == 0, "write %s: %d", p, r);
		}
	}
	CHECK(write_file("big/m1.bin", 1048576 + 7, 7, 1, 1 << 20) == 0, "m1");
	CHECK(write_file("big/m10.bin", (g_small ? 2 : 10) * 1048576 + 3, 8, 0, 2 << 20) == 0, "m10");
	CHECK(write_file("big/m70.bin", (g_small ? 3 : 70) * 1048576 + 1, 9, 1, 4 << 20) == 0, "m70");
	CHECK(write_file("big/m1.bin", 10, 1, 1, 100) == -EEXIST, "create existing");
	CHECK(write_file("big/M1.BIN", 10, 1, 1, 100) == -EEXIST, "create ci existing");
	verify_tree("after writes");

	/* renames */
	CHECK(write_file("rename_src.txt", 1234, 11, 1, 1000) == 0, "rename src");
	al = path16("rename_src.txt", a); bl = path16("", b); cl = u16("Renamed.TXT", c, 256);
	CHECK(nb_rename(V, a, al, b, bl, c, cl) == 0, "rename");
	mrename("rename_src.txt", "Renamed.TXT");
	al = path16("Renamed.TXT", a); cl = u16("renamed.txt", c, 256);
	CHECK(nb_rename(V, a, al, b, bl, c, cl) == 0, "case-only rename");
	mrename("Renamed.TXT", "renamed.txt");
	CHECK(nb_find_ci(V, b, bl, c, cl, found, &flen) == 1, "find ci");

	CHECK(write_file("movable.dat", 300000, 12, 1, 65536) == 0, "movable");
	al = path16("movable.dat", a); bl = path16("테스트 폴더/하위 😀", b); cl = u16("movable.dat", c, 256);
	CHECK(nb_rename(V, a, al, b, bl, c, cl) == 0, "move file");
	mrename("movable.dat", "테스트 폴더/하위 😀/movable.dat");

	CHECK(do_mkdir("dir_to_move") == 0, "mkdir dtm");
	CHECK(write_file("dir_to_move/inner.bin", 5000, 13, 1, 4096) == 0, "inner");
	al = path16("dir_to_move", a); bl = path16("big", b); cl = u16("dir_moved", c, 256);
	CHECK(nb_rename(V, a, al, b, bl, c, cl) == 0, "move dir (non-empty)");
	mrename("dir_to_move", "big/dir_moved");
	al = path16("big", a); bl = path16("big/dir_moved", b); cl = u16("big", c, 256);
	CHECK(nb_rename(V, a, al, b, bl, c, cl) == -EINVAL, "move into own child");
	al = path16("renamed.txt", a); bl = path16("", b); cl = u16("BIG", c, 256);
	CHECK(nb_rename(V, a, al, b, bl, c, cl) == -EEXIST, "rename onto existing (ci)");

	/* deletes */
	CHECK(write_file("to_delete.bin", 99999, 14, 1, 8192) == 0, "to_delete");
	al = path16("to_delete.bin", a);
	CHECK(nb_delete(V, a, al) == 0, "delete file");
	mdel("to_delete.bin");
	CHECK(nb_delete(V, a, al) == -ENOENT, "delete missing");
	al = path16("big", a);
	CHECK(nb_delete(V, a, al) == -ENOTEMPTY, "delete non-empty dir");
	if (!g_prefix[0]) {
		al = path16("", a);
		CHECK(nb_delete(V, a, al) == -EINVAL, "delete root");
	}

	/* overwrite = delete + create */
	CHECK(write_file("overwrite.bin", 100000, 15, 1, 30000) == 0, "ow1");
	al = path16("overwrite.bin", a);
	CHECK(nb_delete(V, a, al) == 0, "ow delete");
	mdel("overwrite.bin");
	CHECK(write_file("overwrite.bin", 50000, 16, 1, 30000) == 0, "ow2");

	/* many small files: index B+tree growth, then shrink */
	CHECK(do_mkdir("many") == 0, "many");
	for (i = 0; i < (g_small ? 100 : 400); i++) {
		snprintf(p, sizeof(p), "many/파일_%03d_긴 이름을 만들어 인덱스 블록을 채운다.txt", i);
		r = write_file(p, (i * 37) % 3000, 1000 + i, i % 3 != 0, 4096);
		CHECK(r == 0, "many %d: %d", i, r);
	}
	verify_tree("after many");
	for (i = 0; i < (g_small ? 100 : 400); i += 2) {
		snprintf(p, sizeof(p), "many/파일_%03d_긴 이름을 만들어 인덱스 블록을 채운다.txt", i);
		al = path16(p, a);
		r = nb_delete(V, a, al);
		CHECK(r == 0, "delete many %d: %d", i, r);
		if (!r)
			mdel(p);
	}

	/* recursive delete of a directory */
	CHECK(do_mkdir("del_dir") == 0, "del_dir");
	CHECK(do_mkdir("del_dir/sub") == 0, "del_dir/sub");
	CHECK(write_file("del_dir/a", 10, 17, 1, 10) == 0, "a");
	CHECK(write_file("del_dir/sub/b", 70000, 18, 1, 9000) == 0, "b");
	al = path16("del_dir/sub/b", a); CHECK(nb_delete(V, a, al) == 0, "rm b");
	al = path16("del_dir/sub", a); CHECK(nb_delete(V, a, al) == 0, "rm sub");
	al = path16("del_dir/a", a); CHECK(nb_delete(V, a, al) == 0, "rm a");
	al = path16("del_dir", a); CHECK(nb_delete(V, a, al) == 0, "rm del_dir");
	mdel("del_dir/sub/b"); mdel("del_dir/sub"); mdel("del_dir/a"); mdel("del_dir");

	flags_test();
	busy_test();

	verify_tree("after edits");
}

/* The OneDrive folder of the volume made by Windows: files that were never
 * downloaded read as zeros and must be refused, the others open. */
static void cloud_test(void)
{
	static const struct { const char *path; int err; const char *start; } want[] = {
		{ "OneDrive/created-online.txt", ENODATA, NULL },
		{ "OneDrive/example.txt", 0, "This is an example" },
		{ "OneDrive/always-keep-on-device.txt", 0, "This is a document" },
		{ "OneDrive/created-from-desktop-while-online.txt", 0, "this file was" },
	};
	uint16_t a[512];
	uint32_t fl = 0;
	int64_t sz, mt;
	int i, err;

	/* its folders have a reparse point like links do, but they are none */
	CHECK(nb_stat(V, a, u16("OneDrive", a, 512), &fl, &sz, &mt) == 0 &&
		(fl & NB_F_DIR) && (fl & NB_F_REPARSE) && !(fl & NB_F_LINK),
		"flags of OneDrive: %x", fl);
	for (i = 0; i < 4; i++) {
		char buf[32];
		nb_file *f = nb_open(V, a, u16(want[i].path, a, 512), &err);

		CHECK(err == want[i].err && !f == !!err, "open %s: %d", want[i].path, err);
		if (!f)
			continue;
		CHECK(nb_read(f, 0, buf, sizeof(buf)) == sizeof(buf) &&
			!memcmp(buf, want[i].start, strlen(want[i].start)),
			"content of %s", want[i].path);
		nb_close(f, -1);
	}
}

static blkdev BD;
static bot_dev BOT;

static nb_volume *mount_first_ntfs(int mode)
{
	part_info parts[PART_MAX];
	int n, i, err = 0;
	nb_volume *v;

	n = part_scan(&BD, parts, PART_MAX);
	CHECK(n > 0, "part_scan: %d", n);
	for (i = 0; i < n; i++) {
		fprintf(stderr, "  partition %d %s %s start=%llu size=%llu ntfs=%llu\n",
			parts[i].index, parts[i].scheme, parts[i].fs,
			(unsigned long long)parts[i].start,
			(unsigned long long)parts[i].size,
			(unsigned long long)parts[i].ntfs_size);
		if (!strcmp(parts[i].fs, "NTFS")) {
			v = nb_mount(&BD, parts[i].start, parts[i].size, mode, &err);
			CHECK(v != NULL, "mount: %s\n%s", strerror(err), nb_log_text());
			return v;
		}
	}
	CHECK(0, "no NTFS partition");
	return NULL;
}

/* Writing more than fits: early ENOSPC with a known size, ENOSPC during
 * the write with an unknown size; the volume must stay consistent. */
static void enospc_test(void)
{
	int64_t total, freeb, after;
	int32_t cl, ver;
	uint16_t d[4], n[32], p[64];
	int nl, pl, err = 0, r = 0;
	nb_file *f;
	uint8_t *buf = malloc(1 << 20);
	uint32_t fl;
	int64_t sz, mt;

	nb_stats(V, &total, &freeb, &cl, &ver);
	memset(buf, 0xA5, 1 << 20);
	nl = u16("too_big.bin", n, 32);
	pl = u16("too_big.bin", p, 64);
	f = nb_create(V, d, 0, n, nl, freeb + (64 << 20), &err);
	if (!f) {
		/* clusters are allocated up front: fails at once, no file left */
		CHECK(err == ENOSPC, "known size beyond free space: %d", err);
		CHECK(nb_stat(V, p, pl, &fl, &sz, &mt) == -ENOENT, "no file left behind");
		fprintf(stderr, "enospc: refused up front\n");
	} else {
		/* compressed folder: the file is sparse, writes fail when full */
		while (!(r = nb_write(f, buf, 1 << 20)))
			;
		CHECK(r == -ENOSPC, "write until full (preallocated): %d", r);
		nb_close(f, -1);
		CHECK(nb_delete(V, p, pl) == 0, "delete partial file");
		fprintf(stderr, "enospc: failed while writing (compressed folder)\n");
	}
	f = nb_create(V, d, 0, n, nl, -1, &err);
	CHECK(f != NULL, "create unknown size: %d", err);
	if (f) {
		while (!(r = nb_write(f, buf, 1 << 20)))
			;
		CHECK(r == -ENOSPC, "write until full: %d", r);
		nb_close(f, -1);
		CHECK(nb_delete(V, p, pl) == 0, "delete partial file 2");
	}
	nb_stats(V, &total, &after, &cl, &ver);
	/* the MFT may have grown while the volume filled up; the cluster
	 * accounting itself is verified by ntfsresize in run_windows.sh */
	CHECK(after <= freeb && after >= freeb - (512 << 10), "free space restored: %lld vs %lld",
		(long long)after, (long long)freeb);
	CHECK(nb_umount(V) == 0, "umount");
	/* still a healthy volume */
	bd_invalidate(&BD);
	V = mount_first_ntfs(NB_MOUNT_RW);
	if (V) {
		nb_stats(V, &total, &after, &cl, &ver);
		CHECK(after <= freeb && after >= freeb - (512 << 10), "free space after remount: %lld vs %lld",
			(long long)after, (long long)freeb);
		CHECK(nb_umount(V) == 0, "umount 2");
	}
	V = NULL;
	free(buf);
}

/* Free space in many small pieces: a large file must still get it. */
static void scattered_test(void)
{
	int64_t total, freeb, after, size;
	int32_t cl, ver;
	uint16_t a[512];
	char p[64];
	int i, n, r;

	CHECK(do_mkdir("s") == 0, "mkdir s");
	for (n = 0; n < MAXF - 10; n++) {
		snprintf(p, sizeof(p), "s/%d", n);
		r = write_file(p, 1 << 20, 100 + n, 1, 1 << 20);
		if (r)
			break;
	}
	CHECK(r == -ENOSPC && n > 100, "filled with %d files: %d", n, r);
	for (i = 0; i < n; i += 2) {
		snprintf(p, sizeof(p), "s/%d", i);
		CHECK(nb_delete(V, a, path16(p, a)) == 0, "delete %d", i);
		mdel(p);
	}
	nb_stats(V, &total, &freeb, &cl, &ver);
	size = freeb / 10 * 9;
	r = write_file("large.bin", size, 7, 1, 4 << 20);
	CHECK(r == 0, "%lld MB into %lld MB of scattered space: %d",
		(long long)size >> 20, (long long)freeb >> 20, r);
	/* and there is something left for small ones */
	for (i = 0; i < 20; i++) {
		snprintf(p, sizeof(p), "small%d", i);
		CHECK((r = write_file(p, 100000, 50 + i, i & 1, 9000)) == 0, "%s: %d", p, r);
	}
	/* too large is still refused at once, with nothing left behind */
	nb_stats(V, &total, &freeb, &cl, &ver);
	r = write_file("too large.bin", freeb + (1 << 20), 8, 1, 4 << 20);
	nb_stats(V, &total, &after, &cl, &ver);
	CHECK(r == -ENOSPC && after == freeb, "too large: %d, free %lld -> %lld", r,
		(long long)freeb, (long long)after);
	verify_tree("scattered");
	fprintf(stderr, "scattered: %lld MB in one file\n", (long long)size >> 20);
	CHECK(nb_umount(V) == 0, "umount");
	bd_invalidate(&BD);
	V = mount_first_ntfs(NB_MOUNT_RW);
	if (V) {
		verify_tree("scattered, after remount");
		CHECK(nb_umount(V) == 0, "umount 2");
	}
	V = NULL;
}

/* "Junction" in the top folder is a link to a folder elsewhere (mkjunction).
 * It can be moved, renamed and deleted, but nothing goes into it: Windows
 * would never show that. */
static void link_test(void)
{
	static const uint32_t want = NB_F_DIR | NB_F_REPARSE | NB_F_LINK;
	uint16_t a[512];
	uint32_t fl = 0;
	int64_t sz, mt;
	int r;

	L.n = 0;
	r = nb_list(V, a, path16("", a), lst_cb, &L);
	CHECK(r == 0 && L.n == 1 && !strcmp(L.names[0], "Junction") && L.flags[0] == want,
		"listed: %d, %d entries, %s %x", r, L.n, L.names[0], L.flags[0]);
	r = nb_stat(V, a, path16("Junction", a), &fl, &sz, &mt);
	CHECK(r == 0 && fl == want, "flags: %d, %x", r, fl);
	L.n = 0;
	r = nb_list(V, a, path16("Junction", a), lst_cb, &L);
	CHECK(r == 0 && L.n == 0, "it is empty: %d, %d entries", r, L.n);

	CHECK((r = do_mkdir("Junction/x")) == -ENOTDIR, "a folder in it: %d", r);
	CHECK((r = write_file("Junction/x", 10, 1, 1, 100)) == -ENOTDIR, "a file in it: %d", r);
	CHECK(do_mkdir("folder") == 0, "mkdir");
	CHECK(write_file("folder/a", 5000, 2, 1, 4096) == 0, "write");
	CHECK((r = move("folder/a", "Junction", "a")) == -ENOTDIR, "a file moved into it: %d", r);

	CHECK((r = move("Junction", "folder", "renamed")) == 0, "move and rename: %d", r);
	CHECK(nb_umount(V) == 0, "umount");
	bd_invalidate(&BD);
	V = mount_first_ntfs(NB_MOUNT_RW);
	if (!V)
		return;
	r = nb_stat(V, a, path16("folder/renamed", a), &fl, &sz, &mt);
	CHECK(r == 0 && fl == want, "flags after moving: %d, %x", r, fl);
	CHECK((r = nb_delete(V, a, path16("folder/renamed", a))) == 0, "delete: %d", r);
	verify_tree("links");
	CHECK(nb_umount(V) == 0, "umount 2");
	V = NULL;
}

/* A volume with a hibernation file must fall back to read-only. */
static void hiber_test(void)
{
	uint8_t page[4096];
	uint16_t d[4], n[32];
	int nl, err = 0, r;
	nb_file *f;

	memset(page, 0, sizeof(page));
	memcpy(page, "HIBR", 4);
	nl = u16("hiberfil.sys", n, 32);
	f = nb_create(V, d, 0, n, nl, sizeof(page), &err);
	CHECK(f != NULL, "create hiberfil: %d", err);
	if (f) {
		CHECK(nb_write(f, page, sizeof(page)) == 0, "write hiberfil");
		CHECK(nb_close(f, -1) == 0, "close hiberfil");
	}
	CHECK(nb_umount(V) == 0, "umount");
	bd_invalidate(&BD);
	V = mount_first_ntfs(NB_MOUNT_RW);
	if (!V)
		return;
	r = nb_readonly_reason(V);
	CHECK(r == NB_RO_HIBERNATED, "hibernated reason: %d\n%s", r, nb_log_text());
	CHECK(do_mkdir("x") == -EROFS, "write refused while hibernated");
	fprintf(stderr, "hibernated volume: reason=%d log tail: %.200s\n", r, nb_log_text());
	nb_umount(V);
	V = NULL;
}

/* The drive disappears in the middle of a large write: errors, no hang. */
static void unplug_test(void *mock)
{
	uint16_t d[4], n[32];
	int nl, err = 0, r = 0, i;
	nb_file *f;
	uint8_t *buf = malloc(1 << 20);

	memset(buf, 0x5A, 1 << 20);
	nl = u16("doomed.bin", n, 32);
	f = nb_create(V, d, 0, n, nl, 50 << 20, &err);
	CHECK(f != NULL, "create doomed: %d", err);
	for (i = 0; f && i < 50; i++) {
		if (i == 20)
			mock_usb_unplug(mock);
		r = nb_write(f, buf, 1 << 20);
		if (r)
			break;
	}
	CHECK(r == -ENODEV || r == -EIO, "write after unplug: %d", r);
	if (f)
		r = nb_close(f, -1);
	fprintf(stderr, "close after unplug: %d\n", r);
	r = nb_umount(V);
	fprintf(stderr, "umount after unplug: %d (errors expected)\n", r);
	V = NULL;
	free(buf);
}

int main(int argc, char **argv)
{
	const usb_ops *ops;
	void *mock;
	scsi_inquiry_data inq;
	uint64_t nblocks, cmds, rw16, resets, injected;
	uint32_t bs;
	int r, faults;
	int64_t total, freeb, freeb2;
	int32_t cl, ver;

	if (argc < 5) {
		fprintf(stderr, "usage: %s image bs faults expected_dir [max_bulk]\n", argv[0]);
		return 2;
	}
	g_expected = argv[4];
	faults = (int)strtol(argv[3], NULL, 0);
	mock = mock_usb_open(argv[1], atoi(argv[2]), faults, &ops);
	if (!mock) {
		perror("mock");
		return 2;
	}
	if (faults & (MF_UAS | MF_UAS_HS)) {
		bot_init(&BOT, ops, mock, 0x83, 0x04, 0);
		BOT.timeout_cap_ms = 300;
		CHECK(uas_attach(&BOT, 0x01, 0x82, 0x83, 0x04,
				!(faults & MF_UAS_HS)) == 0, "uas attach");
	} else {
		bot_init(&BOT, ops, mock, 0x81, 0x02, 0);
	}
	if (argc > 5)
		BOT.max_bulk = atoi(argv[5]);
	r = bot_get_max_lun(&BOT);
	CHECK(r == 0, "max lun %d", r);
	CHECK(scsi_inquiry(&BOT, 0, &inq) == 0, "inquiry");
	fprintf(stderr, "INQUIRY: '%s' '%s' '%s' pdt=%d\n", inq.vendor, inq.product, inq.revision, inq.pdt);
	CHECK(scsi_wait_ready(&BOT, 0, 5000) == 0, "ready");
	CHECK(scsi_read_capacity(&BOT, 0, &nblocks, &bs) == 0, "capacity");
	fprintf(stderr, "capacity: %llu x %u\n", (unsigned long long)nblocks, bs);
	CHECK(bd_init(&BD, &BOT, 0, bs, nblocks, 256) == 0, "bd_init");

	V = mount_first_ntfs(NB_MOUNT_RW);
	if (!V)
		return 1;
	if (argc > 6 && strstr(argv[6], "reset")) {
		/* Windows left the journal unclean: read-only first, then the
		 * ntfsfix-style reset must give a writable volume */
		CHECK(nb_readonly_reason(V) == NB_RO_UNCLEAN, "expected unclean, got %d",
			nb_readonly_reason(V));
		CHECK(do_mkdir("x") == -EROFS, "unclean volume must be read-only");
		nb_umount(V);
		bd_invalidate(&BD);
		V = mount_first_ntfs(NB_MOUNT_RW_RESET_JOURNAL);
		if (!V)
			return 1;
		fprintf(stderr, "after journal reset: reason=%d log: %.300s\n",
			nb_readonly_reason(V), nb_log_text());
		cloud_test();
	}
	CHECK(nb_readonly_reason(V) == 0, "read-only reason %d\n%s", nb_readonly_reason(V), nb_log_text());
	if (argc > 6 && !strncmp(argv[6], "existing", 8)) {
		uint16_t n16[64];
		int nl = u16("ntfswriter_test", n16, 64);

		g_small = strstr(argv[6], "small") != NULL;
		CHECK(nb_mkdir(V, n16, 0, n16, nl) == 0, "mkdir prefix");
		strcpy(g_prefix, "ntfswriter_test");
	}
	if (argc > 6 && !strcmp(argv[6], "enospc")) {
		enospc_test();
		bd_free(&BD);
		mock_usb_close(mock);
		fprintf(stderr, failures ? "RESULT: %d FAILURES\n" : "RESULT: OK\n", failures);
		return failures != 0;
	}
	if (argc > 6 && !strcmp(argv[6], "scattered")) {
		scattered_test();
		bd_free(&BD);
		mock_usb_close(mock);
		fprintf(stderr, failures ? "RESULT: %d FAILURES\n" : "RESULT: OK\n", failures);
		return failures != 0;
	}
	if (argc > 6 && !strcmp(argv[6], "links")) {
		link_test();
		bd_free(&BD);
		mock_usb_close(mock);
		fprintf(stderr, failures ? "RESULT: %d FAILURES\n" : "RESULT: OK\n", failures);
		return failures != 0;
	}
	if (argc > 6 && !strcmp(argv[6], "hiber")) {
		hiber_test();
		bd_free(&BD);
		mock_usb_close(mock);
		fprintf(stderr, failures ? "RESULT: %d FAILURES\n" : "RESULT: OK\n", failures);
		return failures != 0;
	}
	if (argc > 6 && !strcmp(argv[6], "unplug")) {
		unplug_test(mock);
		bd_free(&BD);
		mock_usb_close(mock);
		fprintf(stderr, failures ? "RESULT: %d FAILURES\n" : "RESULT: OK\n", failures);
		return failures != 0;
	}
	nb_stats(V, &total, &freeb, &cl, &ver);
	fprintf(stderr, "volume: total=%lld free=%lld cluster=%d ver=%d\n",
		(long long)total, (long long)freeb, cl, ver);

	workload();
	nb_stats(V, &total, &freeb2, &cl, &ver);
	fprintf(stderr, "free after workload: %lld (used %lld)\n", (long long)freeb2,
		(long long)(freeb - freeb2));
	r = nb_umount(V);
	CHECK(r == 0, "umount %d", r);

	/* drop cached lines: the remount must read everything from "disk" */
	bd_invalidate(&BD);
	V = mount_first_ntfs(NB_MOUNT_RW);
	if (V) {
		verify_tree("after remount");
		check_flags("after remount");
		r = nb_umount(V);
		CHECK(r == 0, "umount 2: %d", r);
	}
	/* read-only mount must refuse writes */
	bd_invalidate(&BD);
	V = mount_first_ntfs(NB_MOUNT_RO);
	if (V) {
		CHECK(nb_readonly_reason(V) == NB_RO_REQUESTED, "ro reason");
		CHECK(do_mkdir("ro_test") == -EROFS, "mkdir on ro mount");
		CHECK(set_flags("flags/desktop.ini", 0) == -EROFS, "flags on ro mount");
		verify_tree("read-only");
		nb_umount(V);
	}

	write_expected();
	mock_usb_counters(mock, &cmds, &rw16, &resets, &injected);
	fprintf(stderr, "stats: scsi cmds=%llu rw16=%llu resets(dev)=%llu resets(host)=%u faults=%llu "
		"reads=%llu writes=%llu MBr=%llu MBw=%llu hits=%llu misses=%llu\n",
		(unsigned long long)cmds, (unsigned long long)rw16,
		(unsigned long long)resets, BOT.resets, (unsigned long long)injected,
		(unsigned long long)BD.cmd_reads, (unsigned long long)BD.cmd_writes,
		(unsigned long long)(BD.bytes_read >> 20),
		(unsigned long long)(BD.bytes_written >> 20),
		(unsigned long long)BD.cache_hits, (unsigned long long)BD.cache_misses);
	bd_free(&BD);
	mock_usb_close(mock);
	fprintf(stderr, failures ? "RESULT: %d FAILURES\n" : "RESULT: OK\n", failures);
	return failures ? 1 : 0;
}
