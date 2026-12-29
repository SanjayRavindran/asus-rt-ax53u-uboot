# ASUS RT-AX53U (192.168.1.78) — Full NAND Backup & Custom U-Boot v2026.10

> **Status:** **LIVE on OpenWrt `25.12.7` (`r33553-be3d18fc70`, Linux `6.12.122`) + custom U-Boot `v2026.10` (`g9444c2c129ce`, `mtd0` + `mtd1`).** Upgraded cleanly via `owut` + `sysupgrade` (no UART needed; `71.5 s` round-trip). All **9** `ax53u-leds` files (with **forced 19:00–07:00 IST blackout**) survived `sysupgrade` intact, `fw_printenv` OK, `mtd0`/`mtd1`/`mtd3`/`mtd4` verified unchanged.  
> **Live `mtd0`:** `head -c 331658 /dev/mtd0 | sha256sum` = `5e1219da24f1314deceed3f2daff2750f699b06ba0be80b15388b3a392e82fa5` (full `512 KiB`: `4bb017f3d24ff870ef22638c322facc8fdade135eda00bf34643d57ce0204b55`).  
> **Live `mtd1`:** `sha256sum /dev/mtd1` = `0708162bfdc10a4eaff36bb38d2d2443a461f82a8259600d0149ead66e621c35` (LE CRC32 `0x5a0c1d54`, `fw_printenv` OK).  
> **Stock backup preserved on `.15`:** `mtd0_u-boot.bin` = `e0c84c42ede5e0701e0d6368e6eabecd835ffeacd8cb2e9bf0e23d5382d023a8`.

## Repository & Documentation Index

| Path | Description |
|---|---|
| [BUILD.md](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/BUILD.md) | Reproducible build, test, deploy & approval-gated UART flash guide |
| [docs/LEDS_AND_BLACKOUT.md](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/docs/LEDS_AND_BLACKOUT.md) | Hardware LED matrix, MT7530 `MMD 0x1f` regs, `ax53u-leds` CLI/LuCI & 19:00–07:00 IST blackout |
| [docs/UBOOT_AND_NAND_SAFETY.md](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/docs/UBOOT_AND_NAND_SAFETY.md) | 128 MiB SLC NAND/NMBM map, ONFI Mode 1 timing, safety fixes & Unicorn sims |
| [docs/backup_meta/](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/docs/backup_meta/) | Verification logs, `SHA256SUMS.txt`, `proc_mtd.txt`, `board_json.txt`, `ubinfo.txt` |
| [uboot/](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/uboot/) | 5 git patches (`0001`–`0005`), `env_rt_ax53u.txt`, `SHA256SUMS.txt` (binaries kept on `.15`) |
| [openwrt/ax53u-leds/](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/openwrt/ax53u-leds/) | C11 source, MIPS32-LE binary, UCI, `procd`, NTP hotplug, LuCI view & `install.sh` |
| [skills/asus-rt-ax53u-ops/SKILL.md](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/skills/asus-rt-ax53u-ops/SKILL.md) | Operational runbook skill (published to `skills-repo` & local Antigravity skills) |

## Important Hardware Finding
`192.168.1.78` (**ASUS RT-AX53U**, MediaTek `MT7621A ver:1 eco:3`, `256 MiB` DDR3, OpenWrt `25.12.7` `ramips/mt7621` `mipsel_24kc`, upgraded from `25.12.6`, MAC `50:eb:f6:83:9d:40`) does **not** use SPI-NOR flash. It uses **128 MiB parallel SLC NAND** (`AMD/Spansion S34ML01G2`, `2048 B` page, `64 B` OOB, `128 KiB` eraseblock, 4-bit HW ECC) managed by **MediaTek NMBM** (management region blocks `960..1023`, `0x07800000..0x08000000`, `0` bad blocks).

## 1. Verified Read-Only NAND Backup (`.15`)
Location on `ubuntu-mcp` (`192.168.1.15`): `/home/zero/asus_rt_ax53u_nand_backup_20261229/` (`chmod 444` on all `.bin` and `.tar.gz` files).

