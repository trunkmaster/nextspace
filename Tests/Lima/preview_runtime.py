"""Verify and publish preview runtime caches without modifying an existing cache."""
import errno
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import stat
import subprocess
import tempfile
import uuid

_CACHE = re.compile(r'(browser-density-update-[0-9a-f]{16})(?:-recovery-[0-9a-f]{12})?\Z')


def user_runtime_directory():
    uid = os.getuid()
    parent = Path('/run/user') / str(uid)
    if not parent.is_symlink() and parent.is_dir() and parent.stat().st_uid == uid:
        return parent
    return None


def create_socket_directory():
    """Give the private session a socket directory usable inside app sandboxes."""
    parent = user_runtime_directory() or Path('/tmp')
    return Path(tempfile.mkdtemp(prefix='nextspace-preview-', dir=parent))


def use_preview_audio_services(env):
    """Keep audio on the VM user's sound server when the display session is private."""
    parent = user_runtime_directory()
    if parent is None:
        return
    servers = (
        ('pipewire-0', 'PIPEWIRE_RUNTIME_DIR', str(parent)),
        ('pulse/native', 'PULSE_SERVER', f'unix:{parent}/pulse/native'),
    )
    for relative, key, value in servers:
        try:
            target = (parent / relative).stat()
        except FileNotFoundError:
            continue
        if stat.S_ISSOCK(target.st_mode) and target.st_uid == os.getuid():
            env.setdefault(key, value)


def use_packaged_network_preferences(stage, runtime):
    """Expose the verified bundle in the preview user's private library domain."""
    bundle = Path(stage) / 'Network.preferences'
    if bundle.is_dir():
        library = Path(runtime) / 'empty-library'
        library.mkdir(exist_ok=True)
        link = library / bundle.name
        if not (link.is_symlink() and link.resolve() == bundle.resolve()):
            link.symlink_to(bundle.resolve())


def _link_application_tree(destination, *roots):
    destination.mkdir()
    entries = {}
    for root in roots:
        if root.is_dir():
            for entry in root.iterdir():
                entries.setdefault(entry.name, []).append(entry)
    for name, sources in entries.items():
        source = sources[-1]
        target = destination / name
        if source.is_dir() and not source.is_symlink():
            _link_application_tree(target, *(path for path in sources if not path.is_symlink()))
        else:
            target.symlink_to(source)


def use_packaged_applications(stage, runtime, env):
    """Use verified app bundles inside the preview while retaining installed apps."""
    packaged = Path(stage) / 'Applications'
    if not packaged.is_dir():
        return
    installed = Path(subprocess.check_output(
        ['gnustep-config', '--variable=GNUSTEP_LOCAL_APPS'], env=env, text=True).strip())
    if not installed.is_absolute() or not installed.is_dir():
        raise ValueError('GNUstep local applications directory could not be resolved')
    applications = Path(runtime) / 'local-apps'
    applications.mkdir()
    bundles = {bundle.name: bundle for bundle in packaged.glob('*.app') if bundle.is_dir()}
    for entry in installed.iterdir():
        if entry.name not in bundles:
            destination = applications / entry.name
            if entry.suffix == '.app' and not entry.is_symlink() and entry.is_dir():
                # GNUstep's recursive bundle search skips symlinked directories.
                _link_application_tree(destination, entry)
            else:
                destination.symlink_to(entry)
    replacements = {}
    for name, bundle in bundles.items():
        # A preview may ship only the executable. Keep the rest of the installed bundle.
        _link_application_tree(applications / name, installed / name, bundle)
        replacements[str(installed / name / bundle.stem)] = str(applications / name / bundle.stem)
    with Path(env['GNUSTEP_CONFIG_FILE']).open('a') as config:
        config.write(f'\nGNUSTEP_LOCAL_APPS={applications}\n')

    # Dock entries store absolute commands and do not search GNUstep's app path.
    # Redirect the standard commands in the preview's private defaults.
    dock_state = Path(runtime) / 'defaults/.NextSpace/WMState.plist'
    source = dock_state if dock_state.is_file() else Path(stage) / 'Workspace.app/Resources/WMState.plist'
    with source.open('rb') as stream:
        state = plistlib.load(stream)
    for entry in state.get('Dock', {}).get('Applications', []):
        command = entry.get('Command')
        if command in replacements:
            entry['Command'] = replacements[command]
    dock_state.parent.mkdir(parents=True, exist_ok=True)
    with dock_state.open('wb') as stream:
        plistlib.dump(state, stream)


