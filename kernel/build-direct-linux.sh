#!/usr/bin/env bash
set -euo pipefail

host="${BUILD_HOST:-root@buildhost.local}"
out="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/artifacts"
mkdir -p "$out"
entry="${X01A_ENTRY:-fb}"
scp -q "$(dirname -- "$out")/kernel/ilitek_tddi_i2c.c" "$host:/root/ksu-balmuda/linux-v7.3/drivers/input/touchscreen/ilitek_tddi_i2c.c"
scp -q "$(dirname -- "$out")/kernel/eoss3-shub.c" "$host:/root/ksu-balmuda/linux-v7.3/drivers/iio/imu/eoss3-shub.c"
scp -q "$(dirname -- "$out")/kernel/x01a-camprobe.c" "$host:/root/ksu-balmuda/linux-v7.3/drivers/media/i2c/x01a-camprobe.c"
scp -q "$(dirname -- "$out")/kernel/ov48b.c" "$(dirname -- "$out")/kernel/ov48b-regs.h" "$host:/root/ksu-balmuda/linux-v7.3/drivers/media/i2c/"
scp -q "$(dirname -- "$out")/kernel/sm7250-kc-mizuki04-x01a.dtsi" "$host:/root/ksu-balmuda/linux-v7.3/arch/arm64/boot/dts/qcom/"
ssh "$host" "X01A_ENTRY=$entry bash -se" <<'REMOTE'
set -euo pipefail
base=/root/ksu-balmuda
cat > "$base/rescue/root/init" <<'INIT'
#!/bin/busybox sh
export PATH=/sbin:/bin:/usr/sbin:/usr/bin
mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs dev /dev
mkdir -p /dev/pts /sys/fs/pstore /sys/kernel/config /run /tmp
mount -t devpts devpts /dev/pts
mount -t pstore pstore /sys/fs/pstore 2>/dev/null
mount -t configfs none /sys/kernel/config 2>/dev/null
/bin/busybox dmesg -n 8
/bin/busybox echo 'X01A mainline Linux init reached' >/dev/kmsg
if [ -c /dev/tty0 ]; then /bin/busybox echo 'Mainline Linux booted' >/dev/tty0 2>/dev/null || true; fi
for P in /sys/fs/pstore/*; do
  [ -f "$P" ] || continue
  /bin/busybox echo "=== Previous boot record: $P ===" >/dev/kmsg
  /bin/busybox cat "$P" >/dev/kmsg 2>/dev/null || true
  if [ -c /dev/tty0 ]; then
    /bin/busybox echo "=== Previous boot record: $P ===" >/dev/tty0 2>/dev/null || true
    /bin/busybox cat "$P" >/dev/tty0 2>/dev/null || true
  fi
done
G=/sys/kernel/config/usb_gadget/x01a
# The DWC3 controller probes late (deferred on clocks, regulators, PHY and
# Type-C), so wait for it. Without a UDC there is no output channel at all;
# reboot so the absence is observable from the host as a self-reboot.
UDC=
T=0
while [ $T -lt 60 ]; do
  for U in /sys/class/udc/*; do
    [ -e "$U" ] && { UDC="${U##*/}"; break; }
  done
  [ -n "$UDC" ] && break
  /bin/busybox sleep 1
  T=$((T + 1))
done
if [ -z "$UDC" ]; then
  /bin/busybox echo 'X01A: no UDC after 60 s, rebooting' >/dev/kmsg
  /bin/busybox reboot -f
fi
/bin/busybox echo "X01A: UDC $UDC after ${T}s" >/dev/kmsg
if [ -d /sys/kernel/config ] && [ ! -e "$G" ]; then
  mkdir -p "$G"/strings/0x409 "$G"/configs/c.1/strings/0x409 "$G"/functions/acm.usb0
  echo 0x18d1 > "$G/idVendor"; echo 0xd00d > "$G/idProduct"
  echo 0x0200 > "$G/bcdUSB"; echo 0x0100 > "$G/bcdDevice"
  echo X01A > "$G"/strings/0x409/manufacturer
  echo Linux-rescue > "$G"/strings/0x409/product
  echo 00000001 > "$G"/strings/0x409/serialnumber
  echo 'Linux diagnostic console' > "$G"/configs/c.1/strings/0x409/configuration
  ln -s "$G"/functions/acm.usb0 "$G"/configs/c.1/acm.usb0
  echo "$UDC" > "$G"/UDC
fi
T=0
while [ $T -lt 10 ] && [ ! -c /dev/ttyGS0 ]; do
  /bin/busybox sleep 1
  T=$((T + 1))
done
if [ -c /dev/ttyGS0 ]; then
  /bin/busybox stty -F /dev/ttyGS0 115200 raw -echo 2>/dev/null || true
  while true; do
    /bin/busybox setsid /bin/busybox sh -i </dev/ttyGS0 >/dev/ttyGS0 2>&1
    /bin/busybox sleep 1
  done &
fi
[ -f /x01a-report ] && . /x01a-report
# Read-only storage summary on the console (nothing is mounted or written).
(
  /bin/busybox sleep 15
  /bin/busybox echo "X01A: block devices:" >/dev/kmsg
  for B in /sys/class/block/sd?; do
    [ -e "$B" ] || continue
    /bin/busybox echo "X01A: ${B##*/} $(( $(/bin/busybox cat "$B"/size) / 2048 )) MiB" >/dev/kmsg
  done
  for B in /sys/class/block/sd*[0-9]; do
    [ -e "$B" ] || continue
    N=$(/bin/busybox sed -n 's/^PARTNAME=//p' "$B"/uevent)
    case "$N" in userdata*|super*|system*|vendor*|boot*|recovery*|dtbo*)
      /bin/busybox echo "X01A: ${B##*/} $N $(( $(/bin/busybox cat "$B"/size) / 2048 )) MiB" >/dev/kmsg ;;
    esac
  done
) &
exec /bin/busybox sh
INIT
chmod 755 "$base/rescue/root/init"
rm -f "$base/rescue/root/x01a-report"
if [ "${X01A_ENTRY:-fb}" = report ]; then
  # Encode a diagnostic code K in the reboot time: reboot at uptime 30+20*K s.
  cat > "$base/rescue/root/x01a-report" <<'REPORT'
