#!/usr/bin/env bash
set -euo pipefail

if [[ $# -lt 1 || $# -gt 3 || -z $1 ]]; then
    echo "Usage: $0 <new libultraship directory> [opengl|deko3d] [trace|prepared]" >&2
    exit 2
fi

mode=${2:-deko3d}
if [[ $mode != opengl && $mode != deko3d ]]; then
    echo "Unknown Switch backend: $mode" >&2
    exit 2
fi

if [[ $# == 3 && $3 != trace && $3 != prepared ]]; then
    echo "Unknown Switch build overlay: $3" >&2
    exit 2
fi

if [[ ${3:-} == prepared && $mode != deko3d ]]; then
    echo "The prepared shader bundle requires deko3d" >&2
    exit 2
fi

baseline=37daaa66e55c9f66a95727b6717f8c5af952c5fa
donor=90af8e5d52e0999048d5a24256c2d242e5a3a4bc
recipe_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
patch=$recipe_dir/libultraship-deko3d.patch
destination=$(realpath -m -- "$1")

if [[ -e $destination || -L $destination ]]; then
    echo "Already exists: $destination" >&2
    exit 2
fi

mkdir -p -- "$(dirname -- "$destination")"
staging=$(mktemp -d -- "$destination.prepare.XXXXXXXX")
trap 'rm -rf -- "$staging"' EXIT

git init --quiet "$staging"
git -C "$staging" config core.autocrlf false
if [[ ${3:-} == prepared ]]; then
    baseline=5d84a21101872f348a4ca67efde8606410befffe
    git -C "$staging" fetch --quiet --depth=1 https://github.com/Parm-1/libultraship.git "$baseline"
    git -C "$staging" checkout --quiet --detach "$baseline"
    git -C "$staging" apply --index "$recipe_dir/libultraship-deko3d-texture-residency.patch"
    git -C "$staging" apply --index --unidiff-zero "$recipe_dir/libultraship-deko3d-embedded-shader-load.patch"
    git -C "$staging" apply --index --unidiff-zero "$recipe_dir/libultraship-deko3d-prepared-bundle.patch"
    git -C "$staging" apply --index "$recipe_dir/libultraship-deko3d-startup-prefetch.patch"
    git -C "$staging" apply --index "$recipe_dir/libultraship-deko3d-maintenance.patch"
    git -C "$staging" apply --index "$recipe_dir/libultraship-deko3d-crt-presets.patch"
    git -C "$staging" apply --index "$recipe_dir/libultraship-deko3d-crt-shader-pins.patch"
else
    git -C "$staging" fetch --quiet --depth=1 https://github.com/Kenix3/libultraship.git "$baseline"
    git -C "$staging" checkout --quiet --detach "$baseline"
    git -C "$staging" apply --index "$recipe_dir/libultraship-switch-platform.patch"
    if [[ $mode == deko3d ]]; then
        git -C "$staging" fetch --quiet --depth=1 https://github.com/MintCarasique/libultraship-nx.git "$donor"
        git -C "$staging" restore --source="$donor" --staged --worktree -- \
            extern/uam \
            include/fast/backends/gfx_deko3d.h \
            src/fast/backends/gfx_deko3d.cpp
        git -C "$staging" apply --index "$patch"
    fi
    git -C "$staging" apply --index "$recipe_dir/libultraship-combiner-key.patch"
    if [[ $mode == deko3d ]]; then
        git -C "$staging" apply --index "$recipe_dir/libultraship-deko3d-fast3d.patch"
        if [[ ${3:-} != trace ]]; then
            git -C "$staging" apply --index "$recipe_dir/libultraship-deko3d-release.patch"
        fi
    fi
    if [[ ${3:-} == trace ]]; then
        git -C "$staging" apply --index "$recipe_dir/libultraship-switch-trace.patch"
        git -C "$staging" apply --index "$recipe_dir/libultraship-$mode-trace.patch"
    fi
fi
git -C "$staging" diff --exit-code

# Publish the prepared directory only after the complete patch applies.
mv -T --no-clobber -- "$staging" "$destination"
if [[ -e $staging ]]; then
    echo "Another process created: $destination" >&2
    exit 2
fi

printf 'Prepared libultraship (%s) at %s\n' "$mode" "$destination"
git -C "$destination" write-tree
