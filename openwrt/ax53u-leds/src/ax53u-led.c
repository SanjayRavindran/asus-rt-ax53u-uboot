/*
 * ax53u-led: Zero-kernel-patch userspace LED controller for ASUS RT-AX53U
 *
 * Controls MT7530 internal Gigabit PHY LEDs (wan=PHY0, lan1=PHY1, lan2=PHY2,
 * lan3=PHY3) via Clause 45 MMD 0x1f (SIOCGMIIREG / SIOCSMIIREG) and optional
 * sysfs LEDs (/sys/class/leds/blue:power, blue:usb, mt76-phy0, mt76-phy1).
 *
 * Verified factory defaults on ASUS RT-AX53U (OpenWrt 25.12.6, MT7621A/MT7530):
 *   phy0..3 MMD 0x1f:
 *     0x21 (LED_CTRL)      = 0x800a
 *     0x22 (LED_BLK_DUR0)  = 0x0c00
 *     0x23 (LED_BLK_DUR1)  = 0x1400
 *     0x24 (LED0_ON_CTRL)  = 0xc007  (EN | POL | LINK1000 | LINK100 | LINK10)
 *     0x25 (LED0_BLK_CTRL) = 0x003f  (1000/100/10 TX+RX)
 *     0x26 (LED1_ON_CTRL)  = 0xc006  (EN | POL | LINK100 | LINK10)
 *     0x27 (LED1_BLK_CTRL) = 0x003c  (100/10 TX+RX)
 *     0x28 (LED2_ON_CTRL)  = 0xc001  (EN | POL | LINK1000)
 *     0x29 (LED2_BLK_CTRL) = 0x0003  (1000 TX+RX)
 */

#define _DEFAULT_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <linux/mii.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef MDIO_PHY_ID_C45
#define MDIO_PHY_ID_C45 0x8000
#endif

#define MMD_VEND2            0x1f
#define REG_LED0_ON_CTRL     0x24
#define REG_LED0_BLK_CTRL    0x25
#define REG_LED1_ON_CTRL     0x26
#define REG_LED1_BLK_CTRL    0x27
#define REG_LED2_ON_CTRL     0x28
#define REG_LED2_BLK_CTRL    0x29

#define LED_ON_ENABLE        (1u << 15)
#define LED_ON_POLARITY      (1u << 14)
#define LED_ON_FORCE_ON      (1u << 6)
#define LED_ON_MASK          0x007fu

#define LED_BLK_FORCE_BLINK  (1u << 9)
#define LED_BLK_MASK         0x03ffu

/* Exact factory defaults captured from live ASUS RT-AX53U */
#define FACTORY_LED0_ON      0xc007u
#define FACTORY_LED0_BLK     0x003fu
#define FACTORY_LED1_ON      0xc006u
#define FACTORY_LED1_BLK     0x003cu
#define FACTORY_LED2_ON      0xc001u
#define FACTORY_LED2_BLK     0x0003u

#define LOCK_PATH            "/var/lock/ax53u-led.lock"
#define STEALTH_FLAG_PATH    "/tmp/ax53u-led.stealth"

#define IST_OFFSET_SEC       19800L      /* UTC+05:30, no DST */
#define MIN_VALID_EPOCH      1700000000L /* ~2023-11, guard unsynced clock */
#define NIGHT_START_HOUR     19          /* 19:00 IST */
#define NIGHT_END_HOUR       7           /* 07:00 IST */

struct port_info {
    const char *name;
    const char *label;
    uint16_t phy;
};

static const struct port_info g_ports[] = {
    { "wan",  "WAN",   0 },
    { "lan1", "LAN 1", 1 },
    { "lan2", "LAN 2", 2 },
    { "lan3", "LAN 3", 3 },
};
#define NUM_PORTS (sizeof(g_ports) / sizeof(g_ports[0]))

static const char *g_sysfs_leds[] = {
    "blue:power",
    "blue:usb",
    "mt76-phy0",
    "mt76-phy1",
};
#define NUM_SYSFS_LEDS (sizeof(g_sysfs_leds) / sizeof(g_sysfs_leds[0]))

struct led_pair_reg {
    uint16_t on_reg;
    uint16_t blk_reg;
    uint16_t factory_on;
    uint16_t factory_blk;
};