| File | Range / Size | SHA-256 | 2-Pass Verify |
|---|---:|---|---|
| `mtd0_u-boot.bin` | `0x000000..0x080000` (`512 KiB`) | `e0c84c42ede5e0701e0d6368e6eabecd835ffeacd8cb2e9bf0e23d5382d023a8` | PASS |
| `mtd1_u-boot-env.bin` | `0x080000..0x0e0000` (`384 KiB`) | `c97fce784428a2e10cd6d4ef97ccc756f2e4c1b146a9b9dc5415d4e3e245b70a` | PASS |
| `mtd2_nvram.bin` | `0x0e0000..0x1e0000` (`1 MiB`) | `4d313191c0a421ba0f5c0ecfb86fe1ee1b9d1eb92c3fdc7336c86f133cb5c97e` | PASS |
| `mtd3_factory.bin` | `0x1e0000..0x2e0000` (`1 MiB`) | `b4d18121ef53f0d49ab60797efaf6e9c861b5d9a4484a2de1b42901c94f49c63` | PASS (`== mtd4`) |
| `mtd4_factory2.bin` | `0x2e0000..0x3e0000` (`1 MiB`) | `b4d18121ef53f0d49ab60797efaf6e9c861b5d9a4484a2de1b42901c94f49c63` | PASS (`== mtd3`) |
| `mtd5_firmware.bin` | `0x3e0000..0x35e0000` (`50 MiB`) | `37c89f4519aed42128e584b7f780a6cceedb8b6bca25fe711f1f8c23868cf2ed` | `== mtd6 + mtd7` |
| `mtd6_kernel.bin` | `0x3e0000..0x7e0000` (`4 MiB`) | `5ddf8fd2a63647774ded2277fa7774e3c47c5b9b9f39b8ec67258c0663c327d9` | PASS |
| `mtd7_ubi.bin` | `0x7e0000..0x35e0000` (`46 MiB`) | `f191224a2f82d8bdd15bdca73118cc34c75e9215332baa4b35cfd8f48d24c47d` | Read-only dump |
| `mtd8_firmware2.bin` | `0x35e0000..0x67e0000` (`50 MiB`) | `d5f8bd7cc437a226685b70640f05181f37015db2beb52820aad651fc5e92f5bb` | PASS |
| `mtd9_jffs2.bin` | `0x67e0000..0x7800000` (`16.125 MiB`) | `3f66ac96ddc511e5bcc0b8cd4e3232bbb13d5c6c6404175b319c55ce2353f355` | PASS |
| `full_nand_nmbm_logical_120M.bin` | `125,829,120 B` (`120 MiB`) | `b096c2daaa5be5bf559d9fe4ff7167e763a3508bce1cc9625256b8344b89e0b3` | Assembled |
| `sysupgrade_config_backup.tar.gz` | `36` files (`8.5 KiB`) | `70024b30cb00a2ef9fbcf827aafa33cd30167fdc1c00aa18a32f2e1f7129963b` | `sysupgrade -b -` |

Metadata also saved in that folder: `BACKUP_VERIFICATION.txt`, `SHA256SUMS.txt`, `proc_mtd.txt`, `dmesg.txt`, `board_json.txt`, `fw_env_config.txt`, `ubinfo.txt`, `gpio.txt`, `clk_summary.txt`, `apk_installed.txt`, `openwrt_release.txt`.

## 2. Stock `mtd0` Audit Summary
- **BootROM SPL Header:** `magic=0x27051956`, `"MT7621 NAND"`, `load=ep=0x80100000`, `size=0x1b0c4`, valid header & data CRC32.
- **Stage Preloader:** Embedded `stage_sram` at `0x011d24` is byte-for-byte identical to official `mt7621_stage_sram.bin` (`SHA-256: 1dda68aa089f0ff262e01539b990dea478952e9fb68bcc0a8cd6f76f0135c62e`).
- **Clocks & DRAM:** CPU `880 MHz` (`cpu_pll_cfg=0xc0005ab2`), **DDR3-1200 MT/s** (`ddr_pll_cfg=0x11000000`, confirmed at stock SPL `0x001080`), 24-word `ddr3_act` at `0x017134` has **0 diffs** vs upstream `CONFIG_MT7621_DRAM_DDR3_2048M`.
- **Factory MAC:** `mtd3_factory.bin` `+0x04` = `50:eb:f6:83:9d:40` (`+0x0a` = `50:eb:f6:83:9d:44`).
- **Stock U-Boot:** `2018.09` LZMA uImage at `0x20000` (`150,516 B` compressed, `393,332 B` raw).
- **OpenWrt Kernel (`mtd6`):** Legacy MIPS LZMA uImage (`3,326,164 B`, `load=ep=0x80001000`).

