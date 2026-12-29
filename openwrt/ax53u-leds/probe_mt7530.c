#include <errno.h>
#include <linux/mii.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef MDIO_PHY_ID_C45
#define MDIO_PHY_ID_C45 0x8000
#endif

static int c22_read(int fd, const char *ifname, uint16_t phy, uint16_t reg, uint16_t *out) {
    struct ifreq ifr;
    struct mii_ioctl_data *mii = (struct mii_ioctl_data *)&ifr.ifr_data;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
    mii->phy_id = phy;
    mii->reg_num = reg;
    if (ioctl(fd, SIOCGMIIREG, &ifr) < 0)
        return -errno;
    *out = mii->val_out;
    return 0;
}

static int c22_write(int fd, const char *ifname, uint16_t phy, uint16_t reg, uint16_t val) {
    struct ifreq ifr;
    struct mii_ioctl_data *mii = (struct mii_ioctl_data *)&ifr.ifr_data;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
    mii->phy_id = phy;
    mii->reg_num = reg;
    mii->val_in = val;
    if (ioctl(fd, SIOCSMIIREG, &ifr) < 0)
        return -errno;
    return 0;
}

static int c45_read(int fd, const char *ifname, uint16_t phy, uint16_t devad, uint16_t reg, uint16_t *out) {
    struct ifreq ifr;
    struct mii_ioctl_data *mii = (struct mii_ioctl_data *)&ifr.ifr_data;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, ifname, IFNAMSIZ - 1);
    mii->phy_id = (uint16_t)(MDIO_PHY_ID_C45 | ((phy & 0x1f) << 5) | (devad & 0x1f));
    mii->reg_num = reg;
    if (ioctl(fd, SIOCGMIIREG, &ifr) < 0)
        return -errno;
    *out = mii->val_out;
    return 0;
}

static int c22_mmd_read(int fd, const char *ifname, uint16_t phy, uint16_t devad, uint16_t reg, uint16_t *out) {
    int rc;
    /* MII_MMD_CTRL = 0x0d, MII_MMD_DATA = 0x0e */
    if ((rc = c22_write(fd, ifname, phy, 0x0d, devad & 0x1f)) < 0)
        return rc;
    if ((rc = c22_write(fd, ifname, phy, 0x0e, reg)) < 0)
        return rc;
    if ((rc = c22_write(fd, ifname, phy, 0x0d, (uint16_t)(0x4000 | (devad & 0x1f)))) < 0)
        return rc;
    return c22_read(fd, ifname, phy, 0x0e, out);
}

int main(void) {
    const char *ifaces[] = { "wan", "lan1", "lan2", "lan3" };
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        perror("socket");
        return 1;
    }

    printf("=== SIOCGMIIPHY ===\n");
    for (int i = 0; i < 4; i++) {
        struct ifreq ifr;
        struct mii_ioctl_data *mii = (struct mii_ioctl_data *)&ifr.ifr_data;
        memset(&ifr, 0, sizeof(ifr));
        strncpy(ifr.ifr_name, ifaces[i], IFNAMSIZ - 1);
        if (ioctl(fd, SIOCGMIIPHY, &ifr) < 0) {
            printf("  %s: FAIL errno=%d (%s)\n", ifaces[i], errno, strerror(errno));
        } else {
            printf("  %s: phy_id=%u (0x%04x) reg=%u val_out=0x%04x\n",
                   ifaces[i], mii->phy_id, mii->phy_id, mii->reg_num, mii->val_out);
        }
    }

    printf("\n=== C22 regs via 'wan' for PHYs 0..4 ===\n");
    for (uint16_t phy = 0; phy <= 4; phy++) {
        uint16_t r0 = 0, r1 = 0, r2 = 0, r3 = 0;
        int e0 = c22_read(fd, "wan", phy, 0, &r0);
        int e1 = c22_read(fd, "wan", phy, 1, &r1);
        int e2 = c22_read(fd, "wan", phy, 2, &r2);
        int e3 = c22_read(fd, "wan", phy, 3, &r3);
        printf("  phy%u: BMCR=0x%04x(%d) BMSR=0x%04x(%d) ID1=0x%04x(%d) ID2=0x%04x(%d)\n",
               phy, r0, e0, r1, e1, r2, e2, r3, e3);
    }

    printf("\n=== Native C45 MMD 0x1f regs 0x21..0x29 via 'wan' for PHYs 0..3 ===\n");
    for (uint16_t phy = 0; phy <= 3; phy++) {
        printf("  phy%u:", phy);
        for (uint16_t reg = 0x21; reg <= 0x29; reg++) {
            uint16_t v = 0;
            int rc = c45_read(fd, "wan", phy, 0x1f, reg, &v);
            if (rc < 0)
                printf(" [%02x]=ERR(%d)", reg, rc);
            else
                printf(" [%02x]=0x%04x", reg, v);
        }
        printf("\n");
    }

    printf("\n=== C22 indirect MMD 0x1f regs 0x21..0x29 via 'wan' for PHYs 0..3 ===\n");
    for (uint16_t phy = 0; phy <= 3; phy++) {
        printf("  phy%u:", phy);
        for (uint16_t reg = 0x21; reg <= 0x29; reg++) {
            uint16_t v = 0;
            int rc = c22_mmd_read(fd, "wan", phy, 0x1f, reg, &v);
            if (rc < 0)
                printf(" [%02x]=ERR(%d)", reg, rc);
            else
                printf(" [%02x]=0x%04x", reg, v);
        }
        printf("\n");
    }

    close(fd);
    return 0;
}
