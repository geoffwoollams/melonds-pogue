#!/bin/bash
# Print the licences of everything linked into melonds-pogue or built into it: a release's THIRD-PARTY.
# usage: scripts/licences.sh TAG [FOLDER...]    after scripts/build.sh, of build/release and build/release-aarch64 or of others
# Fails if one is missing. Adding a library: a line that shows its licence below, and its folder in "known".
set -euo pipefail
cd "$(dirname "$0")/.."
tag=$1; shift
[ $# -gt 0 ] || set -- build/release build/release-aarch64
core=upstream/melonds/src
show() {
    local text; text=$(cat)
    [ -n "$text" ] || { echo "nothing to show for $1" >&2; exit 1; }
    printf '\n======== %s\n\n%s\n' "$1" "$text"
}
comment() { awk '/\/\*/ {on = 1} on {print} /\*\// {if (on) exit}' "$1"; } # a file's first comment
# (one container for all that is asked of it)
work=$(mktemp -d)
trap 'rm -rf "${work:?}"' EXIT
docker run --rm --init --network none -u "$(id -u):$(id -g)" -v "$PWD:$PWD:ro" -v "$work:/work" -w "$PWD" melonds-pogue-build sh -ec '
    cat /usr/share/doc/libstdc++-11-dev/copyright > /work/libstdc++ && for each; do ninja -C "$each" -t deps; done > /work/deps' sh "$@"

echo "What is in melonds-pogue besides its own code, and the licences it comes under. melonds-pogue is under the GNU General Public
License, version 3 or later (LICENSE), as is melonDS, which it is built around. Its own work has an attribution that must be kept
(NOTICE). Its source, as it is built here, all but the compilers' own libraries, is melonds-pogue-source.tar.xz in the same release, and
https://github.com/geoffwoollams/melonds-pogue at $tag.

It has no BIOS or firmware of Nintendo's in it. The BIOS it has is a free one, below."
printf '\n======== melonDS\n\nCopyright 2016-2026 melonDS team\nhttps://github.com/melonDS-emu/melonDS, under the GNU General Public License, version 3 or later (LICENSE).\n'
comment $core/FreeBIOS.cpp | show "the free BIOS (DraStic's, and melonDS's changes): FreeBIOS.cpp"
show "Dolphin, some of its source, under the GNU General Public License, version 2 or later: license_dolphin.txt" < $core/dolphin/license_dolphin.txt
show "FatFs: LICENSE.txt" < $core/fatfs/LICENSE.txt
comment $core/xxhash/xxhash.c | show "xxHash: xxhash.c"
{ sed -n '/^Copyright\|Library Copyright/,/\*\//p' $core/blip-buf/blip_buf.c | head -20; cat $core/blip-buf/license.txt; } | show "blip_buf: blip_buf.c, license.txt"
{ echo "glad.c, glad.h: made by glad (https://glad.dav1d.de), in the public domain"; comment $core/frontend/glad/khrplatform.h; } |
    show "glad: glad.c, khrplatform.h"
show "miniz: LICENSE" < upstream/miniz/LICENSE
{ echo "Each file says that it is in the public domain:"; head -qn 2 upstream/7zip/C/*.c | tr -d '\n' | sed 's,/\* ,\n,g; s, \*/,,g'; } | show "7-Zip's reader of .7z, by Igor Pavlov"
scripts/sdl-licences.sh upstream/SDL3
show "pogue-overlay: THIRD-PARTY.md" < upstream/pogue-overlay/THIRD-PARTY.md
show "pogue-overlay: COPYING.LIB" < upstream/pogue-overlay/COPYING.LIB
show "pogue-overlay: NOTICE" < upstream/pogue-overlay/NOTICE
show "libstdc++: copyright" < "$work/libstdc++"

# everything that went into the build is shown above
known=' 7zip SDL3 crates melonds miniz pogue-overlay melonds/blip-buf melonds/dolphin melonds/fatfs melonds/frontend melonds/xxhash melonds/debug melonds/NDSCart melonds/ARMJIT_x64 melonds/ARMJIT_A64 melonds/OpenGL_shaders '
used=$({ grep -oP 'upstream/\K[^/ ]+(?=/)' "$work/deps"; grep -oP 'build/melonds/src/\K[^/ ]+(?=/)' "$work/deps" | sed 's,^,melonds/,'; } | sort -u)
[ -n "$used" ]
for d in $used; do [[ $known == *" $d "* ]] || { echo "no licence listed for $d" >&2; exit 1; }; done
# pogue-overlay has the crates' licences
for c in upstream/crates/*/; do
    c=$(basename "$c")
    grep -qF "| ${c%-*} | ${c##*-} |" upstream/pogue-overlay/THIRD-PARTY.md || { echo "no licence listed for the crate $c" >&2; exit 1; }
done
if grep -rIlE 'CC[- ]BY-NC|NonCommercial' upstream >&2; then echo "code under a licence the GPL doesn't allow" >&2; exit 1; fi
