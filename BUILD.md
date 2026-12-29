# Build & Deployment Guide — ASUS RT-AX53U (`192.168.1.78`)

All cross-compilation runs on `ubuntu-mcp` (`192.168.1.15`) using the OpenWrt MIPS32-LE (`mipsel_24kc`, musl) toolchain:

```sh
export STAGING_DIR=/home/zero/openwrt-xc220-g3v-v2/staging_dir
export TC=$STAGING_DIR/toolchain-mipsel_24kc_gcc-14.4.0_musl/bin
export CROSS_COMPILE=$TC/mipsel-openwrt-linux-musl-
```

---

## 1. Standalone `ax53u-leds` Add-On (Live on `.78`)

### Build `/usr/sbin/ax53u-led`
```sh
cd /home/zero/ax53u-leds
$TC/mipsel-openwrt-linux-musl-gcc -std=c11 -O2 -Wall -Wextra -Werror -static-libgcc \
  -o rootfs/usr/sbin/ax53u-led src/ax53u-led.c
$TC/mipsel-openwrt-linux-musl-strip rootfs/usr/sbin/ax53u-led

# Verify ELF target and sole libc.so dependency
file rootfs/usr/sbin/ax53u-led
$TC/mipsel-openwrt-linux-musl-readelf -d rootfs/usr/sbin/ax53u-led | grep -E 'NEEDED|SONAME'
```

### Validate Scripts, JSON, and LuCI View
```sh
sh -n rootfs/etc/init.d/ax53u-leds
sh -n rootfs/etc/hotplug.d/ntp/95-ax53u-leds
sh -n install.sh
python3 -m json.tool rootfs/usr/share/luci/menu.d/luci-app-ax53u-leds.json >/dev/null
python3 -m json.tool rootfs/usr/share/rpcd/acl.d/luci-app-ax53u-leds.json >/dev/null
node --check rootfs/www/luci-static/resources/view/system/ax53u_leds.js
```

### Deploy to `.78` (Note: no `sftp-server` on OpenWrt — use `tar | ssh`)
```sh
tar -C /home/zero/ax53u-leds -cf - install.sh rootfs | \
  ssh root@192.168.1.78 '
    set -eu
    rm -rf /tmp/ax53u-leds-pkg
    mkdir -p /tmp/ax53u-leds-pkg
    tar -C /tmp/ax53u-leds-pkg -xf -
    sh /tmp/ax53u-leds-pkg/install.sh
    rm -rf /tmp/ax53u-leds-pkg
  '
```

### Uninstall from `.78`
```sh
tar -C /home/zero/ax53u-leds -cf - install.sh | \
  ssh root@192.168.1.78 'mkdir -p /tmp/ax53u-leds-pkg && tar -C /tmp/ax53u-leds-pkg -xf - && sh /tmp/ax53u-leds-pkg/install.sh uninstall && rm -rf /tmp/ax53u-leds-pkg'
```

### Post-Deploy Verification Checklist
```sh
ax53u-led status --raw
ax53u-led status --json
sysupgrade -l | grep -E 'ax53u|crontabs/root' | sort   # Expect 9 paths
ps w | grep '[c]rond'
ubus call service list '{"verbose":true,"name":"ax53u-leds"}'
```

---

## 2. Custom U-Boot `v2026.10` (LIVE Flashed on `mtd0` + `mtd1`)

> **Guardrail:** Do **not** touch `/home/zero/u-boot-dgs1210-28`, `/home/zero/u-boot-gs1900-8`, or `/home/zero/u-boot-jg926a`.

### Source Baseline & Patches
- Baseline: upstream U-Boot **`v2026.10`** (commit `bdc266ce`).
- Build tree on `.15`: `/home/zero/u-boot-rt-ax53u`
- Patches (mirrored in [uboot/](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/uboot/)):
  1. `0001-mtd-port-MediaTek-NMBM-support-and-env-nmbm-retlen-f.patch` (`b1c3f776`)
  2. `0002-board-asus-add-RT-AX53U-MT7621A-NAND-NMBM-U-Boot-v20.patch` (`3c88a09e`)
  3. `0003-ax53u-harden-NAND-safety-add-ONFI-Mode-1-timing-1004.patch` (`fc2c09b5`)
  4. `0004-ax53u-enable-S-Record-loads-and-add-interactive-ax53.patch` (`814b6136`)
  5. `0005-ax53u-achieve-full-factory-parity-bootmenu-tftpsrv-u.patch` (`9444c2c1`)