/bin/busybox sleep 10
K=8
if [ -z "$(/bin/busybox cat "$G"/UDC 2>/dev/null)" ]; then
  K=0
else
  case "$(/bin/busybox cat /sys/class/udc/"$UDC"/state 2>/dev/null)" in
    'not attached') K=1 ;;
    attached) K=2 ;;
    powered) K=3 ;;
    default) K=4 ;;
    addressed) K=5 ;;
    configured) K=6 ;;
    suspended) K=7 ;;
  esac
fi
/bin/busybox echo "X01A report K=$K" >/dev/kmsg
D=$((30 + 20 * K))
while [ "$(/bin/busybox cut -d. -f1 /proc/uptime)" -lt "$D" ]; do
  /bin/busybox sleep 1
done
/bin/busybox reboot -f
REPORT
fi
(cd "$base/rescue/root" && find . -print0 | cpio --null -o -H newc --owner=0:0 2>/dev/null | gzip -1 > "$base/rescue/rootfs.cpio.gz")
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" --disable EFI
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" \
  --enable FB --disable FB_SIMPLE --enable DRM_SIMPLEDRM --enable FRAMEBUFFER_CONSOLE --enable VT --enable VT_CONSOLE \
  --disable FRAMEBUFFER_CONSOLE_DEFERRED_TAKEOVER --enable BLK_DEV_INITRD \
  --enable PHY_QCOM_USB_SNPS_FEMTO_V2 --enable TYPEC --enable TYPEC_TCPM --enable TYPEC_QCOM_PMIC \
  --enable REGULATOR_QCOM_USB_VBUS --enable USB_ROLE_SWITCH --enable INTERCONNECT_QCOM_SM7250 --enable DEBUG_KERNEL --enable BOOT_PRINTK_DELAY \
  --set-str INITRAMFS_SOURCE ""
# Nura (postmarketOS) kconfig "default" category requirements.
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" \
  --enable DM_CRYPT --enable NLS_ASCII --enable SYN_COOKIES --enable UEVENT_HELPER \
  --module NULL_TTY --enable MODULE_COMPRESS --enable MODULE_COMPRESS_ZSTD --enable MODULE_DECOMPRESS \
  --enable FW_LOADER_COMPRESS --enable FW_LOADER_COMPRESS_ZSTD --enable UDMABUF --enable BPF_LSM \
  --enable FTRACE --enable KPROBES --enable KPROBE_EVENTS
# Touchscreen, zram compressors and nftables for Nura.
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" \
  --enable TOUCHSCREEN_ILITEK_TDDI \
  --enable CRYPTO_ZSTD --enable CRYPTO_LZ4HC --enable ZRAM_BACKEND_LZ4 --enable ZRAM_BACKEND_LZ4HC --enable ZRAM_BACKEND_ZSTD \
  --enable NF_TABLES --enable NF_TABLES_INET --enable NF_TABLES_NETDEV --enable NF_TABLES_IPV4 --enable NF_TABLES_IPV6 \
  --module NF_CONNTRACK --module NF_NAT --module NFT_CT --module NFT_NAT --module NFT_MASQ --module NFT_REDIR \
  --module NFT_REJECT --module NFT_REJECT_INET --module NFT_LOG --module NFT_LIMIT --module NFT_FIB_INET \
  --module NFT_FIB_IPV4 --module NFT_FIB_IPV6 --module NFT_QUOTA --module NFT_SOCKET --module NFT_TPROXY
# X01A peripherals: haptics, ALS/proximity, charger status.
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" \
  --module INPUT_DRV260X_HAPTICS --module STK3310 --module CHARGER_QCOM_PM7250B
# Policy routing: NetworkManager keeps Wi-Fi and mobile data up side by side.
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" \
  --enable IP_ADVANCED_ROUTER --enable IP_MULTIPLE_TABLES --enable IPV6_MULTIPLE_TABLES \
  --enable IP_ROUTE_MULTIPATH --enable NETFILTER_ADVANCED --module NF_TABLES_BRIDGE \
  --module NFT_FIB_NETDEV --module NFT_DUP_NETDEV --module NFT_FWD_NETDEV
python3 - <<'PY'
from pathlib import Path
d = Path('/root/ksu-balmuda/linux-v7.3/drivers/input/touchscreen')
k = d / 'Kconfig'
s = k.read_text()
entry = '''config TOUCHSCREEN_ILITEK_TDDI
	tristate "ILITEK TDDI I2C touchscreen (P5 protocol)"
	depends on I2C
	help
	  ILITEK touch and display driver ICs (ILI7807S, ILI9882) reporting
	  touches over I2C, as found in the BALMUDA Phone.

'''
if entry not in s:
    anchor = 'config TOUCHSCREEN_ILITEK\n'
    assert s.count(anchor) == 1
    k.write_text(s.replace(anchor, entry + anchor, 1))
m = d / 'Makefile'
s = m.read_text()
line = 'obj-$(CONFIG_TOUCHSCREEN_ILITEK_TDDI)\t+= ilitek_tddi_i2c.o\n'
if line not in s:
    m.write_text(s + line)
PY
python3 - <<'PY'
from pathlib import Path
p = Path('/root/ksu-balmuda/linux-v7.3/arch/arm64/boot/dts/qcom/sm7250-kc-mizuki04.dts')
s = p.read_text()
marker = '\tframebuffer@a0000000 {'
if marker not in s:
    needle = '\tchosen {\n\t};\n'
    assert s.count(needle) == 1
    node = '''\tchosen {
\t};

\t/* ABL GOP scanout: expose its reserved 1080x1920 buffer to early fbcon. */
\tframebuffer@a0000000 {
\t\tcompatible = "simple-framebuffer";
\t\treg = <0x0 0xa0000000 0x0 0x2300000>;
\t\twidth = <1080>;
\t\theight = <1920>;
\t\tstride = <4320>;
\t\tformat = "x8r8g8b8";
\t\tmemory-region = <&fbmem>;
\t};
'''
    p.write_text(s.replace(needle, node, 1))
