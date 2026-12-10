#!/bin/bash
# Builds the day-2 probe for QNX x86_64 inside the qnx-build Docker container.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
in_container="/home/$(id -un)${here#"$HOME"}"
docker exec -w "$in_container" qnx-build bash -lc 'source ~/qnx800/qnxsdp-env.sh >/dev/null && mkdir -p out &&
  qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -O2 -o out/frame_source frame_source.c -lsocket &&
  qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -O2 -o out/trace_user trace_user.c'
echo "built: $here/out/frame_source $here/out/trace_user"
