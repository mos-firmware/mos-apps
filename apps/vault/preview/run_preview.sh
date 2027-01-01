#!/bin/sh
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
data=/tmp/vault-sim-data
frames=/tmp/vault-sim-frames
rm -rf "$data" "$frames"
mkdir -p "$data" "$frames"
cp -r "$root/apps/vault/preview/seed/vault" "$data/vault"
nice -n 10 /tmp/vault-sim-build/mos_sim --app /tmp/vault_app.so --app-id vault \
  --data "$data" --script "$root/apps/vault/preview/flow.script" \
  --out "$frames" --prefix vault
echo "FRAMES=$frames"
ls "$frames"