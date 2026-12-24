#!/bin/bash
# Builds the host test harness and runs every test.
# Needs: gcc, sfdisk, mkntfs/ntfsfix/ntfsresize/ntfsck (ntfs-3g tools, path
# /opt/ntfs3g-host by default), sleuthkit (fls/icat/fsstat), 7z, python3.
# The Windows-formatted images come from the dissect.ntfs sdist on PyPI
# (tests/_data/ntfs.bin.gz, ntfs-cloud.bin.gz), unpacked into $WINIMG.
set -e
cd "$(dirname "$0")"
make -j2 all
./test_blockdev
./run_matrix.sh
[ -f "${WINIMG:-/tmp/winimg}/ntfs.bin" ] && ./run_windows.sh || echo "(skipping Windows images: set WINIMG)"
# single situations: free space in small pieces, a hibernated volume, a drive that is pulled out
for m in scattered hiber unplug; do
  ./make_image.sh out/m.img 300 512 gpt > /dev/null 2>&1
  ./test_main out/m.img 512 0 out/exp_m 65536 $m > out/$m.log 2>&1 && echo "PASS $m" || { echo "FAIL $m"; grep FAIL out/$m.log; exit 1; }
done
rm -f out/m.img
# the engine program: protocol edge cases
python3 test_engine_fd.py ./engine_host
