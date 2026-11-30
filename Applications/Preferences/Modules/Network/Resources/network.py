"""Network Preferences backend. One user request on stdin, one JSON reply."""
import ipaddress
import json
import os
from pathlib import Path
import pwd
import subprocess
import sys
import time

import dbus

NM = 'org.freedesktop.NetworkManager'
ROOT = '/org/freedesktop/NetworkManager'
DEVICE = NM + '.Device'
WIRELESS = DEVICE + '.Wireless'
AP = NM + '.AccessPoint'
PROFILE = NM + '.Settings.Connection'
ACTIVE = NM + '.Connection.Active'
WIFI = '802-11-wireless'
SECURITY = WIFI + '-security'


def command(*args, timeout=20):
    result = subprocess.run(args, capture_output=True, text=True, timeout=timeout,
                            env=dict(os.environ, LC_ALL='C', SYSTEMD_COLORS='0'))
    if result.returncode:
        raise ValueError(result.stderr.strip() or 'Network service unavailable.')
    return result.stdout


def optional_json(*args):
    try:
        return json.loads(command(*args))
    except (ValueError, OSError, subprocess.TimeoutExpired):
        return {}


def security(ap):
    flags = ap['WpaFlags'] | ap['RsnFlags']
    if flags & 0x200 or flags & 0x2000:
        return 'Enterprise'
    if flags & 0x400:
        return 'WPA3 Personal'
    if flags & 0x100:
        return 'WPA Personal'
    if flags & (0x800 | 0x1000):
        return 'Enhanced Open'
    if flags or ap['Flags'] & 1:
        return 'Secured'
    return 'Open'


def profile_matches(settings, ap):
    wifi = settings.get(WIFI, {})
    if bytes(wifi.get('ssid', [])) != bytes(ap['Ssid']):
        return False
    if wifi.get('bssid') and bytes(wifi['bssid']).hex() != ap['HwAddress'].replace(':', '').lower():
        return False
    key = settings.get(SECURITY, {}).get('key-mgmt', '')
    flags = ap['WpaFlags'] | ap['RsnFlags']
    return {'wpa-psk': flags & 0x100, 'sae': flags & 0x400,
            'wpa-eap': flags & 0x200, 'wpa-eap-suite-b-192': flags & 0x2000,
            'owe': flags & (0x800 | 0x1000), 'none': security(ap) == 'Secured',
            '': security(ap) == 'Open'}.get(key, False)


