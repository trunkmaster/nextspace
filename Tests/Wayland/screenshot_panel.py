"""Check capture destinations and timed window geometry in a fresh review desktop."""
from pathlib import Path
import sys
import time

from gi.repository import GLib
from PIL import Image

from desktop_input import Desktop


def wait(probe, description, timeout=6):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = probe()
        if result:
            return result
        time.sleep(.05)
    raise AssertionError(description)


def choose_option(desktop, panel, row):
    desktop.click(panel['x'] + 47, panel['y'] + 48)
    menus = wait(lambda: desktop.command('popups'), 'Options did not open')
    menu, = menus
    desktop.click(menu['x'] + menu['width'] // 2,
                  round(menu['y'] + (row + .5) * (menu['height'] - 1) / 12))
    wait(lambda: not desktop.command('popups'), 'Option did not take effect on the first click')


def check_recording_preview(desktop, pictures):
    def window(title):
        return next((w for w in desktop.command('windows') if w['visible'] and w['title'] == title), None)

    before = set(pictures.glob('Screen Recording *.mov'))
    desktop.chord(6, desktop.command_modifier(), 42)
    panel = wait(lambda: window('Screen Capture'), 'capture panel did not open')
    choose_option(desktop, panel, 3)  # Selected Area
    choose_option(desktop, panel, 6)  # Pictures
    choose_option(desktop, panel, 9)  # No timer
    desktop.click(panel['x'] + 309, panel['y'] + 48)
    for command in ('pointer 180 120', 'button 272 1', 'pointer 500 340', 'button 272 0'):
        assert desktop.command(command)['ok']
    stop = wait(lambda: window('Screen Recording'), 'recording did not start', timeout=12)
    desktop.click(stop['x'] + 74, stop['y'] + 48)
    movies = wait(lambda: set(pictures.glob('Screen Recording *.mov')) - before, 'movie was not saved')
    movie, = movies

    def frame():
        preview = window('Recording Preview')
        if preview and preview['width'] == 180 and preview['height'] > 40:
            return preview

    preview = wait(frame, 'decoded frame did not appear')
    desktop.click(preview['x'] + preview['width'] // 2, preview['y'] + preview['height'] // 2)
    player = wait(lambda: window(movie.name), 'clicking the frame did not open the saved movie')
    assert not window('Recording Preview')
    desktop.click(player['x'] + player['width'] // 2, player['y'] + player['height'] // 2)
    desktop.key(16)  # Quit the preview package's player.
    wait(lambda: not window(movie.name), 'movie player did not close')


def check(root):
    desktop = Desktop(root)
    output = desktop.command('outputs')[0]
    scale = output['scale'] / 120
    target = next(w for w in desktop.command('windows') if w['focused'] and w['server_decorated'])
    pictures = Path(GLib.get_user_special_dir(GLib.UserDirectory.DIRECTORY_PICTURES)
                    or Path.home() / 'Pictures')
    desktop_dir = Path(GLib.get_user_special_dir(GLib.UserDirectory.DIRECTORY_DESKTOP)
                       or Path.home() / 'Desktop')
    before = set(pictures.glob('Screen Shot *.png'))

    def capture_panel():
        return next((w for w in desktop.command('windows') if w['visible'] and
                     w['title'] == 'Screen Capture' and w['app_id'] == 'org.nextspace.Workspace'), None)

    desktop.chord(6, desktop.command_modifier(), 42)
    panel = wait(capture_panel, 'capture panel did not open')

    desktop.chord(15, 42)  # Shift+Tab from the default button to Options.
    desktop.key(57)
    menu, = wait(lambda: desktop.command('popups'), 'Space did not open Options')
    assert 0 <= panel['y'] + 34 - (menu['y'] + menu['height']) <= 6
    desktop.key(108)  # Down skips the Capture heading and highlights Entire Screen.
    desktop.key(108)  # Window
    desktop.key(28)
    wait(lambda: not desktop.command('popups'), 'Return did not commit the option')
    assert capture_panel(), 'Return took a screenshot while Options was open'

    x = panel['x'] + 105
    for command in (f"pointer {x} {panel['y']+10}", 'button 272 1', f'pointer {x} 25', 'button 272 0'):
        assert desktop.command(command)['ok']
    wait(lambda: capture_panel()['y'] < 50, 'capture panel did not move to the top')
    panel = capture_panel()
    desktop.click(panel['x'] + 47, panel['y'] + 48)
    menu, = wait(lambda: desktop.command('popups'), 'Options did not reopen')
    assert 0 <= menu['y'] - (panel['y'] + 62) <= 6, 'Options did not open beside its button'
    desktop.click(panel['x'] + 47, panel['y'] + 48)
    wait(lambda: not desktop.command('popups'), 'second click did not dismiss Options')

    choose_option(desktop, panel, 6)  # Save to > Pictures
    choose_option(desktop, panel, 10)  # Timer > 5 Seconds
    desktop.click(panel['x'] + 309, panel['y'] + 48)  # Window capture disables Record Screen.
    assert capture_panel()
    desktop.key(1)
    wait(lambda: not capture_panel(), 'Escape did not close the panel')
    desktop.chord(6, desktop.command_modifier(), 42)
    wait(capture_panel, 'capture panel did not reopen')
    desktop.key(57)  # Space activates the focused button, unlike the default Return shortcut.
    wait(lambda: not capture_panel(), 'Take Screenshot did not have focus on reopen')

    alternate = 125 if desktop.command_modifier() == 56 else 56
    assert desktop.command(f'key {alternate} 1')['ok']
    try:
        desktop.click(target['x'] + target['width'] // 2, target['y'] + 10)
    finally:
        assert desktop.command(f'key {alternate} 0')['ok']

    # Resize during the countdown. Omitting the shadow makes the frame and PNG comparable.
    x, y = target['x'] + target['width'] - 4, target['y'] + target['height'] - 4
    for command in (f'pointer {x} {y}', 'button 272 1', f'pointer {x-94} {y-62}', 'button 272 0'):
        assert desktop.command(command)['ok']
    resized = wait(lambda: next((w for w in desktop.command('windows') if w['id'] == target['id']
                                and w['width'] != target['width'] and w['height'] != target['height']),
                               None), 'window did not resize')
    files = wait(lambda: set(pictures.glob('Screen Shot *.png')) - before,
                 'screenshot did not reach its own destination', timeout=15)
    assert len(files) == 1, files
    with Image.open(files.pop()) as image:
        expected = tuple(resized[k] * scale for k in ('width', 'height'))
        assert all(abs(a-b) <= 1 for a,b in zip(image.size, expected)), (image.size, expected)
        print(f'Timed window screenshot saved in Pictures at {image.width}×{image.height}.')

    def thumbnail():
        return any(w['visible'] and w['title'] == 'Screenshot Preview'
                   for w in desktop.command('windows'))

    wait(lambda: not thumbnail(), 'saved screenshot thumbnail did not dismiss')
    def saved_files():
        return set(pictures.glob('Screen Shot *.png')) | set(desktop_dir.glob('Screen Shot *.png'))

    before = saved_files()
    desktop.chord(4, desktop.command_modifier(), 42, 29)  # Copy the screen to the clipboard.
    wait(thumbnail, 'clipboard capture did not show a thumbnail')
    wait(lambda: not thumbnail(), 'clipboard thumbnail did not dismiss')
    assert saved_files() == before, 'clipboard-only capture wrote a file'

    for _ in range(2):
        desktop.chord(4, desktop.command_modifier(), 42)
        wait(thumbnail, 'screen capture did not show a thumbnail')
    wait(lambda: not thumbnail(), 'last thumbnail did not dismiss')
    files = wait(lambda: saved_files() - before, 'screen captures were not saved')
    assert len(files) == 2, files
    for path in files:
        with Image.open(path) as image:
            image.verify()
    check_recording_preview(desktop, pictures)


if __name__ == '__main__':
    check(Path(sys.argv[1]))
