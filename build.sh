#!/bin/sh
# builds plugin/ingame_music_streaming.prx = version 1.0.0 (unsigned). Needs clang, python3 and plugin/airkey.h (see README). Set PY to use another Python.
set -e; cd "$(dirname "$0")/plugin"; PY=${PY:-python3}
[ -f airkey.h ] || { echo "plugin/airkey.h is missing: see 'Build' in the README"; exit 1; }
"$PY" mkpack.py
"$PY" - <<'P'
import prx
prx.build(['net.c','stream.c','flac.c','aac.c','m4a.c','dns.c','audio.c','util.c','alac.c','aircrypt.c'],'ingame_music_streaming.prx','ps3dlna',('-DMUTE','-DROOM','-DSONG','-DAIRPLAY','-DGWAIT=10000u'))
P
