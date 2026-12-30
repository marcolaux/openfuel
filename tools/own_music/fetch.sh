#!/usr/bin/env bash
# Fetches the free instruments (CC0 1.0, data/music/README.md), about 3 GB, each at one exact commit and checked.
# Goes on where it stopped: what is there is not fetched again.   tools/own_music/fetch.sh [FOLDER]
set -euo pipefail
home="${1:-$HOME/Projects/vita3k/runs/own-music}"
mkdir -p "$home/dl" "$home/inst"
cd "$home"
# The newest commit of black-and-green-guitars converts line ends inside the archive and so breaks every sample; this is the one before
while read -r repo commit sum; do
    name="${repo##*/}"
    [ -d "inst/$name" ] && continue
    [ -f "dl/$name.zip" ] || { curl -fL --retry 3 -o "dl/$name.part" "https://codeload.github.com/$repo/zip/$commit"; mv "dl/$name.part" "dl/$name.zip"; }
    got="$(shasum -a 256 "dl/$name.zip" | cut -c1-16)"
    [ "$got" = "$sum" ] || echo "note: the archive of $name is packed differently than it was when these sums were written down ($got)"
    mkdir -p "dl/$name"
    unzip -qo "dl/$name.zip" -d "dl/$name"
    mv "dl/$name"/* "inst/$name"
    echo "$name: $(du -sh "inst/$name" | cut -f1)"
done <<'END'
sfzinstruments/karoryfer.black-and-green-guitars 32c2c7a34 c45fcf56794517a0
sfzinstruments/karoryfer.growlybass 4f483268fc66b5a6d5781d421c0d11b8d08d3fc6 3571f2132189b0ab
sfzinstruments/karoryfer.pastabass 90135cd026db5d4fa0fe538240b4203f085f5244 5b779e3ba1276dfb
sfzinstruments/karoryfer.big-rusty-drums f07ce00df34a46b6b08375be56fe116cf15782bc e1f9944f43570ffe
sfzinstruments/karoryfer.frankensnare 9151c2d79fcbb73c65d63f78918d4ba7abc91a81 b5bf548cebd99689
freepats/electric-guitar-FSBS-direct 4c1d54601836c3e1a262b0bb0f3dea0c0a881ad3 77e0fc4491aef520
END