class Manager:
    def __init__(self, bus):
        self.bus = bus
        objects = dbus.Interface(bus.get_object(NM, '/org/freedesktop'), 'org.freedesktop.DBus.ObjectManager')
        self.objects = objects.GetManagedObjects(byte_arrays=True)
        self.props = self.objects[ROOT][NM]
        self._wifi_profiles = None
        self.devices = {props[DEVICE]['Interface']: path for path, props in self.objects.items()
                        if DEVICE in props and props[DEVICE]['DeviceType'] in (1, 2)
                        and props[DEVICE]['Managed'] and props[DEVICE]['State'] > 10}

    def interface(self, path, interface):
        return dbus.Interface(self.bus.get_object(NM, path), interface)

    def wifi_profiles(self):
        if self._wifi_profiles is not None:
            return self._wifi_profiles
        profiles = {}
        for path in self.objects[ROOT + '/Settings'][NM + '.Settings']['Connections']:
            try:
                settings = self.interface(path, PROFILE).GetSettings(byte_arrays=True)
            except dbus.DBusException:
                continue
            if settings.get(WIFI, {}).get('ssid') and settings['connection']['type'] == WIFI:
                profiles[path] = settings
        self._wifi_profiles = profiles
        return profiles

    def active_profile(self, device):
        active = self.objects.get(device.get('ActiveConnection'), {})
        return active.get(ACTIVE, {}).get('Connection')

    def saved_networks(self, path):
        device = self.objects[path][DEVICE]
        mac = self.objects[path][WIRELESS].get('PermHwAddress', '').replace(':', '').lower()
        active = self.active_profile(device)
        saved = []
        for profile, settings in self.wifi_profiles().items():
            connection, wifi = settings['connection'], settings[WIFI]
            if connection.get('interface-name') and connection['interface-name'] != device['Interface']:
                continue
            if wifi.get('mac-address') and bytes(wifi['mac-address']).hex() != mac:
                continue
            ssid = bytes(wifi['ssid'])
            name = ssid.decode('utf-8', 'replace')
            label = name if name == connection['id'] else f"{name} ({connection['id']})"
            saved.append(dict(profile=str(profile), uuid=str(connection['uuid']), ssid=ssid.hex(),
                              name=label, active=profile == active))
        return sorted(saved, key=lambda row: (row['name'].casefold(), row['uuid']))

    def networks(self, path):
        props = self.objects[path]
        device = props[DEVICE]
        saved = self.wifi_profiles()
        profiles = [p for p in device['AvailableConnections'] if p in saved]
        active_profile = self.active_profile(device)
        profiles.sort(key=lambda p: p != active_profile)
        wireless = props[WIRELESS]
        result = {}
        for ap_path in wireless['AccessPoints']:
            ap = self.objects.get(ap_path, {}).get(AP)
            if not ap or not ap['Ssid'] or ap['Mode'] != 2:
                continue
            ssid = bytes(ap['Ssid'])
            kind = security(ap)
            key = ssid.hex() + '/' + kind
            row = dict(key=key, name=ssid.decode('utf-8', 'replace'), security=kind,
                       strength=int(ap['Strength']), active=ap_path == wireless['ActiveAccessPoint'],
                       path=str(ap_path), profile=next((str(p) for p in profiles
                                                       if profile_matches(saved[p], ap)), ''))
            rank = (row['active'], bool(row['profile']), row['strength'])
            if key not in result or rank > result[key][0]:
                result[key] = (rank, row)
        return sorted((row for _, row in result.values()), key=lambda row: row['name'].casefold())

    def describe(self, row):
        path = self.devices[row['interface']]
        dev = self.objects[path][DEVICE]
        state = dev['State']
        row.update(manager='NetworkManager', connected=state == 100, activeConnection=str(dev['ActiveConnection']),
                   status={20: 'Unavailable', 30: 'Disconnected', 100: 'Connected',
                           110: 'Disconnecting', 120: 'Connection failed'}.get(state, 'Connecting'),
                   canConnect=state == 30)
        if dev.get('Dhcp4Config', '/') != '/':
            row['method'] = 'Using DHCP'
        ip = self.objects.get(dev['Ip4Config'], {}).get(NM + '.IP4Config', {})
        row['dns'] = ', '.join(str(item['address']) for item in ip.get('NameserverData', [])
                               if 'address' in item)
        if WIRELESS in self.objects[path]:
            enabled = bool(self.props['WirelessEnabled'])
            hardware = bool(self.props['WirelessHardwareEnabled'])
            row.update(wifi=True, radio=enabled, hardware=hardware, networks=self.networks(path),
                       savedNetworks=self.saved_networks(path))
            if not hardware or not enabled:
                row['status'] = 'Hardware switch off' if not hardware else 'Wi-Fi is off'

    def activate(self, path, ap='/', profile='', settings=None):
        manager = self.interface(ROOT, NM)
        created = None
        if profile:
            active = manager.ActivateConnection(profile, path, ap)
        else:
            # Keep failed attempts out of saved networks. A volatile profile is
            # removed by NM on disconnect unless Save succeeds after activation.
            created, active, _ = manager.AddAndActivateConnection2(
                settings, path, ap, {'persist': 'volatile'})
        props = self.interface(active, dbus.PROPERTIES_IFACE)
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            try:
                state = props.Get(ACTIVE, 'State')
            except dbus.DBusException as error:
                if error.get_dbus_name() != 'org.freedesktop.DBus.Error.UnknownMethod' and \
                        error.get_dbus_name() != 'org.freedesktop.DBus.Error.UnknownObject':
                    raise
                break
            if state == 2:
                if created:
                    self.interface(created, PROFILE).Save()
                return
            if state in (3, 4):
                break
            time.sleep(.25)
        else:
            manager.DeactivateConnection(active)
        raise ValueError('Connection failed. Check the network settings or password and try again.')

    def change(self, request):
        path = self.devices.get(request['interface'])
        if not path:
            raise ValueError('The selected interface is no longer managed by NetworkManager.')
        action = request['action']
        if action == 'disconnect':
            active = request.get('activeConnection')
            if not active or active == '/' or active != self.objects[path][DEVICE]['ActiveConnection']:
                raise ValueError('The active connection has changed. Refresh and try again.')
            self.interface(ROOT, NM).DeactivateConnection(active)
            return
        if action == 'forget':
            profile = next((s for s in self.saved_networks(path)
                            if s['profile'] == request.get('profile') and s['uuid'] == request.get('uuid')
                            and s['ssid'] == request.get('ssid')), None)
            if profile is None:
                raise ValueError('The saved connection has changed. Refresh and try again.')
            self.interface(profile['profile'], PROFILE).Delete()
            return
        if action == 'radio':
            self.interface(ROOT, dbus.PROPERTIES_IFACE).Set(
                NM, 'WirelessEnabled', dbus.Boolean(request['enabled']))
            return
        if action == 'scan':
            wireless = self.interface(path, WIRELESS)
            props = self.interface(path, dbus.PROPERTIES_IFACE)
            before = props.Get(WIRELESS, 'LastScan')
            wireless.RequestScan({})
            for _ in range(60):
                time.sleep(.2)
                if props.Get(WIRELESS, 'LastScan') != before:
                    return
            raise ValueError('The scan timed out. Try again.')
        user = pwd.getpwuid(os.getuid()).pw_name
        connection = {'permissions': dbus.Array(['user:' + user + ':'], signature='s')}
        if action == 'connect':
            profiles = self.objects[path][DEVICE]['AvailableConnections']
            self.activate(path, profile=profiles[0] if profiles else '',
                          settings={'connection': dict(connection, type='802-3-ethernet')})
            return
        if action != 'join':
            raise ValueError('Unknown network action.')
        ap = next((a for a in self.networks(path) if a['key'] == request['network']), None)
        if not ap:
            raise ValueError('This network is no longer in range. Scan again.')
        if ap['profile']:
            self.activate(path, ap['path'], ap['profile'])
            return
        settings = {'connection': dict(connection, type=WIFI, id=ap['name']),
                    WIFI: {'ssid': dbus.ByteArray(self.objects[ap['path']][AP]['Ssid'])}}
        kind = ap['security']
        if kind in ('WPA Personal', 'WPA3 Personal'):
            settings[SECURITY] = {'key-mgmt': 'sae' if kind == 'WPA3 Personal' else 'wpa-psk',
                                  'psk': request.get('password', '')}
        elif kind == 'Enhanced Open':
            settings[SECURITY] = {'key-mgmt': 'owe'}
        elif kind != 'Open':
            raise ValueError('This network requires a configured security profile.')
        self.activate(path, ap['path'], settings=settings)


