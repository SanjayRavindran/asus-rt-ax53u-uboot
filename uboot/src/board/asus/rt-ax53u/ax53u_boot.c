// SPDX-License-Identifier: GPL-2.0+
/*
 * Safe boot, recovery, health audit, and flash verification for ASUS RT-AX53U:
 *   - ax53uboot [slot|offset]  : CRC32-verify & boot OpenWrt kernel from nmbm0
 *                                (tolerates -EUCLEAN with warning, reports KiB/s)
 *   - ax53ubootm [addr]        : CRC32-verify & boot uImage/FIT from RAM
 *   - ax53urestore <addr> <len>: validate OpenWrt factory.bin (uImage + UBI#),
 *                                erase FULL 50 MiB firmware (0x3e0000..0x35e0000)
 *                                to prevent stale UBI PEBs, write + stream-verify
 *   - ax53uuboot <addr> <len>  : dual-stage validate Stage 1 BootROM SPL AND
 *                                Stage 2 u-boot-lzma.img, erase full 512 KiB
 *                                mtd0 (0x0..0x80000), write + strict zero-bitflip
 *                                verify
 *   - ax53uhealth              : read-only audit of NFI_ACCCON timing, NAND ECC,
 *                                NMBM state, factory vs factory2 calibration
 *                                mirror (128 KiB CRC32), kernel & env headers
 *   - ax53uled <power|usb> <on|off>
 *   - ax53uload [addr] [file]  : interactive load menu (TFTP/X/Ymodem/Kermit/S-Rec)
 *   - ax53uupgrade <fw|uboot>  : load via 5-protocol menu + safe flash & verify
 *   - ax53ueeprom [check|sync1to2|sync2to1] : audit or repair factory mirror
 *
 * Protected regions never touched by ax53urestore:
 *   u-boot (0x0), u-boot-env (0x80000), nvram (0xe0000), factory (0x1e0000),
 *   factory2 (0x2e0000), firmware2 (0x35e0000), jffs2 (0x67e0000), NMBM (0x7800000)
 */

#include <command.h>
#include <console.h>
#include <env.h>
#include <image.h>
#include <malloc.h>
#include <mtd.h>
#include <net.h>
#include <time.h>
#include <asm/io.h>
#include <linux/bitfield.h>
#include <linux/bitops.h>
#include <linux/mtd/mtd.h>
#include <linux/string.h>
#include <nmbm/nmbm-mtd.h>
#include <u-boot/crc.h>

extern void ax53u_led_set(int gpio, bool on);

#define AX53U_GPIO_LED_POWER		13
#define AX53U_GPIO_LED_USB		14

#define AX53U_LOAD_ADDR			0x83000000UL
#define AX53U_PEB_SIZE			0x00020000U	/* 128 KiB */
#define AX53U_PAGE_SIZE			0x00000800U	/* 2 KiB */

#define AX53U_UBOOT_OFFSET		0x00000000U
#define AX53U_UBOOT_MIN_SIZE		0x00020000U
#define AX53U_UBOOT_MAX_SIZE		0x00080000U	/* 512 KiB */

#define AX53U_ENV_OFFSET		0x00080000U
#define AX53U_ENV_SIZE			0x00020000U	/* 128 KiB */

#define AX53U_FACTORY1_OFFSET		0x001e0000U
#define AX53U_FACTORY2_OFFSET		0x002e0000U
#define AX53U_FACTORY_AUDIT_LEN		0x00020000U	/* Covers eeprom + MAC + precal */

#define AX53U_FW1_OFFSET		0x003e0000U
#define AX53U_FW2_OFFSET		0x035e0000U
#define AX53U_FW_MAX_SIZE		0x03200000U	/* 50 MiB */
#define AX53U_KERNEL_MAX_SIZE		0x00400000U	/* 4 MiB */

#define AX53U_UIMAGE_MAGIC		0x27051956U
#define AX53U_FIT_MAGIC			0xd00dfeedU
#define AX53U_UBI_MAGIC			0x55424923U	/* "UBI#" */

/* MT7621 NFI timing register (125 MHz = 8 ns per cycle) */
#define MT7621_NFI_ACCCON_REG		0xbe00300cUL
#define MT7621_NFI_CYCLE_NS		8U

static struct mtd_info *ax53u_get_nmbm(void)
{
	struct mtd_info *mtd = nmbm_mtd_get_upper_by_index(0);

	if (!mtd)
		printf("ax53u: NMBM device 'nmbm0' not initialized\n");
	return mtd;
}

static int ax53u_verify_legacy_uimage(const u8 *buf, u32 avail, u32 max_data,
				      struct legacy_img_hdr *out_hdr)
{
	struct legacy_img_hdr hdr;
	u32 magic, hcrc, hcalc, dcrc, dcalc, size;

