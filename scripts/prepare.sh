#!/bin/bash
# Lay a copy of upstream/melonds into build/, with patches/ over them. Changes made there are lost.
# scripts/build.sh does this if there is no copy yet, or patches/ or upstream.txt changed since.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build
new=$(mktemp -d "$PWD/build/prepare.XXXXXX")
trap 'rm -rf "${new:?}"' EXIT
for name in melonds; do
    cp -r "upstream/$name" "$new/"
    for p in patches/"$name"/*.patch; do
        echo "== $p"
        # (as in a folder of its own: git apply passes over files outside the repository it is in without a word)
        GIT_CEILING_DIRECTORIES=$PWD/build git -C "$new/$name" apply --whitespace=nowarn "$PWD/$p"
    done
    # only files that changed, so that what is built from the others stays
    rsync -rlEc --delete "$new/$name/" "build/$name/"
done
touch build/prepared