PY
python3 - <<'PY'
from pathlib import Path
p = Path('/root/ksu-balmuda/linux-v7.3/arch/arm64/boot/dts/qcom/sm7250-kc-mizuki04.dts')
s = p.read_text()
# ABL selects the DTB by SoC/board IDs; use the values from the stock X01A DTB.
ids = {
    'qcom,msm-id = <0x1b2 0x10000 0x1cb 0x10000>;': 'qcom,msm-id = <0x190 0x20000 0x1b8 0x20000>;',
    'qcom,board-id = <0x0 0x0>;': 'qcom,board-id = <0x4500005 0x0>;',
}
for old, new in ids.items():
    if new not in s:
        assert s.count(old) == 1
        s = s.replace(old, new, 1)
# dispcc probe reprograms DISP_CC_PLL0, which feeds the bootloader-configured
# MDP scanout of the simple-framebuffer; keep it off until MDSS is brought up.
dispcc = '\n/* X01A: keep the bootloader display clocks untouched */\n&dispcc {\n\tstatus = "disabled";\n};\n'
if dispcc not in s:
    s += dispcc
# The X01A touchscreen is not a GT9886 at 0x5d but the ILITEK TDDI of the
# panel at 0x41 (stock "tchip,ilitek"); it is powered together with the panel.
s = s.replace('\n/* X01A: touchscreen at i2c1 0x5d not present */\n&i2c1 {\n\tstatus = "disabled";\n};\n', '')
i2c1 = '''
/* X01A: ILITEK TDDI touchscreen, stock ilitek@41 */
&i2c1 {
\t/delete-node/ touchscreen@5d;

\ttouchscreen@41 {
\t\tcompatible = "ilitek,ili7807s-tddi";
\t\treg = <0x41>;

\t\tinterrupt-parent = <&tlmm>;
\t\tinterrupts = <9 IRQ_TYPE_EDGE_FALLING>;
\t\treset-gpios = <&tlmm 8 GPIO_ACTIVE_LOW>;

\t\tvdd-supply = <&vreg_l13a_3p0>;
\t\tvccio-supply = <&ts_vddio>;

\t\tpinctrl-names = "default";
\t\tpinctrl-0 = <&ts_int_default>, <&ts_reset_default>;
\t};
};
'''
if i2c1 not in s:
    s += i2c1
# The stock DT spells out the GICR stride; without it the secondary CPUs get
# the wrong redistributor and never receive PPIs (timer) or SGIs (IPI/NMI).
gic = ('\n&intc {\n\t#redistributor-regions = <1>;\n'
       '\tredistributor-stride = <0x0 0x20000>;\n};\n')
if gic not in s:
    s += gic
# Bisect: since the SM7250 interconnect provider exists, these consumers
# probe too, and some CPU then stops taking its arch-timer tick. Keep only USB.
bisect = '\n/* X01A bisect: only USB among interconnect consumers */\n' + ''.join(
    f'&{n} {{\n\tstatus = "disabled";\n}};\n' for n in (
        'i2c0', 'i2c9', 'i2c11', 'uart2', 'uart5',
        'gpu', 'venus', 'mdss'))
if bisect not in s:
    s += bisect
ufs = '\n/* X01A: UFS storage */\n&ufs_mem_hc {\n\tstatus = "okay";\n};\n&ufs_mem_phy {\n\tstatus = "okay";\n};\n'
if ufs not in s:
    s += ufs
# X01A hardware description; must stay the last statement of the file.
inc = '\n#include "sm7250-kc-mizuki04-x01a.dtsi"\n'
s = s.replace(inc, '')
s += inc
p.write_text(s)
PY
python3 - <<'PY'
from pathlib import Path
p = Path('/root/ksu-balmuda/linux-v7.3/arch/arm64/boot/dts/qcom/sm7250-kc-mizuki04.dts')
s = p.read_text()
old = 'reg = <0x0 0x80000000 0x0 0x0>;'
new = 'reg = <0x0 0x80000000 0x0 0x3cc00000 0x1 0x0 0x1 0x0 0x0 0xc0000000 0x0 0x40000000>;'
if new not in s:
    assert s.count(old) == 1
    p.write_text(s.replace(old, new, 1))
PY
python3 - <<'PY'
from pathlib import Path
p = Path('/root/ksu-balmuda/linux-v7.3/arch/arm64/boot/dts/qcom/sm7250-kc-mizuki04.dts')
s = p.read_text()
marker = '\treserved-memory {\n\t\t/*\n\t\t * Downstream: qcom,rmtfs_sharedmem'
node = '''\treserved-memory {
\t\tfbmem: framebuffer@a0000000 {
\t\t\treg = <0x0 0xa0000000 0x0 0x2300000>;
\t\t\tno-map;
\t\t};

\t\tramoops@9fff7000 {
\t\t\tcompatible = "ramoops";
\t\t\treg = <0x0 0x9fff7000 0x0 0x8000>;
\t\t\trecord-size = <0x2000>;
\t\t\tconsole-size = <0x4000>;
\t\t\tpmsg-size = <0x1000>;
\t\t};

\t\t/*
\t\t * Downstream: qcom,rmtfs_sharedmem'''
if 'ramoops@9fff7000' not in s:
    assert s.count(marker) == 1
    p.write_text(s.replace(marker, node, 1))
if 'fbmem: framebuffer@a0000000' not in p.read_text():
    s = p.read_text()
    needle = '\treserved-memory {\n'
    fbmem = '''\treserved-memory {
\t\tfbmem: framebuffer@a0000000 {
\t\t\treg = <0x0 0xa0000000 0x0 0x2300000>;
\t\t\tno-map;
\t\t};

'''
    assert s.count(needle) == 1
    p.write_text(s.replace(needle, fbmem, 1))
