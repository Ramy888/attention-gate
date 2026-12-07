#!/bin/bash
# Installs QNX Software Center (Linux) and QNX SDP 8.0 into ~/qnx800, inside the qnx-build container.
# There is no macOS Software Center for SDP 8.0, so the Linux one runs in Docker instead.
# Run it yourself (you accept the EULA and type your myQNX password; nothing is saved to disk).
# Optional first argument: comma-separated package IDs to install instead of the defaults.
#   docker exec -it qnx-build bash "/home/$USER/Developer/QNX Global Hackathon- \"The power to shape the world\" (Devpost)/tools/install-qnx-sdp.sh"
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
QSC_DIR="$HOME/qnxsc-linux"
SDP_DIR="$HOME/qnx800"

if [ ! -f /.dockerenv ]; then
  echo "Run this inside the qnx-build container (see the comment at the top)." >&2
  exit 1
fi

if [ -z "$(find "$QSC_DIR" -maxdepth 3 -name qnxsoftwarecenter_clt 2>/dev/null)" ]; then
  echo "== Installing QNX Software Center 2.0.4 (Linux) to $QSC_DIR"
  echo "   Read the license; press q, then type y to accept."
  sh "$HERE/qnx-setup-2.0.4-202501021438-linux.run" --nox11 -- -d -t "$QSC_DIR"
fi
CLT="$(find "$QSC_DIR" -maxdepth 3 -name qnxsoftwarecenter_clt | head -1)"
[ -x "$CLT" ] || { echo "qnxsoftwarecenter_clt not found under $QSC_DIR" >&2; exit 1; }

read -rp "myQNX email: " QNX_USER
[ -n "$QNX_USER" ] || { echo "email required"; exit 1; }
read -rsp "myQNX password (hidden): " QNX_PASS; echo

auth=(-myqnx.user "$QNX_USER" -myqnx.password "$QNX_PASS")

if [ ! -f "$SDP_DIR/qnxsdp-env.sh" ]; then
  # Order per QNX's "Unattended installation on Linux or macOS" guide: metadata, then license, then baseline.
  echo "== Mirroring QNX SDP 8.0 package metadata"
  "$CLT" "${auth[@]}" -mirror  # full mirror: the per-baseline ID for 8.0 is undocumented

  echo "== Syncing and activating your license"
  "$CLT" "${auth[@]}" -syncLicenseKeys -activateAll

  echo "== Installing QNX SDP 8.0 to $SDP_DIR (several GB; slow links take a while)"
  "$CLT" "${auth[@]}" -installBaseline com.qnx.qnx800 -destination "$SDP_DIR"
fi

# Extra packages: comma-separated list as the first argument. Default: mkqnximage and QNX's QEMU quick-start image.
PKGS="${1:-com.qnx.qnx800.host.mkqnximage,com.qnx.qnx800.quickstart.qemu}"
echo "== Installing $PKGS"
"$CLT" "${auth[@]}" -destination "$SDP_DIR" -installPackage "$PKGS"
unset QNX_PASS auth

echo "== Done. Installed:"
"$CLT" -listInstalledRoots || true
ls "$SDP_DIR"
