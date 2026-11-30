"""Compare a real toolkit field with a separately mapped GNUstep field in the packaged preview."""
import argparse
from contextlib import contextmanager
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import time

from PIL import Image, ImageChops, ImageOps

from desktop_input import Desktop
from native_toolkit_shortcuts import until

tests = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(tests / 'Lima'))
from preview_toolkit_apps import toolkit_command


def pixel_bounds(rect, scale):
    # The compositor rounds each endpoint with C round(), including half pixels.
    def pixel(point):
        return math.copysign(math.floor(abs(point * scale) + 0.5), point)
    x, y, width, height = rect
    return tuple(int(pixel(point)) for point in (x, y, x + width, y + height))


def client_bounds(window):
    return (window['x'] + window['frame_left'], window['y'] + window['frame_top'],
            window['width'] - window['frame_left'] - window['frame_right'],
            window['height'] - window['frame_top'] - window['frame_bottom'])


def run(root, build, toolkits, background):
    desktop = Desktop(root)
    receipt = json.loads((root / 'runtime-install.json').read_text())
    stage = Path(receipt['stage'])
    env = dict(os.environ, XDG_RUNTIME_DIR=str(desktop.runtime_directory()),
               GNUSTEP_CONFIG_FILE=str(root / 'runtime/GNUstep.conf'),
               XDG_CACHE_HOME=str(root / 'runtime/cache'), XDG_CONFIG_HOME=str(root / 'runtime/toolkit-config'),
               XDG_CURRENT_DESKTOP='NEXTSPACE', NEXTSPACE_GS_BACKEND='wayland', XDG_SESSION_TYPE='wayland')
    for line in (root / 'session.stdout').read_text().splitlines():
        name, _, value = line.partition('=')
        if name in ('WAYLAND_DISPLAY', 'NEXTSPACE_SESSION_ID', 'DBUS_SESSION_BUS_ADDRESS', 'NEXTSPACE_NATIVE_UI_SOCKET'):
            env[name] = value

    def set_scale(ticks):
        output = desktop.command('outputs')[0]
        if output['scale'] != ticks:
            assert desktop.command(f"test-scale {output['name']} {ticks} 30000")['ok']
            assert desktop.command('confirm')['ok']
            time.sleep(1)

    def window(pid, title):
        return next((w for w in desktop.command('windows')
                     if w['visible'] and w['pid'] == pid and w['title'] == title), None)

    @contextmanager
    def mapped(argv, title, directory, *, reference=False):
        (directory / 'finish').unlink(missing_ok=True)
        command, settings = toolkit_command(stage, list(map(str, argv)), env)
        if reference and background:
            settings = dict(settings, NXS_PROBE_CANVAS_RGB=background[1:])
        with (directory / 'processes.log').open('a') as log:
            proc = subprocess.Popen(command, env=settings, stdin=subprocess.PIPE if reference else subprocess.DEVNULL,
                                    stdout=log, stderr=log)
            try:
                until(lambda: window(proc.pid, title), bool, title)
                yield lambda: window(proc.pid, title)
            finally:
                if reference:
                    proc.stdin.close()
                else:
                    (directory / 'finish').touch()
                try:
                    code = proc.wait(8)
                except subprocess.TimeoutExpired:
                    proc.terminate()
                    proc.wait(8)
                    raise
                assert code == 0, (title, code)
                until(lambda: window(proc.pid, title), lambda w: w is None, title + ' closed')

    report = []
    original_scale = desktop.command('outputs')[0]['scale']
    try:
        for toolkit in toolkits:
            set_scale(120)
            directory = root / ('native-field-comparison-' + toolkit)
            directory.mkdir(exist_ok=True)
            state_file = directory / 'state.json'
            state_file.unlink(missing_ok=True)
            major = toolkit[-1]
            if toolkit.startswith('GTK'):
                argv = [sys.executable, tests / 'ForeignScrollers/gtk-line-edit-probe.py', major, directory]
                if background:
                    argv.extend(['--reference-background', background])
            else:
                argv = [build / ('qt-line-edit-probe-' + major), directory]
                if background:
                    argv.append(background)
            screens = []
            with mapped(argv, 'NXS Shared Field ' + toolkit, directory) as current:
                def state():
                    return json.loads(state_file.read_text()) if state_file.exists() else {}
                until(state, lambda s: s.get('late', {}).get('rect', [0, 0, 0, 0])[3] > 0, 'late field')
                assert desktop.command(f"move {current()['id']} 140 0")['ok']

                def field_rect(role):
                    x, y, width, height = state()[role]['rect']
                    left, top, _, _ = client_bounds(current())
                    return left + x, top + y, width, height

                def click(role):
                    x, y, width, height = field_rect(role)
                    desktop.click(x + width // 2, y + height // 2)

                click('derived')
                desktop.chord(30, desktop.command_modifier())
                desktop.chord(18, 42)
                for code in (45, 23, 31, 20, 23, 49, 34):
                    desktop.key(code)
                until(state, lambda s: s['derived']['value'] == 'Existing', 'typed field value')
                click('icon')
                until(state, lambda s: not s['derived']['focus'], 'caret removed')
                for percent in (100, 125, 150, 175, 200):
                    set_scale(percent * 120 // 100)
                    win = current()
                    first_buffer = [win['buffer_width'], win['buffer_height']]
                    started = time.monotonic()
                    def at_density(win):
                        _, _, width, height = client_bounds(win)
                        return (abs(win['buffer_width'] - width*percent/100) <= 1 and
                                abs(win['buffer_height'] - height*percent/100) <= 1)
                    while not at_density(win) and time.monotonic() - started < 5:
                        time.sleep(.05)
                        win = current()
                    buffer_wait = round(time.monotonic() - started, 3)
                    rect = field_rect('derived')
                    bounds = pixel_bounds(rect, percent / 100)
                    with Image.open(desktop.capture(f'field-{toolkit}-{percent}')) as screen:
                        assert 0 <= bounds[0] < bounds[2] <= screen.width and 0 <= bounds[1] < bounds[3] <= screen.height
                        screen.convert('RGB').crop(bounds).save(directory / f'app-{percent}.png')
                    screens.append((percent, rect, bounds, client_bounds(win), first_buffer,
                                    [win['buffer_width'], win['buffer_height']], buffer_wait, at_density(win)))
            for percent, rect, bounds, client, first_buffer, actual_buffer, buffer_wait, at_scale in screens:
                set_scale(percent * 120 // 100)
                left, top, width, height = client
                x, y, fw, fh = rect
                argv = [build / 'native-ui/native-positioned-field-probe', width, height, x-left, y-top, fw, fh,
                        '-GSBackend', 'wayland', '-GSTheme', 'NextSpace',
                        '-GSSuppressMenuActivation', 'YES', '-GSSuppressAppIcon', 'YES']
                with mapped(argv, 'GNUstep positioned field reference', directory, reference=True) as current:
                    win = until(current, lambda w: w and abs(w['buffer_width'] - width*percent/100) <= 1, 'native density')
                    assert desktop.command(f"move {win['id']} {left} {top}")['ok']
                    until(current, lambda w: w and client_bounds(w) == client, 'matching reference window')
                    time.sleep(.3)
                    with Image.open(desktop.capture(f'native-{toolkit}-{percent}')) as screen:
                        reference = screen.convert('RGB').crop(bounds)
                    reference.save(directory / f'native-{percent}.png')
                with Image.open(directory / f'app-{percent}.png') as actual:
                    diff = ImageChops.difference(actual, reference)
                # Measure the whole control independently of the interior so the
                # text and the border can never qualify one another.
                inset = math.ceil(3*percent/100)
                for part, image in [('complete field', diff), ('interior', ImageOps.crop(diff, inset))]:
                    peak = max(maximum for _, maximum in image.getextrema())
                    row = dict(toolkit=toolkit, scale=percent, control=part, action='appearance',
                               status='pass' if at_scale and peak==0 else 'fail', peak=peak,
                               runtime=receipt['manifest_sha256'], reference_background=background,
                               pixels=image.width*image.height, bounds=bounds, app_buffer=actual_buffer,
                               first_buffer=first_buffer, buffer_wait=buffer_wait)
                    report.append(row)
                    print(json.dumps(row), flush=True)
    finally:
        set_scale(original_scale)
        (root / 'native-toolkit-fields.json').write_text(json.dumps(report, indent=2) + '\n')
    return all(row['status'] == 'pass' for row in report)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('preview', type=Path)
    parser.add_argument('build', type=Path, help='ForeignScrollers CMake build containing the field probes')
    parser.add_argument('toolkits', nargs='+', choices=('GTK3', 'GTK4', 'Qt5', 'Qt6'))
    parser.add_argument('--reference-background', help='Set both window canvases to the same #RRGGBB')
    args = parser.parse_args()
    if args.reference_background:
        rgb = args.reference_background
        if len(rgb)!=7 or rgb[0]!='#' or any(c not in '0123456789abcdefABCDEF' for c in rgb[1:]):
            parser.error('--reference-background requires #RRGGBB')
    sys.exit(0 if run(args.preview, args.build, args.toolkits, args.reference_background) else 1)
