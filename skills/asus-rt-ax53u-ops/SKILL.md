---
name: asus-rt-ax53u-ops
description: Operate, back up, upgrade official OpenWrt 25.12.x, manage standalone MT7530 Port LEDs & 19:00-07:00 IST blackout (ax53u-leds), and maintain custom NAND/NMBM U-Boot v2026.10 (ONFI Mode 1, 1004Kc, bootlimit=3) on the ASUS RT-AX53U core AP (192.168.1.78).
---

# ASUS RT-AX53U Operations, LEDs & U-Boot v2026.10 Runbook

Operational reference for the **ASUS RT-AX53U** core AP (`192.168.1.78`, `ax53u`, factory MAC `50:eb:f6:83:9d:40`, MediaTek `MT7621A ver:1 eco:3`, `MIPS 1004Kc`, `256 MiB` DDR3-1200, `128 MiB` `AMD/Spansion S34ML01G2` parallel SLC NAND with **MediaTek NMBM**, `MT7530` MCM switch, `MT7915` AX1800 Wi-Fi), running unmodified official **OpenWrt `25.12.7`** (`r33553-be3d18fc70`, `ramips/mt7621`, `mipsel_24kc`, Linux `6.12.122`, `apk`, upgraded via `owut` from `25.12.6`).

- **Live Add-On:** Standalone zero-kernel-patch **`ax53u-leds`** (MT7530 Port LEDs + LuCI + unconditional `19:00–07:00 IST` blackout, persisted via `/etc/sysupgrade.conf`).
- **Live Bootloader (Flashed `2026-12-29`):** Hardened & ONFI Mode 1 tuned **U-Boot `v2026.10`** (`2026.10-g9444c2c129ce`, 5 commits on `bdc266ce`, **101 commands** vs factory `2018.09`'s 51) is **LIVE on `mtd0` + `mtd1`**. Verified zero-bitflip `ax53uuboot` flash (`CRC32=0x57f62e06`, head `331,658 B` SHA-256 `5e1219da…82fa5`), `saveenv` (`LE CRC32=0x5a0c1d54`, `fw_printenv` OK), unattended boot (`SPL` → Stage 2 `319 ms` → NMBM `51 ms` → OpenWrt), and live `owut`/`sysupgrade` `25.12.6` → `25.12.7` (`71.5 s`, UART detached, all 9 `ax53u-leds` files survived). Note: never power-cycle `ax53u` via `atorch-gr2pws` `.24` — it connects over `ax53u`'s own `phy0-ap1` `WiFi_IoT`!
- **GitHub Repository:** `https://github.com/SanjayRavindran/asus-rt-ax53u-uboot` (pushed from `.15`).
- **Verified `.15` Paths (`ubuntu-mcp`, `192.168.1.15`):**
  - Full read-only NAND backup: `/home/zero/asus_rt_ax53u_nand_backup_20261229/` (`chmod 444` on `.bin`/`.tar.gz`)
  - U-Boot build tree (5 commits on `v2026.10` `bdc266ce`): `/home/zero/u-boot-rt-ax53u`
  - U-Boot artifacts & patches: `/home/zero/asus_rt_ax53u_uboot_artifacts/`
  - `ax53u-leds` source/rootfs/installer: `/home/zero/ax53u-leds/`
  - MIPS32-LE toolchain: `STAGING_DIR=/home/zero/openwrt-xc220-g3v-v2/staging_dir`, `/home/zero/openwrt-xc220-g3v-v2/staging_dir/toolchain-mipsel_24kc_gcc-14.4.0_musl/bin/mipsel-openwrt-linux-musl-`
- **Local Workspace:** `c:\Users\Sanjay\Documents\AI Projects\Asus RT AX 53u\` (`README.md`, `BUILD.md`, `docs/`, `uboot/`, `openwrt/ax53u-leds/`, `skills/asus-rt-ax53u-ops/`).

## 1. Identity & Access
- **LAN IP / SSH:** `192.168.1.78` (`ax53u`, `root@192.168.1.78`, Dropbear SSH key auth from `.15`; note no `sftp-server`, so use `tar | ssh` or `scp -O`).
- **UART Console:** `h61` (`192.168.1.107`), `/dev/ttyUSB0` @ `115200 8N1` via `/home/zero/xc220_uart/uart_ctl.py` (`tmux xc220-uart`).
- **Ports:** `wan` (`mt7530-0:00`, PHY 0, in `br-lan`), `lan1` (`mt7530-0:01`, PHY 1), `lan2` (`mt7530-0:02`, PHY 2), `lan3` (`mt7530-0:03`, PHY 3). `port@0` and `port@4` are DT-disabled (`phy4` unused).
- **Wi-Fi:** `MT7915` (`phy0` 2.4 GHz + `phy1` 5 GHz, `phy0-ap0`/`phy0-ap1` in `br-lan`).
- **System Time:** OpenWrt runs `UTC` by default; `ax53u-led` computes `IST` internally via fixed `+19800s` (`UTC+05:30`).

## 2. Safety Guardrails
- **Live core AP:** **NEVER flash `mtd0`/`mtd1`, run `fw_setenv`, restart `network`/`firewall`/`dnsmasq`, or reboot `192.168.1.78`** without explicit user approval. **Do NOT toggle `atorch-gr2pws` (`.24`) off to power-cycle `.78`** — the plug connects via `ax53u`'s own `phy0-ap1` (`WiFi_IoT`) and cannot be turned back on via HA once `.78` loses power.
- **Calibration protection:** **NEVER erase or overwrite `mtd3` (`factory`) or `mtd4` (`factory2`).**
- **Cross-device isolation:** **NEVER touch** `/home/zero/u-boot-dgs1210-28`, `/home/zero/u-boot-gs1900-8`, `/home/zero/u-boot-jg926a`, or other switches.
- **NAND flash discipline:** Attach UART `115200 8N1` before any U-Boot flash and enforce strict zero-bitflip readback verification before rebooting. **Never re-add `NMBM_F_CREATE` to `board_nmbm_init()`.**
- **No `.bin` dumps in GitHub/docs:** Keep large binary dumps on `.15` only; never commit secrets. Always push GitHub repos from `.15`, never Windows.

## 3. 128 MiB SLC NAND / MediaTek NMBM MTD Map
Flash: `AMD/Spansion S34ML01G2` (`2048 B` page, `64 B` OOB, `128 KiB` PEB, 4-bit HW ECC, `bitflip_threshold=3`). NMBM reserves blocks `960..1023` (`0x07800000..0x08000000`, `0` bad blocks, `NMBM_VER=1.0`, `max_ratio=1`, `max_reserved_blocks=256`).

| Partition | Range | Size | Content | Safety |
|---|---|---:|---|---|
| `mtd0` `u-boot` | `0x000000..0x080000` | `512 KiB` | **LIVE:** custom `v2026.10-g9444c2c129ce` (`331,658 B`); full `4bb017f3…4b55` | Approval + UART |
| `mtd1` `u-boot-env` | `0x080000..0x0e0000` | `384 KiB` | `128 KiB` LE-CRC32 `0x5a0c1d54` (`/dev/mtd1 0x0 0x20000 0x20000`, `0708162b…21c35`) | Env |
| `mtd2` `nvram` | `0x0e0000..0x1e0000` | `1 MiB` | Stock ASUS NVRAM | Preserve |
| `mtd3` `factory` | `0x1e0000..0x2e0000` | `1 MiB` | RF cal + MAC `50:eb:f6:83:9d:40` (`+0x04`) | **PROTECTED** |
| `mtd4` `factory2` | `0x2e0000..0x3e0000` | `1 MiB` | Mirror of `mtd3` (`CRC32=0x0a7f6a60`) | **PROTECTED** |
| `mtd5` `firmware` | `0x3e0000..0x35e0000` | `50 MiB` | OpenWrt `25.12.7` (`mtd6` + `mtd7`) | Sysupgrade/TFTP |
| `mtd6` `kernel` | `0x3e0000..0x7e0000` | `4 MiB` | Legacy MIPS LZMA uImage (`load=ep=0x80001000`) | OS kernel |
| `mtd7` `ubi` | `0x7e0000..0x35e0000` | `46 MiB` | `ubi0` (`rootfs` `39` LEBs, `rootfs_data` `306` LEBs) | OS rootfs/overlay |
| `mtd8` `firmware2` | `0x35e0000..0x67e0000` | `50 MiB` | Secondary slot | Backup |
| `mtd9` `jffs2` | `0x67e0000..0x7800000` | `16.125 MiB` | Stock JFFS2 | Stock leftover |

## 4. Verified Hardware Registers, Clocks & Stock `mtd0` Audit
- **CPU / DRAM:** `880 MHz` (`cpu_pll_cfg=0xc0005ab2`), **DDR3-1200 MT/s** (`ddr_pll_cfg=0x11000000`), `ddr3_act` has 0 diffs vs `CONFIG_MT7621_DRAM_DDR3_2048M`.
- **Stage SRAM:** Stock `mtd0` `+0x011d24` matches official `mt7621_stage_sram.bin` byte-for-byte (`1dda68aa089f0ff262e01539b990dea478952e9fb68bcc0a8cd6f76f0135c62e`).
- **SoC Peripherals:** `NFI_BASE=0x1e003000`, `NFI_ECC_BASE=0x1e003800`, `GPIO=0x1e000600`, `UART0=0x1e000c00`, `ETH=0x1e100000`, `NFI_FDM_SIZE=8`.
- **ONFI Timing (`125 MHz` NFI):** Stock/default `0x30c77fff` (`~256 ns/byte`) → Mode 0 `0x31c07388` (`~104 ns/byte`, `2.46×`) → **Mode 1 `0x21005134` (`~56 ns/byte`, `4.57×`)** (`WST=3, RLT=4`); Modes 2–5 rejected (`rc=-524`).
- **Pinctrl & GPIOs:** `0xbe000060=0x000a05ac` (`wdt` pin 18 & `pcie reset` pin 19 as `gpio`, matching live OpenWrt). Active-low GPIOs: `13`=`blue:power`, `14`=`blue:usb`, `15`=WPS button (`bootmenu 10`), `16`=Reset button (`recovery`). `mt76-phy0`/`mt76-phy1` = MT7915 internal LED pins.

## 5. Standalone `ax53u-leds` Add-On & Forced 19:00–07:00 IST Blackout
Zero-kernel-patch userspace MT7530 Port LED controller (`/usr/sbin/ax53u-led`, `15,024 B` stripped MIPS32-LE, `libc.so` only via `-static-libgcc`, `flock` `/var/lock/ax53u-led.lock`) that survives official OpenWrt `sysupgrade`/`owut`.

- **MT7530 Internal GPHY (`0x03a29412`) LED Registers (native C45 `MMD 0x1f`, verified live on `wan`/`lan1`–`lan3`):**
  - `0x21=0x800a`, `0x22=0x0c00`, `0x23=0x1400`, `LED0` `0xc007/0x003f`, `LED1` `0xc006/0x003c`, `LED2` `0xc001/0x0003` (`EN=BIT(15)`, `POL=BIT(14)=1`).
  - Modes: `hw`, `link_only` (`BLK=0`), `on` (`0xc040/0x0000`), `off` (`0xc000/0x0000`), `blink` (`0xc000/0x0200`).
- **CLI:** `status [--json] [--raw]`, `set <wan|lan1|lan2|lan3|all> <mode>`, `power <default|on|off|heartbeat>`, `stealth <on|off>`, `apply`.
- **LuCI:** `System -> Port LEDs` (`admin/system/ax53u-leds`) with live status table & active IST blackout banner.
- **Forced 19:00–07:00 IST Blackout (overrides ALL UCI):** `+19800s` (`UTC+05:30`), cron `0,30 * * * * /usr/sbin/ax53u-led apply` (`crond` enabled), NTP hotplug `/etc/hotplug.d/ntp/95-ax53u-leds` (verified auto-restoring daytime `hw` mode after reboot clock sync), `procd` triggers on `ax53u_leds` + `system`.
- **Sysupgrade Persistence (9 paths in `/etc/sysupgrade.conf`):** `/usr/sbin/ax53u-led`, `/etc/config/ax53u_leds`, `/etc/init.d/ax53u-leds`, `/etc/rc.d/S95ax53u-leds`, `/etc/hotplug.d/ntp/95-ax53u-leds`, `/etc/crontabs/root`, `/usr/share/luci/menu.d/luci-app-ax53u-leds.json`, `/usr/share/rpcd/acl.d/luci-app-ax53u-leds.json`, `/www/luci-static/resources/view/system/ax53u_leds.js`.

## 6. Live Custom U-Boot `v2026.10` (Flashed on `mtd0` + `mtd1`)
- **Commits on `v2026.10` (`bdc266ce`):**
  - `b1c3f776`: `mtd: port MediaTek NMBM support and env/nmbm retlen fix`
  - `3c88a09e`: `board: asus: add RT-AX53U (MT7621A + NAND/NMBM) U-Boot v2026.10 support`
  - `fc2c09b5`: `ax53u: harden NAND safety, add ONFI Mode 1 timing, 1004Kc/-O2 tuning, and ax53uhealth`
  - `814b6136`: `ax53u: enable S-Record (loads) and add interactive ax53uload transfer menu`
  - `9444c2c1`: `ax53u: achieve full factory parity (bootmenu, tftpsrv, upgrade/eeprom, WPS, skip BBT scan)` (fixes uninit `u16 bad` in `mt7621_nfc_block_bad()`, removes `NMBM_F_CREATE`, `MIPS_RELOCATION_TABLE_SIZE=0x9000`)
- **Live Flash & Unattended Boot (`9444c2c1`, `2026-12-29`):** Flashed from RAM-booted `v2026.10` via `ax53uuboot` (`CRC32=0x57f62e06`, 0 bitflips, readback `5e1219da…82fa5`), `saveenv` (`LE CRC32=0x5a0c1d54`, `fw_printenv` OK), unattended `reset` (`SPL` → Stage 2 `319 ms` → NMBM `51 ms` → `Loading Environment from NMBM... OK` → `ax53uboot` `2,153 ms` / `1,508 KiB/s` → OpenWrt `25.12.6`, SSH `43.6 s`, `ubi0` `0` bad/`0` corrupted). Full `mtd0`: `4bb017f3d24ff870ef22638c322facc8fdade135eda00bf34643d57ce0204b55`; full `mtd1`: `0708162bfdc10a4eaff36bb38d2d2443a461f82a8259600d0149ead66e621c35`.
- **10-Test Intense RAM-Boot Results (`9444c2c1`):** `mtest` `16 MiB` 2 passes `0` errors, `6.5 MiB` NAND read+`sha256` exact match, `ax53uhealth`/`ax53ueeprom check` `corr=0 fail=0` `factory==factory2` (`0x0a7f6a60`), `4 MiB` TFTP `6.6 MiB/s` exact match, `tftpsrv` WRQ `2,952 KiB/s` exact match, `ax53uload` `0` + `lzmadec` == `u-boot-dtb.bin`, USB XHCI + `ax53uled` bit 14 + `mii dump 1 0` OK, negative safety rejections OK, `ax53uboot` `1,742 ms` (`1,864 KiB/s`), manual cold power-cycle OK.
- **Commands (`101` total vs factory `51`):**
  - Custom: `ax53uboot [1|2|offset]`, `ax53ubootm [addr]`, `ax53urestore <addr> <len>`, `ax53uuboot <addr> <len>`, `ax53uupgrade <fw|uboot> [addr] [file]`, `ax53ueeprom [check|sync1to2|sync2to1]`, `ax53uhealth`, `ax53uled <power|usb> <on|off>`, `ax53uload [addr] [file]` (`0`=TFTP, `1`=Xmodem, `2`=Ymodem, `3`=Kermit, `4`=S-Record).
  - Factory parity + bonus: `bootmenu` (`run menu`, `bootmenu_0..7`, WPS GPIO 15), `tftpsrv` (`run tftp_rescue`), `tftpput`, `tftpboot`, `loadx`/`loady`/`loadb`/`loads`/`saves`, `lzmadec`, `mii`, `mdio`, `hash sha256`, `mtd`, `mtdparts`, `nmbm`, `eraseenv`, `usb`/`fat*`, `dm`, `pinmux`, `wdt`.

## 7. Verified Artifact Inventory (SHA-256)
- `u-boot-mt7621.bin` (`331,658 B`, `36.7%` headroom): `5e1219da24f1314deceed3f2daff2750f699b06ba0be80b15388b3a392e82fa5`
- `u-boot-spl-ddr.img` (`71,200 B`): `241bb4ac2b93975f08b25c4d48ae50595ec71d826ee8bdfb6e8c23f94ecfc011`
- `u-boot-lzma.img` (`257,930 B`): `8c1a58724c0b79eb66202518e3aac671cc5fe640675358dc385ada63cc87cad0`
- `u-boot-env-rt-ax53u-128k.bin` (`131,072 B`, LE CRC32 `0x09ed503f`): `13cba32f94998f71807bd7e96ecf51d6e8c46965ece1ad3b5498b87cfb29c1dc`
- `0001-mtd-port-MediaTek-NMBM-support-and-env-nmbm-retlen-f.patch`: `3ad72c0f66b036f19080a05f745cb038a20a8df23fdb1dd86df0e1ce123fc344`
- `0002-board-asus-add-RT-AX53U-MT7621A-NAND-NMBM-U-Boot-v20.patch`: `83025da31a2cc4ce20157a1ea23fb9509f14150a737b3072e55f1b4be22201a5`
- `0003-ax53u-harden-NAND-safety-add-ONFI-Mode-1-timing-1004.patch`: `a050f8abe595f2fec2f3300c0fb611f7c3edd2bea7895a95d5506e9155f31a0f`
- `0004-ax53u-enable-S-Record-loads-and-add-interactive-ax53.patch`: `0c37ad6ab20d737b2bd9a6cd1b2950da4fc6d3da1e328f07460f5224a9ace85e`
- `0005-ax53u-achieve-full-factory-parity-bootmenu-tftpsrv-u.patch`: `2b3bbbd678a1f0769f699b63eb84f2df015d95295b04a20e478432851f199bb9`
- `full_nand_nmbm_logical_120M.bin` (`125,829,120 B`): `b096c2daaa5be5bf559d9fe4ff7167e763a3508bce1cc9625256b8344b89e0b3`
- `mtd0_u-boot.bin` (stock): `e0c84c42ede5e0701e0d6368e6eabecd835ffeacd8cb2e9bf0e23d5382d023a8`
- `mtd3_factory.bin` (`== mtd4_factory2.bin`): `b4d18121ef53f0d49ab60797efaf6e9c861b5d9a4484a2de1b42901c94f49c63`
- `sysupgrade_config_backup.tar.gz`: `70024b30cb00a2ef9fbcf827aafa33cd30167fdc1c00aa18a32f2e1f7129963b`
- `sysupgrade_config_backup_pre_25.12.7.tar.gz` (`19K`): `4465fc2253a8559e98d7555a9b2e546db4490170846b5e0cdfaeb34488083791`

## 8. Recovery, Upgrade & Rollback Quick Reference
- **Bootloader write path:** `mtd0` is read-only (`flags=0x0`) in Linux DT — bootloader updates and rollbacks run from U-Boot over UART (`115200 8N1` via `h61` `.107` `/dev/ttyUSB0`).
- **Bootcount guard:** `bootcount=0`, `bootlimit=3`, `upgrade_available=0` (`CONFIG_BOOTCOUNT_ENV=y` performs zero NAND writes on normal boots; set `upgrade_available=1` only for guarded test boots so 3 failed boots fall back to `altbootcmd` → `run recovery`).
- **Hardware buttons at boot:** Hold **Reset** (`GPIO 16`, active-low) → TFTP recovery (`ax53u-recovery.bin`); hold **WPS** (`GPIO 15`, active-low) → `bootmenu 10`.
- **Rescue without a TFTP server:** Run `run tftp_rescue` (`tftpsrv 0x83000000` listening on `192.168.1.78:69` for UDP WRQ push), or `ax53uload` (`0`=TFTP, `1`=Xmodem, `2`=Ymodem, `3`=Kermit, `4`=S-Record).
- **Stock `2018.09` rollback:** TFTP-load `/home/zero/asus_rt_ax53u_nand_backup_20261229/mtd0_u-boot.bin` (`e0c84c42ede5e0701e0d6368e6eabecd835ffeacd8cb2e9bf0e23d5382d023a8`), verify RAM SHA-256, flash via `ax53uuboot`, and run `eraseenv` (stock `mtd1` was all `0xFF`).
- **Routine OpenWrt upgrades:** `owut download` → `sysupgrade -T /tmp/firmware.bin` → verify kernel uImage (`magic=0x27051956`, `load=ep=0x80001000`, `size <= 4 MiB`) → `sysupgrade -v /tmp/firmware.bin`.