if 'memory-region = <&fbmem>;' not in p.read_text():
    s = p.read_text()
    needle = '\t\tformat = "x8r8g8b8";\n'
    assert s.count(needle) == 1
    p.write_text(s.replace(needle, needle + '\t\tmemory-region = <&fbmem>;\n', 1))
PY
python3 - <<'PY'
from pathlib import Path
p = Path('/root/ksu-balmuda/linux-v7.3/arch/arm64/boot/dts/qcom/sm7250-kc-mizuki04.dts')
s = p.read_text()
if 'linux,initrd-start = <0x0 0xb0000000>;' not in s:
    needle = '\tchosen {\n\t};'
    assert s.count(needle) == 1
    initrd_end = 0xb0000000 + Path('/root/ksu-balmuda/rescue/rootfs.cpio.gz').stat().st_size
    chosen = f'''\tchosen {{
\t\tlinux,initrd-start = <0x0 0xb0000000>;
\t\tlinux,initrd-end = <0x0 0x{initrd_end:x}>;
\t\tbootargs = "console=ttyMSM0,115200,n8 console=tty0 earlycon=qcom_geni,0x888000 fbcon=map:0 fbcon=nodefer rdinit=/init loglevel=8 ignore_loglevel printk.time=1 panic=0 nokaslr";
\t}};'''
    p.write_text(s.replace(needle, chosen, 1))
# Nura's boot.img only appends to these bootargs: keep the console quiet so the
# kernel log does not overwrite the on-screen keyboard (rescue image re-adds it).
s = p.read_text()
s2 = s.replace(' loglevel=8 ignore_loglevel printk.time=1', ' printk.time=1')
if s2 != s:
    p.write_text(s2)
PY
python3 - <<'PY'
import os
from pathlib import Path
p = Path('/root/ksu-balmuda/linux-v7.3/arch/arm64/kernel/head.S')
s = p.read_text()
s = s.replace('''
\t/* X01A framebuffer entry marker */
\tmovz\tx9, #0xa000, lsl #16
\tmovn\tw10, #0
\tmov\tx11, #0x8000
0:\tstr\tw10, [x9], #4
\tsubs\tx11, x11, #1
\tb.ne\t0b
''', '')
# Paint the top quarter of the ABL scanout buffer white at kernel entry
# (MMU off, x0-x3 untouched) to prove the kernel gained control.
entry = 'SYM_CODE_START(primary_entry)\n'
marker = '''\t/* X01A framebuffer entry marker */
\tmovz\tx9, #0xa000, lsl #16
\tmovn\tw10, #0
\tmov\tx11, #0x80000
0:\tstr\tw10, [x9], #4
\tsubs\tx11, x11, #1
\tb.ne\t0b
\tdsb\tsy
'''
# X01A_ENTRY=reset additionally issues PSCI SYSTEM_RESET right after the
# marker: a self-reboot proves the kernel entry point executed.
reset = '''\tmovz\tw0, #0x0009
\tmovk\tw0, #0x8400, lsl #16
\tsmc\t#0
1:\tb\t1b
'''
for m in (marker + reset, marker):
    if m in s:
        s = s.replace(m, '', 1)
mode = os.environ.get('X01A_ENTRY', 'fb')
if mode in ('fb', 'reset'):
    assert s.count(entry) == 1
    s = s.replace(entry, entry + marker + (reset if mode == 'reset' else ''), 1)
p.write_text(s)
print(f'X01A entry mode: {mode}')
PY
python3 - <<'PY'
import os, re
from pathlib import Path
# X01A_ENTRY=stageN: PSCI SYSTEM_RESET at boot checkpoint N; a self-reboot
# means the kernel got that far.
p = Path('/root/ksu-balmuda/linux-v7.3/init/main.c')
s = p.read_text()
s = re.sub(r'\n/\* X01A probe begin \*/.*?/\* X01A probe end \*/\n', '\n', s, flags=re.S)
s = re.sub(r'\tx01a_probe\(\d+\);\n', '', s)
mode = os.environ.get('X01A_ENTRY', 'fb')
stage = int(mode[5:]) if mode.startswith('stage') else 0
helper = f'''
/* X01A probe begin */
#define X01A_STAGE {stage}
static __always_inline void x01a_probe(int n)
{{
\tif (n == X01A_STAGE) {{
\t\tregister unsigned long x0 asm("x0") = 0x84000009;

\t\tasm volatile("smc #0" : "+r"(x0) : : "memory");
\t\tfor (;;)
\t\t\t;
\t}}
}}
/* X01A probe end */
'''
anchor = '\nasmlinkage __visible __init __no_sanitize_address __noreturn __no_stack_protector\nvoid start_kernel(void)\n'
assert s.count(anchor) == 1
s = s.replace(anchor, helper + anchor, 1)
points = [
    ('\tsetup_arch(&command_line);\n', 1, 'before'),
    ('\tsetup_arch(&command_line);\n', 2, 'after'),
    ('\tmm_core_init();\n', 3, 'after'),
    ('\tearly_boot_irqs_disabled = false;\n\tlocal_irq_enable();\n', 4, 'after'),
    ('\tconsole_init();\n', 5, 'after'),
    ('\trest_init();\n', 6, 'before'),
    ('\t\tret = run_init_process(ramdisk_execute_command);\n', 7, 'before'),
]
for line, n, where in points:
    assert s.count(line) == 1, line
    indent = line[:len(line) - len(line.lstrip('\t'))]
    probe = f'{indent}x01a_probe({n});\n'
    s = s.replace(line, probe + line if where == 'before' else line + probe, 1)