def use_packaged_library_resources(stage, runtime, env):
    """Expose the packaged GNUstep resources in this preview session."""
    replacements = {}
    native = Path(stage) / 'native-ui'
    bundle = native / 'StandardPicker.bundle'
    bindings = native / 'DefaultKeyBindings.dict'
    if bundle.is_dir():
        replacements['ColorPickers'] = bundle
    if bindings.is_file():
        replacements['KeyBindings'] = bindings
    if not replacements:
        return
    library = Path(subprocess.check_output(
        ['gnustep-config', '--variable=GNUSTEP_LOCAL_LIBRARY'], env=env, text=True).strip())
    if not library.is_absolute() or not library.is_dir():
        raise ValueError('GNUstep local library could not be resolved')
    overlay = Path(runtime) / 'local-library'
    overlay.mkdir()
    for entry in library.iterdir():
        if entry.name not in replacements:
            (overlay / entry.name).symlink_to(entry)
    for directory, resource in replacements.items():
        destination = overlay / directory
        destination.mkdir()
        installed = library / directory
        if installed.is_dir():
            for entry in installed.iterdir():
                if entry.name != resource.name:
                    (destination / entry.name).symlink_to(entry)
        (destination / resource.name).symlink_to(resource)
    with Path(env['GNUSTEP_CONFIG_FILE']).open('a') as config:
        config.write(f'\nGNUSTEP_LOCAL_LIBRARY={overlay}\n')


# Older preview launchers import this name.
use_packaged_color_picker = use_packaged_library_resources


def cache_key(manifest):
    return 'browser-density-update-' + hashlib.sha256(manifest).hexdigest()[:16]


def cache_family(name):
    match = _CACHE.fullmatch(name)
    return match.group(1) if match else None


def manifest_records(manifest):
    records = json.loads(manifest)
    if not isinstance(records, list):
        raise ValueError('Invalid preview runtime manifest')
    seen = set()
    for row in records:
        if not isinstance(row, dict) or not isinstance(row.get('path'), str):
            raise ValueError('Invalid preview runtime manifest entry')
        relative = Path(row['path'])
        if (relative.is_absolute() or '..' in relative.parts or not relative.parts or
                relative.as_posix() != row['path'] or row['path'] in seen):
            raise ValueError('Invalid preview runtime manifest path')
        seen.add(row['path'])
        if 'link' in row:
            if not isinstance(row['link'], str) or 'sha256' in row:
                raise ValueError('Invalid preview runtime link')
            target = Path(row['link'])
            if target.is_absolute() or '..' in target.parts:
                raise ValueError('Preview runtime links must remain inside the cache')
        elif not isinstance(row.get('sha256'), str) or not re.fullmatch('[0-9a-f]{64}', row['sha256']):
            raise ValueError('Invalid preview runtime digest')
    return records


def manifest_paths(records):
    paths = {'manifest.json'}
    for row in records:
        path = Path(row['path'])
        paths.add(path.as_posix())
        paths.update(parent.as_posix() for parent in path.parents if parent != Path('.'))
    return paths


