#!/bin/bash
# Builds the day-1 probe for QNX x86_64 inside the qnx-build Docker container
# (the Mac's $HOME is mounted at /home/<user> there).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
in_container="/home/$(id -un)${here#"$HOME"}"
docker exec -w "$in_container" qnx-build bash -lc 'source ~/qnx800/qnxsdp-env.sh >/dev/null && mkdir -p out &&
  qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -O2 -o out/attn_resmgr attn_resmgr.c &&
  qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -O2 -o out/attn_client attn_client.c'
echo "built: $here/out/attn_resmgr $here/out/attn_client"
