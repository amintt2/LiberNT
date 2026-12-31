#!/bin/sh
#
# PROJECT:     LiberNT NTFS tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Fail each disk write while a sparse file leaves its record and check the volume with NTFS-3G
# COPYRIGHT:   Copyright 2026 LiberNT
#
# usage: sparse_promotion.sh ntfslib_fuse test mkntfs [ntfsfix ntfsinfo ntfscat]
set -eu
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
printf seed > "$work/payload"
long=$(printf '%0240d' 0)
for size in empty seed crowded; do
    base=$work/$size.img
    truncate -s 48M "$base"
    "$3" -FQ -c 4096 -L SPARSE "$base" >/dev/null 2>&1
    "$1" --create-file "$base" /first >/dev/null
    "$1" --create-dir "$base" /dir >/dev/null
    "$1" --link "$base" /first /dir/second >/dev/null
    if [ $size != empty ]; then
        "$1" --write "$base" /first 0 "$work/payload" >/dev/null
        "$1" --write "$base" /first:s 0 "$work/payload" >/dev/null
    else
        "$1" --write "$base" /first:s 0 "$work/payload" >/dev/null
        "$1" --truncate "$base" /first:s 0 >/dev/null
    fi
    # the names leave no room in the record, so the data runs need an attribute list
    if [ $size = crowded ]; then
        "$1" --link "$base" /first "/$long" >/dev/null
    fi
    "$1" --set-sparse "$base" /first 1 >/dev/null
    for mode in write unaligned grow full; do
        for stream in "" s; do
            # a named stream cannot leave a record as full as this one, sparse or not
            [ $size$stream != crowdeds ] || continue
            cp --sparse=always "$base" "$work/test"
            "$2" "$work/test" $mode $stream
            [ $# -ge 6 ] || continue
            "$4" -n "$work/test" > "$work/fix" 2>&1 || { cat "$work/fix"; exit 1; }
            "$5" -fvF /first "$work/test" > "$work/info" 2>&1 || { cat "$work/info"; exit 1; }
            grep -q SPARSE "$work/info"
            if [ -n "$stream" ]; then
                "$6" -n s "$work/test" /first > "$work/theirs"
            else
                "$6" "$work/test" /first > "$work/theirs"
                "$1" --cat "$work/test" /first > "$work/ours"
                cmp "$work/ours" "$work/theirs"
            fi
            [ "$(wc -c < "$work/theirs")" -ge 16777216 ]
        done
    done
done
