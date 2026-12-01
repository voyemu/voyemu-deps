#!/bin/bash
set -euo pipefail
# Runs the real mirror fetch script against a manifest of fixture URLs served by a recording curl.
project=$(cd "$(dirname "$0")/../../.." && pwd -P)
script="$project/src/dev/mirror/fetch.sh"
mkdir -p "$project/.local/build/jobs"
work=$(mktemp -d "$project/.local/build/jobs/mirror-fetch.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/bin" "$work/served"
cat > "$work/bin/curl" << 'EOF'
#!/bin/bash
# Serves $SERVED/<SHA-1 of the URL> and records each URL.
output= url=
while (( $# )); do
    case "$1" in
        --output) output=$2; shift ;;
        -H) shift ;;
        https://*) url=$1 ;;
    esac
    shift
done
printf '%s\n' "$url" >> "$CURL_LOG"
cp "$SERVED/$(printf %s "$url" | sha1sum | cut -d' ' -f1)" "$output"
EOF
chmod +x "$work/bin/curl"
export PATH="$work/bin:$PATH" SERVED="$work/served" CURL_LOG="$work/curl.log" MIRROR_GITILES_PAUSE=0
serve() { printf '%s' "$2" > "$work/served/$(printf %s "$1" | sha1sum | cut -d' ' -f1)"; }
sha() { printf '%s' "$1" | sha256sum | cut -d' ' -f1; }
tool=https://example.invalid/releases/tool-1.0.tar.gz
blob='https://android.googlesource.com/platform/build/+/0123/target/m4?format=TEXT'
again=https://example.invalid/other/tool-1.0.tar.gz
empty='https://android.googlesource.com/platform/build/+/0123/MODULE_LICENSE_MIT?format=TEXT'
license=https://example.invalid/spdx/MIT.txt
serve "$tool" "tool bytes"
serve "$again" "tool bytes"
serve "$blob" "$(printf 'm4 bytes' | base64)"
serve "$empty" ""
serve "$license" "MIT text"
manifest() {
    cat << EOF
{
    "schema": 1,
    "licenses": {"MIT": {"url": "$license", "sha256": "$(sha "MIT text")"}},
    "files": [
        {"name": "$(sha "tool bytes")-tool-1.0.tar.gz", "url": "$tool", "sha256": "$1", "license": "MIT"},
        {"name": "$(sha "tool bytes")-tool-1.0.tar.gz", "url": "$again", "sha256": "$(sha "tool bytes")", "license": "MIT"},
        {"name": "$(sha "m4 bytes")-m4", "url": "$blob", "sha256": "$(sha "m4 bytes")", "license": "MIT", "source": "https://example.invalid/m4-src"},
        {"name": "$(sha "")-MODULE_LICENSE_MIT", "url": "$empty", "sha256": "$(sha "")", "license": "MIT"}
    ]
}
EOF
}
manifest "$(sha "tool bytes")" > "$work/mirror.json"
bash "$script" "$work/mirror.json" "$work/out" > /dev/null
cmp <(printf 'tool bytes') "$work/out/$(sha "tool bytes")-tool-1.0.tar.gz"
echo "PASS file named by its SHA-256 and upstream file name"
cmp <(printf 'm4 bytes') "$work/out/$(sha "m4 bytes")-m4"
echo "PASS gitiles text decoded to the pinned bytes"
[[ ! -e "$work/out/$(sha "")-MODULE_LICENSE_MIT" ]] && grep -qF "$empty" "$work/curl.log"
echo "PASS empty file checked and not published"
grep -qF "$again" "$work/curl.log"
[[ $(find "$work/out" -name '*-tool-1.0.tar.gz' | wc -l) == 1 ]]
echo "PASS second upstream URL of a file checked, one asset"
cmp <(printf 'MIT text') "$work/out/LICENSE-MIT.txt"
grep -qF "| $(sha "m4 bytes")-m4 | $blob | MIT | https://example.invalid/m4-src |" "$work/out/NOTICE.md"
cmp "$work/mirror.json" "$work/out/mirror.json"
(cd "$work/out" && sha256sum --quiet -c SHA256SUMS)
echo "PASS license text, notice, manifest and checksums"
# The upstream host now serves other bytes for the pinned file.
serve "$tool" "other bytes"
if bash "$script" "$work/mirror.json" "$work/mismatch" > "$work/mismatch.log" 2>&1; then
    echo "FAIL accepted a file that differs from its SHA-256" >&2
    exit 1
fi
grep -q "SHA-256 mismatch for $tool" "$work/mismatch.log"
echo "PASS SHA-256 mismatch"