## 3. Built Custom U-Boot `v2026.10` Artifacts (`.15` — Hardened & Tuned)
- **Build tree:** `/home/zero/u-boot-rt-ax53u` (5 clean commits on top of `v2026.10` `bdc266ce`, HEAD `9444c2c1`)
- **Artifacts dir:** `/home/zero/asus_rt_ax53u_uboot_artifacts/`

| Artifact | Size | SHA-256 | Notes |
|---|---:|---|---|
| `u-boot-mt7621.bin` | `331,658 B` (`0x50f8a`) | `5e1219da24f1314deceed3f2daff2750f699b06ba0be80b15388b3a392e82fa5` | **36.7% headroom** under `512 KiB` `mtd0` |
| `u-boot-spl-ddr.img` | `71,200 B` (`0x11620`) | `241bb4ac2b93975f08b25c4d48ae50595ec71d826ee8bdfb6e8c23f94ecfc011` | **63.8% headroom** under `0x30000`, Mode 1 `0x21005134` |
| `u-boot-lzma.img` | `257,930 B` (`0x3ef8a`) | `8c1a58724c0b79eb66202518e3aac671cc5fe640675358dc385ada63cc87cad0` | Offset `0x12000` matches `spl_nand_get_uboot_raw_page()` |
| `u-boot-env-rt-ax53u-128k.bin` | `131,072 B` (`0x20000`) | `13cba32f94998f71807bd7e96ecf51d6e8c46965ece1ad3b5498b87cfb29c1dc` | LE CRC32 `0x09ed503f`, `bootmenu_0..7`, `tftp_rescue`, `tftpwindowsize=16` |
| `0001-mtd-port-MediaTek-NMBM-support-and-env-nmbm-retlen-f.patch` | `137 KiB` | `3ad72c0f66b036f19080a05f745cb038a20a8df23fdb1dd86df0e1ce123fc344` | NMBM port + `env/nmbm.c` `retlen` NULL-deref & heap fixes |
| `0002-board-asus-add-RT-AX53U-MT7621A-NAND-NMBM-U-Boot-v20.patch` | `29 KiB` | `83025da31a2cc4ce20157a1ea23fb9509f14150a737b3072e55f1b4be22201a5` | DTS, board init, recovery cmds, defconfig |
| `0003-ax53u-harden-NAND-safety-add-ONFI-Mode-1-timing-1004.patch` | `31 KiB` | `a050f8abe595f2fec2f3300c0fb611f7c3edd2bea7895a95d5506e9155f31a0f` | `-EUCLEAN` fixes, full `mtd5` erase, dual-stage verify, `ax53uhealth`, ONFI Mode 1, `1004Kc`/`-O2`, no `BOOTSTD`/WDT autostart |
| `0004-ax53u-enable-S-Record-loads-and-add-interactive-ax53.patch` | `3.5 KiB` | `0c37ad6ab20d737b2bd9a6cd1b2950da4fc6d3da1e328f07460f5224a9ace85e` | Enables `loads` (`SYS_LOADS_BAUD_CHANGE`) + interactive `ax53uload` menu (0=TFTP, 1=Xmodem, 2=Ymodem, 3=Kermit, 4=S-Record) |
| `0005-ax53u-achieve-full-factory-parity-bootmenu-tftpsrv-u.patch` | `~13 KiB` | `2b3bbbd678a1f0769f699b63eb84f2df015d95295b04a20e478432851f199bb9` | `bootmenu`, `tftpsrv`, `tftpput`, `saves`, `lzmadec`, `mii`, `mdio`, `ax53uupgrade`, `ax53ueeprom`, WPS button, `NAND_SKIP_BBTSCAN`, `mt7621_nfc_block_bad()` uninit `u16` fix, remove `NMBM_F_CREATE`, `MIPS_RELOCATION_TABLE_SIZE=0x9000` |