static const struct led_pair_reg g_led_regs[] = {
    { REG_LED0_ON_CTRL, REG_LED0_BLK_CTRL, FACTORY_LED0_ON, FACTORY_LED0_BLK },
    { REG_LED1_ON_CTRL, REG_LED1_BLK_CTRL, FACTORY_LED1_ON, FACTORY_LED1_BLK },
    { REG_LED2_ON_CTRL, REG_LED2_BLK_CTRL, FACTORY_LED2_ON, FACTORY_LED2_BLK },
};
#define NUM_LED_REGS (sizeof(g_led_regs) / sizeof(g_led_regs[0]))

enum port_mode {
    MODE_HW = 0,
    MODE_LINK_ONLY,
    MODE_ON,
    MODE_OFF,
    MODE_BLINK,
    MODE_CUSTOM,
};

static const char *mode_to_str(enum port_mode m) {
    switch (m) {
    case MODE_HW:        return "hw";
    case MODE_LINK_ONLY: return "link_only";
    case MODE_ON:        return "on";
    case MODE_OFF:       return "off";
    case MODE_BLINK:     return "blink";
    default:             return "custom";
    }
}

static bool parse_port_mode(const char *s, enum port_mode *out) {
    if (strcmp(s, "hw") == 0)        { *out = MODE_HW; return true; }
    if (strcmp(s, "link_only") == 0) { *out = MODE_LINK_ONLY; return true; }
    if (strcmp(s, "on") == 0)        { *out = MODE_ON; return true; }
    if (strcmp(s, "off") == 0)       { *out = MODE_OFF; return true; }
    if (strcmp(s, "blink") == 0)     { *out = MODE_BLINK; return true; }
    return false;
}

static int acquire_lock(void) {
    int fd = open(LOCK_PATH, O_CREAT | O_RDWR, 0600);
    if (fd < 0)
        return -errno;
    if (flock(fd, LOCK_EX) < 0) {
        int err = -errno;
        close(fd);
        return err;
    }
    return fd;
}

static void release_lock(int fd) {
    if (fd >= 0) {
        flock(fd, LOCK_UN);
        close(fd);
    }
}

static int c22_read_if(int sock, const char *ifname, uint16_t phy, uint16_t reg, uint16_t *out) {
    struct ifreq ifr;
    struct mii_ioctl_data *mii = (struct mii_ioctl_data *)&ifr.ifr_data;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
    mii->phy_id = phy;
    mii->reg_num = reg;
    if (ioctl(sock, SIOCGMIIREG, &ifr) < 0)
        return -errno;
    *out = mii->val_out;
    return 0;
}

static int c45_read_if(int sock, const char *ifname, uint16_t phy, uint16_t devad, uint16_t reg, uint16_t *out) {
    struct ifreq ifr;
    struct mii_ioctl_data *mii = (struct mii_ioctl_data *)&ifr.ifr_data;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
    mii->phy_id = (uint16_t)(MDIO_PHY_ID_C45 | ((phy & 0x1fu) << 5) | (devad & 0x1fu));
    mii->reg_num = reg;
    if (ioctl(sock, SIOCGMIIREG, &ifr) < 0)
        return -errno;
    *out = mii->val_out;
    return 0;
}

static int c45_write_if(int sock, const char *ifname, uint16_t phy, uint16_t devad, uint16_t reg, uint16_t val) {
    struct ifreq ifr;
    struct mii_ioctl_data *mii = (struct mii_ioctl_data *)&ifr.ifr_data;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
    mii->phy_id = (uint16_t)(MDIO_PHY_ID_C45 | ((phy & 0x1fu) << 5) | (devad & 0x1fu));
    mii->reg_num = reg;
    mii->val_in = val;
    if (ioctl(sock, SIOCSMIIREG, &ifr) < 0)
        return -errno;
    return 0;
}

static bool iface_exists_and_ready(int sock, const char *ifname) {
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
    if (ioctl(sock, SIOCGIFFLAGS, &ifr) < 0)
        return false;
    return (ifr.ifr_flags & IFF_UP) != 0;
}