	if (avail < sizeof(hdr)) {
		printf("ax53u: image too small (%u B)\n", avail);
		return -1;
	}
	memcpy(&hdr, buf, sizeof(hdr));
	magic = be32_to_cpu(hdr.ih_magic);
	if (magic != AX53U_UIMAGE_MAGIC) {
		printf("ax53u: bad uImage magic 0x%08x\n", magic);
		return -1;
	}
	hcrc = be32_to_cpu(hdr.ih_hcrc);
	hdr.ih_hcrc = 0;
	hcalc = crc32(0, (const u8 *)&hdr, sizeof(hdr));
	if (hcalc != hcrc) {
		printf("ax53u: hdr CRC 0x%08x != 0x%08x\n", hcalc, hcrc);
		return -1;
	}
	size = be32_to_cpu(hdr.ih_size);
	if (!size || size > avail - sizeof(hdr) || size > max_data) {
		printf("ax53u: bad payload size 0x%x (avail 0x%x, max 0x%x)\n",
		       size, avail - (u32)sizeof(hdr), max_data);
		return -1;
	}
	dcrc = be32_to_cpu(hdr.ih_dcrc);
	dcalc = crc32(0, buf + sizeof(hdr), size);
	if (dcalc != dcrc) {
		printf("ax53u: data CRC 0x%08x != 0x%08x\n", dcalc, dcrc);
		return -1;
	}
	if (out_hdr)
		*out_hdr = hdr;
	return 0;
}

static int ax53u_nmbm_flash_verify(u32 flash_off, const u8 *src, u32 len,
				   u32 erase_total_len, u32 max_len,
				   bool strict_no_bitflip, const char *tag)
{
	struct mtd_info *mtd = ax53u_get_nmbm();
	struct erase_info ei;
	u32 erase_len = erase_total_len ? ALIGN(erase_total_len, AX53U_PEB_SIZE)
					: ALIGN(len, AX53U_PEB_SIZE);
	u32 write_len = ALIGN(len, AX53U_PAGE_SIZE);
	u32 off, chunk, c_rb = 0;
	size_t retlen = 0;
	u8 *rbuf, *pbuf = NULL;
	const u8 *wptr = src;
	bool saw_bitflip = false;
	int ret = CMD_RET_FAILURE;
	int mret;

	if (!mtd)
		return CMD_RET_FAILURE;
	if ((flash_off & (AX53U_PEB_SIZE - 1)) != 0) {
		printf("%s: offset 0x%08x not 128 KiB aligned\n", tag, flash_off);
		return CMD_RET_FAILURE;
	}
	if (ALIGN(len, AX53U_PEB_SIZE) > erase_len || erase_len > max_len) {
		printf("%s: size error (len=0x%x erase=0x%x max=0x%x)\n",
		       tag, len, erase_len, max_len);
		return CMD_RET_FAILURE;
	}

	rbuf = malloc(AX53U_PEB_SIZE);
	if (!rbuf) {
		printf("%s: malloc(%u) failed\n", tag, AX53U_PEB_SIZE);
		return CMD_RET_FAILURE;
	}

	if (write_len != len) {
		pbuf = malloc(AX53U_PAGE_SIZE);
		if (!pbuf) {
			printf("%s: page pad malloc failed\n", tag);
			goto out;
		}
	}

	printf("%s: erasing nmbm0 @0x%08x len 0x%x (%u MiB)...\n",
	       tag, flash_off, erase_len, erase_len / (1024 * 1024));
	memset(&ei, 0, sizeof(ei));
	ei.mtd = mtd;
	ei.addr = flash_off;
	ei.len = erase_len;
	if (mtd_erase(mtd, &ei)) {
		printf("%s: erase failed\n", tag);
		goto out;
	}

	printf("%s: writing %u B (aligned %u B) to nmbm0 @0x%08x...\n",
	       tag, len, write_len, flash_off);
	for (off = 0; off < len; off += chunk) {
		u32 remain = len - off;

		if (remain >= AX53U_PEB_SIZE) {
			chunk = AX53U_PEB_SIZE;
			wptr = src + off;
		} else if ((remain & (AX53U_PAGE_SIZE - 1)) == 0) {
			chunk = remain;
			wptr = src + off;
		} else {
			u32 full_pages = remain & ~(AX53U_PAGE_SIZE - 1);

			if (full_pages) {
				chunk = full_pages;
				wptr = src + off;
			} else {
				memset(pbuf, 0xff, AX53U_PAGE_SIZE);
				memcpy(pbuf, src + off, remain);
				chunk = AX53U_PAGE_SIZE;
				wptr = pbuf;
			}
		}
		retlen = 0;
		if (mtd_write(mtd, flash_off + off, chunk, &retlen, wptr) ||
		    retlen != chunk) {
			printf("%s: write failed @0x%08x\n", tag, flash_off + off);
			goto out;
		}
	}

	printf("%s: verifying %u B readback...\n", tag, len);
	for (off = 0; off < len; off += chunk) {
		chunk = min((u32)AX53U_PEB_SIZE, len - off);
		retlen = 0;
		mret = mtd_read(mtd, flash_off + off, chunk, &retlen, rbuf);
		if (mtd_is_bitflip(mret)) {
			if (strict_no_bitflip) {
				printf("%s: VERIFY FAILED: bitflip on fresh block @0x%08x\n",
				       tag, flash_off + off);
				goto out;
			}
			saw_bitflip = true;
			printf("%s: WARNING: corrected bitflip on fresh block @0x%08x\n",
			       tag, flash_off + off);
		} else if (mret) {
			printf("%s: VERIFY READ ERROR (%d) @0x%08x\n",
			       tag, mret, flash_off + off);
			goto out;
		}
		if (retlen != chunk || memcmp(src + off, rbuf, chunk)) {
			printf("%s: VERIFY MISMATCH @0x%08x\n", tag, flash_off + off);
			goto out;
		}
		c_rb = crc32(c_rb, rbuf, chunk);
	}

	printf("%s: OK! VERIFIED %u B @0x%08x CRC32=0x%08x%s\n",
	       tag, len, flash_off, c_rb,
	       saw_bitflip ? " (WITH BITFLIP WARNING)" : "");
	ret = CMD_RET_SUCCESS;
out:
	free(pbuf);
	free(rbuf);
	return ret;
}