p.write_text(s)
print(f'X01A C probe stage: {stage or "off"}')
PY
if [ "${X01A_ENTRY:-fb}" = init ]; then
  sed -i "s|^/bin/busybox echo 'X01A mainline Linux init reached' >/dev/kmsg$|&\n/bin/busybox reboot -f|" "$base/rescue/root/init"
  grep -q '^/bin/busybox reboot -f$' "$base/rescue/root/init"
  (cd "$base/rescue/root" && find . -print0 | cpio --null -o -H newc --owner=0:0 2>/dev/null | gzip -1 > "$base/rescue/rootfs.cpio.gz")
fi
python3 - <<'PY'
from pathlib import Path
# Bring-up: keep the bootloader's interconnect votes (display scanout, DDR)
# instead of dropping them once all consumers have probed.
p = Path('/root/ksu-balmuda/linux-v7.3/drivers/interconnect/core.c')
s = p.read_text()
old = '\tcount++;\n\n\tif (count < providers_count)\n\t\treturn;\n'
new = old + '\n\t/* X01A bring-up: keep boot-time bandwidth votes */\n\treturn;\n'
if new not in s:
    assert s.count(old) == 1
    p.write_text(s.replace(old, new, 1))
PY
python3 - <<'PY'
from pathlib import Path
# geni-i2c queues a read's CONFIG+GO TREs on the TX channel without IEOT, so
# no TX completion event ever retires them: the TX ring fills up after a few
# reads ("not enough space in ring"). When the RX DMA TRE of an I2C transfer
# completes, the controller has consumed everything queued before it on TX.
p = Path('/root/ksu-balmuda/linux-v7.3/drivers/dma/qcom/gpi.c')
s = p.read_text()
helper = '''
/* X01A: retire TX TREs of an I2C read that never get a completion event */
static void gpi_i2c_retire_tx(struct gpii *gpii)
{
	struct gchan *tx = &gpii->gchan[GPI_TX_CHAN];
	struct virt_dma_desc *vd, *tmp;
	unsigned long flags;
	LIST_HEAD(done);

	spin_lock_irqsave(&tx->vc.lock, flags);
	list_splice_tail_init(&tx->vc.desc_issued, &done);
	tx->ch_ring.rp = tx->ch_ring.wp;
	spin_unlock_irqrestore(&tx->vc.lock, flags);
	smp_wmb();

	list_for_each_entry_safe(vd, tmp, &done, node) {
		list_del(&vd->node);
		dma_cookie_complete(&vd->tx);
		kfree(to_gpi_desc(vd));
	}
}

/* process DMA Immediate completion data events */
static void gpi_process_imed_data_event('''
anchor = '\n/* process DMA Immediate completion data events */\nstatic void gpi_process_imed_data_event('
if 'gpi_i2c_retire_tx' not in s:
    assert s.count(anchor) == 1
    s = s.replace(anchor, helper, 1)
    call = '\tchid = compl_event->chid;\n'
    assert s.count(call) == 1
    s = s.replace(call, call + '\tif (gchan->protocol == QCOM_GPI_I2C && chid == GPI_RX_CHAN)\n\t\tgpi_i2c_retire_tx(gpii);\n', 1)
    call = '\tchid = imed_event->chid;\n'
    assert s.count(call) == 1
    s = s.replace(call, call + '\tif (gchan->protocol == QCOM_GPI_I2C && chid == GPI_RX_CHAN)\n\t\tgpi_i2c_retire_tx(gpii);\n', 1)
    p.write_text(s)
PY
# Fixes from the Moto G 5G Plus (SM7250) port: github.com/effeffe/nairoArchLinuxArmTools
for n in 0045 0069 0117; do
  f=$(ls "$base"/nairo/kernel/patches/$n-*.patch)
  if ! patch -d "$base/linux-v7.3" -p1 -R --dry-run -s -f < "$f" >/dev/null 2>&1; then
    patch -d "$base/linux-v7.3" -p1 -N -s < "$f"
  fi
done
# QGauge fuel gauge from nairo; its Makefile hunk does not apply to this tree.
if [ ! -e "$base/linux-v7.3/drivers/power/supply/qcom_qg.c" ]; then
  sed '/^diff --git a\/drivers\/power\/supply\/Makefile/,/^diff --git/{/^diff --git a\/drivers\/power\/supply\/qcom_qg.c/!d}' \
    "$base"/nairo/kernel/patches/0046-*.patch | patch -d "$base/linux-v7.3" -p1 -N -s
  echo 'obj-$(CONFIG_BATTERY_QCOM_QG)	+= qcom_qg.o' >> "$base/linux-v7.3/drivers/power/supply/Makefile"
  patch -d "$base/linux-v7.3" -p1 -N -s < "$base"/nairo/kernel/patches/0116-*.patch
fi
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" --enable BATTERY_QCOM_QG
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" \
  --enable SM_VIDEOCC_7250
# USB both ways: dwc3 dual role under the PM7250B Type-C port
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" \
  --disable USB_DWC3_GADGET --enable USB_DWC3_DUAL_ROLE \
  --enable USB_UAS --module EXFAT_FS --module NTFS3_FS
# QuickLogic EOS S3 sensor hub (Kyocera micon firmware) behind spi@988000
python3 - <<'PY'
from pathlib import Path
d = Path('/root/ksu-balmuda/linux-v7.3/drivers/iio/imu')
k = d / 'Kconfig'
s = k.read_text()
entry = '''config EOSS3_SENSOR_HUB
	tristate "QuickLogic EOS S3 sensor hub (Kyocera firmware)"
	depends on SPI && OF
	help
	  Accelerometer, gyroscope, magnetometer and pressure sensors behind
	  the QuickLogic EOS S3 hub of the BALMUDA Phone.

'''
if entry not in s:
    anchor = 'config FXOS8700\n'
    assert s.count(anchor) == 1
    k.write_text(s.replace(anchor, entry + anchor, 1))
m = d / 'Makefile'
s = m.read_text()
line = 'obj-$(CONFIG_EOSS3_SENSOR_HUB)\t+= eoss3-shub.o\n'
if line not in s:
    m.write_text(s + line)
PY
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" \
  --module EOSS3_SENSOR_HUB