/* Prefer the port's own interface, fallback to any other UP switch port */
static const char *pick_mdio_iface(int sock, const char *preferred) {
    if (preferred && iface_exists_and_ready(sock, preferred))
        return preferred;
    for (size_t i = 0; i < NUM_PORTS; i++) {
        if (iface_exists_and_ready(sock, g_ports[i].name))
            return g_ports[i].name;
    }
    /* Last resort: try preferred or wan directly */
    return preferred ? preferred : g_ports[0].name;
}

static int phy_c22_read(int sock, const struct port_info *p, uint16_t reg, uint16_t *out) {
    return c22_read_if(sock, pick_mdio_iface(sock, p->name), p->phy, reg, out);
}

static int phy_mmd_read(int sock, const struct port_info *p, uint16_t reg, uint16_t *out) {
    return c45_read_if(sock, pick_mdio_iface(sock, p->name), p->phy, MMD_VEND2, reg, out);
}

static int phy_mmd_write(int sock, const struct port_info *p, uint16_t reg, uint16_t val) {
    return c45_write_if(sock, pick_mdio_iface(sock, p->name), p->phy, MMD_VEND2, reg, val);
}

static int read_text_file(const char *path, char *buf, size_t len) {
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -errno;
    ssize_t n = read(fd, buf, len - 1);
    int err = errno;
    close(fd);
    if (n < 0)
        return -err;
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = '\0';
    return 0;
}

static int write_text_file(const char *path, const char *val) {
    int fd = open(path, O_WRONLY | O_TRUNC);
    if (fd < 0)
        return -errno;
    size_t len = strlen(val);
    ssize_t n = write(fd, val, len);
    int err = errno;
    close(fd);
    if (n < 0 || (size_t)n != len)
        return n < 0 ? -err : -EIO;
    return 0;
}

static void extract_active_trigger(const char *raw, char *out, size_t out_len) {
    const char *lb = strchr(raw, '[');
    const char *rb = lb ? strchr(lb + 1, ']') : NULL;
    if (lb && rb && rb > lb + 1) {
        size_t n = (size_t)(rb - lb - 1);
        if (n >= out_len)
            n = out_len - 1;
        memcpy(out, lb + 1, n);
        out[n] = '\0';
    } else {
        snprintf(out, out_len, "%s", raw);
    }
}

static int set_sysfs_led(const char *name, const char *trigger, const char *brightness) {
    char path[128];
    int rc = 0;
    if (trigger) {
        snprintf(path, sizeof(path), "/sys/class/leds/%s/trigger", name);
        rc = write_text_file(path, trigger);
        if (rc < 0)
            return rc;
    }
    if (brightness) {
        snprintf(path, sizeof(path), "/sys/class/leds/%s/brightness", name);
        rc = write_text_file(path, brightness);
    }
    return rc;
}

static int set_power_led(const char *mode) {
    if (strcmp(mode, "default") == 0 || strcmp(mode, "on") == 0) {
        return set_sysfs_led("blue:power", "none", "1");
    } else if (strcmp(mode, "off") == 0) {
        return set_sysfs_led("blue:power", "none", "0");
    } else if (strcmp(mode, "heartbeat") == 0) {
        return set_sysfs_led("blue:power", "heartbeat", NULL);
    }
    return -EINVAL;
}

static enum port_mode decode_port_mode(const uint16_t on_vals[NUM_LED_REGS],
                                       const uint16_t blk_vals[NUM_LED_REGS]) {
    bool is_hw = true, is_link_only = true, is_on = true, is_off = true, is_blink = true;
    for (size_t i = 0; i < NUM_LED_REGS; i++) {
        uint16_t on = on_vals[i];
        uint16_t blk = blk_vals[i];
        uint16_t pol = g_led_regs[i].factory_on & LED_ON_POLARITY;
        uint16_t fact_on = g_led_regs[i].factory_on;
        uint16_t fact_blk = g_led_regs[i].factory_blk;

        if (on != fact_on || blk != fact_blk)
            is_hw = false;
        if (on != fact_on || blk != 0)
            is_link_only = false;
        if ((on & (LED_ON_ENABLE | LED_ON_MASK)) != (LED_ON_ENABLE | LED_ON_FORCE_ON) || blk != 0)
            is_on = false;
        if (!(((on & LED_ON_MASK) == 0 && ((on & ~LED_ON_POLARITY) == LED_ON_ENABLE || (on & ~LED_ON_POLARITY) == 0)) && blk == 0))
            is_off = false;
        if (on != (LED_ON_ENABLE | pol) || blk != LED_BLK_FORCE_BLINK)
            is_blink = false;
    }
    if (is_hw)        return MODE_HW;
    if (is_link_only) return MODE_LINK_ONLY;
    if (is_on)        return MODE_ON;
    if (is_off)       return MODE_OFF;
    if (is_blink)     return MODE_BLINK;
    return MODE_CUSTOM;
}

