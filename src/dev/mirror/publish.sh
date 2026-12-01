#!/bin/bash
# Publishes the files that fetch.sh wrote as the assets of the release TAG of REPO.
# Usage: publish.sh REPO TAG OUT
# Creates the release on the existing tag when it is missing and uploads each file of OUT that the
# release lacks or holds only partly uploaded, so a rerun after a failure or a rate limit completes
# the release. An asset that is already there must have the size, and when GitHub reports it the
# SHA-256, of the file in OUT.
# GH_TOKEN must allow writing releases of REPO.
set -euo pipefail
repo=${1:?repository required}
tag=${2:?release tag required}
out=${3:?file directory required}
[[ "$tag" =~ ^mirror-[0-9a-f]{8}$ ]] || { echo "Unexpected mirror tag $tag" >&2; exit 1; }
if ! gh release view "$tag" --repo "$repo" > /dev/null 2>&1; then
    gh release create "$tag" --repo "$repo" --verify-tag --latest=false --title "$tag" \
        --notes "Byte-for-byte mirror of the third-party files that Voyemu pins, listed in mirror.json (src/app/mirror.json of the tagged commit) with their upstream URLs, SHA-256 and licenses. NOTICE.md names the upstream URL, license and corresponding source of each asset; LICENSE-<id>.txt holds the license texts. Each asset is named by its SHA-256 and upstream file name. No OEM input."
fi
id=$(gh api "repos/$repo/releases/tags/$tag" --jq .id)
existing=$(gh api --paginate "repos/$repo/releases/$id/assets?per_page=100" \
    --jq '.[] | select(.state == "uploaded") | [.name, (.size | tostring), (.digest // "")] | @tsv')
uploaded=0
while read -r name; do
    file="$out/$name"
    size=$(stat -c %s "$file")
    row=$(awk -F'\t' -v n="$name" '$1 == n' <<< "$existing")
    if [[ -n "$row" ]]; then
        IFS=$'\t' read -r _ asset_size digest <<< "$row"
        [[ "$asset_size" == "$size" ]] || { echo "Published $name has $asset_size bytes, expected $size" >&2; exit 1; }
        if [[ -n "$digest" ]]; then
            [[ "$digest" == "sha256:$(sha256sum "$file" | cut -d' ' -f1)" ]] || { echo "Published $name differs" >&2; exit 1; }
        fi
        continue
    fi
    for attempt in 1 2 3 4 5 6; do
        if gh release upload "$tag" --repo "$repo" --clobber "$file"; then
            break
        fi
        (( attempt < 6 )) || { echo "Upload of $name failed" >&2; exit 1; }
        # A secondary rate limit of content creation clears within minutes.
        sleep $((60 * attempt))
    done
    uploaded=$((uploaded + 1))
    # Stay below the hourly limit of content-creating requests.
    sleep "${MIRROR_UPLOAD_PAUSE:-8}"
done < <(find "$out" -maxdepth 1 -type f -printf '%f\n' | LC_ALL=C sort)
echo "Uploaded $uploaded assets to $tag"
