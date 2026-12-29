// SPDX-License-Identifier: GPL-2.0+
/*
 * Board support for ASUS RT-AX53U / RT-AX1800U
 *   - MediaTek MT7621A @ 880 MHz, 256 MiB DDR3 @ 1200 MT/s
 *   - Spansion S34ML01G2 128 MiB parallel SLC NAND (2048+64, 128 KiB PEB)
 *   - MediaTek NMBM management region at blocks 960..1023 (0x07800000..0x08000000)
 *   - Factory MAC stored in nmbm0 offset 0x1e0004 (factory+0x4), mirrored at
 *     0x2e0004 (factory2+0x4)
 *   - GPIOs (active-low): 13=blue:power, 14=blue:usb, 15=WPS, 16=Reset
 */

#include <env.h>
#include <init.h>
#include <mtd.h>
#include <net.h>
#include <asm/io.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/mtd/mtd.h>
#include <linux/string.h>
#include <nmbm/nmbm.h>
#include <nmbm/nmbm-mtd.h>

#define AX53U_NMBM_MAX_RATIO		1
#define AX53U_NMBM_MAX_BLOCKS		256
#define AX53U_FACTORY1_MAC_OFFSET	0x001e0004U
#define AX53U_FACTORY2_MAC_OFFSET	0x002e0004U

#define MT7621_GPIO_BASE		0xbe000600UL
#define MT7621_GPIO_CTRL0		(MT7621_GPIO_BASE + 0x00)
#define MT7621_GPIO_DATA0		(MT7621_GPIO_BASE + 0x20)
#define MT7621_GPIO_DSET0		(MT7621_GPIO_BASE + 0x30)
#define MT7621_GPIO_DCLR0		(MT7621_GPIO_BASE + 0x40)

#define AX53U_GPIO_LED_POWER		13
#define AX53U_GPIO_LED_USB		14
#define AX53U_GPIO_BTN_WPS		15
#define AX53U_GPIO_BTN_RESET		16

static const u8 ax53u_fallback_mac[6] = { 0x50, 0xeb, 0xf6, 0x83, 0x9d, 0x40 };

void ax53u_led_set(int gpio, bool on)
{
	u32 bit = BIT(gpio);
	u32 val;

	/* Output direction */
	val = readl((void __iomem *)MT7621_GPIO_CTRL0);
	if (!(val & bit))
		writel(val | bit, (void __iomem *)MT7621_GPIO_CTRL0);

	/* Active-low: LOW = ON, HIGH = OFF */
	if (on)
		writel(bit, (void __iomem *)MT7621_GPIO_DCLR0);
	else
		writel(bit, (void __iomem *)MT7621_GPIO_DSET0);
}

static bool ax53u_button_pressed(int gpio)
{
	u32 bit = BIT(gpio);
	u32 val;
	int i, pressed = 0;

	/* Ensure input direction */
	val = readl((void __iomem *)MT7621_GPIO_CTRL0);
	if (val & bit)
		writel(val & ~bit, (void __iomem *)MT7621_GPIO_CTRL0);

	/* ~50 ms debounce (5 samples x 10 ms), active-low */
	for (i = 0; i < 5; i++) {
		if (!(readl((void __iomem *)MT7621_GPIO_DATA0) & bit))
			pressed++;
		mdelay(10);
	}
	return pressed >= 4;
}

static int read_mac_at(struct mtd_info *mtd, u32 offset, u8 mac[6],
		       const char *name)
{
	size_t retlen = 0;
	int ret;

	ret = mtd_read(mtd, offset, 6, &retlen, mac);
	if (mtd_is_bitflip(ret)) {
		printf("ASUS RT-AX53U: WARNING: corrected bitflips reading %s MAC (0x%x)\n",
		       name, offset);
	} else if (ret) {
		printf("ASUS RT-AX53U: WARNING: %s MAC read error (%d) at 0x%x\n",
		       name, ret, offset);
		return ret;
	}
	if (retlen != 6 || !is_valid_ethaddr(mac))
		return -EINVAL;
	return 0;
}

