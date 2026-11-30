/proc/boot/bin/devb-ram ram capacity=65536,address=0x86800000,nodinit blk devdir=/dev/ud,cache=512k qnx6 sync=optional &
qm_userdata_driver=$!
qm_userdata_wait=0
while [ "$qm_userdata_wait" -lt 100 ]; do
set -- /dev/ud/hd*
if [ "$#" -eq 1 ] && [ -b "$1" ]; then break; fi
kill -0 "$qm_userdata_driver" 2>/dev/null || { echo 'QSTORE FAIL userdata-driver'; exit 1; }
/bin/sleep 0.1; qm_userdata_wait=$((qm_userdata_wait+1))
done
[ "$#" -eq 1 ] && [ -b "$1" ] || { echo 'QSTORE FAIL userdata-device'; exit 1; }
qm_userdata_device=$1
VOYEMU_USERDATA_INITIALIZE=1 VOYEMU_USERDATA_DEVICE="$qm_userdata_device" LD_PRELOAD=/proc/boot/bin/Snapdragon.rgb /bin/ls
qm_userdata_initialize=$?
case "$qm_userdata_initialize" in
0) qm_bounded userdata-format /sbin/mkqnx6fs -q "$qm_userdata_device" || exit 1 ;;
1) ;;
*) echo 'QSTORE FAIL userdata-initialization'; exit 1 ;;
esac
qm_bounded userdata-mount /bin/mount -t qnx6 -o sync=optional "$qm_userdata_device" /var || exit 1
qm_bounded userdata-dirs /bin/mkdir -p /var/pps_persist /var/run /var/data || exit 1
qm_bounded userdata-mcu /bin/mkdir -p -m 0700 /var/voyemu-mcu || exit 1
qm_bounded userdata-data /bin/ln -sfP /var/data /data || exit 1
# The OEM setting service initializes its own update metadata on the first boot.
qm_bind_oem_update() {
[ ! -e /update ] && [ ! -L /update ] && [ ! -L /var/update ] || return 1
qm_bounded userdata-update-dir /bin/mkdir -p -m 0700 /var/update &&
qm_bounded userdata-update-link /bin/ln -sP /var/update /update
}
qm_bind_oem_update || { echo 'QSTORE FAIL userdata-update'; exit 1; }
VOYEMU_STARTUP_EXTENSION=1 LD_PRELOAD=/proc/boot/bin/Snapdragon.rgb /bin/ls || { echo 'QSTORE FAIL startup-extension'; exit 1; }
qm_ancestor_preload_present=${LD_PRELOAD+x}
qm_ancestor_preload=${LD_PRELOAD-}
. /log/startup-extension.sh || { echo 'QSTORE FAIL startup-hook'; exit 1; }
qm_extension_preload=${LD_PRELOAD-}
qm_render_preload="${qm_extension_preload:+$qm_extension_preload:}/proc/boot/bin/Snapdragon.rgb"
qm_observer_preload="${qm_extension_preload:+$qm_extension_preload:}/proc/boot/bin/qditest"
if [ "$qm_ancestor_preload_present" = x ]; then
export LD_PRELOAD="$qm_ancestor_preload"
else
unset LD_PRELOAD
fi
echo 'QSTORE READY root=ro userdata=persistent'
qm_setting_state() {
if [ ! -e "$1" ] && [ ! -L "$1" ] && [ ! -e "$2" ] && [ ! -L "$2" ]; then
echo fresh
elif [ -f "$1" ] && [ ! -L "$1" ] && [ ! -s "$1" ] && [ -f "$2" ] && [ ! -L "$2" ] &&
[ "$(/usr/bin/wc -c <"$2")" -eq 10 ]; then echo saved
else return 1
fi
}
qm_pid_matches() {
[ -f "$2" ] && [ ! -L "$2" ] && [ "$(/usr/bin/wc -c <"$2")" -eq "${#1}" ] && [ "$(/bin/cat "$2")" = "$1" ]
}
qm_ready() (
/bin/sleep "$2" &
qm_end=$!
trap '{ kill "$qm_end" || :; wait "$qm_end" || :; } 2>/dev/null' 0
while kill -0 "$1" && kill -0 "$qm_end"; do
/bin/grep -q FATAL: "$3" && return 1
if case "$4" in
pid) qm_pid_matches "$1" "$5";;
saved) /bin/grep -Fqx "QIP SETTING OEM-LOADED pid=$1" "$3";;
fresh) [ -f "$6" ] && [ ! -L "$6" ] && [ ! -s "$6" ] && qm_pid_matches "$1" "$5";;
*) return 1;;
esac && kill -0 "$1" && kill -0 "$qm_end"; then return 0; fi
/bin/sleep .05 || return 1
done 2>/dev/null
return 1
)
qm_owner_pid() {
qm_file=/log/run/$1.pid
qm_i=0
while [ "$qm_i" -lt 100 ]; do
qm_pid=$([ ! -f "$qm_file" ] || /bin/cat "$qm_file")
case "$qm_pid" in
''|0*|1|*[!0-9]*|???????????*) ;;
*) if kill -0 "$qm_pid" 2>/dev/null; then echo "$qm_pid"; return 0; fi;;
esac
/bin/sleep 0.1
qm_i=$((qm_i+1))
done
echo "QIP FAIL graphics-owner=$1" >&2
return 1
}
qm_sc() { VOYEMU_SUPERVISOR_CONFIG=$1 LD_PRELOAD=/proc/boot/bin/Snapdragon.rgb /bin/ls; }
qm_so() { VOYEMU_SUPERVISOR_CONFIG=owners VOYEMU_SUPERVISOR_PRELOAD=$qm_render_preload LD_PRELOAD=/proc/boot/bin/Snapdragon.rgb /bin/ls; }
qm_fail() { qm_sc abort;exit 1; }
qm_sc ensure
case $? in
0) ;;
2)
qm_bounded og /usr/bin/clusterboot -b gen
[ $? = 1 ]||qm_fail
qm_so||qm_fail
qm_sc ensure||qm_fail;;
*) qm_fail;;
esac
