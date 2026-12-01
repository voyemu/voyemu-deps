#!/bin/sh
# The Passion runtime replaces slay, which no Passion image carries, with qm_slay: it stops every
# process whose pidin name matches and leaves the others alone.
set -eu
source=$1
work=$(mktemp -d "${TMPDIR:-/tmp}/voyemu-passion-runtime.XXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
cat > "$work/pidin" <<'PIDIN'
#!/bin/sh
[ "$1" = -F ] && [ "$2" = '%a %N' ] || exit 2
printf '%s\n' '1 /proc/boot/procnto-smp-instr' '42 /bin/message_center' '43 /usr/bin/msg_center_test' \
    '44 message_center' '45 /usr/bin/ic_service'
PIDIN
chmod 700 "$work/pidin"
grep '^qm_slay()' "$source" > "$work/slay"
[ "$(wc -l < "$work/slay")" -eq 1 ]
! grep -q '/bin/slay\|head ' "$source"
(
    qm_pidin=$work/pidin
    kill() { printf '%s\n' "$@" >> "$work/killed"; }
    . "$work/slay"
    qm_slay message_center
)
[ "$(cat "$work/killed")" = "$(printf '42\n44')" ]
echo "Passion runtime slay fallback passed"
