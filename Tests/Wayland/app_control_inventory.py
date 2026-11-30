"""Inventory one application's current surfaces in a running packaged preview.

Run again after opening menus, changing tabs, and entering nested dialogs. The
inventory records discovery only. Mouse, keyboard, appearance and effect need
independent interaction evidence.
"""
import argparse
from collections import Counter
from contextlib import ExitStack, contextmanager, nullcontext
import json
import os
from pathlib import Path
import time

from desktop_input import Desktop


@contextmanager
def enable_toolkit_accessibility(bus, Gio, GLib):
    """Enable Qt discovery only for the lifetime of the inventory."""
    interface = 'org.a11y.Status'

    def call(method, arguments):
        return bus.call_sync('org.a11y.Bus', '/org/a11y/bus',
                             'org.freedesktop.DBus.Properties', method, arguments,
                             None, Gio.DBusCallFlags.NONE, 3000, None)

    def set_enabled(property_name, enabled):
        return call('Set', GLib.Variant('(ssv)',
                    (interface, property_name, GLib.Variant('b', enabled))))

    with ExitStack() as restore:
        for property_name in ('IsEnabled', 'ScreenReaderEnabled'):
            value, = call('Get', GLib.Variant('(ss)', (interface, property_name))).unpack()
            if not value:
                set_enabled(property_name, True)
                restore.callback(set_enabled, property_name, False)
        yield


def matching_applications(tree, processes, GLib):
    applications = []
    errors = []
    for index in range(tree.get_child_count()):
        application = tree.get_child_at_index(index)
        if application is None:
            continue
        try:
            pid = application.get_process_id()
            if pid in processes:
                applications.append((pid, application))
        except GLib.Error as exc:
            errors.append({'desktop_child': index, 'error': str(exc)})
    return applications, errors


def inventory(session, app_ids, virtual_page=0, *, enable_accessibility=False):
    desktop = Desktop(session)
    for line in (session / 'session.stdout').read_text().splitlines():
        name, _, value = line.partition('=')
        if name in ('DBUS_SESSION_BUS_ADDRESS', 'WAYLAND_DISPLAY'):
            os.environ[name] = value
    os.environ['XDG_RUNTIME_DIR'] = str(desktop.runtime_directory())

    import gi
    gi.require_version('Atspi', '2.0')
    from gi.repository import Atspi, Gio, GLib

    bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    discovery = enable_toolkit_accessibility(bus, Gio, GLib) if enable_accessibility else nullcontext()
    with discovery:
        return collect_inventory(session, desktop, app_ids, virtual_page, bus, Atspi, Gio, GLib,
                                 wait_for_registration=enable_accessibility)


