/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * Configuration header for ASUS RT-AX53U / RT-AX1800U
 */

#ifndef __CONFIG_ASUS_RT_AX53U_H
#define __CONFIG_ASUS_RT_AX53U_H

#define CFG_SYS_SDRAM_BASE		0x80000000
#define CFG_MAX_MEM_MAPPED		0x1c000000
#define CFG_SYS_INIT_SP_OFFSET		0x800000

/* Serial SPL */
#if defined(CONFIG_XPL_BUILD) && defined(CONFIG_SPL_SERIAL)
#define CFG_SYS_NS16550_CLK		50000000
#define CFG_SYS_NS16550_COM1		0xbe000c00
#endif

/* Serial common */
#define CFG_SYS_BAUDRATE_TABLE		{ 9600, 19200, 38400, 57600, 115200, \
					  230400, 460800, 921600 }

/* Dummy value */
#define CFG_SYS_UBOOT_BASE		0

#define CFG_EXTRA_ENV_SETTINGS \
	"ethaddr=50:eb:f6:83:9d:40\0" \
	"ipaddr=192.168.1.78\0" \
	"serverip=192.168.1.15\0" \
	"netmask=255.255.255.0\0" \
	"netretry=no\0" \
	"tftpwindowsize=16\0" \
	"upgrade_available=0\0" \
	"bootcount=0\0" \
	"mtdids=nmbm0=nmbm0\0" \
	"mtdparts=nmbm0:512k(u-boot),384k(u-boot-env),1024k(nvram),1024k(factory),1024k(factory2),51200k(firmware),51200k(firmware2),16512k(jffs2)\0" \
	"recovery_file=ax53u-recovery.bin\0" \
	"factory_file=ax53u-factory.bin\0" \
	"uboot_file=u-boot-mt7621.bin\0" \
	"tftp_boot=tftpboot 0x83000000 ${recovery_file} && ax53ubootm 0x83000000\0" \
	"tftp_restore=tftpboot 0x83000000 ${factory_file} && ax53urestore 0x83000000 ${filesize} && ax53uboot\0" \
	"tftp_rescue=echo 'TFTP server listening on 192.168.1.78 (push image to 0x83000000)...'; tftpsrv 0x83000000\0" \
	"menu=bootmenu 10\0" \
	"bootmenu_0=Startup OpenWrt (Default)=ax53uboot\0" \
	"bootmenu_1=Boot secondary slot (firmware2)=ax53uboot 2\0" \
	"bootmenu_2=Upgrade firmware (TFTP/X/Ymodem/Kermit/S-Rec)=ax53uupgrade firmware\0" \
	"bootmenu_3=Upgrade bootloader (TFTP/X/Ymodem/Kermit/S-Rec)=ax53uupgrade uboot\0" \
	"bootmenu_4=Load & RAM-boot image (TFTP/X/Ymodem/Kermit/S-Rec)=ax53uload && ax53ubootm 0x83000000\0" \
	"bootmenu_5=TFTP Server Rescue (push to 192.168.1.78)=run tftp_rescue\0" \
	"bootmenu_6=Hardware & NAND Health Audit=ax53uhealth; ax53ueeprom check\0" \
	"bootmenu_7=U-Boot Console=echo 'U-Boot console ready'\0" \
	"recovery=echo '*** ASUS RT-AX53U RECOVERY MODE ***'; ax53uled power off; if run tftp_boot; then true; else echo 'TFTP recovery image not found. Shell ready.'; echo 'Use: run menu | run tftp_boot | run tftp_restore | run tftp_rescue | ax53uupgrade | ax53uhealth | reset'; fi\0"

#endif /* __CONFIG_ASUS_RT_AX53U_H */
