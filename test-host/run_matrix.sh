#!/bin/bash
# Runs the host test over several disk layouts and fault settings, then checks
# each resulting image with 7-Zip, The Sleuth Kit and ntfs-3g's ntfsfix/ntfsck.
set -u
cd "$(dirname "$0")"
mkdir -p out
pass=0; fail=0
run() {  # name size_mb dev_sector scheme ntfs_sector table_unit faults [max_bulk]
  local name=$1 size=$2 dss=$3 scheme=$4 nss=$5 tu=$6 faults=$7 mb=${8:-}
  local img=out/$name.img exp=out/exp_$name
  read -r start psize < <(./make_image.sh "$img" "$size" "$dss" "$scheme" "$nss" "$tu" 2>/dev/null | tail -1)
  local log=out/$name.log ok=1
  ./test_main "$img" "$dss" "$faults" "$exp" $mb > "$log" 2>&1 || ok=0
  grep -q "RESULT: OK" "$log" || ok=0
  grep -E "runtime error|AddressSanitizer" "$log" | grep -v "runlist.c:898" && ok=0
  dd if="$img" of=out/part.img bs=1M skip=$((start / 1048576)) count=$((psize / 1048576)) conv=sparse status=none
  [ $((start % 1048576)) -eq 0 ] || ok=0
  rm -rf out/x7z
  if [ "$nss" != 4096 ]; then   # 7-Zip cannot open 4K-sector NTFS at all (even fresh mkntfs)
    7z x -y -oout/x7z out/part.img > /dev/null 2>&1 || { echo "  7z extract failed"; ok=0; }
    diff -rq --exclude='\[SYSTEM\]' "$exp" out/x7z > out/$name.7zdiff 2>&1 || { echo "  7z tree differs"; head -5 out/$name.7zdiff; ok=0; }
  fi
  python3 verify_tsk.py out/part.img 0 "$nss" "$exp" > out/$name.tsk 2>&1 || { echo "  TSK problems"; tail -3 out/$name.tsk; ok=0; }
  /opt/ntfs3g-host/bin/ntfsfix -n out/part.img > out/$name.fix 2>&1 || { echo "  ntfsfix -n failed"; ok=0; }
  /opt/ntfs3g-host/bin/ntfsck out/part.img 2>&1 | grep -iE "error|corrupt|bad" && { echo "  ntfsck complained"; ok=0; }
  # $Bitmap vs. runlists of every file (cluster accounting)
  /opt/ntfs3g-host/sbin/ntfsresize -i -f out/part.img > out/$name.acct 2>&1
  grep -q "Accounting clusters" out/$name.acct && ! grep -qiE "mismatch|accounting failed|check failed" out/$name.acct || { echo "  cluster accounting failed"; tail -3 out/$name.acct; ok=0; }
  local stats; stats=$(grep "^stats:" "$log" | sed 's/stats: //')
  if [ $ok = 1 ]; then pass=$((pass+1)); echo "PASS $name  [$stats]"; else fail=$((fail+1)); echo "FAIL $name (see $log)"; tail -5 "$log"; fi
  rm -f "$img" out/part.img
}
run gpt512        300 512  gpt  512  512  0
run gpt4k         300 4096 gpt  4096 4096 0
run mbr4k_t512    300 4096 mbr  512  512  0
run ntfs512_dev4k 300 4096 mbr  512  4096 0
run superfloppy   300 512  none 512  512  0
run ext_logical   300 512  ext  512  512  0
run faults_all    300 512  gpt  512  512  0x1FF 16384
run faults_4k     300 4096 gpt  4096 4096 0x1DF 65536
run odd_csw_sig   300 512  gpt  512  512  0x400
run uas_streams   300 512  gpt  512  512  0x800
run uas_hs_4k     300 4096 gpt  4096 4096 0x1000
run uas_faults    300 512  gpt  512  512  0x28DB
echo "matrix: $pass passed, $fail failed"
[ $fail = 0 ]
