"""Check the first Copy click on a freshly launched app in the packaged preview."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time

from desktop_input import Desktop


def menu_point(desktop, endpoint, app, menu_title, label):
    items_path = endpoint.parent / 'menus' / str(app['id']) / 'native-items.json'
    deadline = time.monotonic() + 12
    while time.monotonic() < deadline:
        menus = [w for w in desktop.command('windows')
                 if w['visible'] and w['level'] == 20 and w['title'] == menu_title]
        if len(menus) == 1 and items_path.is_file():
            try:
                items = json.loads(items_path.read_text())
            except json.JSONDecodeError:
                time.sleep(.05)
                continue
            matches = [item for item in items if item['visible'] and item['title'] == label]
            if len(matches) == 1:
                x, y, width, height = matches[0]['frame']
                point = round(x + width / 2), round(y + height / 2)
                if width > 0 and height > 0 and desktop.command(f'hit {point[0]} {point[1]}')['id'] == menus[0]['id']:
                    return point
        time.sleep(.05)
    raise RuntimeError(f'{menu_title} did not expose a visible {label} row to the seat')


def check(args):
    desktop = Desktop(args.root)
    env = dict(os.environ, XDG_RUNTIME_DIR=str(desktop.runtime_directory()))
    for line in (args.root / 'session.stdout').read_text().splitlines():
        name, _, value = line.partition('=')
        if name in ('DBUS_SESSION_BUS_ADDRESS', 'WAYLAND_DISPLAY', 'NEXTSPACE_NATIVE_UI_SOCKET'):
            env[name] = value
    app, = [w for w in desktop.command('windows')
            if w['focused'] and w['app_id'] == args.app_id and w['appmenu_path']]
    x, y = menu_point(desktop, Path(env['NEXTSPACE_NATIVE_UI_SOCKET']), app, args.menu_title, args.label)
    start = desktop.command('selection-state')
    desktop.click(x, y)
    deadline = time.monotonic() + 5
    state = desktop.command('selection-state')
    while time.monotonic() < deadline:
        if state['owned'] and not state['pending'] and state['serial'] != start['serial']:
            break
        time.sleep(.05)
        state = desktop.command('selection-state')
    fresh = state['owned'] and not state['pending'] and state['serial'] != start['serial']
    focused = any(w['id'] == app['id'] and w['focused'] for w in desktop.command('windows'))
    copied = None
    if fresh:
        with tempfile.TemporaryDirectory() as scratch:
            path = Path(scratch) / 'clipboard.txt'
            subprocess.run([str(args.reader), '--clipboard-read', str(path), 'text/plain;charset=utf-8'],
                           env=env, timeout=8, check=True, capture_output=True)
            copied = path.read_text()
    passed = fresh and focused and copied == args.expected
    print(json.dumps(dict(app=args.app_id, before=start, after=state, focused=focused,
                          copy_matches=copied == args.expected, passed=passed)))
    return int(not passed)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('app_id')
    parser.add_argument('menu_title')
    parser.add_argument('--reader', type=Path, required=True, help='Path to registry-probe')
    parser.add_argument('--expected', required=True)
    parser.add_argument('--label', default='Copy')
    raise SystemExit(check(parser.parse_args()))
