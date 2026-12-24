/*
 * Makes a junction, a link to another folder, which only Windows does
 * otherwise. For a volume image without a partition table.
 *   usage: mkjunction IMAGE FOLDER TARGET        (TARGET as in C:\Users)
 * FOLDER is empty, or a new name in the top folder.
 *
 * Uses the desktop build of libntfs-3g (see make_image.sh), which reads
 * ordinary files; the engine's own copy leaves that part out.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "types.h"
#include "layout.h"
#include "volume.h"
#include "inode.h"
#include "dir.h"
#include "reparse.h"
#include "unistr.h"

int main(int argc, char **argv)
{
	ntfs_volume *vol;
	ntfs_inode *ni;
	char nt[512], buf[2048];
	ntfschar *name = NULL;
	le16 *d;
	int n, size, r;

	if (argc != 4)
		return 2;
	vol = ntfs_mount(argv[1], 0);
	if (!vol) {
		perror(argv[1]);
		return 1;
	}
	ni = ntfs_pathname_to_inode(vol, NULL, argv[2]);
	if (!ni && !strchr(argv[2], '/')) {
		ntfs_inode *top = ntfs_inode_open(vol, FILE_root);

		n = ntfs_mbstoucs(argv[2], &name);
		if (top && n > 0)
			ni = ntfs_create(top, const_cpu_to_le32(0), name, n, S_IFDIR);
		free(name);
		name = NULL;
		ntfs_inode_close(top);
	}
	snprintf(nt, sizeof(nt), "\\??\\%s", argv[3]);
	n = ntfs_mbstoucs(nt, &name);
	if (!ni || n < 0 || n > 400) {
		perror(argv[2]);
		return 1;
	}
	/* tag, length, 0; offset and length of the target and of the name to show; both texts */
	memset(buf, 0, sizeof(buf));
	*(le32 *)buf = IO_REPARSE_TAG_MOUNT_POINT;
	d = (le16 *)(buf + 8);
	d[1] = cpu_to_le16(n * 2);
	d[2] = cpu_to_le16(n * 2 + 2);
	d[3] = cpu_to_le16(0);
	memcpy(d + 4, name, n * 2);
	size = 8 + 8 + n * 2 + 2 + 2;
	((le16 *)buf)[2] = cpu_to_le16(size - 8);
	r = ntfs_set_ntfs_reparse_data(ni, buf, size, 0);
	if (r)
		perror("ntfs_set_ntfs_reparse_data");
	free(name);
	if (ntfs_inode_close(ni) || ntfs_umount(vol, FALSE)) {
		perror("closing");
		return 1;
	}
	return r != 0;
}