static int apply_port_mode(int sock, const struct port_info *p, enum port_mode mode) {
    for (size_t i = 0; i < NUM_LED_REGS; i++) {
        uint16_t cur_on = 0;
        uint16_t pol = g_led_regs[i].factory_on & LED_ON_POLARITY;
        /* Preserve current polarity bit if register read succeeds */
        if (phy_mmd_read(sock, p, g_led_regs[i].on_reg, &cur_on) == 0)
            pol = cur_on & LED_ON_POLARITY;

        uint16_t new_on = 0;
        uint16_t new_blk = 0;
        switch (mode) {
        case MODE_HW:
            new_on = g_led_regs[i].factory_on;
            new_blk = g_led_regs[i].factory_blk;
            break;
        case MODE_LINK_ONLY:
            new_on = (uint16_t)((g_led_regs[i].factory_on & ~LED_ON_POLARITY) | pol);
            new_blk = 0;
            break;
        case MODE_ON:
            new_on = (uint16_t)(LED_ON_ENABLE | pol | LED_ON_FORCE_ON);
            new_blk = 0;
            break;
        case MODE_OFF:
            new_on = (uint16_t)(LED_ON_ENABLE | pol);
            new_blk = 0;
            break;
        case MODE_BLINK:
            new_on = (uint16_t)(LED_ON_ENABLE | pol);
            new_blk = LED_BLK_FORCE_BLINK;
            break;
        default:
            return -EINVAL;
        }

        int rc = phy_mmd_write(sock, p, g_led_regs[i].on_reg, new_on);
        if (rc < 0)
            return rc;
        rc = phy_mmd_write(sock, p, g_led_regs[i].blk_reg, new_blk);
        if (rc < 0)
            return rc;
    }
    return 0;
}

static int run_cmd(const char *cmd) {
    int rc = system(cmd);
    return rc == 0 ? 0 : -EIO;
}

static bool is_night_blackout_ist(int *out_hour, int *out_min, bool *out_synced) {
    time_t now = time(NULL);
    bool synced = (now >= MIN_VALID_EPOCH);
    time_t ist = now + IST_OFFSET_SEC;
    struct tm tm_ist;
    gmtime_r(&ist, &tm_ist);
    if (out_hour)   *out_hour = tm_ist.tm_hour;
    if (out_min)    *out_min = tm_ist.tm_min;
    if (out_synced) *out_synced = synced;
    return synced && (tm_ist.tm_hour >= NIGHT_START_HOUR || tm_ist.tm_hour < NIGHT_END_HOUR);
}