static int ax53u_boot_from_ram(ulong addr)
{
	const u8 *buf = (const u8 *)addr;
	struct legacy_img_hdr hdr;
	u32 magic;
	char cmd[32];

	magic = be32_to_cpu(*(const u32 *)buf);
	if (magic == AX53U_FIT_MAGIC) {
		u32 fdt_size = be32_to_cpu(((const u32 *)buf)[1]);

		if (fdt_size < 0x100 || fdt_size > AX53U_FW_MAX_SIZE) {
			printf("ax53u: bad FIT size 0x%x\n", fdt_size);
			return CMD_RET_FAILURE;
		}
		printf("ax53u: booting FIT image @0x%08lx (%u B)\n",
		       addr, fdt_size);
	} else if (magic == AX53U_UIMAGE_MAGIC) {
		if (ax53u_verify_legacy_uimage(buf, AX53U_FW_MAX_SIZE,
					       AX53U_FW_MAX_SIZE, &hdr))
			return CMD_RET_FAILURE;
		printf("ax53u: booting verified uImage '%.32s' (%u B) @0x%08lx\n",
		       hdr.ih_name, be32_to_cpu(hdr.ih_size), addr);
	} else {
		printf("ax53u: unknown image magic 0x%08x @0x%08lx\n",
		       magic, addr);
		return CMD_RET_FAILURE;
	}

	snprintf(cmd, sizeof(cmd), "bootm 0x%08lx", addr);
	return run_command(cmd, 0);
}

static int do_ax53uboot(struct cmd_tbl *cmdtp, int flag, int argc,
			char *const argv[])
{
	struct mtd_info *mtd = ax53u_get_nmbm();
	u32 off = AX53U_FW1_OFFSET;
	u8 hdr_buf[64];
	u32 magic, total_size, kbps = 0;
	size_t retlen = 0;
	ulong t0, dt_ms;
	int mret;
	bool saw_bitflip = false;
	u8 *dest = (u8 *)AX53U_LOAD_ADDR;

	if (!mtd)
		return CMD_RET_FAILURE;

	if (argc >= 2) {
		if (!strcmp(argv[1], "2") || !strcmp(argv[1], "firmware2"))
			off = AX53U_FW2_OFFSET;
		else if (!strcmp(argv[1], "1") || !strcmp(argv[1], "firmware"))
			off = AX53U_FW1_OFFSET;
		else
			off = (u32)hextoul(argv[1], NULL);
	}

	if (off >= mtd->size) {
		printf("ax53uboot: offset 0x%08x out of range (size 0x%llx)\n",
		       off, (unsigned long long)mtd->size);
		return CMD_RET_FAILURE;
	}

	t0 = get_timer(0);
	mret = mtd_read(mtd, off, sizeof(hdr_buf), &retlen, hdr_buf);
	if (mtd_is_bitflip(mret)) {
		saw_bitflip = true;
	} else if (mret) {
		printf("ax53uboot: header read failed (%d) @0x%08x\n", mret, off);
		return CMD_RET_FAILURE;
	}
	if (retlen != sizeof(hdr_buf)) {
		printf("ax53uboot: short header read (%zu/64) @0x%08x\n",
		       retlen, off);
		return CMD_RET_FAILURE;
	}

	magic = be32_to_cpu(*(const u32 *)hdr_buf);
	if (magic == AX53U_UIMAGE_MAGIC) {
		const struct legacy_img_hdr *h =
			(const struct legacy_img_hdr *)hdr_buf;
		u32 dsize = be32_to_cpu(h->ih_size);

		if (!dsize || dsize > AX53U_FW_MAX_SIZE) {
			printf("ax53uboot: bad uImage size 0x%x\n", dsize);
			return CMD_RET_FAILURE;
		}
		total_size = sizeof(*h) + dsize;
	} else if (magic == AX53U_FIT_MAGIC) {
		total_size = be32_to_cpu(((const u32 *)hdr_buf)[1]);
		if (total_size < 0x100 || total_size > AX53U_FW_MAX_SIZE) {
			printf("ax53uboot: bad FIT size 0x%x\n", total_size);
			return CMD_RET_FAILURE;
		}
	} else {
		printf("ax53uboot: no valid uImage/FIT @0x%08x (magic=0x%08x)\n",
		       off, magic);
		return CMD_RET_FAILURE;
	}

	printf("ax53uboot: reading %u B from nmbm0 @0x%08x -> 0x%08lx...\n",
	       total_size, off, AX53U_LOAD_ADDR);
	retlen = 0;
	mret = mtd_read(mtd, off, total_size, &retlen, dest);
	if (mtd_is_bitflip(mret)) {
		saw_bitflip = true;
	} else if (mret) {
		printf("ax53uboot: payload read failed (%d, %zu/%u)\n",
		       mret, retlen, total_size);
		return CMD_RET_FAILURE;
	}
	if (retlen != total_size) {
		printf("ax53uboot: short payload read (%zu/%u)\n",
		       retlen, total_size);
		return CMD_RET_FAILURE;
	}
	dt_ms = get_timer(t0);
	if (dt_ms)
		kbps = (u32)(((u64)total_size * 1000ULL) / ((u64)dt_ms * 1024ULL));
	printf("ax53uboot: read %u B in %lu ms (%u KiB/s)\n",
	       total_size, dt_ms, kbps);
	if (saw_bitflip)
		printf("ax53uboot: WARNING: correctable NAND bitflips reached threshold during kernel read\n");

	return ax53u_boot_from_ram(AX53U_LOAD_ADDR);
}