## 4. Register/OpenWrt Parity, NAND Safety & Performance Tuning
- **Address, Register & OpenWrt Parity:**
  - Exact same partition layout (`mtdids=nmbm0=nmbm0`, `mtdparts=nmbm0:512k(u-boot),384k(u-boot-env),1024k(nvram),1024k(factory),1024k(factory2),51200k(firmware),51200k(firmware2),16512k(jffs2)`).
  - MediaTek **NMBM** (`max_ratio=1`, `max_reserved_blocks=256` → block `960`, `0x07800000`, `NMBM_VER=1.0`, identical to OpenWrt `mtk_bmt_nmbm.c`).
  - `mt7621_nand.c` OOB layout (`NFI_FDM_SIZE=8`, 4-bit HW ECC, `bitflip_threshold=3`), `NFI_BASE=0x1e003000`, `NFI_ECC_BASE=0x1e003800`, `GPIO=0x1e000600`, `UART0=0x1e000c00`, `ETH=0x1e100000`, `MT7530` MCM switch, **pinctrl `gpios` now includes `"pcie reset"`** matching live `.78` `pinmux-pins` pin 19 and stock U-Boot DTB.
  - Persistent `128 KiB` env in NMBM (`0x80000`), exact match to `/etc/fw_env.config` (`/dev/mtd1 0x0 0x20000 0x20000`).
- **NAND Safety & Protection Fixes:**
  - **`-EUCLEAN` bitflip tolerance** in `env/nmbm.c` (`readenv()`), `board.c` (MAC load), and `ax53uboot` (header + payload reads) — prints a console warning instead of falsely failing valid data on 3/4-bit corrected flips.
  - **Redundant `factory` / `factory2` MAC fallback & parity check** (`0x1e0004` / `0x2e0004`) on boot.
  - **`env/nmbm.c` crash & stack fixes:** passes `&retlen` to `mtd_write()` (fixes NULL-deref in OpenWrt patch `100-11`) and uses `memalign()` instead of a 128 KiB stack buffer.
  - **`ax53urestore` stale-UBI prevention:** erases the **full `50 MiB` `firmware` partition (`0x3e0000..0x35e0000`)** before writing `factory.bin` (`uImage` + `UBI#`), preventing leftover PEB sequence-number errors.
  - **`ax53uuboot` dual-stage + zero-bitflip verification:** validates BOTH Stage 1 BootROM SPL (`MT7621 NAND`, `0x80100000`) and Stage 2 `u-boot-lzma.img` (`0x80200000`, LZMA, `@ALIGN(spl, 4096)`) before erasing full `512 KiB` `mtd0`, then rejects any `-EUCLEAN` bitflip on readback.
  - **Watchdog safety:** `# CONFIG_WATCHDOG_AUTOSTART is not set` (keeps `mt7621-wdt` + `wdt` CLI available without leaving WDT unexpectedly armed into OpenWrt or recovery shell).
  - **New `ax53uhealth` command:** read-only audit of `NFI_ACCCON` timing (`ns/byte`), `nand0`/`nmbm0` ECC stats, NMBM info, `128 KiB` `factory` vs `factory2` calibration mirror CRC32 (`0x0a7f6a60`), kernel uImage header, and env CRC32.
  - **On-device verification & tools:** `CMD_HASH`, `HASH_VERIFY` (`hash sha256`), `CMD_MTDPARTS`, `CMD_ERASEENV`, `nmbm`, `mtd markbad`, `ax53uload` (5-protocol menu: `0`=`tftpboot`, `1`=`loadx`, `2`=`loady`, `3`=`loadb`, `4`=`loads` with `SYS_LOADS_BAUD_CHANGE`), `bootlimit=3` (`CONFIG_BOOTCOUNT_ENV=y`, `upgrade_available=0`), Reset button (`GPIO 16`, active-low) recovery, `ax53uled <power|usb> <on|off>`.