static int cmd_status(int sock, bool json, bool raw) {
    bool stealth = (access(STEALTH_FLAG_PATH, F_OK) == 0);
    int ist_hour = 0, ist_min = 0;
    bool synced = false;
    bool night = is_night_blackout_ist(&ist_hour, &ist_min, &synced);

    if (json) {
        printf("{\"stealth\":%s,\"night_blackout\":%s,\"ist_time\":\"%02d:%02d\",\"ports\":[",
               stealth ? "true" : "false",
               night ? "true" : "false",
               ist_hour, ist_min);
    } else {
        printf("ASUS RT-AX53U LED Status (stealth=%s, night_blackout=%s, ist=%02d:%02d%s)\n",
               stealth ? "on" : "off",
               night ? "on" : "off",
               ist_hour, ist_min,
               synced ? "" : " unsynced");
        printf("Ethernet Port LEDs (MT7530 MMD 0x1f):\n");
    }

    for (size_t i = 0; i < NUM_PORTS; i++) {
        const struct port_info *p = &g_ports[i];
        uint16_t bmsr = 0;
        uint16_t on_vals[NUM_LED_REGS] = {0};
        uint16_t blk_vals[NUM_LED_REGS] = {0};
        uint16_t r21 = 0, r22 = 0, r23 = 0;
        int rc = phy_c22_read(sock, p, 0x01, &bmsr);
        bool link = (rc == 0) && ((bmsr & 0x0004u) != 0);

        for (size_t j = 0; j < NUM_LED_REGS; j++) {
            if (rc == 0)
                rc = phy_mmd_read(sock, p, g_led_regs[j].on_reg, &on_vals[j]);
            if (rc == 0)
                rc = phy_mmd_read(sock, p, g_led_regs[j].blk_reg, &blk_vals[j]);
        }
        if (raw && rc == 0) {
            (void)phy_mmd_read(sock, p, 0x21, &r21);
            (void)phy_mmd_read(sock, p, 0x22, &r22);
            (void)phy_mmd_read(sock, p, 0x23, &r23);
        }

        const char *mode_str = (rc == 0) ? mode_to_str(decode_port_mode(on_vals, blk_vals)) : "error";
        if (json) {
            printf("%s{\"name\":\"%s\",\"label\":\"%s\",\"phy\":%u,\"link\":%s,\"mode\":\"%s\","
                   "\"led0_on\":\"0x%04x\",\"led0_blk\":\"0x%04x\","
                   "\"led1_on\":\"0x%04x\",\"led1_blk\":\"0x%04x\","
                   "\"led2_on\":\"0x%04x\",\"led2_blk\":\"0x%04x\"}",
                   i ? "," : "", p->name, p->label, p->phy,
                   link ? "true" : "false", mode_str,
                   on_vals[0], blk_vals[0],
                   on_vals[1], blk_vals[1],
                   on_vals[2], blk_vals[2]);
        } else {
            printf("  %-5s (phy%u)  link=%-4s  mode=%-9s",
                   p->name, p->phy, link ? "up" : "down", mode_str);
            if (rc != 0)
                printf("  err=%d", rc);
            else if (raw)
                printf("  [21]=0x%04x [22]=0x%04x [23]=0x%04x [24]=0x%04x [25]=0x%04x [26]=0x%04x [27]=0x%04x [28]=0x%04x [29]=0x%04x",
                       r21, r22, r23,
                       on_vals[0], blk_vals[0],
                       on_vals[1], blk_vals[1],
                       on_vals[2], blk_vals[2]);
            printf("\n");
        }
    }

    if (json)
        printf("],\"sysfs\":[");
    else
        printf("Sysfs LEDs:\n");

    for (size_t i = 0; i < NUM_SYSFS_LEDS; i++) {
        const char *name = g_sysfs_leds[i];
        char path[128], raw_trig[512] = "", trig[64] = "n/a", br[32] = "n/a", max_br[32] = "n/a";
        snprintf(path, sizeof(path), "/sys/class/leds/%s/trigger", name);
        if (read_text_file(path, raw_trig, sizeof(raw_trig)) == 0)
            extract_active_trigger(raw_trig, trig, sizeof(trig));
        snprintf(path, sizeof(path), "/sys/class/leds/%s/brightness", name);
        (void)read_text_file(path, br, sizeof(br));
        snprintf(path, sizeof(path), "/sys/class/leds/%s/max_brightness", name);
        (void)read_text_file(path, max_br, sizeof(max_br));

        if (json) {
            printf("%s{\"name\":\"%s\",\"trigger\":\"%s\",\"brightness\":\"%s\",\"max_brightness\":\"%s\"}",
                   i ? "," : "", name, trig, br, max_br);
        } else {
            printf("  %-12s  trigger=%-10s  brightness=%s/%s\n", name, trig, br, max_br);
        }
    }

    if (json)
        printf("]}\n");
    return 0;
}

struct uci_config {
    bool enabled;
    char global_mode[32];
    char power_led[32];
    enum port_mode port_modes[NUM_PORTS];
};

