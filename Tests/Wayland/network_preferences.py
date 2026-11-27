"""Regression checks for the Network Preferences service and connection data."""
import importlib.util
import json
from pathlib import Path
import unittest
from unittest.mock import Mock, patch

source = Path(__file__).resolve().parents[2] / 'Applications/Preferences/Modules/Network/Resources/network.py'
spec = importlib.util.spec_from_file_location('network', source)
network = importlib.util.module_from_spec(spec)
spec.loader.exec_module(network)


class NetworkPreferencesTest(unittest.TestCase):
    def test_ethernet_form_uses_ipv4_and_the_actual_prefix_length(self):
        link = {'ifname': 'test0', 'flags': ['LOWER_UP'], 'link_type': 'ether', 'addr_info': [
            {'scope': 'global', 'family': 'inet6', 'local': '2001:db8::2', 'prefixlen': 64},
            {'scope': 'global', 'family': 'inet', 'local': '192.0.2.130', 'prefixlen': 25}]}
        with patch.object(network, 'command', return_value=json.dumps([link])), \
             patch.object(network, 'optional_json', side_effect=[
                 [], {'NetworkFile': 'test.network', 'AdministrativeState': 'configured', 'DHCPv4Client': {'State': 'bound'}}]):
            row, = network.snapshot(None)
        self.assertEqual((row['ipv4'], row['netmask'], row['method']), ('192.0.2.130', '255.255.255.128', 'Using DHCP'))
        self.assertIn('2001:db8::2/64', row['ip'])

    def access_point(self, flags=0, rsn=0, strength=50):
        return {'Flags': flags, 'WpaFlags': 0, 'RsnFlags': rsn, 'Strength': strength,
                'Ssid': b'office:\xff', 'HwAddress': '00:11:22:33:44:55', 'Mode': 2}

    def test_saved_password_is_scoped_to_ssid_security_and_bssid(self):
        ap = self.access_point(1, 0x100)
        profile = {network.WIFI: {'ssid': ap['Ssid']}, network.SECURITY: {'key-mgmt': 'wpa-psk'}}
        self.assertTrue(network.profile_matches(profile, ap))
        self.assertFalse(network.profile_matches(profile, self.access_point()))
        self.assertFalse(network.profile_matches(profile, self.access_point(1, 0x200)))
        profile[network.WIFI]['bssid'] = bytes.fromhex('001122334466')
        self.assertFalse(network.profile_matches(profile, ap))
        profile[network.WIFI] = {'ssid': b'office:\xfe'}
        self.assertFalse(network.profile_matches(profile, ap))

    def test_active_ap_wins_over_stronger_neighbor_and_open_twin_stays_separate(self):
        manager = network.Manager.__new__(network.Manager)
        manager._wifi_profiles = {}
        manager.objects = {'wlan': {network.DEVICE: {'AvailableConnections': []},
                                    network.WIRELESS: {'AccessPoints': ['weak', 'strong', 'open', 'gone'],
                                                       'ActiveAccessPoint': 'weak'}}}
        for path, ap in [('weak', self.access_point(1, 0x100, 20)),
                         ('strong', self.access_point(1, 0x100, 90)), ('open', self.access_point())]:
            manager.objects[path] = {network.AP: ap}
        rows = manager.networks('wlan')
        self.assertEqual({row['path'] for row in rows}, {'weak', 'open'})
        self.assertTrue(next(row for row in rows if row['path'] == 'weak')['active'])

    def manager_with_saved_profiles(self):
        manager = network.Manager.__new__(network.Manager)
        manager.devices = {'wlan0': 'wlan'}
        manager.objects = {'wlan': {network.DEVICE: {'Interface': 'wlan0', 'ActiveConnection': '/active',
                                                      'AvailableConnections': ['/first', '/second']},
                                    network.WIRELESS: {'PermHwAddress': '00:11:22:33:44:55',
                                                       'ActiveAccessPoint': '/ap', 'AccessPoints': ['/ap']}},
                           '/ap': {network.AP: self.access_point(1, 0x100)},
                           '/active': {network.ACTIVE: {'Connection': '/second'}}}
        manager._wifi_profiles = {path: {'connection': {'type': network.WIFI, 'id': 'Office', 'uuid': path[1:]},
                                         network.WIFI: {'ssid': b'office:\xff'}, network.SECURITY: {'key-mgmt': 'wpa-psk'}}
                                  for path in ('/first', '/second', '/elsewhere')}
        manager._wifi_profiles['/elsewhere']['connection']['interface-name'] = 'wlan1'
        manager.interface = Mock()
        return manager

    def test_active_profile_wins_when_two_profiles_match_the_same_access_point(self):
        manager = self.manager_with_saved_profiles()
        self.assertEqual(manager.networks('wlan')[0]['profile'], '/second')

    def test_saved_network_can_be_forgotten_out_of_range(self):
        manager = self.manager_with_saved_profiles()
        manager.objects['wlan'][network.WIRELESS]['AccessPoints'] = []
        manager.objects['wlan'][network.DEVICE]['AvailableConnections'] = []
        saved = manager.saved_networks('wlan')
        self.assertEqual({row['profile'] for row in saved}, {'/first', '/second'})
        selected = next(row for row in saved if row['profile'] == '/first')
        manager.change(dict(selected, interface='wlan0', action='forget'))
        manager.interface.assert_called_once_with('/first', network.PROFILE)
        manager.interface.return_value.Delete.assert_called_once_with()

    def test_forget_rechecks_profile_after_confirmation(self):
        manager = self.manager_with_saved_profiles()
        selected = manager.saved_networks('wlan')[0]
        manager._wifi_profiles[selected['profile']]['connection']['uuid'] = 'replacement'
        with self.assertRaisesRegex(ValueError, 'changed'):
            manager.change(dict(selected, interface='wlan0', action='forget'))
        manager.interface.assert_not_called()

    def test_disconnect_targets_only_the_connection_seen_in_the_pane(self):
        manager = self.manager_with_saved_profiles()
        request = dict(interface='wlan0', action='disconnect', activeConnection='/active')
        manager.change(request)
        manager.interface.return_value.DeactivateConnection.assert_called_once_with('/active')
        manager.objects['wlan'][network.DEVICE]['ActiveConnection'] = '/replacement'
        with self.assertRaisesRegex(ValueError, 'changed'):
            manager.change(request)
        self.assertEqual(manager.interface.call_count, 1)


if __name__ == '__main__':
    unittest.main()
