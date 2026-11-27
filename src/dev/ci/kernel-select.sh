#!/bin/bash
# Run from the checkout root before installing or building kernel inputs.
set -euo pipefail
if [[ "$GITHUB_REF_TYPE" == tag ]]; then
    [[ "$GITHUB_REF_NAME" =~ ^kernel-(qinggan-(09|11)|passion)(-(x86_64))?-([0-9a-f]{8})$ ]] || { echo "Unexpected tag $GITHUB_REF_NAME" >&2; exit 1; }
    kernel=${BASH_REMATCH[1]}
    abi=${BASH_REMATCH[4]}
else
    kernel=$INPUT_KERNEL
    abi=${INPUT_ABI:-}
fi
case "$kernel" in
    qinggan-09) platform=qinggan09 ;;
    qinggan-11) platform=qinggan11 ;;
    passion) platform=passion ;;
    *) echo "Unknown kernel $kernel" >&2; exit 1 ;;
esac
kernel_pin() {
    local definition=$1 query=$2 index=${3:-} result status
    if [[ ! -r "$definition" ]]; then
        printf 'Cannot read kernel pins: %s\n' "$definition" >&2
        return 2
    fi
    if result=$(cmake -DDEFINITION="$definition" -DPLATFORM="$platform" -DABI="$abi" -DINDEX="$index" -DQUERY="$query" -P src/dev/ci/kernel-pin.cmake); then
        # Keep the selector statuses for an unavailable field and a JSON error.
        [[ "$result" == value:* ]] || return 4
        printf '%s' "${result#value:}"
    else
        status=$?
        if (( status == 1 )); then
            return 5
        fi
        return "$status"
    fi
}
# Images of the ABI of the base recipe are released as kernel-NAME, images of another ABI as
# kernel-NAME-ABI. A variant recipe builds for the ABIs of its base recipe.
recipe="profiles/common-$kernel/components/kernel/component.json"
kind=$(kernel_pin "$recipe" kind)
if [[ "$kind" == development-kernel-variant ]]; then
    recipe="profiles/$(kernel_pin "$recipe" base)/components/kernel/component.json"
fi
release_abi=$(kernel_pin "$recipe" abi)
abi=${abi:-$release_abi}
[[ "$abi" =~ ^(arm64-v8a|x86_64)$ ]] || { echo "Unknown ABI $abi" >&2; exit 1; }
name=$kernel
if [[ "$abi" != "$release_abi" ]]; then
    name=$kernel-$abi
fi
# Every development kernel of this ABI that a profile of the platform pins, for the profile or one
# of its build targets, must be this one.
pins=()
for definition in profiles/*/profile.json; do
    count=$(kernel_pin "$definition" count)
    for ((index = 0; index < count; index++)); do
        pins+=("$definition:$index")
    done
done
(( ${#pins[@]} )) || { echo "No $platform profile pins a $abi development kernel" >&2; exit 1; }
base=$(kernel_pin src/app/toolchain.json releaseBase)
[[ "$base" == "https://github.com/voyemu/voyemu-deps/releases/download/" ]] || { echo "Invalid dependency release base: $base" >&2; exit 1; }
sha=
for entry in "${pins[@]}"; do
    definition=${entry%:*}
    profile=$(basename "$(dirname "$definition")")
    pin=$(kernel_pin "$definition" sha256 "${entry##*:}")
    [[ "$pin" =~ ^[0-9a-f]{64}$ ]] || { echo "Invalid SHA-256 in $profile" >&2; exit 1; }
    if [[ -z "$sha" ]]; then
        sha=$pin
    fi
    [[ "$pin" == "$sha" ]] || { echo "Profile $profile differs from the $name Image pin" >&2; exit 1; }
    tag="kernel-$name-${sha:0:8}"
    url=$(kernel_pin "$definition" url "${entry##*:}")
    [[ "$url" == "$base$tag/Image" ]] || { echo "Profile $profile URL $url does not name $tag" >&2; exit 1; }
done
if [[ "$GITHUB_REF_TYPE" == tag && "$GITHUB_REF_NAME" != "$tag" ]]; then
    echo "Tag $GITHUB_REF_NAME differs from the profile pin $tag" >&2
    exit 1
fi
{
    echo "kernel=$kernel"
    echo "abi=$abi"
    echo "set=kernel-$name"
    echo "sha=$sha"
    echo "tag=$tag"
} >> "$GITHUB_OUTPUT"