static void load_uci_config(struct uci_config *cfg) {
    cfg->enabled = true;
    strncpy(cfg->global_mode, "hw", sizeof(cfg->global_mode));
    strncpy(cfg->power_led, "default", sizeof(cfg->power_led));
    for (size_t i = 0; i < NUM_PORTS; i++)
        cfg->port_modes[i] = MODE_HW;

    FILE *fp = popen("/sbin/uci show ax53u_leds 2>/dev/null", "r");
    if (!fp)
        return;

    char line[256];
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';

        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        char *key = line;
        char *val = eq + 1;
        /* Strip surrounding single quotes emitted by uci show */
        size_t vlen = strlen(val);
        if (vlen >= 2 && val[0] == '\'' && val[vlen - 1] == '\'') {
            val[vlen - 1] = '\0';
            val++;
        }

        if (strcmp(key, "ax53u_leds.main.enabled") == 0) {
            cfg->enabled = (strcmp(val, "0") != 0);
        } else if (strcmp(key, "ax53u_leds.main.mode") == 0) {
            strncpy(cfg->global_mode, val, sizeof(cfg->global_mode) - 1);
            cfg->global_mode[sizeof(cfg->global_mode) - 1] = '\0';
        } else if (strcmp(key, "ax53u_leds.main.power_led") == 0) {
            strncpy(cfg->power_led, val, sizeof(cfg->power_led) - 1);
            cfg->power_led[sizeof(cfg->power_led) - 1] = '\0';
        } else {
            for (size_t i = 0; i < NUM_PORTS; i++) {
                char pkey[64];
                snprintf(pkey, sizeof(pkey), "ax53u_leds.%s.mode", g_ports[i].name);
                if (strcmp(key, pkey) == 0) {
                    enum port_mode pm;
                    if (parse_port_mode(val, &pm))
                        cfg->port_modes[i] = pm;
                }
            }
        }
    }
    pclose(fp);
}

static int enable_stealth(int sock) {
    int rc = 0;
    for (size_t i = 0; i < NUM_PORTS; i++) {
        int prc = apply_port_mode(sock, &g_ports[i], MODE_OFF);
        if (prc < 0 && rc == 0)
            rc = prc;
    }
    for (size_t i = 0; i < NUM_SYSFS_LEDS; i++) {
        int src = set_sysfs_led(g_sysfs_leds[i], "none", "0");
        if (src < 0 && rc == 0)
            rc = src;
    }
    int fd = open(STEALTH_FLAG_PATH, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd >= 0) {
        (void)write(fd, "1\n", 2);
        close(fd);
    }
    return rc;
}

static int disable_stealth_and_restore(int sock, const struct uci_config *cfg) {
    (void)unlink(STEALTH_FLAG_PATH);
    /* Restore USB and Wi-Fi LEDs managed by OpenWrt /etc/config/system */
    (void)run_cmd("/etc/init.d/led restart >/dev/null 2>&1");
    (void)set_power_led(cfg->power_led);

    int rc = 0;
    for (size_t i = 0; i < NUM_PORTS; i++) {
        enum port_mode pm = MODE_HW;
        if (strcmp(cfg->global_mode, "off") == 0)
            pm = MODE_OFF;
        else if (strcmp(cfg->global_mode, "custom") == 0)
            pm = cfg->port_modes[i];
        int prc = apply_port_mode(sock, &g_ports[i], pm);
        if (prc < 0 && rc == 0)
            rc = prc;
    }
    return rc;
}

static int cmd_apply(int sock) {
    /* Unconditional 19:00-07:00 IST blackout overrides all UCI config */
    if (is_night_blackout_ist(NULL, NULL, NULL))
        return enable_stealth(sock);

    struct uci_config cfg;
    load_uci_config(&cfg);

    if (cfg.enabled && strcmp(cfg.global_mode, "stealth") == 0)
        return enable_stealth(sock);

    bool was_stealth = (access(STEALTH_FLAG_PATH, F_OK) == 0);
    if (was_stealth) {
        if (!cfg.enabled) {
            strncpy(cfg.global_mode, "hw", sizeof(cfg.global_mode));
            strncpy(cfg.power_led, "default", sizeof(cfg.power_led));
        }
        return disable_stealth_and_restore(sock, &cfg);
    }

    if (!cfg.enabled)
        return 0;

    (void)set_power_led(cfg.power_led);

    int rc = 0;
    for (size_t i = 0; i < NUM_PORTS; i++) {
        enum port_mode pm = MODE_HW;
        if (strcmp(cfg.global_mode, "off") == 0)
            pm = MODE_OFF;
        else if (strcmp(cfg.global_mode, "custom") == 0)
            pm = cfg.port_modes[i];
        int prc = apply_port_mode(sock, &g_ports[i], pm);
        if (prc < 0 && rc == 0)
            rc = prc;
    }
    return rc;
}