# Camera slot probe (diagnostic) and the CAMSS/CCI side of the cameras
python3 - <<'PY'
from pathlib import Path
d = Path('/root/ksu-balmuda/linux-v7.3/drivers/media/i2c')
k = d / 'Kconfig'
s = k.read_text()
entry = '''config VIDEO_X01A_CAMPROBE
	tristate "BALMUDA X01A camera slot probe"
	depends on I2C && OF
	help
	  Diagnostic driver that powers a camera slot and reports chip IDs.

'''
ov48b_entry = '''config VIDEO_OV48B
	tristate "OmniVision OV48B sensor support"
	select V4L2_CCI_I2C
	help
	  V4L2 driver for the OmniVision OV48B 48MP camera sensor.

'''
if ov48b_entry not in s:
    anchor = 'config VIDEO_OV8856\n'
    assert s.count(anchor) == 1
    s = s.replace(anchor, ov48b_entry + anchor, 1)
    k.write_text(s)
if entry not in s:
    anchor = 'config VIDEO_OV8856\n'
    assert s.count(anchor) == 1
    k.write_text(s.replace(anchor, entry + anchor, 1))
# ov8856: G_FMT(ACTIVE) passed the caller's code to update_pad_format(),
# which reset cur_mbus_index to the mode default. libcamera then saw the
# sensor drop back to GRBG after setting BGGR and the pipeline got EPIPE.
o = d / 'ov8856.c'
s = o.read_text()
old = ('\telse\n'
       '\t\tov8856_update_pad_format(ov8856, ov8856->cur_mode, &fmt->format);\n')
new = ('\telse {\n'
       '\t\tfmt->format.code = ov8856_mbus_codes[ov8856->cur_mbus_index];\n'
       '\t\tov8856_update_pad_format(ov8856, ov8856->cur_mode, &fmt->format);\n'
       '\t}\n')
if new not in s:
    assert s.count(old) == 1
    o.write_text(s.replace(old, new, 1))
m = d / 'Makefile'
s = m.read_text()
for line in ('obj-$(CONFIG_VIDEO_X01A_CAMPROBE) += x01a-camprobe.o\n',
             'obj-$(CONFIG_VIDEO_OV48B) += ov48b.o\n'):
    if line not in s:
        s += line
m.write_text(s)
PY
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" \
  --module VIDEO_X01A_CAMPROBE --module VIDEO_OV8856 --module I2C_QCOM_CCI \
  --module VIDEO_OV48B \
  --module VIDEO_QCOM_CAMSS
# stk3310: the X01A STK3335 saturates proximity at the reset IR LED current.
python3 - <<'PY'
from pathlib import Path
p = Path('/root/ksu-balmuda/linux-v7.3/drivers/iio/light/stk3310.c')
s = p.read_text()
if 'sensortek,led-ctrl' not in s:
    old = '\t/* Enable PS interrupts */\n'
    assert s.count(old) == 1
    s = s.replace(old, '''\tif (!device_property_read_u8(&client->dev, "sensortek,led-ctrl", &state)) {
\t\tret = regmap_write(data->regmap, 0x03, state);
\t\tif (ret < 0)
\t\t\treturn ret;
\t}

''' + old, 1)
    p.write_text(s)
PY
# WLED: the bootloader leaves the module on, so the OVP IRQ is still enabled
# at probe and the first brightness update enables it a second time.
python3 - <<'PY'
from pathlib import Path
p = Path('/root/ksu-balmuda/linux-v7.3/drivers/video/backlight/qcom-wled.c')
s = p.read_text()
if 'ovp_irq_enabled' not in s:
    def sub(old, new):
        global s
        assert s.count(old) == 1, old
        s = s.replace(old, new, 1)
    sub('\tint ovp_irq;\n', '\tint ovp_irq;\n\tbool ovp_irq_enabled;\n')
    sub('''					 struct wled, ovp_work.work);
	enable_irq(wled->ovp_irq);
''', '''					 struct wled, ovp_work.work);
	if (!wled->ovp_irq_enabled) {
		enable_irq(wled->ovp_irq);
		wled->ovp_irq_enabled = true;
	}
''')
    sub('''			if (!cancel_delayed_work_sync(&wled->ovp_work))
				disable_irq(wled->ovp_irq);
''', '''			cancel_delayed_work_sync(&wled->ovp_work);
			if (wled->ovp_irq_enabled) {
				disable_irq(wled->ovp_irq);
				wled->ovp_irq_enabled = false;
			}
''')
    sub('''	/* Keep OVP irq disabled until module is enabled */
	if (!(val & WLED3_CTRL_REG_MOD_EN_MASK))
		disable_irq(wled->ovp_irq);
''', '''	/* Keep OVP irq disabled until module is enabled */
	wled->ovp_irq_enabled = true;
	if (!(val & WLED3_CTRL_REG_MOD_EN_MASK)) {
		disable_irq(wled->ovp_irq);
		wled->ovp_irq_enabled = false;
	}
''')
    sub('''	disable_irq(wled->short_irq);
	disable_irq(wled->ovp_irq);
}
''', '''	disable_irq(wled->short_irq);
	if (wled->ovp_irq_enabled)
		disable_irq(wled->ovp_irq);
}
''')
    p.write_text(s)
PY
# X01A panel: ILI7807S in-cell TDDI, video mode, 1080x1920. Its registers come
# from OTP, the stock on-commands are only exit-sleep and display-on. ABL has
# the panel running: resetting it also resets the in-cell touch controller, so
# the first prepare keeps it (x01a_boot_reset=1 forces the reset).
"$base/linux-v7.3/scripts/config" --file "$base/out-mizuki/.config" \
  --enable DRM_PANEL_ILITEK_ILI7807S
