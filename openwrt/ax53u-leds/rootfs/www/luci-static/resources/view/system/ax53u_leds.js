'use strict';
'require view';
'require form';
'require fs';

return view.extend({
	load: function() {
		return fs.exec('/usr/sbin/ax53u-led', ['status', '--json']).then(function(res) {
			if (res && res.code === 0 && res.stdout) {
				try {
					return JSON.parse(res.stdout);
				} catch (e) {
					return null;
				}
			}
			return null;
		}).catch(function() {
			return null;
		});
	},

	render: function(statusData) {
		var m, s, o;

		m = new form.Map('ax53u_leds', _('RT-AX53U Port LEDs'),
			_('Control the ASUS RT-AX53U MT7530 internal Gigabit PHY Ethernet LEDs ' +
			  '(WAN, LAN 1-3) and optional Stealth / Power LED modes. ' +
			  'Forced Night Blackout turns ALL router LEDs OFF from 19:00 to 07:00 IST regardless of settings below. ' +
			  'USB and Wi-Fi LED triggers remain configurable under System -> LED Configuration. ' +
			  'This standalone add-on uses zero kernel patches and survives sysupgrade via /etc/sysupgrade.conf.'));

		if (statusData && Array.isArray(statusData.ports)) {
			s = m.section(form.NamedSection, 'main', 'global', _('Live Status'));
			s.anonymous = true;
			s.render = function() {
				var rows = statusData.ports.map(function(p) {
					return E('tr', { 'class': 'tr' }, [
						E('td', { 'class': 'td' }, p.label + ' (' + p.name + ')'),
						E('td', { 'class': 'td' }, 'PHY ' + p.phy),
						E('td', { 'class': 'td' }, p.link ? _('Up') : _('Down')),
						E('td', { 'class': 'td' }, p.mode),
						E('td', { 'class': 'td' }, p.led0_on + ' / ' + p.led0_blk)
					]);
				});
				var sysRows = (statusData.sysfs || []).map(function(l) {
					return E('tr', { 'class': 'tr' }, [
						E('td', { 'class': 'td' }, l.name),
						E('td', { 'class': 'td' }, l.trigger),
						E('td', { 'class': 'td' }, l.brightness + ' / ' + l.max_brightness)
					]);
				});
				var hdrText = _('Live Hardware Status');
				if (statusData.night_blackout) {
					hdrText += ' (' + _('Night Blackout 19:00-07:00 IST Active - overrides config') + ')';
				} else if (statusData.ist_time) {
					hdrText += ' (IST ' + statusData.ist_time + ' | ' + _('Night Blackout 19:00-07:00 IST') + ')';
				} else if (statusData.stealth) {
					hdrText += ' (' + _('Stealth Active') + ')';
				}
				return E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, hdrText),
					E('table', { 'class': 'table' }, [
						E('tr', { 'class': 'tr table-titles' }, [
							E('th', { 'class': 'th' }, _('Port')),
							E('th', { 'class': 'th' }, _('PHY')),
							E('th', { 'class': 'th' }, _('Link')),
							E('th', { 'class': 'th' }, _('LED Mode')),
							E('th', { 'class': 'th' }, _('LED0 ON / BLK'))
						])
					].concat(rows)),
					E('table', { 'class': 'table', 'style': 'margin-top:0.5em' }, [
						E('tr', { 'class': 'tr table-titles' }, [
							E('th', { 'class': 'th' }, _('System LED')),
							E('th', { 'class': 'th' }, _('Trigger')),
							E('th', { 'class': 'th' }, _('Brightness'))
						])
					].concat(sysRows))
				]);
			};
		}

		s = m.section(form.NamedSection, 'main', 'global', _('Global Settings'));
		s.anonymous = true;

		o = s.option(form.Flag, 'enabled', _('Enable Port LED Management'));
		o.rmempty = false;

		o = s.option(form.ListValue, 'mode', _('Global Mode'));
		o.value('hw', _('Hardware Automatic (Factory Link / Activity)'));
		o.value('custom', _('Per-Port Custom Override'));
		o.value('off', _('All Ethernet Port LEDs Off'));
		o.value('stealth', _('Stealth Mode (All Router LEDs Off)'));
		o.rmempty = false;

		o = s.option(form.ListValue, 'power_led', _('Power LED Mode'));
		o.value('default', _('Default (Solid On)'));
		o.value('off', _('Off'));
		o.value('heartbeat', _('Heartbeat'));
		o.depends('mode', 'hw');
		o.depends('mode', 'custom');
		o.depends('mode', 'off');
		o.rmempty = false;

		s = m.section(form.GridSection, 'port', _('Per-Port Ethernet LEDs'));
		s.anonymous = false;
		s.addremove = false;
		s.sortable = false;

		o = s.option(form.DummyValue, 'label', _('Port'));
		o.readonly = true;

		o = s.option(form.DummyValue, 'phy', _('PHY Address'));
		o.readonly = true;

		o = s.option(form.ListValue, 'mode', _('LED Mode'));
		o.value('hw', _('Hardware (Link / Activity)'));
		o.value('link_only', _('Link Only (Solid, No Blink)'));
		o.value('on', _('Force On'));
		o.value('off', _('Force Off'));
		o.value('blink', _('Force Blink'));
		o.rmempty = false;

		return m.render();
	}
});