- **Performance Optimizations (Zero Overclocking):**
  - **ONFI Dynamic NAND Timing (`mt7621_nfc_setup_data_interface` @ `125 MHz` NFI clock):** ported from OpenWrt Linux (and fixed so `CHECK_ONLY` never clobbers `NFI_ACCCON` and unsigned underflows are guarded). Moves `S34ML01G2` from default `0x30c77fff` (`~256 ns/byte`) to **ONFI Mode 1 `0x21005134` (`~56 ns/byte`, 4.57× faster bus cycle)** in both **SPL** and **U-Boot**!
  - **CPU & Compiler Tuning:** added `CONFIG_MIPS_TUNE_1004KC` (verified `-O2 -march=mips32r2 -mtune=1004kc` on `board.o` and `LzmaDec.o`), `CONFIG_OPTIMIZE_INLINING=y`, `CONFIG_SPL_OPTIMIZE_INLINING=y`, `CONFIG_CC_OPTIMIZE_LIBS_FOR_SPEED=y`.
  - **Bloat Removal:** `# CONFIG_BOOTSTD is not set`.
  - **TFTP Throughput:** `CONFIG_TFTP_WINDOWSIZE=16`, `CONFIG_TFTP_BLOCKSIZE=1468` (matches MT7621 PDMA's 32 RX descriptors; runtime-overridable via `setenv tftpwindowsize 1`).
  - **Boot Throughput Telemetry:** `ax53uboot` prints exact read time and `KiB/s`.

## 5. Offline Verification Results
- **Dual-Stage & OpenWrt Integrity:** Stage 1 SPL (`71,200 B`) + Stage 2 `u-boot-lzma.img` (`@0x12000`, `246,673 B`) both pass header/data CRC32 and LZMA decompress matches `u-boot-dtb.bin` byte-for-byte. Live `mtd6_kernel.bin` (`3,326,228 B`) passes `ax53uboot` checks; `mtd3` vs `mtd4` 128 KiB calibration mirror matches (`CRC32=0x0a7f6a60`, MAC `50:eb:f6:83:9d:40`).
- **Symbols, DTB & Flags:** All 13 critical symbols verified in `System.map`; DTB includes `"pcie reset"` in `gpios` pinctrl; `.cmd` confirms `-O2 -march=mips32r2 -mtune=1004kc`; `BOOTSTD` and `WATCHDOG_AUTOSTART` confirmed disabled; SPL `mt7621_nfc_spl_post_init` confirmed writing exact `0x21005134`.
- **Unicorn MIPS32-LE Simulation 5a (SPL `prepare_stage_bin`):** `cpu_pll_cfg=0xc0005ab2` (880 MHz), `ddr_pll_cfg=0x11000000` (DDR3-1200 MT/s), `baudrate=115200`, `ddr3_act` and `ddr2_act` match stock `mtd0` byte-for-byte.
- **Unicorn MIPS32-LE Simulation 5b (`mt7621_nfc_setup_data_interface`):**
  - Mode 0: `CHECK_ONLY=OK` (unmodified), apply `0x31c07388` (`~104 ns/byte`, `2.46×`).
  - Mode 1: `CHECK_ONLY=OK` (unmodified), apply **`0x21005134`** (`~56 ns/byte`, **`4.57×`**).
  - Modes 2–5: `CHECK_ONLY=REJECTED` (`rc=-524`, hardware floor `twst/trlt >= 3` enforced).
- **Env Image:** `u-boot-env-rt-ax53u-128k.bin` (`131,072 B`), LE CRC32 `0x1fd256bc` verified.

## 6. Live Flash & Unattended Boot Verification (`2026-12-29`)
Flashed from RAM-booted `v2026.10-g9444c2c129ce` over `h61` UART (`115200 8N1`) using `ax53uuboot` (Linux `mtd0` is read-only `flags=0x0`):
- **Pre-flash RAM verify:** `tftpboot 0x84000000 u-boot-mt7621.bin` (`331,658 B` / `0x50f8a`) → `hash sha256` = `5e1219da24f1314deceed3f2daff2750f699b06ba0be80b15388b3a392e82fa5`.
- **`ax53uuboot` result:** `dual-stage verified! SPL 71200 B + U-Boot @0x12000 257930 B (total 331658 B)` → `OK! VERIFIED 331658 B @0x00000000 CRC32=0x57f62e06` (**0 bitflips**).
- **Independent readback:** `mtd read u-boot 0x85000000 0 0x50f8a; hash sha256` = `5e1219da…82fa5` (exact match).
- **Environment persisted:** `setenv bootcount 0; saveenv` → `Erasing on NMBM... Writing on NMBM... OK` (`LE CRC32=0x5a0c1d54`), `fw_printenv` in OpenWrt reads all keys cleanly (`ethaddr=50:eb:f6:83:9d:40`, `bootlimit=3`, `upgrade_available=0`, `bootmenu_0..7`).
- **Unattended boot from flashed `mtd0` (`reset`):**
  - `U-Boot SPL 2026.10-g9444c2c129ce` → Stage 2 loaded from NAND in **`319 ms`** → `U-Boot 2026.10-g9444c2c129ce`
  - `NMBM has been successfully attached` (`51 ms` cold attach, signature `1023`, info tables `960`/`963`)
  - `Loading Environment from NMBM... OK` (zero bad CRC warning)
  - `ax53uboot: read 3326228 B in 2153 ms (1508 KiB/s)` → `Linux 6.12.112` (OpenWrt `25.12.6`)
  - SSH online in **`43.6 s`**; `lan1`/`br-lan`/`phy0-ap0`/`phy0-ap1` UP; `ubi0` `368` good / `0` bad / `0` corrupted PEBs; `ax53u-led` auto-restored daytime `hw` mode (`ist=12:22`).

### OpenWrt `25.12.7` Upgrade Verification (`2026-12-29`, UART Detached)
- **Pre-upgrade backup (`.15`):** `/home/zero/asus_rt_ax53u_nand_backup_20261229/sysupgrade_config_backup_pre_25.12.7.tar.gz` (`19K`, SHA-256 `4465fc2253a8559e98d7555a9b2e546db4490170846b5e0cdfaeb34488083791`).
- **ASU build & pre-flash check:** `owut download` built `25.12.7 r33553-be3d18fc70` (Linux `6.12.122`, `7.8M`, SHA-256 `b1fba0216c65ffe18098e9d8c4df8e6ee14686fc11f16fa22c4924a37bcc54bb`, `74 s`); `sysupgrade -T` passed; extracted kernel uImage verified (`magic=0x27051956`, `3,342,420 B`, `load=ep=0x80001000`, `LZMA`).
- **Upgrade & boot:** `sysupgrade -v /tmp/firmware.bin` back online in **`71.5 s`**; `owut check` reports **"All packages are up-to-date"**.
- **Stack verification:** `mtd0` (`5e1219da…82fa5` head, `4bb017f3…4b55` full), `mtd1` (`0708162b…21c35`), `mtd3==mtd4` (`b4d18121…49c63`) unchanged; `fw_printenv` OK; `ubi0` `368` good / `0` bad / `0` corrupted PEBs; `lan1`/`br-lan`/`phy0-ap0`/`phy0-ap1` UP (`atorch-gr2pws` reconnected `-38 dBm`, `relay_state=on`, `3.77 W`); pings & DNS OK; LuCI HTTPS serves `AX53U | Overview`; all **9** `ax53u-leds` files survived (`ubus` JSON OK, `procd` triggers OK, `crond` active, `wan` `on`↔`hw` test passed).

## 7. Standalone `ax53u-leds` Add-On (Installed & Verified Live)
Zero-kernel-patch, sysupgrade-independent userspace add-on exposing the **MT7530 internal Gigabit PHY Ethernet LEDs** (`wan`/`phy0`, `lan1`/`phy1`, `lan2`/`phy2`, `lan3`/`phy3`) plus optional Power LED & unified Stealth control on unmodified official OpenWrt `25.12.x`.

- **Source & build:** `/home/zero/ax53u-leds/` (`.15`), mirrored locally in [openwrt/ax53u-leds/](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/openwrt/ax53u-leds/).
- **Binary:** `/usr/sbin/ax53u-led` (`15,024 B` stripped MIPS32-LE, `libc.so` only via `-static-libgcc`, native Clause 45 `MMD 0x1f` over `SIOCGMIIREG`/`SIOCSMIIREG`, `flock` lock `/var/lock/ax53u-led.lock`).
- **Forced Night Blackout (`19:00–07:00 IST` / `UTC+05:30`):** Unconditionally turns off all 4 Ethernet + all 4 sysfs LEDs (`blue:power`, `blue:usb`, `mt76-phy0`, `mt76-phy1`) regardless of UCI `enabled`, `mode`, `power_led`, or `System -> LED Configuration`. Uses fixed `UTC+05:30` offset in C (timezone-independent, guarded against unsynced clock `< 1700000000`). Enforced by:
  - Cron (`/etc/crontabs/root`): `0,30 * * * * /usr/sbin/ax53u-led apply` (hits `13:30 UTC` = `19:00 IST` and `01:30 UTC` = `07:00 IST`, plus self-heals every 30 min; `crond` enabled).
  - NTP hotplug (`/etc/hotplug.d/ntp/95-ax53u-leds`): re-applies on `stratum`/`step` after boot clock sync.
  - `procd` reload triggers on both `ax53u_leds` and `system` (`1000 ms` debounce).
- **LuCI UI:** `System -> Port LEDs` (`admin/system/ax53u-leds`), showing live hardware status, active IST blackout banner, and global/per-port modes. USB and Wi-Fi LED triggers remain under `System -> LED Configuration`.
- **Default daytime config on `.78`:** `enabled='1'`, `mode='hw'`, `power_led='default'` (all 4 Ethernet ports restored to exact factory defaults at `07:00 IST`: `0x24=0xc007/0x25=0x003f`, `0x26=0xc006/0x27=0x003c`, `0x28=0xc001/0x29=0x0003`, `POL=1`).
- **CLI usage:**
  - `ax53u-led status [--json] [--raw]` (reports `night_blackout` and `ist_time`)
  - `ax53u-led set <wan|lan1|lan2|lan3|all> <hw|link_only|on|off|blink>`
  - `ax53u-led power <default|on|off|heartbeat>`
  - `ax53u-led stealth <on|off>` (turns off all 4 Ethernet + `blue:power`, `blue:usb`, `mt76-phy0`, `mt76-phy1`; `off` runs `/etc/init.d/led restart` and restores config)
  - `ax53u-led apply` (enforces forced 19:00–07:00 IST blackout before reading UCI)
- **Sysupgrade persistence (`/etc/sysupgrade.conf`, verified `sysupgrade -l | grep -E 'ax53u|crontabs/root'` = 9 files):**
  - `/usr/sbin/ax53u-led`
  - `/etc/config/ax53u_leds`
  - `/etc/init.d/ax53u-leds`
  - `/etc/rc.d/S95ax53u-leds`
  - `/etc/hotplug.d/ntp/95-ax53u-leds`
  - `/etc/crontabs/root`
  - `/usr/share/luci/menu.d/luci-app-ax53u-leds.json`
  - `/usr/share/rpcd/acl.d/luci-app-ax53u-leds.json`
  - `/www/luci-static/resources/view/system/ax53u_leds.js`
- **Uninstall:** `sh install.sh uninstall` restores factory HW defaults, restarts `/etc/init.d/led`, removes the crontab line, restarts `cron`, removes all add-on files and their `/etc/sysupgrade.conf` entries, and reloads `rpcd`.
- **Live verification performed on `.78`:**
  - Live blackout verified at `06:52 IST` (`01:22 UTC`): `night_blackout=on`, `stealth=on`, all 4 Ethernet PHYs `mode=off` (`0xc000/0x0000`), and `blue:power`, `blue:usb`, `mt76-phy0`, `mt76-phy1` all `trigger=none`, `brightness=0` **despite `ax53u_leds.main.mode='hw'`**.
  - `crond` active (`0,30 * * * * /usr/sbin/ax53u-led apply`); NTP hotplug executable (`0755`); `procd` triggers confirmed for both `ax53u_leds` and `system`.
  - Earlier non-disruptive write/readback cycle on unconnected `wan` verified `on`/`blink`/`off`/`link_only`/`hw`.
  - `lan1..lan3`, `phy0-ap0`, `phy0-ap1`, and uptime (`15 days, 6:43`) remained undisturbed.
