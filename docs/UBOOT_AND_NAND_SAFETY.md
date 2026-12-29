# ASUS RT-AX53U Custom U-Boot `v2026.10` & NAND/NMBM Safety Reference

> **Status:** **LIVE on OpenWrt `25.12.7` (`r33553-be3d18fc70`, Linux `6.12.122`) + U-Boot `v2026.10` (`2026.10-g9444c2c129ce`, `mtd0` + `mtd1`).** Hardened & tuned U-Boot (**101 commands** vs factory's 51) passed dual Unicorn simulations, the 10-test intense RAM-boot battery (plus manual cold power-cycle), zero-bitflip `ax53uuboot` flash, `saveenv` (`LE CRC32=0x5a0c1d54`), unattended boot, and live `owut`/`sysupgrade` upgrade from `25.12.6` → `25.12.7` (`71.5 s`, UART detached, `fw_printenv` OK, all 9 `ax53u-leds` files preserved).

## 1. Flash Architecture (128 MiB Parallel SLC NAND + MediaTek NMBM)
- **Chip:** `AMD/Spansion S34ML01G2` (`2048 B` page, `64 B` OOB, `128 KiB` PEB, 4-bit HW ECC, `bitflip_threshold=3`, `NFI_FDM_SIZE=8`).
- **NMBM Management Region:** Blocks `960..1023` (`0x07800000..0x08000000`), `0` bad blocks, `NMBM_VER=1.0`, `max_ratio=1`, `max_reserved_blocks=256` (exact match to OpenWrt `mtk_bmt_nmbm.c`).
- **Logical `mtdparts`:** `nmbm0:512k(u-boot),384k(u-boot-env),1024k(nvram),1024k(factory),1024k(factory2),51200k(firmware),51200k(firmware2),16512k(jffs2)`

| Partition | Range | Size | SHA-256 (Verified Read-Only Dump) | Notes |
|---|---|---:|---|---|
| `mtd0` `u-boot` | `0x000000..0x080000` | `512 KiB` | `e0c84c42ede5e0701e0d6368e6eabecd835ffeacd8cb2e9bf0e23d5382d023a8` | 2-pass PASS |
| `mtd1` `u-boot-env` | `0x080000..0x0e0000` | `384 KiB` | `c97fce784428a2e10cd6d4ef97ccc756f2e4c1b146a9b9dc5415d4e3e245b70a` | 2-pass PASS; `/dev/mtd1 0x0 0x20000 0x20000` |
| `mtd2` `nvram` | `0x0e0000..0x1e0000` | `1 MiB` | `4d313191c0a421ba0f5c0ecfb86fe1ee1b9d1eb92c3fdc7336c86f133cb5c97e` | 2-pass PASS |
| `mtd3` `factory` | `0x1e0000..0x2e0000` | `1 MiB` | `b4d18121ef53f0d49ab60797efaf6e9c861b5d9a4484a2de1b42901c94f49c63` | **PROTECTED** (`== mtd4`, MAC `50:eb:f6:83:9d:40`) |
| `mtd4` `factory2` | `0x2e0000..0x3e0000` | `1 MiB` | `b4d18121ef53f0d49ab60797efaf6e9c861b5d9a4484a2de1b42901c94f49c63` | **PROTECTED** (`== mtd3`, `CRC32=0x0a7f6a60`) |
| `mtd5` `firmware` | `0x3e0000..0x35e0000` | `50 MiB` | `37c89f4519aed42128e584b7f780a6cceedb8b6bca25fe711f1f8c23868cf2ed` | `== mtd6 + mtd7` |
| `mtd6` `kernel` | `0x3e0000..0x7e0000` | `4 MiB` | `5ddf8fd2a63647774ded2277fa7774e3c47c5b9b9f39b8ec67258c0663c327d9` | 2-pass PASS (legacy LZMA uImage) |
| `mtd7` `ubi` | `0x7e0000..0x35e0000` | `46 MiB` | `f191224a2f82d8bdd15bdca73118cc34c75e9215332baa4b35cfd8f48d24c47d` | `ubi0`: `rootfs` 39 LEBs, `rootfs_data` 306 LEBs |
| `mtd8` `firmware2` | `0x35e0000..0x67e0000` | `50 MiB` | `d5f8bd7cc437a226685b70640f05181f37015db2beb52820aad651fc5e92f5bb` | 2-pass PASS |
| `mtd9` `jffs2` | `0x67e0000..0x7800000` | `16.125 MiB` | `3f66ac96ddc511e5bcc0b8cd4e3232bbb13d5c6c6404175b319c55ce2353f355` | 2-pass PASS |

Backup metadata is stored in [docs/backup_meta/](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/docs/backup_meta/). Full binary dumps stay on `.15` at `/home/zero/asus_rt_ax53u_nand_backup_20261229/`.

## 2. Stock `mtd0` Audit & Hardware Register Parity
- **BootROM SPL Header:** `magic=0x27051956`, `"MT7621 NAND"`, `load=ep=0x80100000`, `size=0x1b0c4`.
- **Stage SRAM Preloader:** `+0x011d24` matches official `mt7621_stage_sram.bin` byte-for-byte (`1dda68aa089f0ff262e01539b990dea478952e9fb68bcc0a8cd6f76f0135c62e`).
- **Clocks & DRAM:** CPU `880 MHz` (`cpu_pll_cfg=0xc0005ab2`), **DDR3-1200 MT/s** (`ddr_pll_cfg=0x11000000`), `ddr3_act` at `0x017134` has **0 diffs** vs upstream `CONFIG_MT7621_DRAM_DDR3_2048M`.
- **Peripherals:** `NFI_BASE=0x1e003000`, `NFI_ECC_BASE=0x1e003800`, `GPIO=0x1e000600`, `UART0=0x1e000c00`, `ETH=0x1e100000`, `MT7530` MCM switch, pinctrl `gpios` includes `"pcie reset"` (pin 19).

## 3. ONFI Dynamic NAND Timing (`125 MHz` NFI Clock)
Ported `mt7621_nfc_setup_data_interface()` from OpenWrt Linux (fixing `CHECK_ONLY` so it never clobbers `NFI_ACCCON` and guarding unsigned underflows). Applied identically in both **SPL** and **U-Boot**:

| Mode | `NFI_ACCCON` | Cycle (`ns/byte`) | Speedup vs Default | Unicorn `CHECK_ONLY` |
|---|---|---:|---:|---|
| Default / Stock | `0x30c77fff` | `~256` | `1.00×` | — |
| ONFI Mode 0 | `0x31c07388` | `~104` | `2.46×` | OK (no clobber) |
| **ONFI Mode 1 (Active)** | **`0x21005134`** | **`~56`** | **`4.57×`** | OK (no clobber) |
| ONFI Modes 2–5 | Rejected | — | — | `rc=-524` (`twst/trlt >= 3` floor) |

## 4. NAND Safety Hardening & Performance Changes
- **`env/nmbm.c` bug fixes:** passes `&retlen` to `mtd_write()` (fixes NULL-deref from OpenWrt patch `100-11`) and replaces a `128 KiB` stack buffer with `memalign()`/`free()`.
- **`-EUCLEAN` bitflip handling:** `env/nmbm.c` (`readenv`), `board.c` (MAC load), and `ax53uboot` tolerate corrected bitflips with a console warning; `ax53uuboot` enforces **zero bitflips** on freshly flashed `mtd0`.
- **Redundant calibration fallback:** `factory` (`0x1e0004`) / `factory2` (`0x2e0004`) MAC fallback & parity check.
- **`ax53urestore` stale-UBI fix:** erases the **full `50 MiB` `firmware` partition (`0x3e0000..0x35e0000`)** before writing `factory.bin`.
- **`ax53uuboot` dual-stage verification:** checks Stage 1 BootROM SPL (`0x80100000`) and Stage 2 `u-boot-lzma.img` (`0x80200000` @ `ALIGN(spl, 4096)`) before erasing `mtd0`.
- **Watchdog & bloat:** `# CONFIG_WATCHDOG_AUTOSTART is not set`, `# CONFIG_BOOTSTD is not set`.
- **Compiler & network tuning:** `CONFIG_MIPS_TUNE_1004KC` (`-O2 -march=mips32r2 -mtune=1004kc`), `CONFIG_OPTIMIZE_INLINING=y`, `CONFIG_SPL_OPTIMIZE_INLINING=y`, `CONFIG_CC_OPTIMIZE_LIBS_FOR_SPEED=y`, `CONFIG_TFTP_WINDOWSIZE=16`, `CONFIG_TFTP_BLOCKSIZE=1468`.

## 5. Custom U-Boot Commands & Environment (Factory Parity Matrix)
Full env file: [uboot/env_rt_ax53u.txt](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/uboot/env_rt_ax53u.txt) (`bootlimit=3`, `upgrade_available=0`, `ipaddr=192.168.1.78`, `serverip=192.168.1.15`, Reset GPIO 16 → recovery, WPS GPIO 15 → `bootmenu 10`).

- `ax53uboot [1|2|offset]` — boots OpenWrt kernel from `mtd6`/`mtd8` with throughput telemetry (`KiB/s`).
- `ax53ubootm <addr>` — boots uImage/FIT from RAM.
- `ax53urestore <addr> <len>` — validates image, erases full `50 MiB` `mtd5`, flashes & verifies.
- `ax53uuboot <addr> <len>` — dual-stage validates SPL + Stage 2, flashes `mtd0`, rejects any `-EUCLEAN` bitflip.
- `ax53uupgrade <firmware|uboot> [addr] [filename]` — factory `mtkupgrade` parity across all 5 load protocols + safe flash/verify.
- `ax53ueeprom [check|sync1to2|sync2to1]` — factory EEPROM check & explicit zero-bitflip mirror repair.
- `ax53uhealth` — read-only audit of `NFI_ACCCON`, ECC stats, NMBM info, `factory`/`factory2` CRC32 (`0x0a7f6a60`), kernel header, and env CRC32.
- `ax53uload [addr] [filename]` — interactive 5-protocol load menu (`0` TFTP `tftpboot`, `1` Xmodem `loadx`, `2` Ymodem `loady`, `3` Kermit `loadb`, `4` S-Record `loads` with `SYS_LOADS_BAUD_CHANGE`).
- `ax53uled <power|usb> <on|off>` — controls SoC GPIO 13/14 LEDs from U-Boot.
- **Factory-parity + bonus commands (`101` total):** `bootmenu` (`run menu`, `bootmenu_0..7`), `tftpsrv` (`run tftp_rescue`), `tftpput`, `saves`, `lzmadec`, `mii`, `mdio`, `hash sha256`, `mtd`, `mtdparts`, `nmbm`, `eraseenv`, `usb`/`fat*`, `dm`, `pinmux`, `wdt`.

## 6. Offline & Live RAM-Boot Verification Results
- **Dual-stage image (`9444c2c1`, `2026.10-g9444c2c129ce`):** `u-boot-spl-ddr.img` (`71,200 B`, `63.8%` headroom under `0x30000`) + `u-boot-lzma.img` (`257,930 B` @ `0x12000`, decompresses cleanly to `u-boot-dtb.bin` byte-for-byte) → total `u-boot-mt7621.bin` **`331,658 B`** (`36.7%` headroom under `512 KiB`, `MIPS_RELOCATION_TABLE_SIZE=0x9000`).
- **Command table:** `101` compiled commands (all 21 factory-parity + custom commands confirmed in `System.map`).
- **Critical RAM-boot bug caught & fixed (`2cb68121` → `9444c2c1`):** `mt7621_nfc_block_bad()` had an uninitialized stack `u16 bad;` compared as 16-bit against `0xFF`, causing all blocks to appear bad once `NAND_SKIP_BBTSCAN` bypassed `chip->bbt`. Fixed (`u16 bad = 0;` + 8-bit/16-bit mask) AND removed `NMBM_F_CREATE` from `board_nmbm_init()` so live NAND can never be auto-formatted on signature failure.
- **Live UART RAM-boot (`9444c2c1` via `h61` `.107` `/dev/ttyUSB0`, zero NAND writes):**
  - **NMBM attach:** **`29 ms`** (`06:36:50.596` → `06:36:50.625`, **62× faster** than prior `1,811 ms`; matches stock `26 ms`), signature block `1023`, info tables `960`/`963`.
  - **`ax53uhealth` / `ax53ueeprom check`:** `NFI_ACCCON=0x21005134` (`~56 ns/byte`), `corr=0 fail=0`, `factory == factory2` (`CRC32=0x0a7f6a60`, `MAC=50:eb:f6:83:9d:40` valid), kernel uImage valid.
  - **New commands verified live:** `ax53uload` (`0–4` menu, `q` cancels), `bootmenu 5` (all 8 items + `0. Exit`, `Ctrl-C` exits), `mii info` (PHYs `0x00..0x04` `OUI=0xE8A5`, `PHY 0x1F` `MT7530`), `tftpsrv`/`tftpput`/`loads`/`saves`/`lzmadec`/`ax53uupgrade`, `ax53u_reset_btn=0`, `ax53u_wps_btn=0`.
  - **Prior `fc2c09b5` register/LED/TFTP audit:** `0xbe00002c=0x40a00000`, `0xbe000060=0x000a05ac` (matches live OpenWrt `pinmux-pins`), `0xbe00300c=0x21005134`, `0xbe000600=0x04046000`, `ax53uled power off/on` toggled `0xbe000620` (`0x0bf1e007` ↔ `0x03d1c007`), TFTP `5.6 MiB/s`.
  - **`ax53uboot` → OpenWrt `25.12.6`:** NAND read **`1,697 ms` (`1,914 KiB/s`)** (`1,625 ms` / `1,998 KiB/s` on `fc2c09b5` vs stock `1,872 ms` / `~1,735 KiB/s`), `mtd0` SHA-256 unchanged (`e0c84c42ede5e0701e0d6368e6eabecd835ffeacd8cb2e9bf0e23d5382d023a8`), `ubi0` `0` bad/`0` corrupted PEBs, `95-ax53u-leds` NTP hotplug restored daytime `hw` mode automatically once clock synced (`12:08 IST`).
- **Unicorn 5a (`prepare_stage_bin`):** `cpu_pll_cfg=0xc0005ab2` (880 MHz), `ddr_pll_cfg=0x11000000` (DDR3-1200 MT/s), `baudrate=115200`, `ddr3_act`/`ddr2_act` match stock `mtd0` byte-for-byte.
- **Unicorn 5b (`mt7621_nfc_setup_data_interface`):** Mode 0 `0x31c07388` (`2.46×`), Mode 1 `0x21005134` (`4.57×`), Modes 2–5 rejected (`rc=-524`), `CHECK_ONLY` never modifies `NFI_ACCCON`.
- **10-Test Intense RAM-Boot Battery (`9444c2c1`, zero NAND writes):**
  - `mtest 0x84000000 0x85000000 0xaa55aa55 2`: 2 passes, **0 errors** (`0.68 s`).
  - `6.5 MiB` NAND read + `hash sha256`: `u-boot` (`e0c84c42…`), `factory` & `factory2` (`b4d18121…`), `firmware` (`5ddf8fd2…`) — all exact matches.
  - `ax53uhealth` / `ax53ueeprom check`: `NFI_ACCCON=0x21005134`, `corr=0 fail=0`, `factory==factory2` (`0x0a7f6a60`).
  - `ping` + `4 MiB` TFTP client + `sha256`: `.15`/`.1` alive, **`6.6 MiB/s`**, exact SHA-256 match.
  - `tftpsrv 0x84000000` WRQ push rescue: pushed `131,072 B` env in `0.043 s` (`2,952 KiB/s` client), SHA-256 `13cba32f…c1dc` exact match.
  - `ax53uload` option `0` + `lzmadec`: fetched `257,930 B` (`4 MiB/s`), decompressed `697,992 B` (`0xaa688`) matching `u-boot-dtb.bin` (`7ff77946…22e7d`).
  - Peripherals: `usb start` (XHCI 0.96 root hub), `wdt list` (not started), `ax53uled usb on/off` (`0xbe000620` bit 14 toggle), `mdio list`, `mii dump 1 0`, `dm tree`, `pinmux list` (`pinctrl@1e000060`).
  - Negative safety rejections (zeroed `0x85000000`): `ax53uuboot` (`bad uImage magic`), `ax53urestore` (`invalid factory.bin size`), `ax53ubootm` (`unknown image magic`).
  - `ax53uboot` → OpenWrt `25.12.6`: `1,742 ms` (`1,864 KiB/s`), SSH `38.5 s`, NTP hotplug restored `hw` mode.
  - Cold power-cycle (manual; Atorch relay skipped because `atorch-gr2pws` `.24` associates to `ax53u`'s own `phy0-ap1` `WiFi_IoT`): clean `stage1` → DDR3-1200 cal → NMBM → `ubi0` (`0` bad/`0` corrupted) → OpenWrt `25.12.6`.
- **Live Flash & Unattended Boot (`2026-12-29`):**
  - `ax53uuboot 0x84000000 0x50f8a`: `OK! VERIFIED 331658 B @0x00000000 CRC32=0x57f62e06` (**0 bitflips**); independent `mtd read` SHA-256 `5e1219da…82fa5`.
  - `setenv bootcount 0; saveenv`: `LE CRC32=0x5a0c1d54`; full `/dev/mtd0` SHA-256 = `4bb017f3d24ff870ef22638c322facc8fdade135eda00bf34643d57ce0204b55`, `/dev/mtd1` = `0708162bfdc10a4eaff36bb38d2d2443a461f82a8259600d0149ead66e621c35`.
  - Unattended `reset`: `U-Boot SPL 2026.10-g9444c2c129ce` → Stage 2 (`319 ms`) → NMBM (`51 ms`) → `Loading Environment from NMBM... OK` → `ax53uboot` (`2,153 ms`, `1,508 KiB/s`) → OpenWrt `25.12.6` (SSH `43.6 s`, `fw_printenv` OK, `0` NAND/UBI errors).
  - Live `owut`/`sysupgrade` `25.12.6` → `25.12.7` (`r33553-be3d18fc70`, Linux `6.12.122`, `71.5 s`, UART detached): `mtd0`/`mtd1`/`mtd3`/`mtd4` unchanged, `fw_printenv` OK, `owut check` up-to-date, `ubi0` `0` bad/`0` corrupted, all **9** `ax53u-leds` files survived.
- **Env image:** `u-boot-env-rt-ax53u-128k.bin` (`131,072 B`), LE CRC32 `0x09ed503f`, SHA-256 `13cba32f94998f71807bd7e96ecf51d6e8c46965ece1ad3b5498b87cfb29c1dc`.
