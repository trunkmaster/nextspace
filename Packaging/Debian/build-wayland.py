#!/usr/bin/env python3
"""Build an opt-in compositor package with its private pinned graphics libraries."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

from common import (digest, source_digest, snapshot_sources, run, source_files as collect_sources,
                    verify_source_snapshot, write_binary)

PACKAGE = 'nextspace-wayland-compositor'
PREFIX = 'usr/NextSpace'
LIBDIR = 'lib/nextspace-wayland'
MENU_PATH = 'etc/xdg/menus/nextspace-applications.menu'
LAUNCHERS = ('nextspace-wayland-session', 'nextspace-wayland-greeter', 'nextspace-wayland-locker',
    'nextspace-wayland-capture')
SOURCE_DIRS = ('Applications/Compositor', 'Applications/Session', 'Protocols',
    'Libraries/gnustep/back/Source/wayland/protocols',
    'Libraries/gnustep/nextspace-theme/Resources/ThemeImages',
    'Tests/Wayland', 'Tests/GNUstep-GUI', 'Packaging/Debian')


def source_files(repo):
    return collect_sources(repo, SOURCE_DIRS,
        ['LICENSE', 'Libraries/NativeUI/Host/Activation.h',
         'Libraries/gnustep/back/Source/cairo/WaylandCapture.h',
         'Libraries/gnustep/gnustep-gui-images.tar.gz',
         'Applications/Artwork/CheckGlyphs.svg',
         'Packaging/Sources/vector_art.py',
         'Libraries/gnustep/Artwork.svg',
         'Libraries/gnustep/SliderKnobs.svg',
         'Libraries/gnustep/PageOrientation.svg',
         'Libraries/gnustep/TabEdges.svg',
         'Libraries/gnustep/StepperButtons.svg',
         'Libraries/gnustep/RulerMarkers.svg',
         'Libraries/gnustep/ProgressSpinners.svg',
         'Libraries/gnustep/ProgressStripes.svg',
         'Applications/Artwork/Fonts/TeXGyreHeros/GUST-FONT-LICENSE.txt',
         'OS/Linux/' + MENU_PATH, *['OS/Linux/usr/NextSpace/bin/' + name for name in LAUNCHERS]])


def build(repo, work, output, version, maintainer, dependency):
    subprocess.run(['dpkg', '--validate-version', version], check=True)
    if '\n' in maintainer or '\r' in maintainer:
        raise ValueError('Maintainer must be one control-field line')
    work.mkdir(parents=True, exist_ok=True)
    output.mkdir(parents=True, exist_ok=True)
    files = source_files(repo)
    expected = {name: source_digest(path) for name, path in files.items()}
    with (work / 'dependency-build.log').open('w') as log:
        run([sys.executable, str(repo / 'Applications/Compositor/build-wlroots.py'),
             str(repo), str(dependency)], log)
    metadata = json.loads((dependency / 'wlroots-build.json').read_text())
    manifest = json.loads((repo / 'Protocols/manifest.json').read_text())
    specs = {**manifest['wlroots_prerequisites'], 'pixman': manifest['pixman'], 'wlroots': manifest['wlroots']}
    for specification in specs.values():
        archive = specification['archive']
        files['sources/' + archive] = Path(metadata['archives'][archive])
        expected['sources/' + archive] = specification['sha256']
    for name, path in files.items():
        if source_digest(path) != expected[name]:
            raise ValueError(f'Build input changed: {name}')
    key = hashlib.sha256(json.dumps(expected, sort_keys=True).encode()).hexdigest()[:16]
    build_root = work / key
    source = build_root / 'source'
    if source.exists():
        verify_source_snapshot(source, expected)
    else:
        snapshot_sources(files, source, expected)
    stage = build_root / 'stage'
    build_dir = build_root / 'build'
    env = dict(os.environ, PKG_CONFIG_PATH=metadata['pkgconfig'])
    env.pop('LD_LIBRARY_PATH', None)
    with (build_root / 'stage-build.log').open('w') as log:
        setup = ['meson', 'setup'] + (['--reconfigure'] if build_dir.exists() else [])
        run(setup + [str(build_dir), str(source / 'Applications/Compositor'), '--wrap-mode=nodownload', '--prefix=/' + PREFIX,
            '-Dwlroots_rpath=$ORIGIN/../' + LIBDIR], log, env=env)
        run(['meson', 'compile', '-C', str(build_dir), '-j', os.environ.get('JOBS', '4')], log, env=env)
        run(['meson', 'test', '-C', str(build_dir), '--print-errorlogs'], log, env=env)
        run(['meson', 'install', '-C', str(build_dir), '--destdir', str(stage)], log, env=env)
    verify_source_snapshot(source, expected)
    architecture = subprocess.check_output(['dpkg', '--print-architecture'], text=True).strip()
    package_stem = f'{PACKAGE}_{version}_{architecture}'
    binary_package = output / (package_stem + '.deb')
    source_package = output / (package_stem + '.source.tar.gz')
    if binary_package.exists() or source_package.exists():
        raise FileExistsError('Package output already exists: ' + package_stem)
    with tempfile.TemporaryDirectory(prefix='deb-', dir=build_root) as temporary:
        temporary = Path(temporary)
        package = temporary / PACKAGE
        payload = [PREFIX + '/bin/' + name for name in ('nextspace-compositor', 'nextspace-session', *LAUNCHERS)]
        for relative in payload:
            target = package / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(stage / relative, target)
        private_libraries = package / PREFIX / LIBDIR
        private_libraries.mkdir(parents=True)
        for name, library in metadata['runtime'].items():
            shutil.copy2(library, private_libraries / name)
        menu = package / MENU_PATH
        menu.parent.mkdir(parents=True)
        shutil.copy2(stage / MENU_PATH, menu)
        docs = package / 'usr/share/doc' / PACKAGE
        docs.mkdir(parents=True)
        shutil.copy2(source / 'LICENSE', docs / 'LICENSE.nextspace')
        for name, directory in metadata['sources'].items():
            for license_file in Path(directory).iterdir():
                if license_file.is_file() and license_file.name.startswith(('LICENSE', 'COPYING')):
                    shutil.copy2(license_file, docs / f'{license_file.name}.{name}')
        libdrm = Path(metadata['sources']['libdrm'])
        with (docs / 'LICENSE.libdrm').open('w') as notices:
            for name in ('xf86drm.c', 'xf86drmHash.c', 'xf86drmMode.c', 'xf86drmRandom.c', 'xf86drmSL.c'):
                header = (libdrm / name).read_text().split('#include', 1)[0]
                comments = re.findall(r'/\*.*?\*/', header, re.DOTALL)
                license_text = next(comment for comment in comments if 'Permission is hereby granted' in comment)
                notices.write(f'{name}\n{license_text}\n\n')
        (docs / 'build-inputs.json').write_text(json.dumps(expected, indent=2) + '\n')
        debian = temporary / 'debian'
        debian.mkdir()
        (debian / 'control').write_text(f'Source: {PACKAGE}\nSection: x11\nPriority: optional\nMaintainer: {maintainer}\n\n'
            f'Package: {PACKAGE}\nArchitecture: any\nDescription: NEXTSPACE Wayland compositor and supervisor\n')
        overrides = debian / 'shlibs.local'
        abi = '.'.join(manifest['wlroots']['version'].split('.')[:2])
        shlibs = [('libwlroots', abi)]
        shlibs.extend(name.split('.so.') for name in metadata['runtime'] if '.so.' in name)
        overrides.write_text(''.join(f'{name} {major} {PACKAGE} (= {version})\n' for name, major in shlibs))
        dependencies = subprocess.check_output(['dpkg-shlibdeps', '-O', '-L' + str(overrides),
            '-l' + str(private_libraries), '-x' + PACKAGE,
            *['-e' + str(package / relative) for relative in payload[:2]],
            *['-e' + str(private_libraries / name) for name in metadata['runtime']]],
            cwd=temporary, text=True, stderr=subprocess.PIPE).strip()
        assert dependencies.startswith('shlibs:Depends='), dependencies
        dependencies = dependencies.split('=', 1)[1] + ', dbus-daemon, swaylock (>= 1.8.2), ffmpeg, wf-recorder (>= 0.5), wf-recorder (<< 0.6)'
        built = write_binary(package, binary_package, dict(Package=PACKAGE, Version=version, Architecture=architecture,
            Section='x11', Priority='optional', Maintainer=maintainer, Depends=dependencies,
            Recommends='mate-polkit'),
            'NEXTSPACE Wayland compositor and supervised sessions\n'
            'Wayland compositor and session supervisor for an existing NEXTSPACE\n'
            'installation, including its private pinned graphics libraries.',
            conffiles=('/' + MENU_PATH,))
        payload_hashes = built['payload_hashes']
    with tarfile.open(source_package, 'w:gz') as archive:
        inputs = source / 'build-inputs.json'
        inputs.write_text(json.dumps(expected, indent=2) + '\n')
        archive.add(inputs, arcname='nextspace/build-inputs.json')
        for relative in expected:
            archive.add(source / relative, arcname='nextspace/' + relative)
    result = dict(package=PACKAGE, version=version, architecture=architecture,
        binary=str(binary_package), binary_sha256=digest(binary_package),
        source=str(source_package), source_sha256=digest(source_package),
        build=str(build_root), dependencies=dependencies, payload_hashes=payload_hashes, inputs=expected)
    (output / (package_stem + '.json')).write_text(json.dumps(result, indent=2) + '\n')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument('--build-dir', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--version', required=True)
    parser.add_argument('--maintainer', default='NEXTSPACE local build <root@localhost>')
    parser.add_argument('--dependency-cache', type=Path)
    args = parser.parse_args()
    result = build(args.repo.resolve(), args.build_dir.resolve(), args.output.resolve(), args.version,
                   args.maintainer, (args.dependency_cache or args.build_dir / 'wlroots').resolve())
    print(json.dumps({key: result[key] for key in
        ('package', 'version', 'architecture', 'binary', 'binary_sha256', 'source', 'source_sha256')}, indent=2))