To reproduce from a clean `v2026.10` checkout:
```sh
git clone https://source.denx.de/u-boot/u-boot.git u-boot-rt-ax53u
cd u-boot-rt-ax53u
git checkout v2026.10
git am /home/zero/asus_rt_ax53u_uboot_artifacts/000*.patch
```

### Build
```sh
cd /home/zero/u-boot-rt-ax53u
make O=build asus_rt_ax53u_defconfig
make O=build -j$(nproc)
```

Key outputs (mirrored under `/home/zero/asus_rt_ax53u_uboot_artifacts/`):
- `build/u-boot-mt7621.bin` (`331,658 B`, SHA-256 `5e1219da24f1314deceed3f2daff2750f699b06ba0be80b15388b3a392e82fa5`)
- `build/u-boot-spl-ddr.img` (`71,200 B`, SHA-256 `241bb4ac2b93975f08b25c4d48ae50595ec71d826ee8bdfb6e8c23f94ecfc011`)
- `build/u-boot-lzma.img` (`257,930 B`, SHA-256 `8c1a58724c0b79eb66202518e3aac671cc5fe640675358dc385ada63cc87cad0`)

### Environment Image (`128 KiB`, LE CRC32)
```sh
build/tools/mkenvimage -s 0x20000 -o u-boot-env-rt-ax53u-128k.bin \
  /home/zero/asus_rt_ax53u_uboot_artifacts/env_rt_ax53u.txt
# Expected SHA-256: 13cba32f94998f71807bd7e96ecf51d6e8c46965ece1ad3b5498b87cfb29c1dc
# LE CRC32: 0x09ed503f
```

### Offline Verification Summary
See [docs/UBOOT_AND_NAND_SAFETY.md](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/docs/UBOOT_AND_NAND_SAFETY.md) for:
- Dual-stage SPL (`0x80100000`) + Stage 2 LZMA (`0x80200000` @ `0x12000`) CRC32 checks.
- Unicorn MIPS32-LE `prepare_stage_bin()` simulation (`cpu_pll=0xc0005ab2`, `ddr_pll=0x11000000`, `115200`).
- Unicorn MIPS32-LE `mt7621_nfc_setup_data_interface()` simulation (Mode 1 `0x21005134`, `CHECK_ONLY` safe, Modes 2–5 rejected).

### Completed First-Flash Procedure (`2026-12-29`, Executed & Verified)
Because `mtd0` is read-only (`flags=0x0`) in Linux DT, flashing runs from RAM-booted `v2026.10` via UART (`115200 8N1`):
1. Verified stock backup `/home/zero/asus_rt_ax53u_nand_backup_20261229/mtd0_u-boot.bin` (`e0c84c42…d023a8`).
2. Chainloaded `u-boot-lzma.img` (`257,930 B`) into RAM via stock `=>` prompt (`bootm 0x83000000`).
3. Loaded `u-boot-mt7621.bin` (`331,658 B` / `0x50f8a`) to `0x84000000` and verified `hash sha256 0x84000000 0x50f8a` == `5e1219da24f1314deceed3f2daff2750f699b06ba0be80b15388b3a392e82fa5`.
4. Flashed with `ax53uuboot 0x84000000 0x50f8a` (`CRC32=0x57f62e06`, zero bitflips) and confirmed independent `mtd read u-boot 0x85000000 0 0x50f8a; hash sha256` match.
5. Reset `bootcount=0`, ran `saveenv` (`LE CRC32=0x5a0c1d54`), verified `ax53uhealth` (`corr=0 fail=0`, `mirror: OK`).
6. Ran `reset`, verified unattended `SPL` -> `Stage 2` -> `NMBM` -> `Loading Environment from NMBM... OK` -> `ax53uboot` -> OpenWrt `25.12.6` (`43.6 s` to SSH, `fw_printenv` OK).