static bool read_factory_mac_from_nmbm(u8 mac[6], const char **src_out)
{
	struct mtd_info *mtd;
	u8 mac2[6];
	int r1, r2;

	mtd = nmbm_mtd_get_upper_by_index(0);
	if (!mtd)
		return false;

	r1 = read_mac_at(mtd, AX53U_FACTORY1_MAC_OFFSET, mac, "factory");
	r2 = read_mac_at(mtd, AX53U_FACTORY2_MAC_OFFSET, mac2, "factory2");

	if (!r1 && !r2 && memcmp(mac, mac2, 6) != 0)
		printf("ASUS RT-AX53U: WARNING: factory MAC (%pM) != factory2 MAC (%pM)\n",
		       mac, mac2);

	if (!r1) {
		*src_out = "factory (0x1e0004)";
		return true;
	}
	if (!r2) {
		memcpy(mac, mac2, 6);
		*src_out = "factory2 (0x2e0004)";
		return true;
	}
	return false;
}

int board_nmbm_init(void)
{
#ifdef CONFIG_NMBM_MTD
	struct mtd_info *lower, *upper;
	int ret;

	printf("\nInitializing NMBM ...\n");

	mtd_probe_devices();

	lower = get_mtd_device_nm("nand0");
	if (IS_ERR(lower) || !lower) {
		printf("ASUS RT-AX53U: lower MTD 'nand0' not found\n");
		return 0;
	}

	ret = nmbm_attach_mtd(lower,
			      NMBM_F_EMPTY_PAGE_ECC_OK,
			      AX53U_NMBM_MAX_RATIO,
			      AX53U_NMBM_MAX_BLOCKS, &upper);
	printf("\n");
	if (ret) {
		printf("ASUS RT-AX53U: NMBM attach failed (%d)\n", ret);
		return 0;
	}

	add_mtd_device(upper);
#endif
	return 0;
}

int board_late_init(void)
{
	u8 mac[6];
	const char *mac_src = NULL;

	/* Power LED ON, USB LED OFF */
	ax53u_led_set(AX53U_GPIO_LED_POWER, true);
	ax53u_led_set(AX53U_GPIO_LED_USB, false);

	if (!eth_env_get_enetaddr("ethaddr", mac)) {
		if (read_factory_mac_from_nmbm(mac, &mac_src)) {
			eth_env_set_enetaddr("ethaddr", mac);
			printf("ASUS RT-AX53U: loaded MAC %pM from nmbm0 %s\n",
			       mac, mac_src);
		} else {
			memcpy(mac, ax53u_fallback_mac, 6);
			eth_env_set_enetaddr("ethaddr", mac);
			printf("ASUS RT-AX53U: using fallback MAC %pM\n", mac);
		}
	} else {
		/* Still audit factory/factory2 MAC parity on boot */
		u8 m1[6], m2[6];
		struct mtd_info *mtd = nmbm_mtd_get_upper_by_index(0);

		if (mtd) {
			int r1 = read_mac_at(mtd, AX53U_FACTORY1_MAC_OFFSET, m1, "factory");
			int r2 = read_mac_at(mtd, AX53U_FACTORY2_MAC_OFFSET, m2, "factory2");
			if (!r1 && !r2 && memcmp(m1, m2, 6) != 0)
				printf("ASUS RT-AX53U: WARNING: factory MAC (%pM) != factory2 MAC (%pM)\n",
				       m1, m2);
		}
	}

	if (ax53u_button_pressed(AX53U_GPIO_BTN_RESET)) {
		env_set("ax53u_reset_btn", "1");
		printf("ASUS RT-AX53U: RESET button held -> entering recovery mode\n");
	} else {
		env_set("ax53u_reset_btn", "0");
	}

	if (ax53u_button_pressed(AX53U_GPIO_BTN_WPS)) {
		env_set("ax53u_wps_btn", "1");
		printf("ASUS RT-AX53U: WPS button held -> launching bootmenu\n");
	} else {
		env_set("ax53u_wps_btn", "0");
	}

	printf("ASUS RT-AX53U: MT7621A + S34ML01G2 NAND (NMBM) + MT7530 ready, MAC %pM\n",
	       mac);
	return 0;
}
