#!/usr/bin/env python3
"""Build the pinned compositor libraries into a private Linux SDK."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


OPTIONS = {
    'wayland': ['-Dtests=false', '-Ddocumentation=false'],
    'wayland-protocols': ['-Dtests=false'],
    'libdrm': ['-Dauto_features=disabled', '-Dtests=false', '-Dudev=true'],
    'libxkbcommon': ['-Denable-tools=false', '-Denable-wayland=false', '-Denable-x11=false',
                     '-Denable-xkbregistry=false', '-Dxkb-config-root=/usr/share/X11/xkb',
                     '-Dxkb-config-extra-path=/etc/xkb', '-Dx-locale-root=/usr/share/X11/locale'],
    'pixman': ['-Dtests=disabled', '-Ddemos=disabled'],
    'wlroots': ['-Dexamples=false', '-Dxwayland=disabled', '-Drenderers=gles2',
                '-Dbackends=drm,libinput', '-Dallocators=gbm', '-Dsession=enabled',
                '-Dlibliftoff=enabled', '-Dcolor-management=disabled'],
}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def source_hashes(root):
    return {str(path.relative_to(root)): digest(path) for path in sorted(root.rglob('*'))
            if path.is_file() and path.name != '.nextspace-source.json'}


def fetch(repo, destination, specification):
    archive = destination / specification['archive']
    if not archive.exists():
        with tempfile.TemporaryDirectory(prefix='download-', dir=destination) as temporary:
            pending = Path(temporary) / archive.name
            bundled = repo / 'sources' / archive.name
            if bundled.is_file():
                shutil.copyfile(bundled, pending)
            else:
                subprocess.run(['curl', '-fLsS', specification['source'], '-o', str(pending)], check=True)
            if digest(pending) != specification['sha256']:
                raise ValueError(f'Archive checksum differs: {pending}')
            pending.replace(archive)
    if digest(archive) != specification['sha256']:
        raise ValueError(f'Archive checksum differs: {archive}')
    return archive


def unpack(archive, source):
    marker = source / '.nextspace-source.json'
    if not source.exists():
        with tempfile.TemporaryDirectory(prefix='unpack-', dir=source.parent) as temporary:
            unpacked = Path(temporary) / 'source'
            unpacked.mkdir()
            subprocess.run(['tar', 'xf', str(archive), '--strip-components=1', '-C', str(unpacked)], check=True)
            (unpacked / marker.name).write_text(json.dumps(source_hashes(unpacked), sort_keys=True) + '\n')
            unpacked.rename(source)
    if not marker.is_file() or json.loads(marker.read_text()) != source_hashes(source):
        raise ValueError(f'Modified source cache: {source}')


def build(repo, destination):
    destination.mkdir(parents=True, exist_ok=True)
    manifest = json.loads((repo / 'Protocols/manifest.json').read_text())
    specs = {**manifest['wlroots_prerequisites'], 'pixman': manifest['pixman'], 'wlroots': manifest['wlroots']}
    build_key = [specs, digest(Path(__file__))]
    work = destination / hashlib.sha256(json.dumps(build_key, sort_keys=True).encode()).hexdigest()[:16]
    work.mkdir(exist_ok=True)
    sdk = work / 'sdk'
    library_dir = sdk / 'lib'
    pkgconfig = str(library_dir / 'pkgconfig')
    env = dict(os.environ, PKG_CONFIG_PATH=os.pathsep.join((pkgconfig, str(sdk / 'share/pkgconfig'))))
    sources, archives = {}, {}
    for name, options in OPTIONS.items():
        archive = fetch(repo, destination, specs[name])
        source = work / name
        unpack(archive, source)
        sources[name] = str(source)
        archives[archive.name] = str(archive)
        output = work / (name + '-build')
        configure = ['meson', 'setup'] + (['--reconfigure'] if (output / 'build.ninja').exists() else [])
        subprocess.run(configure + [str(output), str(source), '--wrap-mode=nodownload',
            '--prefix=' + str(sdk), '--libdir=lib', '--buildtype=debugoptimized', *options], env=env, check=True)
        subprocess.run(['meson', 'compile', '-C', str(output), '-j', os.environ.get('JOBS', '4')], env=env, check=True)
        subprocess.run(['meson', 'install', '-C', str(output)], env=env, check=True)

    abi = '.'.join(specs['wlroots']['version'].split('.')[:2])
    runtime_names = (f'libwlroots-{abi}.so', 'libpixman-1.so.0', 'libwayland-client.so.0',
                     'libwayland-server.so.0', 'libdrm.so.2', 'libxkbcommon.so.0')
    runtime = {name: str((library_dir / name).resolve(strict=True)) for name in runtime_names}
    shutil.copyfile(Path(sources['wlroots']) / '.nextspace-source.json', destination / 'wlroots-source-hashes.json')
    result = dict(pkgconfig=env['PKG_CONFIG_PATH'], library_dir=str(library_dir),
                  sources=sources, archives=archives, runtime=runtime)
    (destination / 'wlroots-build.json').write_text(json.dumps(result, indent=2) + '\n')
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('repo', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    build(args.repo.resolve(), args.destination.resolve())