static int do_ax53ubootm(struct cmd_tbl *cmdtp, int flag, int argc,
			 char *const argv[])
{
	ulong addr = AX53U_LOAD_ADDR;

	if (argc >= 2)
		addr = hextoul(argv[1], NULL);
	return ax53u_boot_from_ram(addr);
}

static int do_ax53urestore(struct cmd_tbl *cmdtp, int flag, int argc,
			   char *const argv[])
{
	ulong addr;
	u32 len, ksize, ubi_magic;
	const u8 *buf;
	struct legacy_img_hdr hdr;

	if (argc < 3)
		return CMD_RET_USAGE;

	addr = hextoul(argv[1], NULL);
	len = (u32)hextoul(argv[2], NULL);
	buf = (const u8 *)addr;

	if (len <= AX53U_KERNEL_MAX_SIZE + 4 || len > AX53U_FW_MAX_SIZE) {
		printf("ax53urestore: invalid factory.bin size %u B (expect %u..%u)\n",
		       len, AX53U_KERNEL_MAX_SIZE + 4, AX53U_FW_MAX_SIZE);
		return CMD_RET_FAILURE;
	}

	if (ax53u_verify_legacy_uimage(buf, AX53U_KERNEL_MAX_SIZE,
				       AX53U_KERNEL_MAX_SIZE - sizeof(hdr),
				       &hdr))
		return CMD_RET_FAILURE;
	ksize = sizeof(hdr) + be32_to_cpu(hdr.ih_size);

	ubi_magic = be32_to_cpu(*(const u32 *)(buf + AX53U_KERNEL_MAX_SIZE));
	if (ubi_magic != AX53U_UBI_MAGIC) {
		printf("ax53urestore: missing 'UBI#' @+0x%x (got 0x%08x)\n",
		       AX53U_KERNEL_MAX_SIZE, ubi_magic);
		return CMD_RET_FAILURE;
	}

	printf("ax53urestore: validated OpenWrt factory.bin (kernel %u B + UBI %u B)\n",
	       ksize, len - AX53U_KERNEL_MAX_SIZE);
	/* Erase FULL 50 MiB firmware partition to prevent stale UBI PEBs */
	return ax53u_nmbm_flash_verify(AX53U_FW1_OFFSET, buf, len,
				       AX53U_FW_MAX_SIZE, AX53U_FW_MAX_SIZE,
				       false, "ax53urestore");
}

static int do_ax53uuboot(struct cmd_tbl *cmdtp, int flag, int argc,
			 char *const argv[])
{
	ulong addr;
	u32 len, spl_size, uboot_off, uboot_size;
	const u8 *buf;
	struct legacy_img_hdr hdr, hdr2;

	if (argc < 3)
		return CMD_RET_USAGE;

	addr = hextoul(argv[1], NULL);
	len = (u32)hextoul(argv[2], NULL);
	buf = (const u8 *)addr;

	if (len < AX53U_UBOOT_MIN_SIZE || len > AX53U_UBOOT_MAX_SIZE) {
		printf("ax53uuboot: invalid size %u B (expect %u..%u)\n",
		       len, AX53U_UBOOT_MIN_SIZE, AX53U_UBOOT_MAX_SIZE);
		return CMD_RET_FAILURE;
	}

	/* Stage 1: validate MT7621 NAND BootROM SPL header at offset 0 */
	if (ax53u_verify_legacy_uimage(buf, len, len - sizeof(hdr), &hdr))
		return CMD_RET_FAILURE;
	if (strncmp((const char *)hdr.ih_name, "MT7621 NAND", 11) != 0) {
		printf("ax53uuboot: bad BootROM name '%.16s' (expect 'MT7621 NAND')\n",
		       hdr.ih_name);
		return CMD_RET_FAILURE;
	}
	if (be32_to_cpu(hdr.ih_load) != 0x80100000U ||
	    be32_to_cpu(hdr.ih_ep) != 0x80100000U) {
		printf("ax53uuboot: unexpected Stage1 load/ep 0x%08x/0x%08x\n",
		       be32_to_cpu(hdr.ih_load), be32_to_cpu(hdr.ih_ep));
		return CMD_RET_FAILURE;
	}
	spl_size = sizeof(hdr) + be32_to_cpu(hdr.ih_size);

	/* Stage 2: validate U-Boot LZMA uImage at ALIGN(spl_size, 4096) */
	uboot_off = ALIGN(spl_size, 0x1000U);
	if (uboot_off + sizeof(hdr2) > len) {
		printf("ax53uuboot: Stage2 offset 0x%x past image end 0x%x\n",
		       uboot_off, len);
		return CMD_RET_FAILURE;
	}
	if (ax53u_verify_legacy_uimage(buf + uboot_off, len - uboot_off,
				       len - uboot_off - sizeof(hdr2), &hdr2)) {
		printf("ax53uuboot: Stage2 U-Boot image invalid @0x%x\n", uboot_off);
		return CMD_RET_FAILURE;
	}
	if (be32_to_cpu(hdr2.ih_load) != 0x80200000U ||
	    be32_to_cpu(hdr2.ih_ep) != 0x80200000U ||
	    hdr2.ih_comp != IH_COMP_LZMA) {
		printf("ax53uuboot: unexpected Stage2 load/ep/comp 0x%08x/0x%08x/%u\n",
		       be32_to_cpu(hdr2.ih_load), be32_to_cpu(hdr2.ih_ep),
		       hdr2.ih_comp);
		return CMD_RET_FAILURE;
	}
	uboot_size = sizeof(hdr2) + be32_to_cpu(hdr2.ih_size);

	printf("ax53uuboot: dual-stage verified! SPL %u B + U-Boot @0x%x %u B (total %u B)\n",
	       spl_size, uboot_off, uboot_size, len);
	return ax53u_nmbm_flash_verify(AX53U_UBOOT_OFFSET, buf, len,
				       AX53U_UBOOT_MAX_SIZE, AX53U_UBOOT_MAX_SIZE,
				       true, "ax53uuboot");
}