def collect_inventory(session, desktop, app_ids, virtual_page, bus, Atspi, Gio, GLib, *,
                      wait_for_registration):
    windows = [w for w in desktop.command('windows') if w['visible'] and w['app_id'] in app_ids]
    if not windows:
        raise RuntimeError('No visible compositor window matches the requested application.')
    processes = {w['pid'] for w in windows}
    result = {
        'runtime': json.loads((session / 'runtime-install.json').read_text())['manifest_sha256'],
        'outputs': desktop.command('outputs'),
        'windows': [{k: w.get(k) for k in ('id', 'app_id', 'pid', 'title', 'focused', 'width', 'height',
                                             'x', 'y', 'parent_id', 'appmenu_service', 'appmenu_path')}
                    for w in windows],
        'applications': [], 'nodes': [], 'menu_items': [], 'errors': [],
    }
    tree = Atspi.get_desktop(0)
    applications, errors = matching_applications(tree, processes, GLib)
    if wait_for_registration:
        deadline = time.monotonic() + 2
        while not processes.issubset(pid for pid, _ in applications) and time.monotonic() < deadline:
            time.sleep(.05)
            applications, errors = matching_applications(tree, processes, GLib)
    result['errors'].extend(errors)
    for pid, application in applications:
        try:
            result['applications'].append({'pid': pid, 'name': application.get_name(),
                                           'toolkit': application.get_toolkit_name()})
        except GLib.Error as exc:
            result['errors'].append({'pid': pid, 'error': str(exc)})
            continue
        stack = [(application, [])]
        while stack:
            node, path = stack.pop()
            try:
                states = [s.value_nick for s in node.get_state_set().get_states()]
                interfaces = sorted(node.get_interfaces())
                role = node.get_role_name()
                item = {'pid': pid, 'path': path, 'id': node.get_accessible_id(),
                        'name': node.get_name(), 'role': role, 'states': states,
                        'interfaces': interfaces, 'qualification': 'untested'}
                if 'Action' in interfaces:
                    item['actions'] = [
                        {'name': Atspi.Action.get_action_name(node, j),
                         'binding': Atspi.Action.get_key_binding(node, j)}
                        for j in range(Atspi.Action.get_n_actions(node))]
                if 'Component' in interfaces and 'showing' in states:
                    rect = node.get_extents(Atspi.CoordType.WINDOW)
                    item['window_rect'] = [rect.x, rect.y, rect.width, rect.height]
                count = node.get_child_count()
                item['child_count'] = count
                result['nodes'].append(item)
                start, stop = 0, count
                if 'manages-descendants' in states:
                    item['virtual_children'] = True
                    if count > 256:
                        start = min(virtual_page * 256, count)
                        stop = min(start + 256, count)
                    item['child_range'] = [start, stop]
                for index in reversed(range(start, stop)):
                    child = node.get_child_at_index(index)
                    if child is None:
                        result['errors'].append({'pid': pid, 'path': path + [index], 'error': 'Missing child'})
                    else:
                        stack.append((child, path + [index]))
            except GLib.Error as exc:
                result['errors'].append({'pid': pid, 'path': path, 'error': str(exc)})
    exposed = {a['pid'] for a in result['applications']}
    result['windows_without_accessible_process'] = [w['id'] for w in windows if w['pid'] not in exposed]

    menus = {}
    for w in windows:
        if w.get('appmenu_path') and w.get('appmenu_service'):
            menus.setdefault((w['appmenu_service'], w['appmenu_path']), []).append(w['id'])
    for (service, path), owners in menus.items():
        try:
            reply = bus.call_sync(service, path, 'com.canonical.dbusmenu', 'GetLayout',
                                  GLib.Variant('(iias)', (0, -1, [])), None,
                                  Gio.DBusCallFlags.NONE, 3000, None)
            _, root = reply.unpack()
            stack = [(root, [])]
            while stack:
                (item_id, props, children), parents = stack.pop()
                result['menu_items'].append({
                    'window_ids': owners, 'parents': parents, 'id': item_id,
                    'label': props.get('label', ''), 'type': props.get('type', 'standard'),
                    'enabled': props.get('enabled', True), 'visible': props.get('visible', True),
                    'shortcut': props.get('shortcut', []), 'toggle_type': props.get('toggle-type'),
                    'toggle_state': props.get('toggle-state'), 'key_only': props.get('x-nextspace-key-only', False),
                    'qualification': 'untested',
                })
                stack.extend((child, parents + [item_id]) for child in reversed(children))
        except GLib.Error as exc:
            result['errors'].append({'window_ids': owners, 'menu': path, 'error': str(exc)})
    toolkits = {app['pid']: app['toolkit'] or 'unknown' for app in result['applications']}
    roles = Counter((toolkits[node['pid']], node['role']) for node in result['nodes']
                    if 'showing' in node['states'] and
                    ('focusable' in node['states'] or node.get('actions')))
    result['interactive_roles'] = [dict(toolkit=toolkit, role=role, count=count)
                                   for (toolkit, role), count in sorted(roles.items())]
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('session', type=Path)
    parser.add_argument('app_ids', nargs='+', help='Compositor IDs of the app and its auxiliary processes')
    parser.add_argument('--enable-accessibility', action='store_true',
                        help='Temporarily enable toolkit accessibility on the preview session bus')
    parser.add_argument('--virtual-page', type=int, default=0,
                        help='Zero-based page of 256 children for large virtual lists')
    args = parser.parse_args()
    if args.virtual_page < 0:
        parser.error('--virtual-page must be nonnegative')
    print(json.dumps(inventory(args.session, args.app_ids, args.virtual_page,
                               enable_accessibility=args.enable_accessibility), ensure_ascii=False))
