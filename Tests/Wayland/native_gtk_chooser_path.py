"""Exercise shared GTK chooser navigation against the actual GFile at every preview scale."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from PIL import Image

from desktop_input import Desktop
from native_toolkit_shortcuts import until

tests = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(tests / 'Lima'))
from preview_toolkit_apps import toolkit_command


def run(root, majors):
    desktop = Desktop(root)
    receipt = json.loads((root / 'runtime-install.json').read_text())
    stage = Path(receipt['stage'])
    env = dict(os.environ, XDG_RUNTIME_DIR=str(desktop.runtime_directory()),
               GNUSTEP_CONFIG_FILE=str(root / 'runtime/GNUstep.conf'),
               XDG_CACHE_HOME=str(root / 'runtime/cache'), XDG_CONFIG_HOME=str(root / 'runtime/toolkit-config'),
               XDG_CURRENT_DESKTOP='NEXTSPACE', NEXTSPACE_GS_BACKEND='wayland', XDG_SESSION_TYPE='wayland')
    for line in (root / 'session.stdout').read_text().splitlines():
        key, _, value = line.partition('=')
        if key in ('WAYLAND_DISPLAY', 'NEXTSPACE_SESSION_ID', 'DBUS_SESSION_BUS_ADDRESS', 'NEXTSPACE_NATIVE_UI_SOCKET'):
            env[key] = value

    def scale(ticks):
        output = desktop.command('outputs')[0]
        if output['scale'] != ticks:
            assert desktop.command(f"test-scale {output['name']} {ticks} 30000")['ok']
            assert desktop.command('confirm')['ok']
            time.sleep(.7)

    def exercise(major, mode, directory):
        scale(120)
        title = f'GTK{major} {mode} path test'
        probe = tests / 'ForeignScrollers/gtk-chooser-path-probe.py'
        argv, settings = toolkit_command(stage, [sys.executable, str(probe), major, mode, str(directory)], env)
        with (root / f'path-probe-{major}-{mode}.log').open('w') as log:
            proc = subprocess.Popen(argv, env=settings, stdout=log, stderr=log)
            try:
                def window():
                    return next((w for w in desktop.command('windows')
                                 if w['pid'] == proc.pid and w['focused'] and w['title'] == title), {})

                def state():
                    path = directory / 'state.json'
                    return json.loads(path.read_text()) if path.is_file() else {}

                until(window, bool, title, 35)
                until(state, lambda s: 'Résumé' in s.get('buttons', {}), title + ' visible leaf')
                parent = directory / 'Parent folder'
                for percent in (100, 125, 150, 175, 200):
                    scale(percent * 120 // 100)
                    for action, folder in [('ancestor', parent), ('repeat', parent), ('leaf', parent / 'Résumé')]:
                        name = folder.name
                        current = until(state, lambda s: name in s.get('buttons', {}), name)
                        win = window()
                        x, y, width, height = current['buttons'][name]['rect']
                        left = win['x'] + win['frame_left']
                        top = win['y'] + win['frame_top']
                        desktop.click(left + x + width / 2, top + y + height / 2)
                        def arrived(s):
                            return s.get('folder') == str(folder) and s['buttons'].get(name, {}).get('active')
                        result = until(state, arrived, name + ' changes actual directory')
                        def highlight():
                            frame = desktop.capture(f'path-probe-{major}-{mode}-{percent}')
                            view = window()
                            with Image.open(frame) as image:
                                actual = {}
                                for title, button in state()['buttons'].items():
                                    bx, by, bw, bh = button['rect']
                                    if bw < 3:
                                        continue
                                    px = round((view['x'] + view['frame_left'] + bx + bw / 2) * percent / 100)
                                    py = round((view['y'] + view['frame_top'] + by + bh / 2 + 9) * percent / 100)
                                    # The native cell is centered at 22 logical pixels tall.
                                    # Sample across its top edge to include fractional coverage.
                                    edge = (view['y'] + view['frame_top'] + by + (bh-22)//2) * percent / 100
                                    first = max(0, int(edge)-1)
                                    last = min(image.height, int(edge + percent/100) + 2)
                                    if 0 <= px < image.width and 0 <= py < image.height and first < last:
                                        actual[title] = dict(fill=image.getpixel((px, py))[:3],
                                            edge=min(max(image.getpixel((px, ey))[:3]) for ey in range(first, last)))
                            return actual
                        def visible(colors):
                            other = 'Parent folder' if name == 'Résumé' else 'Résumé'
                            if name not in colors or other not in colors:
                                return False
                            return colors[name]['edge'] + 35 < colors[other]['edge']
                        colors = until(highlight, visible, f'{title} {name} visible highlight', 4)
                        if result['theme'] == 'OneStepBack':
                            assert result['base_rgb'] == [168, 168, 168], result
                        print(json.dumps(dict(toolkit='GTK' + major, mode=mode, scale=percent, status='pass', colors=colors,
                                              theme=result['theme'], base_rgb=result['base_rgb'],
                                              action=action, folder=result['folder'], control=name)), flush=True)
            except Exception:
                desktop.capture(f'failed-path-{major}-{mode}')
                print(json.dumps(dict(toolkit='GTK'+major,mode=mode,status='fail',window=window(),state=state())),flush=True)
                raise
            finally:
                (directory / 'finish').touch()
                try:
                    proc.wait(8)
                except subprocess.TimeoutExpired:
                    proc.terminate()
                    proc.wait(8)
                    raise
                assert proc.returncode == 0, (title, proc.returncode)

    original_scale = desktop.command('outputs')[0]['scale']
    try:
        for major in majors:
            for mode in ('OPEN', 'SAVE', 'SELECT_FOLDER'):
                with tempfile.TemporaryDirectory(prefix='chooser') as directory:
                    exercise(major, mode, Path(directory))
    finally:
        scale(original_scale)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('preview', type=Path)
    parser.add_argument('majors', nargs='+', choices=('3', '4'))
    args = parser.parse_args()
    run(args.preview, args.majors)