static int do_ax53uhealth(struct cmd_tbl *cmdtp, int flag, int argc,
			  char *const argv[])
{
	struct mtd_info *lower = get_mtd_device_nm("nand0");
	struct mtd_info *upper = ax53u_get_nmbm();
	u32 acccon, poecs, precs, c2r, w2r, wh, wst, rlt, rd_ns;
	u8 *f1 = NULL, *f2 = NULL;
	u8 hdr_buf[64];
	size_t retlen = 0;
	int r1, r2;

	printf("=== ASUS RT-AX53U Hardware & NAND Health Audit ===\n");

	/* 1. NFI_ACCCON timing */
	acccon = readl((void __iomem *)MT7621_NFI_ACCCON_REG);
	poecs = (acccon >> 28) & 0x0f;
	precs = (acccon >> 22) & 0x3f;
	c2r   = (acccon >> 16) & 0x3f;
	w2r   = (acccon >> 12) & 0x0f;
	wh    = (acccon >> 8)  & 0x0f;
	wst   = (acccon >> 4)  & 0x0f;
	rlt   =  acccon        & 0x0f;
	rd_ns = (wh + 1 + rlt + 1) * MT7621_NFI_CYCLE_NS;
	printf("NFI_ACCCON : 0x%08x (POECS=%u PRECS=%u C2R=%u W2R=%u WH=%u WST=%u RLT=%u -> ~%u ns/byte @125MHz)\n",
	       acccon, poecs, precs, c2r, w2r, wh, wst, rlt, rd_ns);

	/* 2. MTD & ECC status */
	if (!IS_ERR_OR_NULL(lower))
		printf("nand0      : %llu MiB, peb=%u, page=%u, oob=%u, ecc=%u-bit (thr=%u), corr=%u fail=%u\n",
		       (unsigned long long)(lower->size >> 20), lower->erasesize,
		       lower->writesize, lower->oobsize, lower->ecc_strength,
		       lower->bitflip_threshold, lower->ecc_stats.corrected,
		       lower->ecc_stats.failed);
	if (!upper)
		return CMD_RET_FAILURE;
	printf("nmbm0      : %llu MiB, ecc_corr=%u ecc_fail=%u\n",
	       (unsigned long long)(upper->size >> 20),
	       upper->ecc_stats.corrected, upper->ecc_stats.failed);

	/* 3. NMBM info */
	nmbm_mtd_print_info("nmbm0");

	/* 4. Factory vs Factory2 mirror audit (128 KiB covers EEPROM + MAC + precal) */
	f1 = malloc(AX53U_FACTORY_AUDIT_LEN);
	f2 = malloc(AX53U_FACTORY_AUDIT_LEN);
	if (f1 && f2) {
		retlen = 0;
		r1 = mtd_read(upper, AX53U_FACTORY1_OFFSET,
			      AX53U_FACTORY_AUDIT_LEN, &retlen, f1);
		retlen = 0;
		r2 = mtd_read(upper, AX53U_FACTORY2_OFFSET,
			      AX53U_FACTORY_AUDIT_LEN, &retlen, f2);
		if ((r1 && !mtd_is_bitflip(r1)) || (r2 && !mtd_is_bitflip(r2))) {
			printf("factory    : READ ERROR (r1=%d r2=%d)\n", r1, r2);
		} else {
			u32 c1 = crc32(0, f1, AX53U_FACTORY_AUDIT_LEN);
			u32 c2 = crc32(0, f2, AX53U_FACTORY_AUDIT_LEN);
			bool eq = (memcmp(f1, f2, AX53U_FACTORY_AUDIT_LEN) == 0);

			printf("factory    : CRC32=0x%08x MAC=%pM%s\n",
			       c1, f1 + 4, mtd_is_bitflip(r1) ? " [BITFLIP]" : "");
			printf("factory2   : CRC32=0x%08x MAC=%pM%s\n",
			       c2, f2 + 4, mtd_is_bitflip(r2) ? " [BITFLIP]" : "");
			printf("mirror     : %s\n", eq ? "OK (byte-for-byte identical)" : "MISMATCH!");
		}
	}
	free(f1);
	free(f2);

	/* 5. Kernel uImage header check */
	retlen = 0;
	r1 = mtd_read(upper, AX53U_FW1_OFFSET, sizeof(hdr_buf), &retlen, hdr_buf);
	if ((!r1 || mtd_is_bitflip(r1)) && retlen == sizeof(hdr_buf)) {
		const struct legacy_img_hdr *h = (const struct legacy_img_hdr *)hdr_buf;

		if (be32_to_cpu(h->ih_magic) == AX53U_UIMAGE_MAGIC)
			printf("kernel     : uImage '%.32s' size=%u B%s\n",
			       h->ih_name, be32_to_cpu(h->ih_size),
			       mtd_is_bitflip(r1) ? " [BITFLIP]" : "");
		else
			printf("kernel     : magic=0x%08x (not legacy uImage)\n",
			       be32_to_cpu(h->ih_magic));
	}

	/* 6. Env region header check */
	retlen = 0;
	r1 = mtd_read(upper, AX53U_ENV_OFFSET, 16, &retlen, hdr_buf);
	if ((!r1 || mtd_is_bitflip(r1)) && retlen == 16) {
		u32 ecrc = le32_to_cpu(*(const u32 *)hdr_buf);

		if (ecrc == 0xffffffffU)
			printf("u-boot-env : erased (using default env)\n");
		else
			printf("u-boot-env : LE CRC32=0x%08x%s\n", ecrc,
			       mtd_is_bitflip(r1) ? " [BITFLIP]" : "");
	}

	return CMD_RET_SUCCESS;
}