python3 - <<'PY'
from pathlib import Path
p = Path('/root/ksu-balmuda/linux-v7.3/drivers/gpu/drm/panel/panel-ilitek-ili7807s.c')
s = p.read_text()
if 'x01a_desc' not in s:
    def sub(old, new):
        global s
        assert s.count(old) == 1, old
        s = s.replace(old, new, 1)
    sub('\tvoid (*init)(struct mipi_dsi_multi_context *dsi_ctx);\n',
        '\tvoid (*init)(struct mipi_dsi_multi_context *dsi_ctx);\n\tbool boot_on;\n')
    sub('\tstruct gpio_desc *reset_gpio;\n',
        '\tstruct gpio_desc *reset_gpio;\n\tbool booted;\n')
    sub('static void ili7807s_reset(struct ili7807s *ctx)\n{\n',
        '''static bool x01a_boot_reset;
module_param(x01a_boot_reset, bool, 0444);

static void ili7807s_reset(struct ili7807s *ctx)
{
\tif (ctx->desc->boot_on && !ctx->booted && !x01a_boot_reset) {
\t\tctx->booted = true;
\t\treturn;
\t}
\tctx->booted = true;

''')
    sub('static int ili7807s_on(struct ili7807s *ctx)\n',
        '''static void x01a_init_sequence(struct mipi_dsi_multi_context *dsi_ctx)
{
\tmipi_dsi_dcs_exit_sleep_mode_multi(dsi_ctx);
\tmipi_dsi_msleep(dsi_ctx, 120);

\tmipi_dsi_dcs_set_display_on_multi(dsi_ctx);
\tmipi_dsi_msleep(dsi_ctx, 20);
}

static int ili7807s_on(struct ili7807s *ctx)
''')
    sub('static int ili7807s_probe(struct mipi_dsi_device *dsi)\n',
        '''static const struct drm_display_mode x01a_mode = {
\t.clock = (1080 + 24 + 4 + 24) * (1920 + 80 + 4 + 35) * 60 / 1000,

\t.hdisplay    = 1080,
\t.hsync_start = 1080 + 24,
\t.hsync_end   = 1080 + 24 + 4,
\t.htotal      = 1080 + 24 + 4 + 24,

\t.vdisplay    = 1920,
\t.vsync_start = 1920 + 80,
\t.vsync_end   = 1920 + 80 + 4,
\t.vtotal      = 1920 + 80 + 4 + 35,

\t.width_mm  = 60,
\t.height_mm = 109,
\t.type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED,
};

static const struct panel_desc x01a_desc = {
\t.mode       = &x01a_mode,
\t.lanes      = 4,
\t.format     = MIPI_DSI_FMT_RGB888,
\t.mode_flags = MIPI_DSI_MODE_VIDEO,
\t.init       = x01a_init_sequence,
\t.boot_on    = true,
};

static int ili7807s_probe(struct mipi_dsi_device *dsi)
''')
    sub('\tctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);\n',
        '\tctx->reset_gpio = devm_gpiod_get(dev, "reset",\n\t\t\t\t\t desc->boot_on ? GPIOD_ASIS : GPIOD_OUT_HIGH);\n')
    sub('\t{ .compatible = "dlc,dlc0697", .data = &dlc0697_desc },\n',
        '\t{ .compatible = "dlc,dlc0697", .data = &dlc0697_desc },\n\t{ .compatible = "balmuda,x01a-panel", .data = &x01a_desc },\n')
    p.write_text(s)
PY
# Firmware is on the rootfs, which is mounted long before the probe finishes.
sed -i '/^static const struct qcom_pas_data sm7250_cdsp_resource = {/,/^};/s/\.auto_boot = false,/.auto_boot = true,/' \
  "$base/linux-v7.3/drivers/remoteproc/qcom_q6v5_pas.c"
make -C "$base/linux-v7.3" O="$base/out-mizuki" ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- olddefconfig
rm -f "$base/out-mizuki/arch/arm64/boot/dts/qcom/sm7250-kc-mizuki04.dtb"
make -C "$base/linux-v7.3" O="$base/out-mizuki" ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j"$(nproc)" DTC_FLAGS=-@ Image modules qcom/sm7250-kc-mizuki04.dtb
# ABL always overlays the matching stock dtbo_b entry onto the boot DTB and
# aborts the boot if that fails. Give every label the overlay references an
# inert target under a compatible-less node so the overlay applies harmlessly.
python3 - <<'PY'
import re, struct, subprocess
from pathlib import Path
base = Path('/root/ksu-balmuda')
src = base / 'out-mizuki/arch/arm64/boot/dts/qcom/sm7250-kc-mizuki04.dtb'
out = base / 'rescue/x01a-mizuki04.dtb'
ovl = base / 'rescue/x01a-dtbo-b-board.dtbo'
b = (base / 'x01a-stock/dtbo_b.img').read_bytes()
magic, _, _, esz, cnt, off = struct.unpack_from('>6I', b, 0)
assert magic == 0xd7b7ab1e
board_id = subprocess.check_output(['fdtget', '-t', 'x', str(src), '/', 'qcom,board-id'], text=True).split()[0]
for i in range(cnt):
    sz, o = struct.unpack_from('>2I', b, off + i * esz)
    ovl.write_bytes(b[o:o + sz])
    r = subprocess.run(['fdtget', '-t', 'x', str(ovl), '/', 'qcom,board-id'], capture_output=True, text=True)
    if r.returncode == 0 and r.stdout.split()[0] == board_id:
        break
else:
    raise SystemExit(f'no dtbo_b entry for board-id {board_id}')
labels = subprocess.check_output(['fdtget', '-p', str(ovl), '/__fixups__'], text=True).split()
out.write_bytes(src.read_bytes())
dts = subprocess.check_output(['dtc', '-q', '-I', 'dtb', '-O', 'dts', str(out)], text=True)
phandle = max(int(x, 16) for x in re.findall(r'phandle = <0x([0-9a-f]+)>', dts))
subprocess.check_call(['fdtput', '-c', str(out), '/x01a-dtbo-sink'])
for label in labels:
    node = f'/x01a-dtbo-sink/{label}'
    phandle += 1
    subprocess.check_call(['fdtput', '-c', str(out), node])
    subprocess.check_call(['fdtput', '-t', 'u', str(out), node, 'phandle', str(phandle)])
    subprocess.check_call(['fdtput', '-t', 's', str(out), '/__symbols__', label, node])
