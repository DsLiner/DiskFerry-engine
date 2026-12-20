#!/bin/bash
# Creates a partitioned disk image with one NTFS partition.
# usage: make_image.sh OUT SIZE_MB DEVICE_SECTOR SCHEME [NTFS_SECTOR] [TABLE_UNIT]
#   SCHEME: mbr | gpt | none (superfloppy) | ext (MBR extended + logical)
#   TABLE_UNIT: sector size used to write the partition table (default DEVICE_SECTOR)
# Prints "START_BYTES SIZE_BYTES" of the NTFS partition.
set -euo pipefail
OUT=$1; SIZE_MB=$2; DSS=$3; SCHEME=$4; NSS=${5:-$DSS}; TU=${6:-$DSS}
MKNTFS=${MKNTFS:-/opt/ntfs3g-host/sbin/mkntfs}
MB=$((1024 * 1024))
rm -f "$OUT" "$OUT.part"
truncate -s "${SIZE_MB}M" "$OUT"
START=$MB
case "$SCHEME" in
  none)
    START=0
    PSIZE=$((SIZE_MB * MB))
    ;;
  mbr)
    { echo "sector-size: $TU"; echo "label: dos"; echo "start=$((START / TU)), type=7"; } | sfdisk -q "$OUT"
    PSIZE=$(( (SIZE_MB - 1) * MB ))
    ;;
  ext)
    { echo "sector-size: $TU"; echo "label: dos"
      echo "start=$((MB / TU)), size=$((4 * MB / TU)), type=c"
      echo "start=$((8 * MB / TU)), type=5"
      echo "start=$((9 * MB / TU)), type=7"; } | sfdisk -q "$OUT"
    START=$((9 * MB))
    PSIZE=$(( (SIZE_MB - 9) * MB ))
    ;;
  gpt)
    { echo "sector-size: $TU"; echo "label: gpt"
      echo "start=$((START / TU)), size=$(( (SIZE_MB - 2) * MB / TU )), type=EBD0A0A2-B9E5-4433-87C0-68B6B72699C7, name=\"데이터\""; } | sfdisk -q "$OUT"
    PSIZE=$(( (SIZE_MB - 2) * MB ))
    ;;
esac
truncate -s "$PSIZE" "$OUT.part"
"$MKNTFS" -F -Q -q -s "$NSS" -p $((START / NSS)) -H 255 -S 63 -L "테스트볼륨" "$OUT.part"
dd if="$OUT.part" of="$OUT" bs=1M seek=$((START / MB)) conv=notrunc,sparse status=none
rm -f "$OUT.part"
echo "$START $PSIZE"
