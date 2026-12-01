#!/bin/bash
# Downloads the files and license texts of a mirror manifest and checks each SHA-256.
# Usage: fetch.sh MANIFEST OUT
# OUT receives every non-empty file under its asset name, LICENSE-<id>.txt for each license of the
# manifest, NOTICE.md with the upstream URL, license and source of each asset, the manifest as
# mirror.json and SHA256SUMS. Gitiles serves a ?format=TEXT file as base64 of its pinned bytes, so
# such a file is decoded before the check. GitHub refuses empty release assets: an empty file is
# checked but not written, and loaders create empty pinned files without a download.
set -euo pipefail
manifest=${1:?manifest required}
out=${2:?output directory required}
empty=e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855
downloader="$(cd "$(dirname "$0")/../toolchains" && pwd -P)/pinned-download.cmake"
mkdir -p "$out"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Every file goes through the shared pinned download, which retries transient failures, HTTP 429 and
# server errors such as the 618 of busy GitHub downloads. It checks the SHA-256 itself except for a
# gitiles text file, whose base64 is decoded here first.
fetch() {
    local url=$1 sha=$2 target=$3 header=()
    [[ "$url" == https://* ]] || { echo "Not an HTTPS URL: $url" >&2; return 1; }
    [[ "$url" != https://ghcr.io/v2/homebrew/core/* ]] || header=("-DHEADER=Authorization: Bearer QQ==")
    rm -f "$work/download"
    if [[ "$url" == https://android.googlesource.com/* && "$url" == *'?format=TEXT' ]]; then
        # Gitiles throttles bursts of blob requests from one runner.
        sleep "${MIRROR_GITILES_PAUSE:-1}"
        cmake "-DURL=$url" -DSHA256= "-DFILE=$work/encoded" -P "$downloader"
        base64 -d < "$work/encoded" > "$work/download"
    else
        cmake "-DURL=$url" "-DSHA256=$sha" "-DFILE=$work/download" "${header[@]}" -P "$downloader"
    fi
    local actual
    actual=$(sha256sum "$work/download" | cut -d' ' -f1)
    [[ "$actual" == "$sha" ]] || { echo "SHA-256 mismatch for $url: $actual, pinned $sha" >&2; return 1; }
    mv "$work/download" "$target"
}

while IFS=$'\t' read -r id url sha; do
    [[ "$id" =~ ^[A-Za-z0-9.+-]+$ ]] || { echo "Invalid license id $id" >&2; exit 1; }
    fetch "$url" "$sha" "$out/LICENSE-$id.txt"
done < <(jq -r '.licenses | to_entries[] | [.key, .value.url, .value.sha256] | @tsv' "$manifest")

{
    echo "# Mirrored third-party files"
    echo
    echo "Each asset is a byte-for-byte copy of its upstream file, named by its SHA-256 and upstream file name. LICENSE-<id>.txt holds the text of each license; the archives keep their own notices. For a binary under a copyleft license, the source column names where its upstream publisher offers the corresponding source. Empty files are not published; Voyemu creates them without a download."
    echo
    echo "| Asset | Upstream URL | License | Source |"
    echo "| --- | --- | --- | --- |"
} > "$out/NOTICE.md"
while IFS=$'\t' read -r name url sha license source; do
    [[ "$name" =~ ^[0-9a-f]{64}-[A-Za-z0-9._-]+$ && "$name" == "$sha-"* ]] || { echo "Invalid asset name $name" >&2; exit 1; }
    if [[ "$sha" == "$empty" ]]; then
        fetch "$url" "$sha" "$work/empty"
    elif [[ -f "$out/$name" ]]; then
        # Another upstream URL of the same file: check it, keep one asset.
        fetch "$url" "$sha" "$work/same"
    else
        fetch "$url" "$sha" "$out/$name"
    fi
    printf '| %s | %s | %s | %s |\n' "$name" "$url" "$license" "$source" >> "$out/NOTICE.md"
done < <(jq -r '.files[] | [.name, .url, .sha256, .license, (.source // "")] | @tsv' "$manifest")
cp "$manifest" "$out/mirror.json"
(cd "$out" && find . -maxdepth 1 -type f ! -name SHA256SUMS -printf '%f\n' | LC_ALL=C sort | xargs -d '\n' sha256sum > SHA256SUMS)
echo "Fetched $(($(wc -l < "$out/SHA256SUMS") - 1)) files into $out"