static void usage(const char *prog) {
    fprintf(stderr,
            "Usage:\n"
            "  %s status [--json] [--raw]\n"
            "  %s set <wan|lan1|lan2|lan3|all> <hw|link_only|on|off|blink>\n"
            "  %s power <default|on|off|heartbeat>\n"
            "  %s stealth <on|off>\n"
            "  %s apply\n",
            prog, prog, prog, prog, prog);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        usage(argv[0]);
        return 2;
    }

    int lock_fd = acquire_lock();
    if (lock_fd < 0) {
        fprintf(stderr, "ax53u-led: failed to acquire lock %s: %s\n",
                LOCK_PATH, strerror(-lock_fd));
        return 1;
    }

    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        perror("ax53u-led: socket");
        release_lock(lock_fd);
        return 1;
    }

    int rc = 0;
    const char *cmd = argv[1];

    if (strcmp(cmd, "status") == 0) {
        bool json = false, raw = false;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--json") == 0) json = true;
            else if (strcmp(argv[i], "--raw") == 0) raw = true;
            else {
                usage(argv[0]);
                rc = 2;
                goto out;
            }
        }
        rc = cmd_status(sock, json, raw);
    } else if (strcmp(cmd, "set") == 0) {
        if (argc != 4) {
            usage(argv[0]);
            rc = 2;
            goto out;
        }
        enum port_mode pm;
        if (!parse_port_mode(argv[3], &pm)) {
            fprintf(stderr, "ax53u-led: invalid mode '%s'\n", argv[3]);
            rc = 2;
            goto out;
        }
        if (strcmp(argv[2], "all") == 0) {
            for (size_t i = 0; i < NUM_PORTS; i++) {
                int prc = apply_port_mode(sock, &g_ports[i], pm);
                if (prc < 0 && rc == 0)
                    rc = prc;
            }
        } else {
            bool found = false;
            for (size_t i = 0; i < NUM_PORTS; i++) {
                if (strcmp(argv[2], g_ports[i].name) == 0) {
                    rc = apply_port_mode(sock, &g_ports[i], pm);
                    found = true;
                    break;
                }
            }
            if (!found) {
                fprintf(stderr, "ax53u-led: invalid port '%s'\n", argv[2]);
                rc = 2;
                goto out;
            }
        }
    } else if (strcmp(cmd, "power") == 0) {
        if (argc != 3) {
            usage(argv[0]);
            rc = 2;
            goto out;
        }
        rc = set_power_led(argv[2]);
        if (rc == -EINVAL) {
            fprintf(stderr, "ax53u-led: invalid power mode '%s'\n", argv[2]);
            rc = 2;
            goto out;
        }
    } else if (strcmp(cmd, "stealth") == 0) {
        if (argc != 3) {
            usage(argv[0]);
            rc = 2;
            goto out;
        }
        if (strcmp(argv[2], "on") == 0) {
            rc = enable_stealth(sock);
        } else if (strcmp(argv[2], "off") == 0) {
            struct uci_config cfg;
            load_uci_config(&cfg);
            if (strcmp(cfg.global_mode, "stealth") == 0)
                strncpy(cfg.global_mode, "hw", sizeof(cfg.global_mode));
            rc = disable_stealth_and_restore(sock, &cfg);
        } else {
            fprintf(stderr, "ax53u-led: invalid stealth arg '%s'\n", argv[2]);
            rc = 2;
            goto out;
        }
    } else if (strcmp(cmd, "apply") == 0) {
        if (argc != 2) {
            usage(argv[0]);
            rc = 2;
            goto out;
        }
        rc = cmd_apply(sock);
    } else {
        usage(argv[0]);
        rc = 2;
    }

out:
    close(sock);
    release_lock(lock_fd);
    if (rc < 0) {
        fprintf(stderr, "ax53u-led: error: %s\n", strerror(-rc));
        return 1;
    }
    return rc;
}