static int do_ax53uled(struct cmd_tbl *cmdtp, int flag, int argc,
		       char *const argv[])
{
	int gpio;
	bool on;

	if (argc < 3)
		return CMD_RET_USAGE;

	if (!strcmp(argv[1], "power"))
		gpio = AX53U_GPIO_LED_POWER;
	else if (!strcmp(argv[1], "usb"))
		gpio = AX53U_GPIO_LED_USB;
	else
		return CMD_RET_USAGE;

	if (!strcmp(argv[2], "on") || !strcmp(argv[2], "1"))
		on = true;
	else if (!strcmp(argv[2], "off") || !strcmp(argv[2], "0"))
		on = false;
	else
		return CMD_RET_USAGE;

	ax53u_led_set(gpio, on);
	printf("ax53uled: %s -> %s\n", argv[1], on ? "ON" : "OFF");
	return CMD_RET_SUCCESS;
}


static int do_ax53uload(struct cmd_tbl *cmdtp, int flag, int argc,
			char *const argv[])
{
	ulong addr = CONFIG_SYS_LOAD_ADDR;
	const char *fname = env_get("recovery_file");
	char cmd[192];
	int ch;

	if (!fname || !fname[0])
		fname = "ax53u-recovery.bin";

	if (argc >= 2)
		addr = hextoul(argv[1], NULL);
	if (argc >= 3)
		fname = argv[2];

	printf("Select load method (target 0x%08lx):\n"
	       "    0 - TFTP client (Default)\n"
	       "    1 - Xmodem\n"
	       "    2 - Ymodem\n"
	       "    3 - Kermit\n"
	       "    4 - S-Record\n"
	       "Choice [0]: ", addr);

	ch = getchar();
	if (ch == 3 || ch == 'q' || ch == 'Q') {
		printf("^C\nCancelled.\n");
		return CMD_RET_FAILURE;
	}
	if (ch == '\r' || ch == '\n')
		ch = '0';
	printf("%c\n", ch);

	switch (ch) {
	case '0':
		snprintf(cmd, sizeof(cmd), "tftpboot 0x%08lx %s", addr, fname);
		break;
	case '1':
		snprintf(cmd, sizeof(cmd), "loadx 0x%08lx", addr);
		break;
	case '2':
		snprintf(cmd, sizeof(cmd), "loady 0x%08lx", addr);
		break;
	case '3':
		snprintf(cmd, sizeof(cmd), "loadb 0x%08lx", addr);
		break;
	case '4':
		snprintf(cmd, sizeof(cmd), "loads 0x%08lx", addr);
		break;
	default:
		printf("ax53uload: invalid choice '%c' (expected 0-4)\n", ch);
		return CMD_RET_FAILURE;
	}

	return run_command(cmd, 0);
}


