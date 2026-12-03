"""Start the toolkit preview through the ordinary desktop launcher."""
import hashlib
import os
from pathlib import Path
import subprocess
import sysconfig


def use_packaged_gtk_theme(stage, env):
    """Also give independently launched preview browsers the session's GTK theme."""
    data = stage / 'toolkit-ui/share'
    if not (data / 'themes/OneStepBack/gtk-3.0/gtk.css').is_file():
        return
    directories = (env.get('XDG_DATA_DIRS') or '/usr/local/share:/usr/share').split(os.pathsep)
    if str(data) not in directories:
        env['XDG_DATA_DIRS'] = os.pathsep.join([str(data), *directories])
    env.setdefault('GTK_THEME', 'OneStepBack')


def remove_legacy_preview_defaults():
    """Remove the defaults written by the previous preview update."""
    destination = Path('/usr/share/firefox-esr/browser/defaults/preferences/nextspace.js')
    prior_digest = '58a7d1c9a4760208fc7e41af32154a538c004a97a13a52ed9e1149944b974d6d'
    if destination.is_symlink() or not destination.is_file():
        return
    if hashlib.sha256(destination.read_bytes()).hexdigest() == prior_digest:
        subprocess.run(['sudo', '-n', '/usr/bin/rm', '-f', '--', str(destination)], check=True)


def toolkit_command(stage, argv, env):
    recorder_bin = stage / 'recorder/bin'
    if (recorder_bin / 'wf-recorder').is_file():
        env = dict(env, PATH=str(recorder_bin) + os.pathsep + env.get('PATH', os.defpath))
    adapters = stage / 'toolkit-ui'
    if not adapters.is_dir():
        return argv, env
    library_paths = [stage / 'native-ui', stage, '/Library/Libraries', '/usr/NextSpace/lib']
    # Private Wayland backports match the exact distribution library. Use
    # the system version as soon as a distribution update replaces it.
    multiarch = sysconfig.get_config_var('MULTIARCH')
    if multiarch:
        # The original preview ships the D-Bus menu libraries for Firefox.
        # GTK bridges also need them when the guest has no system copies.
        menu_libraries = Path('/var/tmp/nextspace-native-ui/firefox-menu-dependencies/root/usr/lib') / multiarch
        if menu_libraries.is_dir():
            library_paths.append(menu_libraries)
        for directory, soname in (('gdk3', 'libgdk-3.so.0'), ('gtk3', 'libgtk-3.so.0'),
                                  ('qt5-wayland', 'libQt5WaylandClient.so.5')):
            variants = adapters / directory
            installed = Path('/usr/lib') / multiarch / soname
            if not variants.is_dir() or not installed.is_file():
                continue
            variant = variants / hashlib.sha256(installed.read_bytes()).hexdigest()
            if (variant / soname).is_file():
                library_paths.insert(0, variant)
    settings = dict(
        NEXTSPACE_SCROLLER_LIBDIR=str(adapters),
        NEXTSPACE_GTK3_GEOMETRY_LIBRARY=str(stage / 'native-ui/libnextspace-gtk3-geometry.so.1'),
        NEXTSPACE_NATIVE_UI_PROVIDER=str(stage / 'native-ui/libnextspace-native-ui-gnustep.so.1'),
        GDK_BACKEND='wayland',
        QT_QPA_PLATFORM='wayland',
        # Installed apps use their distribution libraries. The preview's
        # pinned browser dependencies belong to the browser launches.
        LD_LIBRARY_PATH=':'.join(map(str, library_paths)),
    )
    bootstrap = '/workspace/Libraries/ForeignScrollers/session.sh'
    return ['sh', '-c', '. "$1"; shift; exec "$@"', 'nextspace', bootstrap, *argv], dict(env, **settings)


def launch(stage, root, runtime, session_env, children):
    adapters = stage / 'toolkit-ui'
    selected = os.environ.get('NEXTSPACE_PREVIEW_APP')
    if not adapters.is_dir() or os.environ.get('NEXTSPACE_PREVIEW_FIXTURE') == 'browser-scrollbars':
        return
    if selected in ('chromium', 'firefox'):
        return
    config = runtime / 'toolkit-config'
    config.mkdir()
    fixture = root / 'Toolkit preview.txt'
    directory = root / 'Toolkit files'
    directory.mkdir()
    for index in range(1, 97):
        (directory / f'Example {index:03d}.txt').touch()
    fixture.write_text(''.join(f'{line:03d}  NEXTSPACE toolkit preview\n' for line in range(1, 181)))
    settings = dict(
        XDG_CONFIG_HOME=str(config),
        XDG_SESSION_TYPE='wayland',
        XDG_CURRENT_DESKTOP='NEXTSPACE',
    )
    env = dict(session_env, **settings)
    terminal = adapters / 'konsole'
    apps = (
        ('konsole', [str(terminal), '--separate', '-e', 'sh', '-c',
                     'cat "$1"; exec /bin/bash --noprofile --norc', 'preview', str(fixture)]),
        ('mousepad', ['mousepad', '--disable-server', str(fixture)]),
        ('kate', ['kate', '--new', str(fixture)]),
        ('thunar', ['thunar', str(directory)])
    )
    tracked = {}
    for name, argv in apps:
        if selected and name != selected:
            continue
        if not (Path('/usr/bin') / name).is_file():
            print(f'Preview app unavailable: {name}', flush=True)
            continue
        command, app_env = toolkit_command(stage, argv, env)
        with (root / f'{name}.stdout').open('w') as out, (root / f'{name}.stderr').open('w') as err:
            process = subprocess.Popen(command, env=app_env, stdout=out, stderr=err)
            tracked[('org.kde.' if name in ('konsole', 'kate') else '') + name] = process
            children.append(process)
    return tracked
