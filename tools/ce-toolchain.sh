#!/bin/sh
# Extract the ARM and SH3 tools and H/PC SDK from eMbedded Visual Tools 3.0.
# The paths on the discs come from pMail's CE toolchain setup.
set -eu

prefix=$1
media=$2
tools=$prefix/drive_c/evc3
url=https://archive.org/download/embedvt-3

mkdir -p "$media"
download=
trap 'if [ -n "$download" ]; then rm -f "$download"; fi' EXIT
trap 'exit 1' HUP INT TERM

disc()
{
    name=$1
    hash=$2
    iso=$media/$name
    if [ -f "$iso" ]; then
        printf '%s  %s\n' "$hash" "$iso" | sha256sum -c -
    else
        download=$(mktemp "$media/$name.XXXXXX")
        curl -fL "$url/$name" -o "$download"
        printf '%s  %s\n' "$hash" "$download" | sha256sum -c -
        mv "$download" "$iso"
        download=
    fi
}

disc EMBEDVT3_CD1.iso f8a5f476a91df61be714e697fa401af8123cd1a8ac40adfafb20d3318c963040
disc EMBEDVT3_CD2.iso 52e25aa6e98004fbbf4a05c933bce75c96652eefd4d94a5113583e777e7211a3

mkdir -p "$tools"
7z x -y -o"$tools" "$media/EMBEDVT3_CD1.iso" 'WCE/WCE300/BIN/*' >/dev/null
7z x -y -o"$tools" "$media/EMBEDVT3_CD2.iso" 'POCKTSDK/PROGRAM FILES/LIB/ARM/*' 'POCKTSDK/PROGRAM FILES/INCLUDE/*' >/dev/null
7z x -y -o"$tools/cd1" "$media/EMBEDVT3_CD1.iso" 'WCE/WCE200/*' >/dev/null
7z e -y -o"$tools/cd1/WCE/WCE200/BIN" "$media/EMBEDVT3_CD1.iso" OS/SYSTEM/MSVCP50.DLL >/dev/null
7z x -y -o"$tools/cd2" "$media/EMBEDVT3_CD2.iso" 'HPC30SDK/INCLUDE/*' 'HPC30SDK/APPINST/*' >/dev/null

WINEPREFIX=$prefix WINEDEBUG=-all wineboot -i
printf 'Windows CE ARM and SH3 tools installed in %s\n' "$prefix"
