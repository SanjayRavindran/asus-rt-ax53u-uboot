#!/bin/sh
set -eu

SCRIPT_DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOTFS="$SCRIPT_DIR/rootfs"
CRON_LINE="0,30 * * * * /usr/sbin/ax53u-led apply"

REMOVE_PATHS="
/usr/sbin/ax53u-led
/etc/config/ax53u_leds
/etc/init.d/ax53u-leds
/etc/rc.d/S95ax53u-leds
/etc/hotplug.d/ntp/95-ax53u-leds
/usr/share/luci/menu.d/luci-app-ax53u-leds.json
/usr/share/rpcd/acl.d/luci-app-ax53u-leds.json
/www/luci-static/resources/view/system/ax53u_leds.js
"

PERSIST_PATHS="
$REMOVE_PATHS
/etc/crontabs/root
"

if [ "${1:-install}" = "uninstall" ]; then
	if [ -x /etc/init.d/ax53u-leds ]; then
		/etc/init.d/ax53u-leds disable || true
	fi
	if [ -x /usr/sbin/ax53u-led ]; then
		/usr/sbin/ax53u-led set all hw || true
		rm -f /tmp/ax53u-led.stealth
		/etc/init.d/led restart >/dev/null 2>&1 || true
	fi
	if [ -f /etc/crontabs/root ]; then
		grep -vxF "$CRON_LINE" /etc/crontabs/root > /tmp/crontab.new || true
		mv /tmp/crontab.new /etc/crontabs/root
		/etc/init.d/cron restart >/dev/null 2>&1 || true
	fi
	for p in $REMOVE_PATHS; do
		rm -f "$p"
	done
	for p in $PERSIST_PATHS; do
		if [ -f /etc/sysupgrade.conf ]; then
			grep -vxF "$p" /etc/sysupgrade.conf > /tmp/sysupgrade.conf.new || true
			mv /tmp/sysupgrade.conf.new /etc/sysupgrade.conf
		fi
	done
	rm -f /tmp/luci-indexcache* /tmp/luci-modulecache/*
	/etc/init.d/rpcd reload || true
	echo "ax53u-leds uninstalled."
	exit 0
fi

mkdir -p /usr/sbin /etc/init.d /etc/config /etc/crontabs \
         /etc/hotplug.d/ntp \
         /usr/share/luci/menu.d /usr/share/rpcd/acl.d \
         /www/luci-static/resources/view/system

cp "$ROOTFS/usr/sbin/ax53u-led" /usr/sbin/ax53u-led
cp "$ROOTFS/etc/init.d/ax53u-leds" /etc/init.d/ax53u-leds
cp "$ROOTFS/etc/hotplug.d/ntp/95-ax53u-leds" /etc/hotplug.d/ntp/95-ax53u-leds
if [ ! -f /etc/config/ax53u_leds ]; then
	cp "$ROOTFS/etc/config/ax53u_leds" /etc/config/ax53u_leds
fi
cp "$ROOTFS/usr/share/luci/menu.d/luci-app-ax53u-leds.json" /usr/share/luci/menu.d/luci-app-ax53u-leds.json
cp "$ROOTFS/usr/share/rpcd/acl.d/luci-app-ax53u-leds.json" /usr/share/rpcd/acl.d/luci-app-ax53u-leds.json
cp "$ROOTFS/www/luci-static/resources/view/system/ax53u_leds.js" /www/luci-static/resources/view/system/ax53u_leds.js

chmod 0755 /usr/sbin/ax53u-led /etc/init.d/ax53u-leds /etc/hotplug.d/ntp/95-ax53u-leds
chmod 0644 /etc/config/ax53u_leds \
           /usr/share/luci/menu.d/luci-app-ax53u-leds.json \
           /usr/share/rpcd/acl.d/luci-app-ax53u-leds.json \
           /www/luci-static/resources/view/system/ax53u_leds.js

touch /etc/crontabs/root
chmod 0600 /etc/crontabs/root
if ! grep -qxF "$CRON_LINE" /etc/crontabs/root; then
	printf '%s\n' "$CRON_LINE" >> /etc/crontabs/root
fi

touch /etc/sysupgrade.conf
for p in $PERSIST_PATHS; do
	if ! grep -qxF "$p" /etc/sysupgrade.conf; then
		printf '%s\n' "$p" >> /etc/sysupgrade.conf
	fi
done

/etc/init.d/cron enable
/etc/init.d/cron restart
/etc/init.d/ax53u-leds enable
/etc/init.d/ax53u-leds start
rm -f /tmp/luci-indexcache* /tmp/luci-modulecache/*
/etc/init.d/rpcd reload || true
echo "ax53u-leds installed, scheduled (19:00-07:00 IST blackout), and enabled."
