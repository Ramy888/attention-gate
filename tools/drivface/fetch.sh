#!/bin/sh
# Fetch DrivFace (UCI ML Repository, dataset 378) into a folder OUTSIDE the repo; the images are never committed.
# Licence: the UCI page says CC BY 4.0; the readme in the zip says "free for academic usage". Cite:
# Diaz-Chito, Hernandez-Sabate, Lopez, "A reduced feature set for driver head pose estimation", ASC 2016.
# Usage: sh tools/drivface/fetch.sh <dir>     then: tools/drivface/run.py <dir>/DrivFace ...
set -e
mkdir -p "$1" && cd "$1"
curl -sSL -o drivface.zip https://archive.ics.uci.edu/static/public/378/drivface.zip
unzip -o -q drivface.zip && cd DrivFace && unzip -o -q DrivImages.zip
ls DrivImages | wc -l
