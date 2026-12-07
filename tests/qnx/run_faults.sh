#!/bin/sh
# Go/no-go criterion 4 on the real chain (see faults.py). Run as qnxuser in a directory holding the binaries,
# frame_source, watcher.py, face.task, face.rgb (one 320x400 RGB still) and limits.lock: sh run_faults.sh
cd "$(dirname "$0")"
rm -rf frun && mkdir frun
python3 faults.py limits.lock
