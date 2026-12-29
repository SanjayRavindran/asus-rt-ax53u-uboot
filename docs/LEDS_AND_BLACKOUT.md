# ASUS RT-AX53U LEDs (`ax53u-leds`) & Forced 19:00–07:00 IST Blackout

Zero-kernel-patch, sysupgrade-independent userspace LED controller installed live on `192.168.1.78` (OpenWrt `25.12.7`, `ramips/mt7621`, upgraded from `25.12.6`). Source is under [openwrt/ax53u-leds/](file:///c:/Users/Sanjay/Documents/AI%20Projects/Asus%20RT%20AX%2053u/openwrt/ax53u-leds/).

## 1. Complete Hardware LED Matrix

| Physical LED | Controller / Pin | OpenWrt Sysfs | Default Trigger | Controlled By |
|---|---|---|---|---|
| Power | SoC GPIO 13 (active-low) | `/sys/class/leds/blue:power` | `[none]`, brightness `1/1` | `ax53u-led power` / `stealth` |
| USB | SoC GPIO 14 (active-low) | `/sys/class/leds/blue:usb` | `[usbport]` (`usb1-port2`) | OpenWrt `System -> LED Configuration` (+ `ax53u-led stealth`) |
| Wi-Fi 2.4 GHz | MT7915 internal LED pin | `/sys/class/leds/mt76-phy0` | `[phy0tpt]` | OpenWrt `System -> LED Configuration` (+ `ax53u-led stealth`) |
| Wi-Fi 5 GHz | MT7915 internal LED pin | `/sys/class/leds/mt76-phy1` | `[phy1tpt]` | OpenWrt `System -> LED Configuration` (+ `ax53u-led stealth`) |
| WAN | MT7530 `mt7530-0:00` (PHY 0) | *Not exposed in sysfs* | HW link/activity | **`ax53u-led`** (C45 `MMD 0x1f`) |
| LAN 1 | MT7530 `mt7530-0:01` (PHY 1) | *Not exposed in sysfs* | HW link/activity | **`ax53u-led`** (C45 `MMD 0x1f`) |
| LAN 2 | MT7530 `mt7530-0:02` (PHY 2) | *Not exposed in sysfs* | HW link/activity | **`ax53u-led`** (C45 `MMD 0x1f`) |
| LAN 3 | MT7530 `mt7530-0:03` (PHY 3) | *Not exposed in sysfs* | HW link/activity | **`ax53u-led`** (C45 `MMD 0x1f`) |

Upstream `mtk-ge.c` lacks PHY LED callbacks and `mt7621_asus_rt-ax53u.dts` omits `gpio-controller;` on `&switch0`, which is why the 4 Ethernet LEDs are not visible in `/sys/class/leds/`.

## 2. MT7530 Internal GPHY (`0x03a29412`) LED Registers

Accessed atomically via native Clause 45 `SIOCGMIIREG`/`SIOCSMIIREG` (`MDIO_PHY_ID_C45 | (phy << 5) | 0x1f`, devad `0x1f`). All 4 active PHYs (`0..3`) share identical factory values (`EN=BIT(15)`, `POL=BIT(14)=1`, active-high):

| Reg | Name | Factory Value | Meaning |
|---|---|---:|---|
| `0x21` | `LED_CTRL` | `0x800a` | Global PHY LED control |
| `0x22` | `LED_BLK_DUR0` | `0x0c00` | Blink duration 0 |
| `0x23` | `LED_BLK_DUR1` | `0x1400` | Blink duration 1 |
| `0x24` | `LED0_ON_CTRL` | `0xc007` | `EN \| POL \| LINK1000 \| LINK100 \| LINK10` |
| `0x25` | `LED0_BLK_CTRL` | `0x003f` | `1000/100/10` TX + RX blink |
| `0x26` | `LED1_ON_CTRL` | `0xc006` | `EN \| POL \| LINK100 \| LINK10` |
| `0x27` | `LED1_BLK_CTRL` | `0x003c` | `100/10` TX + RX blink |
| `0x28` | `LED2_ON_CTRL` | `0xc001` | `EN \| POL \| LINK1000` |
| `0x29` | `LED2_BLK_CTRL` | `0x0003` | `1000` TX + RX blink |

### Mode Register Encoding (all 3 pairs `LED0..2`, preserving `POL`)
| Mode | `ON_CTRL` | `BLK_CTRL` | Behavior |
|---|---|---|---|
| `hw` | `0xc007` / `0xc006` / `0xc001` | `0x003f` / `0x003c` / `0x0003` | Exact factory link + activity blink |
| `link_only` | `0xc007` / `0xc006` / `0xc001` | `0x0000` | Solid link indicator, no blinking |
| `on` | `0xc040` | `0x0000` | `EN \| POL \| FORCE_ON` |
| `off` | `0xc000` | `0x0000` | `EN \| POL`, zero on/blink masks |
| `blink` | `0xc000` | `0x0200` | `EN \| POL`, `FORCE_BLINK (BIT(9))` |

## 3. CLI Reference (`/usr/sbin/ax53u-led`)
- `ax53u-led status [--json] [--raw]` — Shows `stealth`, `night_blackout`, `ist_time`, PHY link/mode/registers, and sysfs LEDs.
- `ax53u-led set <wan|lan1|lan2|lan3|all> <hw|link_only|on|off|blink>` — Immediate per-port override (overridden on next blackout `apply`).
- `ax53u-led power <default|on|off|heartbeat>` — Controls `/sys/class/leds/blue:power`.
- `ax53u-led stealth <on|off>` — `on` blacks out all 8 LEDs and writes `/tmp/ax53u-led.stealth`; `off` removes the flag, runs `/etc/init.d/led restart`, and restores UCI config.
- `ax53u-led apply` — Enforces the forced `19:00–07:00 IST` blackout first, then applies `/etc/config/ax53u_leds`.

Binary details: `15,024 B` stripped MIPS32-LE, dynamically linked solely against `libc.so` (`-static-libgcc`), serialized via `flock` on `/var/lock/ax53u-led.lock`.

## 4. Forced 19:00–07:00 IST Night Blackout
- **Timezone-independent:** `ax53u-led.c` adds fixed `IST_OFFSET_SEC = 19800` (`UTC+05:30`, no DST) to `time(NULL)`, guarded by `epoch >= 1700000000` so an unsynced cold-boot clock will not falsely black out LEDs.
- **Unconditional override:** From `19:00` through `06:59 IST`, `ax53u-led apply` calls `enable_stealth()` regardless of `enabled`, `mode`, `power_led`, per-port modes, or `System -> LED Configuration`.
- **Clean morning recovery:** At `07:00 IST`, `apply` clears `/tmp/ax53u-led.stealth`, runs `/etc/init.d/led restart` (restoring USB/Wi-Fi triggers), and restores UCI settings (falling back to `hw` + `power_led=default` if `enabled='0'`).
- **Triggers:**
  - Cron (`/etc/crontabs/root`, `crond` enabled): `0,30 * * * * /usr/sbin/ax53u-led apply` (hits `13:30 UTC` = `19:00 IST` and `01:30 UTC` = `07:00 IST`, plus self-heals every 30 min).
  - NTP hotplug (`/etc/hotplug.d/ntp/95-ax53u-leds`): runs on `stratum` / `step` events.
  - `procd` reload triggers (`/etc/init.d/ax53u-leds`): watches both `ax53u_leds` and `system` (`1000 ms` debounce).

## 5. LuCI & Sysupgrade Persistence
- **LuCI page:** `System -> Port LEDs` (`admin/system/ax53u-leds`) renders live hardware status, an active `Night Blackout 19:00-07:00 IST Active - overrides config` banner, global controls, and per-port modes.
- **Preserved paths in `/etc/sysupgrade.conf` (verified `sysupgrade -l` = 9 files):**
  1. `/usr/sbin/ax53u-led`
  2. `/etc/config/ax53u_leds`
  3. `/etc/init.d/ax53u-leds`
  4. `/etc/rc.d/S95ax53u-leds`
  5. `/etc/hotplug.d/ntp/95-ax53u-leds`
  6. `/etc/crontabs/root`
  7. `/usr/share/luci/menu.d/luci-app-ax53u-leds.json`
  8. `/usr/share/rpcd/acl.d/luci-app-ax53u-leds.json`
  9. `/www/luci-static/resources/view/system/ax53u_leds.js`

## 6. Live Verification Summary (`2026-12-29`)
- Write/readback cycle on unconnected `wan` (`NO-CARRIER`): `on` (`0xc040/0x0000`) → `blink` (`0xc000/0x0200`) → `off` (`0xc000/0x0000`) → `link_only` (`0xc007/0x0000`) → `hw` (`0xc007/0x003f`).
- `procd` reload trigger verified for both `ax53u_leds` and `system` (`1000 ms` debounce).
- Live blackout verified at `06:52 IST` (`01:22 UTC`): `night_blackout=on`, `stealth=on`, all 4 Ethernet PHYs `mode=off` (`0xc000/0x0000`), and all 4 sysfs LEDs `trigger=none`, `brightness=0` despite `ax53u_leds.main.mode='hw'`.
- Live `owut`/`sysupgrade` survival verified (`25.12.6` → `25.12.7`, `r33553-be3d18fc70`, Linux `6.12.122`): all **9** preserved files survived intact, `ubus call file exec` JSON OK, `procd` triggers active (`ax53u_leds` + `system`), `crond` active (`0,30 * * * * /usr/sbin/ax53u-led apply`), NTP hotplug auto-restored daytime `hw` mode, and post-upgrade `wan` test toggled `on` (`0xc040/0x0000`) → `hw` (`0xc007/0x003f`) → `apply` cleanly.
