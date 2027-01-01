#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Make the interlaced H.264 test streams and their job files in work/streams.
#   fields_*  generated.  The motion of the bottom field starts at a multiple of 256 bytes
#             only for some sizes (fields_640), so there are others as well.
#   the rest  JVT conformance streams, downloaded from FFmpeg's test suite.  MR9_BT_B has
#             long-term references.
# Then: scripts/jobs.sh out/open_vcn.bin own $(scripts/mkstreams_interlaced.sh)
S="$(cd "$(dirname "$0")" && pwd)"; mkdir -p "$S/../work/streams" && cd "$S/../work/streams" || exit 1
URL=https://fate-suite.ffmpeg.org/h264-conformance

# fields <name> <size of a field> [option of FFmpeg...]
# Only spatial direct blocks stay valid in mkpaff.py.
fields() {
  local name=fields_$1 size=$2
  shift 2
  ffmpeg -v error -y -f lavfi -i "testsrc2=size=$size:rate=50,noise=alls=12:allf=t" \
    -frames:v 14 -pix_fmt yuv420p -c:v libx264 -threads 1 -profile:v high -coder 0 -qp 28 \
    -refs 3 -bf 2 "$@" -bsf:v h264_mp4toannexb \
    -x264-params "scenecut=0:weightp=0:weightb=0:b-adapt=0:b-pyramid=0:direct=spatial" \
    -f h264 "$name.tmp" &&
    python3 "$S/mkpaff.py" "$name.tmp" "$name.h264" &&
    python3 "$S/mkjob.py" "$name.h264" "$name.job" >&2 && echo "$name"
  rm -f "$name.tmp"
}

# jvt <file> <sha256>
jvt() {
  local name=${1%.*}
  [ -s "$name.h264" ] || curl -sfL -o "$name.h264" "$URL/$1"
  echo "$2  $name.h264" | sha256sum -c --quiet >&2 &&
    python3 "$S/mkjob.py" "$name.h264" "$name.job" >&2 && echo "$name"
}

fields 640 640x240
fields 720 720x240
fields 720_l31 720x240 -level 3.1
fields 352 352x144
fields 352_l40 352x144 -level 4.0
jvt CAFI1_SVA_C.264 e29f14280edf5d10ad9857efc43114d829ed692dd156abf61bd68b2ab8f43d37
jvt CAPAMA3_Sand_F.264 a6490cfa63b5a3a8ce7e0a9d64af5dc2b32a1e66d2f0630bbcb182dceeef336c
jvt camp_mot_fld0_full.26l 2ff34d3b7fa25106dda248350730de340beeb32c94ed2028eb610dfeea377499
jvt CVNLFI2_Sony_H.jsv 448ea665fe7f81f1d2d76a53e75b34448d09d7df0c1c40ee154f85cd0e625468
jvt MR9_BT_B.h264 dd2712e64c602bfd5b79b1eff6ac9ed5826bd3619b0d70653850768ab95c4817
jvt CVPA1_TOSHIBA_B.264 23c2b3299efed3475956b0f7e6a098387ceba1cf3f0b17aff8906daadaf09dc3
jvt CVMANL1_TOSHIBA_B.264 22342adae9a2c629aca85f348f76b5852b4f2cc17b1bc212546fd4102b0d37c4
jvt CVSE3_Sony_H.jsv abe5743d9ee4e94fed9f203b6eaec147a0654c865407dd1b27a18917f141f827
jvt CVMA1_Sony_D.jsv f5268668039ae7bf115702643a0dabe11d94b752288afb245a0ab1caf34c73eb
jvt Sharp_MP_Field_1_B.jvt 19f22b627c6da7d075efc552c0b0d04429375f4ac7317b357175684d7c91ca19
