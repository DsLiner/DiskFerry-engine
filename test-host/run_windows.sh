#!/bin/bash
# Volumes formatted by Windows (test images from the dissect.ntfs project):
#  - ntfs-cloud.bin: OneDrive folders, left unclean by Windows -> must open
#    read-only, then writable after the ntfsfix-style journal reset; existing
#    files must be untouched.
#  - ntfs.bin: tiny volume with a compressed root folder -> out-of-space
#    handling. Plus a tiny uncompressed mkntfs volume for the up-front ENOSPC.
set -u
cd "$(dirname "$0")"
W=${WINIMG:-/tmp/winimg}
ok=1
acct() { /opt/ntfs3g-host/sbin/ntfsresize -i -f "$1" > out/acct.log 2>&1
  grep -q "Accounting clusters" out/acct.log && ! grep -qiE "mismatch|accounting failed" out/acct.log; }

cp "$W/ntfs-cloud.bin" out/wcloud.img
rm -rf out/orig7z out/after7z; 7z x -y -oout/orig7z out/wcloud.img > /dev/null 2>&1
./test_main out/wcloud.img 512 0 out/exp_wcloud 65536 existing-reset > out/wcloud.log 2>&1 && grep -q "RESULT: OK" out/wcloud.log || { echo "FAIL wcloud test"; ok=0; }
7z x -y -oout/after7z out/wcloud.img > /dev/null 2>&1
diff -rq out/exp_wcloud out/after7z/ntfswriter_test > /dev/null || { echo "FAIL wcloud 7z new tree"; ok=0; }
diff -rq --exclude='\[SYSTEM\]' --exclude=ntfswriter_test out/orig7z out/after7z > /dev/null || { echo "FAIL wcloud: existing files changed"; ok=0; }
python3 verify_tsk.py out/wcloud.img 0 512 out/exp_wcloud ntfswriter_test > out/wcloud.tsk || { echo "FAIL wcloud TSK"; ok=0; }
acct out/wcloud.img || { echo "FAIL wcloud accounting"; ok=0; }
[ $ok = 1 ] && echo "PASS windows-unclean (journal reset, OneDrive volume): $(cat out/wcloud.tsk)"

cp "$W/ntfs.bin" out/wsmall.img
./test_main out/wsmall.img 512 0 out/exp_ws 65536 enospc > out/wsmall.log 2>&1 && grep -q "RESULT: OK" out/wsmall.log || { echo "FAIL wsmall enospc"; ok=0; }
acct out/wsmall.img || { echo "FAIL wsmall accounting"; ok=0; }
grep -q "enospc:" out/wsmall.log && echo "PASS windows-compressed-root ENOSPC: $(grep enospc: out/wsmall.log | head -1)"

./make_image.sh out/tiny.img 12 512 gpt > /dev/null 2>&1
./test_main out/tiny.img 512 0 out/exp_t 65536 enospc > out/tiny.log 2>&1 && grep -q "RESULT: OK" out/tiny.log || { echo "FAIL tiny enospc"; tail -3 out/tiny.log; ok=0; }
dd if=out/tiny.img of=out/tinyp.img bs=1M skip=1 count=10 status=none
acct out/tinyp.img || { echo "FAIL tiny accounting"; ok=0; }
grep -q "enospc:" out/tiny.log && echo "PASS tiny uncompressed ENOSPC: $(grep enospc: out/tiny.log | head -1)"
rm -f out/*.img
[ $ok = 1 ] && echo "windows: all passed"
[ $ok = 1 ]
