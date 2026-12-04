#!/bin/sh
# Extract proprietary firmware from an already-working X01A phone.
# Usage: PHONE=<phone-ssh> ./tools/fetch-firmware.sh
# Result: ./x01a-firmware/ and ./x01a-firmware.tar.gz (NEVER commit these).
set -eu

PHONE="${PHONE:?set PHONE to your phone's SSH destination, e.g. <phone-ssh>}"
OUT="${OUT:-./x01a-firmware}"
FW="/usr/lib/firmware/qcom/sm7250/balmuda/x01a"

mkdir -p "$OUT/bt" "$OUT/modem_pr"

ssh "$PHONE" "mkdir -p /tmp/x01a-fw/bt /tmp/x01a-fw/modem_pr && \
  cp -r $FW/. /tmp/x01a-fw/ && \
  cp /usr/lib/firmware/qca/crbtfw32.tlv /usr/lib/firmware/qca/crnv32.bin \
     /usr/lib/firmware/qca/crnv32u.bin /tmp/x01a-fw/bt/ && \
  cp /usr/lib/firmware/ath10k/WCN3990/hw1.0/balmuda/x01a/board.bin \
     /tmp/x01a-fw/bdwlan.bin && \
  cp /usr/lib/firmware/ath10k/WCN3990/hw1.0/regdb.bin /tmp/x01a-fw/regdb.bin"

scp -r "$PHONE:/tmp/x01a-fw/." "$OUT/"
ssh "$PHONE" 'rm -rf /tmp/x01a-fw'

# The APKBUILD expects pre-squashed .mbn. Remove its build() step if you
# populate the tarball from a running phone instead of .mdt from an OTA.
tar czf "${OUT}.tar.gz" -C "$(dirname "$OUT")" "$(basename "$OUT")"

cat <<'EOF'
Done. Files are proprietary and may be device-specific.
Do NOT commit the resulting archive, calibration files or any EFS/modem
configuration to a public repository. See docs/FIRMWARE.md and docs/PRIVACY.md.
EOF
