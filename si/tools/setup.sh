#!/bin/sh
# Use the same compiler as the published PI32v2 experiments.
set -eu
cd "$(dirname "$0")/../.."

if [ "$(uname -s)-$(uname -m)" != Linux-x86_64 ]; then
    echo "The pinned JieLi toolchain needs Linux x86-64." >&2
    exit 1
fi
version=20260730.1
tools=${F5_TOOLS:-work/toolchain}
dir=$tools/jieli-linux-toolchains-$version
archive=a1545cddbc451a06bac43eb5cd96d831470c42a97c5c0b1f98879a20fc7647bd
compiler=c45189ee624de0430deb0db02e6dce171fb5538e7fe323e3964dc8ac6236240f

mkdir -p "$tools"
if [ ! -d "$dir" ]; then
    tmp=$(mktemp -d "$tools/jieli.XXXXXX")
    trap 'rm -rf "$tmp"' EXIT
    curl -fLsS --retry 3 "https://jl-update.oss-cn-shenzhen.aliyuncs.com/${dir##*/}.tar.xz" \
        -o "$tmp/tools.tar.xz"
    echo "$archive  $tmp/tools.tar.xz" | sha256sum -c -
    tar -xJf "$tmp/tools.tar.xz" -C "$tmp" "${dir##*/}/common" "${dir##*/}/pi32v2"
    mv "$tmp/${dir##*/}" "$dir"
fi
echo "$compiler  $dir/pi32v2/bin/clang" | sha256sum -c -
"$dir/pi32v2/bin/clang" -target pi32v2 -mcpu=r3 --version