subprocess.check_call(['fdtoverlay', '-i', str(out), '-o', '/tmp/x01a-overlay-check.dtb', str(ovl)])
print(f'dtbo_b entry {i} (board-id {board_id}) applies cleanly: {len(labels)} labels redirected to /x01a-dtbo-sink')
PY
python3 - <<'PY'
from pathlib import Path
import struct
base = Path('/root/ksu-balmuda')
image = bytearray((base / 'out-mizuki/arch/arm64/boot/Image').read_bytes())
dtb = (base / 'rescue/x01a-mizuki04.dtb').read_bytes()
assert image[:2] != b'MZ' and image[56:60] == b'ARMd'
# X01A ABL loads a 64-bit kernel at KernelBaseAddr + 0x80000.
# Match the ARM64 Image text_offset to that fixed placement.
struct.pack_into('<Q', image, 8, 0x80000)
(base / 'rescue/x01a-linux-kernel.raw').write_bytes(image)
PY
python3 "$base/mkbootimg/mkbootimg.py" \
  --kernel "$base/rescue/x01a-linux-kernel.raw" \
  --ramdisk "$base/rescue/rootfs.cpio.gz" \
  --dtb "$base/rescue/x01a-mizuki04.dtb" \
  --header_version 2 --pagesize 4096 --base 0 \
  --kernel_offset 0x00008000 --ramdisk_offset 0x01000000 \
  --second_offset 0 --tags_offset 0x00000100 --dtb_offset 0x01f00000 \
   --cmdline 'console=ttyMSM0,115200,n8 console=tty0 earlycon=qcom_geni,0x888000 fbcon=map:0 fbcon=nodefer fbcon=font:TER16x32 cpuidle.off=1 arm-smmu.disable_bypass=0 clk_ignore_unused pd_ignore_unused rdinit=/init loglevel=8 ignore_loglevel printk.time=1 panic=0 nokaslr' \
  --output "$base/rescue/x01a-linux-direct.img"
python3 - <<'PY'
from pathlib import Path
import struct
base = Path('/root/ksu-balmuda')
b = (base / 'rescue/x01a-linux-direct.img').read_bytes()
assert b[:8] == b'ANDROID!'
page = struct.unpack_from('<I', b, 36)[0]
size = struct.unpack_from('<I', b, 8)[0]
kernel = (base / 'rescue/x01a-linux-kernel.raw').read_bytes()
dtb = (base / 'rescue/x01a-mizuki04.dtb').read_bytes()
assert b[page:page + size] == kernel
assert struct.unpack_from('<I', b, 40)[0] == 2
kernel_addr = struct.unpack_from('<I', b, 12)[0]
assert kernel_addr == 0x8000
assert struct.unpack_from('<Q', kernel, 8)[0] == 0x80000  # ABL's 64-bit load offset
assert struct.unpack_from('<Q', kernel, 16)[0] >= len(kernel)  # rounded kernel image_size
assert struct.unpack_from('<Q', kernel, 24)[0] & 0x8 == 0x8  # anywhere in physical RAM is valid
assert struct.unpack_from('<I', b, 16)[0] > 0
assert struct.unpack_from('<I', b, 20)[0] == 0x01000000
assert struct.unpack_from('<I', b, 32)[0] == 0x00000100
assert struct.unpack_from('<I', b, 36)[0] == 4096
assert struct.unpack_from('<Q', b, 1652)[0] == 0x01f00000
assert b.find(dtb) >= page + size
kernel_phys = 0xA7E00000 + 0x80000
kernel_end = 0xA7E00000 + 0x10000000
ramdisk_size = struct.unpack_from('<I', b, 16)[0]
ramdisk_rounded = (ramdisk_size + 4095) & ~4095
ramdisk_phys = kernel_end - ramdisk_rounded - 4096
dtb_phys = ramdisk_phys - 0x200000 - 4096
assert kernel_phys % 0x200000 == 0x80000
assert kernel_phys + struct.unpack_from('<Q', kernel, 16)[0] < dtb_phys
assert dtb_phys + len(dtb) < ramdisk_phys
assert ramdisk_phys + ramdisk_rounded + 4096 == kernel_end
print(f'Verified X01A ABL layout: kernel {kernel_phys:#x} (text_offset 0x80000), DTB {dtb_phys:#x}, initramfs {ramdisk_phys:#x}, reserved end {kernel_end:#x}')
PY
# Payload for the Nura linux-balmuda-x01a package (prebuilt kernel).
nura="$base/rescue/nura-kernel"
rm -rf "$nura"
mkdir -p "$nura/boot/dtbs/qcom" "$nura/usr/share/kernel/balmuda-x01a"
make -C "$base/linux-v7.3" O="$base/out-mizuki" ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- \
  INSTALL_MOD_PATH="$nura/usr" INSTALL_MOD_STRIP=1 modules_install >/dev/null
rm -f "$nura"/usr/lib/modules/*/build
cp "$base/rescue/x01a-linux-kernel.raw" "$nura/boot/vmlinuz"
cp "$base/rescue/x01a-mizuki04.dtb" "$nura/boot/dtbs/qcom/sm7250-kc-mizuki04.dtb"
cp "$base/out-mizuki/include/config/kernel.release" "$nura/usr/share/kernel/balmuda-x01a/kernel.release"
tar -C "$nura" --owner=0 --group=0 -cf "$base/rescue/x01a-kernel.tar" .
rm -f "$base/rescue/x01a-linux-kernel.raw"
sha256sum "$base/rescue/x01a-linux-direct.img"
REMOTE
scp "$host:/root/ksu-balmuda/rescue/x01a-linux-direct.img" "$out/x01a-linux-direct.img"
sha256sum "$out/x01a-linux-direct.img"