static int do_ax53uupgrade(struct cmd_tbl *cmdtp, int flag, int argc,
			   char *const argv[])
{
	const char *target, *fname;
	ulong addr = AX53U_LOAD_ADDR;
	ulong fsize;
	char *load_argv[3];
	char addr_str[20];
	char cmd[96];
	int ret;

	if (argc < 2)
		return CMD_RET_USAGE;

	target = argv[1];
	if (!strcmp(target, "firmware") || !strcmp(target, "fw")) {
		target = "firmware";
		fname = env_get("factory_file");
		if (!fname || !fname[0])
			fname = "ax53u-factory.bin";
	} else if (!strcmp(target, "uboot") || !strcmp(target, "bootloader")) {
		target = "uboot";
		fname = env_get("uboot_file");
		if (!fname || !fname[0])
			fname = "u-boot-mt7621.bin";
	} else {
		printf("ax53uupgrade: invalid target '%s' (expected firmware|uboot)\n",
		       target);
		return CMD_RET_USAGE;
	}

	if (argc >= 3)
		addr = hextoul(argv[2], NULL);
	if (argc >= 4)
		fname = argv[3];

	snprintf(addr_str, sizeof(addr_str), "0x%08lx", addr);
	load_argv[0] = "ax53uload";
	load_argv[1] = addr_str;
	load_argv[2] = (char *)fname;

	env_set("filesize", NULL);
	ret = do_ax53uload(cmdtp, flag, 3, load_argv);
	if (ret != CMD_RET_SUCCESS)
		return ret;

	fsize = env_get_hex("filesize", 0);
	if (!fsize) {
		printf("ax53uupgrade: transfer reported filesize=0, aborting flash\n");
		return CMD_RET_FAILURE;
	}

	printf("ax53uupgrade: loaded %lu (0x%lx) B at %s -> %s\n",
	       fsize, fsize, addr_str, target);
	if (!strcmp(target, "firmware"))
		snprintf(cmd, sizeof(cmd), "ax53urestore %s 0x%lx", addr_str, fsize);
	else
		snprintf(cmd, sizeof(cmd), "ax53uuboot %s 0x%lx", addr_str, fsize);

	return run_command(cmd, 0);
}

