#!/bin/bash
set -euo pipefail
# Runs the real pin pull request script against a local product repository and a recording gh.
project=$(cd "$(dirname "$0")/../../.." && pwd -P)
script="$project/src/dev/ci/pin-pr.sh"
mkdir -p "$project/.local/build/jobs"
work=$(mktemp -d "$project/.local/build/jobs/pin-pr.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
tag=e2fs-helpers-0123abcd
base="https://github.com/voyemu/voyemu-deps/releases/download/$tag"
mkdir -p "$work/bin" "$work/tag/src/app"
cat > "$work/bin/gh" << 'EOF'
#!/bin/bash
printf '%s\n' "$*" >> "$GH_LOG"
EOF
chmod +x "$work/bin/gh"
export PATH="$work/bin:$PATH" GH_LOG="$work/gh.log"
manifest() {
    printf '{\n    "schema": 1,\n    "e2fsprogs": {\n        "helpers": {\n            "linux-x64": {\n                "a9": {\n                    "url": "%s",\n                    "sha256": "%s"\n                }\n            }\n        }\n    },\n    "other": [\n        1\n    ]\n}\n' "$1" "$2"
}
manifest "$base/a9-linux-x64" bbbb > "$work/tag/src/app/toolchain.json"
git init -q --bare "$work/origin.git"
git init -q -b main "$work/product"
mkdir -p "$work/product/src/app"
manifest "https://github.com/voyemu/voyemu-deps/releases/download/e2fs-helpers-old/a9-linux-x64" aaaa > "$work/product/src/app/toolchain.json"
git -C "$work/product" add -A
git -C "$work/product" -c user.name=t -c user.email=t@example.invalid commit -q -m base
git -C "$work/product" remote add origin "$work/origin.git"
cd "$work/tag"
bash "$script" "$work/product" "$tag" .e2fsprogs.helpers
cmp <(manifest "$base/a9-linux-x64" bbbb) <(git -C "$work/origin.git" show "pins/$tag:src/app/toolchain.json")
[[ "$(git -C "$work/origin.git" log -1 --format=%s "pins/$tag")" == "Pin $tag" ]]
grep -q "^pr create --repo voyemu/voyemu --base main --head pins/$tag --title Pin $tag" "$work/gh.log"
echo "PASS pull request with the release pins"
# A product that already pins the release opens nothing.
git -C "$work/product" checkout -q main
git -C "$work/product" merge -q --ff-only "pins/$tag"
: > "$work/gh.log"
bash "$script" "$work/product" "$tag" .e2fsprogs.helpers | grep -q "already pins"
[[ ! -s "$work/gh.log" ]]
echo "PASS no change"
# A pin outside the release is refused.
manifest "https://example.invalid/a9" cccc > "$work/tag/src/app/toolchain.json"
if bash "$script" "$work/product" "$tag" .e2fsprogs.helpers > refused.log 2>&1; then
    echo "FAIL accepted a pin outside the release" >&2
    exit 1
fi
grep -q "outside the release" refused.log
echo "PASS foreign URL"
# A mirror release points the upstream pins of the product at its assets and adds the manifest.
sha=$(printf 'tool bytes' | sha256sum | cut -d' ' -f1)
origin=https://example.invalid/releases/tool-1.0.tar.gz
mkdir -p "$work/mirror-tag/src/app" "$work/mirror-tag/src/dev/mirror"
cp "$project/src/dev/mirror/switch.cmake" "$work/mirror-tag/src/dev/mirror/"
printf '{\n    "schema": 1,\n    "licenses": {},\n    "files": [\n        {"name": "%s-tool-1.0.tar.gz", "url": "%s", "sha256": "%s", "license": "MIT"}\n    ]\n}\n' \
    "$sha" "$origin" "$sha" > "$work/mirror-tag/src/app/mirror.json"
mirror_tag="mirror-$(sha256sum "$work/mirror-tag/src/app/mirror.json" | cut -c1-8)"
git -C "$work/product" checkout -q main
mkdir -p "$work/product/profiles/sample"
printf '{\n    "tool": {\n        "url": "%s",\n        "sha256": "%s"\n    }\n}\n' "$origin" "$sha" > "$work/product/profiles/sample/component.json"
git -C "$work/product" add -A
git -C "$work/product" -c user.name=t -c user.email=t@example.invalid commit -q -m upstream
: > "$work/gh.log"
cd "$work/mirror-tag"
# The workflow passes the product checkout as a path relative to the tag checkout.
bash "$script" ../product "$mirror_tag" mirror > /dev/null
git -C "$work/origin.git" show "pins/$mirror_tag:profiles/sample/component.json" |
    grep -qF "\"url\": \"https://github.com/voyemu/voyemu-deps/releases/download/$mirror_tag/$sha-tool-1.0.tar.gz\""
cmp src/app/mirror.json <(git -C "$work/origin.git" show "pins/$mirror_tag:src/app/mirror.json")
grep -q "^pr create --repo voyemu/voyemu --base main --head pins/$mirror_tag" "$work/gh.log"
echo "PASS mirror pins"
# A tag that is not the release of the manifest is refused.
if bash "$script" "$work/product" mirror-00000000 mirror > refused.log 2>&1; then
    echo "FAIL accepted a tag of another manifest" >&2
    exit 1
fi
grep -q "is not the release of src/app/mirror.json" refused.log
echo "PASS foreign mirror tag"