def snapshot(manager):
    links = json.loads(command('ip', '-j', 'address', 'show'))
    routes = optional_json('ip', '-j', 'route', 'show', 'default')
    rows = []
    for link in links:
        if 'LOOPBACK' in link['flags'] or link.get('link_type') == 'ieee802.11/radiotap':
            continue
        name = link['ifname']
        sysfs = Path('/sys/class/net') / name
        wifi = (sysfs / 'wireless').exists() or (sysfs / 'phy80211').exists()
        addresses = [item for item in link['addr_info'] if item['scope'] == 'global']
        ipv4 = next((item for item in addresses if item['family'] == 'inet'), None)
        up = 'LOWER_UP' in link['flags']
        row = dict(interface=name, wifi=wifi, connected=up, manager='',
                   title='Wi-Fi' if wifi else 'Ethernet' if (sysfs / 'device').exists() and
                   link['link_type'] == 'ether' else name,
                   status='Connected' if up and addresses else 'Link up' if up else 'Disconnected',
                   ip=', '.join(item['local'] + '/' + str(item['prefixlen']) for item in addresses),
                   router=', '.join(r['gateway'] for r in routes if r.get('dev') == name and r.get('gateway')),
                   dns='', networks=[], virtualEthernet=False)
        if ipv4:
            address = ipaddress.IPv4Interface((ipv4['local'], ipv4['prefixlen']))
            row.update(ipv4=str(address.ip), netmask=str(address.netmask))
        if manager and name in manager.devices:
            manager.describe(row)
            if row['wifi']:
                row['title'] = 'Wi-Fi'
        else:
            details = optional_json('networkctl', '--json=short', 'status', name)
            if details.get('NetworkFile') and details.get('AdministrativeState') == 'configured':
                row.update(manager='systemd-networkd', renew=bool(details.get('DHCPv4Client')),
                           virtualEthernet=details.get('Driver') == 'virtio_net')
                if row['renew']:
                    row['method'] = 'Using DHCP'
            row['dns'] = ', '.join(dict.fromkeys(str(ipaddress.ip_address(bytes(d['Address'])))
                                                for d in details.get('DNS', []) if d.get('Address')))
        rows.append(row)
    return sorted(rows, key=lambda s: (not s['wifi'], not s['connected'], s['interface']))


def handle(request):
    manager = None
    try:
        bus = dbus.SystemBus()
        if bus.name_has_owner(NM):
            manager = Manager(bus)
    except dbus.DBusException:
        if request['action'] != 'status':
            raise
    action = request['action']
    if action == 'renew':
        # networkctl asks networkd to renew the lease under its usual policy.
        name = request['interface']
        if not any(s['interface'] == name and s.get('renew') for s in snapshot(manager)):
            raise ValueError('This interface has no DHCP lease to renew.')
        command('networkctl', 'renew', '--', name, timeout=120)
    elif action != 'status':
        if manager is None:
            raise ValueError('NetworkManager is unavailable.')
        manager.change(request)
    if action != 'status' and manager:
        manager = Manager(bus)
    reply = {'services': snapshot(manager)}
    if action == 'renew':
        reply['notice'] = 'DHCP lease renewal requested.'
    return reply


if __name__ == '__main__':
    try:
        reply = handle(json.load(sys.stdin))
    except (ValueError, KeyError, OSError, subprocess.SubprocessError, dbus.DBusException) as error:
        reply = {'error': str(error)}
    print(json.dumps(reply))
