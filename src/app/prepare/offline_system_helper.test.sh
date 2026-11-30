#!/bin/bash
set -euo pipefail
[[ $# == 5 ]] || exit 2
helper="$1"; mke2fs="$2"; debugfs="$3"; e2fsck="$4"; work="$5"
mkdir -p "$work"
hash() { shasum -a 256 "$1" | awk '{print $1}'; }
blocks=6144
offset=4096
extent=$((blocks * 4096))
# An ext4 filesystem in the shape of an API30 system image: no journal, resize inode or flex_bg,
# few groups and inodes, deduplicated blocks shared by two files.
slice="$work/fixture.ext4"
truncate -s $((4096 * 4096)) "$slice"
printf "[fs_types]\n\tdefault = {\n\t}\n" > "$work/mke2fs.conf"
MKE2FS_CONFIG="$work/mke2fs.conf" "$mke2fs" -q -F -T default -b 4096 -g 2048 -N 128 -I 256 \
    -O ^has_journal,^resize_inode,^flex_bg,^metadata_csum,^64bit,uninit_bg,extent,ext_attr,dir_nlink,extra_isize,huge_file "$slice" 4096
head -c 4096 /dev/zero | tr '\000' S > "$work/shared.bin"
printf 'ro.a=1\n' > "$work/old.prop"
cat > "$work/fixture.cmd" <<EOF
mkdir /system
mkdir /system/bin
mkdir /system/emptydir
write $work/shared.bin /system/bin/shared1
write $work/shared.bin /system/bin/shared2
write $work/old.prop /system/build.prop
write $work/old.prop /system/old
EOF
"$debugfs" -w -f "$work/fixture.cmd" "$slice" >/dev/null 2>&1
first="$("$debugfs" -R 'bmap /system/bin/shared1 0' "$slice" 2>/dev/null)"
second="$("$debugfs" -R 'bmap /system/bin/shared2 0' "$slice" 2>/dev/null)"
[[ "$first" =~ ^[0-9]+$ && "$second" =~ ^[0-9]+$ && "$first" != "$second" ]]
# The second file maps the block of the first; its own block is freed.
"$debugfs" -w -R "sif /system/bin/shared2 block[5] $first" "$slice" >/dev/null 2>&1
"$debugfs" -w -R "freeb $second" "$slice" >/dev/null 2>&1
"$debugfs" -w -R 'feature shared_blocks' "$slice" >/dev/null 2>&1
# debugfs frees the block in the bitmap only; e2fsck repairs the free counts and keeps the sharing.
"$e2fsck" -fy "$slice" >/dev/null 2>&1 || true
"$e2fsck" -fn "$slice" >/dev/null
[[ "$("$debugfs" -R 'bmap /system/bin/shared2 0' "$slice" 2>/dev/null)" == "$first" ]]
image="$work/image.img"
truncate -s $((offset + extent + 4096)) "$image"
dd if="$slice" of="$image" bs=4096 seek=1 conv=notrunc status=none
printf prefix | dd of="$image" conv=notrunc status=none
printf suffix | dd of="$image" bs=4096 seek=$((1 + blocks)) conv=notrunc status=none
original="$(hash "$image")"
cp "$image" "$work/pristine.img"
head -c 10000 /dev/urandom > "$work/lib.so"
printf 'ro.a=2\nro.b=3\n' > "$work/new.prop"
label=u:object_r:system_file:s0
{
    printf 'voyemu-offline-system\t1\n'
    printf 'grow\t%s\n' "$blocks"
    printf 'dir\t/system/bin\t0751\t0\t2000\t%s\n' "u:object_r:system_bin_file:s0"
    printf 'dir\t/system/lib64\t0755\t0\t0\t%s\n' "u:object_r:system_lib_file:s0"
    printf 'file\t/system/lib64/lib.so\t0644\t0\t0\t%s\t%s\t%s\n' "u:object_r:system_lib_file:s0" "$(hash "$work/lib.so")" "$work/lib.so"
    printf 'file\t/system/build.prop\t0600\t1000\t1000\t%s\t%s\t%s\n' "$label" "$(hash "$work/new.prop")" "$work/new.prop"
    printf 'remove\t/system/bin/shared2\n'
    printf 'remove\t/system/old\n'
    printf 'remove\t/system/emptydir\n'
} > "$work/manifest"
manifest="$(hash "$work/manifest")"
reject() { if "$helper" "$@" 2>/dev/null; then echo 'unexpected success' >&2; exit 1; fi; [[ "$(hash "$image")" == "$original" ]]; }
zero=0000000000000000000000000000000000000000000000000000000000000000
reject "$image" "$zero" "$offset" "$extent" "$work/manifest" "$manifest"
reject "$image" "$original" "$offset" "$extent" "$work/manifest" "$zero"
reject "$image" "$original" 100 "$extent" "$work/manifest" "$manifest"
reject "$image" "$original" "$offset" $((extent - 4096)) "$work/manifest" "$manifest"
ln "$image" "$work/alias.img"
reject "$image" "$original" "$offset" "$extent" "$work/manifest" "$manifest"
rm "$work/alias.img"
ln -s "$image" "$work/link.img"
reject "$work/link.img" "$original" "$offset" "$extent" "$work/manifest" "$manifest"
rm "$work/link.img"
# Entries are checked before any write: a source that differs from its pin, a relative path,
# a misplaced grow, a label outside the context syntax, a .. component and a relative source.
single() { printf 'voyemu-offline-system\t1\n'; printf "$@"; printf '\n'; }
single 'file\t/system/x\t0644\t0\t0\t%s\t%s\t%s' "$label" "$zero" "$work/lib.so" > "$work/bad1"
single 'remove\tsystem/old' > "$work/bad2"
single 'remove\t/system/old\ngrow\t9000' > "$work/bad3"
single 'dir\t/system/x\t0755\t0\t0\tsystem_file' > "$work/bad4"
single 'dir\t/system/../x\t0755\t0\t0\t%s' "$label" > "$work/bad5"
single 'file\t/system/x\t0644\t0\t0\t%s\t%s\tlib.so' "$label" "$(hash "$work/lib.so")" > "$work/bad6"
for bad in "$work"/bad[1-6]; do
    reject "$image" "$original" "$offset" "$extent" "$bad" "$(hash "$bad")"
done
out="$("$helper" "$image" "$original" "$offset" "$extent" "$work/manifest" "$manifest")"
[[ "$out" == "blocks=$blocks "* ]]
[[ "$(dd if="$image" bs=6 count=1 status=none)" == prefix ]]
[[ "$(dd if="$image" bs=4096 skip=$((1 + blocks)) count=1 status=none | head -c 6)" == suffix ]]
dd if="$image" of="$slice" bs=4096 skip=1 count="$blocks" status=none
"$e2fsck" -fn "$slice" >/dev/null
inode_stat() { "$debugfs" -R "stat $1" "$slice" 2>/dev/null; }
expect() {
    local s; s="$(inode_stat "$1")"
    [[ "$s" == *"Mode:  $2"* && "$s" =~ User:\ +$3\ +Group:\ +$4[^0-9] && "$s" == *"$5"* ]] || { echo "metadata of $1 differs" >&2; exit 1; }
}
expect /system/bin 0751 0 2000 u:object_r:system_bin_file:s0
expect /system/lib64 0755 0 0 u:object_r:system_lib_file:s0
expect /system/lib64/lib.so 0644 0 0 u:object_r:system_lib_file:s0
expect /system/build.prop 0600 1000 1000 "$label"
cmp <("$debugfs" -R 'cat /system/lib64/lib.so' "$slice" 2>/dev/null) "$work/lib.so"
cmp <("$debugfs" -R 'cat /system/build.prop' "$slice" 2>/dev/null) "$work/new.prop"
cmp <("$debugfs" -R 'cat /system/bin/shared1' "$slice" 2>/dev/null) "$work/shared.bin"
[[ "$("$debugfs" -R 'testb '"$first" "$slice" 2>/dev/null)" == *"marked in use"* ]]
for gone in /system/bin/shared2 /system/old /system/emptydir; do
    [[ "$(inode_stat "$gone")" != *Inode:* ]]
done
features="$("$debugfs" -R 'feature' "$slice" 2>/dev/null)"
[[ "$features" == *shared_blocks* ]]
# The same inputs give the same bytes.
cp "$work/pristine.img" "$work/again.img"
"$helper" "$work/again.img" "$original" "$offset" "$extent" "$work/manifest" "$manifest" >/dev/null
[[ "$(hash "$work/again.img")" == "$(hash "$image")" ]]
# A repeated run sees a changed image and a removed path.
patched="$(hash "$image")"
reject_patched() { if "$helper" "$@" 2>/dev/null; then echo 'unexpected success' >&2; exit 1; fi; }
reject_patched "$image" "$original" "$offset" "$extent" "$work/manifest" "$manifest"
[[ "$(hash "$image")" == "$patched" ]]
# Writes that break the filesystem rules stop the helper: a removed directory with children,
# a file entry on a hard-linked file and a path below a missing parent.
for bad in 'remove\t/system/bin' 'dir\t/system/missing/x\t0755\t0\t0\tu:object_r:a:s0'; do
    cp "$work/pristine.img" "$work/bad.img"
    printf "voyemu-offline-system\t1\n$bad\n" > "$work/bad"
    reject_patched "$work/bad.img" "$original" "$offset" "$extent" "$work/bad" "$(hash "$work/bad")"
done
cp "$work/pristine.img" "$work/bad.img"
dd if="$work/bad.img" of="$slice" bs=4096 skip=1 count=4096 status=none
"$debugfs" -w -R 'ln /system/old /system/bin/old' "$slice" >/dev/null 2>&1
"$debugfs" -w -R 'sif /system/old links_count 2' "$slice" >/dev/null 2>&1
dd if="$slice" of="$work/bad.img" bs=4096 seek=1 conv=notrunc status=none
printf 'voyemu-offline-system\t1\nfile\t/system/old\t0644\t0\t0\t%s\t%s\t%s\n' "$label" "$(hash "$work/new.prop")" "$work/new.prop" > "$work/bad"
reject_patched "$work/bad.img" "$(hash "$work/bad.img")" "$offset" "$extent" "$work/bad" "$(hash "$work/bad")"
echo 'offline system helper tests passed'