def verify_runtime(root, manifest, records, *, expected_paths=None):
    root = Path(root)
    try:
        marker = root / 'manifest.json'
        if marker.is_symlink() or marker.read_bytes() != manifest:
            raise RuntimeError('Preview runtime manifest differs: ' + str(marker))
        for row in records:
            relative = Path(row['path']); path = root / relative
            if any((root / parent).is_symlink() for parent in relative.parents):
                raise RuntimeError('Preview runtime directory is a link: ' + str(path))
            if 'link' in row:
                if not path.is_symlink() or os.readlink(path) != row['link']:
                    raise RuntimeError('Preview runtime link differs: ' + str(path))
            elif path.is_symlink() or hashlib.sha256(path.read_bytes()).hexdigest() != row['sha256']:
                raise RuntimeError('Preview runtime file differs: ' + str(path))
        if expected_paths is not None:
            for path in root.rglob('*'):
                if path.relative_to(root).as_posix() not in expected_paths:
                    raise RuntimeError('Preview runtime contains an unlisted entry: ' + str(path))
    except OSError as error:
        raise RuntimeError('Preview runtime is incomplete: ' + str(error.filename)) from error


def _owned_directory(path):
    if path.is_symlink() or not path.is_dir() or path.stat().st_uid != os.getuid():
        raise RuntimeError('Preview runtime directory has a different owner or type: ' + str(path))


def _sync_directory(path):
    descriptor = os.open(path, os.O_RDONLY | getattr(os, 'O_DIRECTORY', 0))
    try:
        try:
            os.fsync(descriptor)
        except OSError as error:
            if error.errno not in (errno.EINVAL, errno.ENOTSUP):
                raise
    finally:
        os.close(descriptor)


def _sync_copy(root, records):
    # Force delayed allocation/write errors before publishing the directory.
    for name in ['manifest.json', *[row['path'] for row in records if 'link' not in row]]:
        with (root / name).open('rb') as source:
            os.fsync(source.fileno())
    for directory, children, files in os.walk(root, topdown=False, followlinks=False):
        _sync_directory(directory)


def install_update(payload, parent=None, report=None):
    payload = Path(payload)
    manifest = (payload / 'manifest.json').read_bytes()
    records = manifest_records(manifest)
    expected = manifest_paths(records)
    parent = Path('/var/tmp/nextspace-native-ui') if parent is None else Path(parent)
    _owned_directory(parent)
    canonical = parent / cache_key(manifest)
    invalid = []

    def finish(stage, *, copied):
        if report:
            report(dict(stage=str(stage), manifest_sha256=hashlib.sha256(manifest).hexdigest(),
                        records=len(records), copied=copied, recovered=stage != canonical,
                        preserved_invalid_caches=invalid))
        return stage

    candidates = [canonical, *sorted(parent.glob(canonical.name + '-recovery-*'))]
    for stage in candidates:
        if not stage.exists() and not stage.is_symlink():
            continue
        if cache_family(stage.name) != canonical.name:
            continue
        _owned_directory(stage)
        try:
            verify_runtime(stage, manifest, records, expected_paths=expected)
        except RuntimeError as error:
            invalid.append(dict(path=str(stage), reason=str(error)))
        else:
            return finish(stage, copied=False)

    # Validate source bytes before touching any installation. Damaged caches
    # stay intact, including caches still mapped by another process.
    verify_runtime(payload, manifest, records)
    def unlisted(directory, names):
        relative = Path(directory).relative_to(payload)
        return [name for name in names if (relative / name).as_posix() not in expected]

    with tempfile.TemporaryDirectory(prefix='preview-install-', dir=parent) as scratch:
        temporary = Path(scratch) / 'runtime'
        shutil.copytree(payload, temporary, symlinks=True, ignore=unlisted)
        _sync_copy(temporary, records)
        verify_runtime(temporary, manifest, records, expected_paths=expected)
        stage = canonical
        if stage.exists() or stage.is_symlink():
            stage = parent / (canonical.name + '-recovery-' + uuid.uuid4().hex[:12])
        try:
            temporary.rename(stage)
        except OSError as error:
            if error.errno not in (errno.EEXIST, errno.ENOTEMPTY):
                raise
            _owned_directory(stage)
            verify_runtime(stage, manifest, records, expected_paths=expected)
            return finish(stage, copied=False)
        _sync_directory(parent)
    verify_runtime(stage, manifest, records, expected_paths=expected)
    return finish(stage, copied=True)