static int do_ax53ueeprom(struct cmd_tbl *cmdtp, int flag, int argc,
			  char *const argv[])
{
	const char *sub = (argc >= 2) ? argv[1] : "check";
	struct mtd_info *upper = ax53u_get_nmbm();
	u8 *f1 = NULL, *f2 = NULL, *vb = NULL;
	const u8 *src;
	size_t retlen = 0;
	u32 src_off, dst_off;
	const char *src_name, *dst_name;
	struct erase_info ei;
	int r1, r2, src_r, rc = CMD_RET_FAILURE;

	if (!upper)
		return CMD_RET_FAILURE;

	f1 = memalign(ARCH_DMA_MINALIGN, AX53U_FACTORY_AUDIT_LEN);
	f2 = memalign(ARCH_DMA_MINALIGN, AX53U_FACTORY_AUDIT_LEN);
	if (!f1 || !f2) {
		printf("ax53ueeprom: out of memory\n");
		goto out;
	}

	retlen = 0;
	r1 = mtd_read(upper, AX53U_FACTORY1_OFFSET, AX53U_FACTORY_AUDIT_LEN,
		      &retlen, f1);
	if ((r1 && !mtd_is_bitflip(r1)) || retlen != AX53U_FACTORY_AUDIT_LEN) {
		printf("ax53ueeprom: factory read failed (%d, %zu/%u)\n",
		       r1, retlen, AX53U_FACTORY_AUDIT_LEN);
		goto out;
	}
	retlen = 0;
	r2 = mtd_read(upper, AX53U_FACTORY2_OFFSET, AX53U_FACTORY_AUDIT_LEN,
		      &retlen, f2);
	if ((r2 && !mtd_is_bitflip(r2)) || retlen != AX53U_FACTORY_AUDIT_LEN) {
		printf("ax53ueeprom: factory2 read failed (%d, %zu/%u)\n",
		       r2, retlen, AX53U_FACTORY_AUDIT_LEN);
		goto out;
	}

	if (!strcmp(sub, "check")) {
		u32 c1 = crc32(0, f1, AX53U_FACTORY_AUDIT_LEN);
		u32 c2 = crc32(0, f2, AX53U_FACTORY_AUDIT_LEN);
		bool eq = (memcmp(f1, f2, AX53U_FACTORY_AUDIT_LEN) == 0);

		printf("factory    : CRC32=0x%08x MAC=%pM (%s)%s\n",
		       c1, f1 + 4, is_valid_ethaddr(f1 + 4) ? "valid" : "INVALID",
		       mtd_is_bitflip(r1) ? " [BITFLIP]" : "");
		printf("factory2   : CRC32=0x%08x MAC=%pM (%s)%s\n",
		       c2, f2 + 4, is_valid_ethaddr(f2 + 4) ? "valid" : "INVALID",
		       mtd_is_bitflip(r2) ? " [BITFLIP]" : "");
		printf("mirror     : %s\n",
		       eq ? "OK (byte-for-byte identical)" : "MISMATCH!");
		rc = eq ? CMD_RET_SUCCESS : CMD_RET_FAILURE;
		goto out;
	}

	if (!strcmp(sub, "sync1to2")) {
		src_off = AX53U_FACTORY1_OFFSET;
		dst_off = AX53U_FACTORY2_OFFSET;
		src_name = "factory";
		dst_name = "factory2";
	} else if (!strcmp(sub, "sync2to1")) {
		src_off = AX53U_FACTORY2_OFFSET;
		dst_off = AX53U_FACTORY1_OFFSET;
		src_name = "factory2";
		dst_name = "factory";
	} else {
		rc = CMD_RET_USAGE;
		goto out;
	}

	src = (src_off == AX53U_FACTORY1_OFFSET) ? f1 : f2;
	src_r = (src_off == AX53U_FACTORY1_OFFSET) ? r1 : r2;
	if (!is_valid_ethaddr(src + 4)) {
		printf("ax53ueeprom: REFUSING sync -- %s MAC %pM is invalid\n",
		       src_name, src + 4);
		goto out;
	}
	if (mtd_is_bitflip(src_r))
		printf("ax53ueeprom: WARNING: corrected bitflips in source %s\n",
		       src_name);

	if (memcmp(f1, f2, AX53U_FACTORY_AUDIT_LEN) == 0) {
		printf("ax53ueeprom: %s and %s already byte-for-byte identical; no write needed\n",
		       src_name, dst_name);
		rc = CMD_RET_SUCCESS;
		goto out;
	}

	vb = memalign(ARCH_DMA_MINALIGN, AX53U_FACTORY_AUDIT_LEN);
	if (!vb) {
		printf("ax53ueeprom: out of memory (verify buffer)\n");
		goto out;
	}

	printf("ax53ueeprom: erasing %s @0x%08x (%u B)...\n",
	       dst_name, dst_off, AX53U_FACTORY_AUDIT_LEN);
	memset(&ei, 0, sizeof(ei));
	ei.mtd = upper;
	ei.addr = dst_off;
	ei.len = AX53U_FACTORY_AUDIT_LEN;
	if (mtd_erase(upper, &ei)) {
		printf("ax53ueeprom: erase failed on %s\n", dst_name);
		goto out;
	}

	printf("ax53ueeprom: writing %s -> %s...\n", src_name, dst_name);
	retlen = 0;
	if (mtd_write(upper, dst_off, AX53U_FACTORY_AUDIT_LEN, &retlen, src) ||
	    retlen != AX53U_FACTORY_AUDIT_LEN) {
		printf("ax53ueeprom: write failed on %s (%zu/%u)\n",
		       dst_name, retlen, AX53U_FACTORY_AUDIT_LEN);
		goto out;
	}

	retlen = 0;
	r2 = mtd_read(upper, dst_off, AX53U_FACTORY_AUDIT_LEN, &retlen, vb);
	if (r2 || retlen != AX53U_FACTORY_AUDIT_LEN ||
	    memcmp(src, vb, AX53U_FACTORY_AUDIT_LEN) != 0) {
		printf("ax53ueeprom: VERIFY FAILED on %s (ret=%d, %zu/%u)\n",
		       dst_name, r2, retlen, AX53U_FACTORY_AUDIT_LEN);
		goto out;
	}

	printf("ax53ueeprom: %s -> %s sync & zero-bitflip verify OK (CRC32=0x%08x)\n",
	       src_name, dst_name, crc32(0, src, AX53U_FACTORY_AUDIT_LEN));
	rc = CMD_RET_SUCCESS;

out:
	free(vb);
	free(f2);
	free(f1);
	return rc;
}

U_BOOT_CMD(ax53uboot, 2, 0, do_ax53uboot,
	   "CRC32-verify and boot OpenWrt kernel from nmbm0",
	   "[1|firmware|2|firmware2|hex_offset]");

U_BOOT_CMD(ax53ubootm, 2, 0, do_ax53ubootm,
	   "CRC32-verify and boot uImage/FIT from RAM",
	   "[addr]");

U_BOOT_CMD(ax53urestore, 3, 0, do_ax53urestore,
	   "validate OpenWrt factory.bin, erase full 50 MiB firmware, flash & verify",
	   "<addr> <len>");

U_BOOT_CMD(ax53uuboot, 3, 0, do_ax53uuboot,
	   "dual-stage validate and flash MT7621 NAND U-Boot to mtd0 (0x0)",
	   "<addr> <len>");

U_BOOT_CMD(ax53uhealth, 1, 0, do_ax53uhealth,
	   "read-only audit of NFI timing, NAND ECC, NMBM, factory mirror & headers",
	   "");

U_BOOT_CMD(ax53uled, 3, 0, do_ax53uled,
	   "control ASUS RT-AX53U front LEDs",
	   "<power|usb> <on|off>");

U_BOOT_CMD(ax53uload, 3, 0, do_ax53uload,
	   "interactive image load menu (TFTP, Xmodem, Ymodem, Kermit, S-Record)",
	   "[addr] [filename]");

U_BOOT_CMD(ax53uupgrade, 4, 0, do_ax53uupgrade,
	   "load firmware/uboot via 5-protocol menu and safely flash + verify",
	   "<firmware|uboot> [addr] [filename]");

U_BOOT_CMD(ax53ueeprom, 2, 0, do_ax53ueeprom,
	   "audit or repair redundant factory/factory2 128 KiB EEPROM mirror",
	   "[check|sync1to2|sync2to1]");
