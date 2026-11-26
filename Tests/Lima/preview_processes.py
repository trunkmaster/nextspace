"""Reap only processes from a private preview after its desktop has stopped."""
import os
from pathlib import Path
import re
import signal
import time


def reap_preview_processes(runtime, grace=3):
    runtime=Path(runtime)
    uid = os.getuid()
    legacy = runtime.name == 'runtime' and runtime.parent.name.startswith('macbook-preview-')
    socket_directory = (
        runtime.parent in {Path('/run/user') / str(uid), Path('/tmp')}
        and re.fullmatch(r'nextspace-preview-[a-z0-9_]+', runtime.name)
    )
    if (not runtime.is_absolute() or not (legacy or socket_directory) or
            runtime.is_symlink() or not runtime.is_dir() or runtime.stat().st_uid != uid):
        raise ValueError('Cleanup requires an owned private preview runtime')
    marker=os.fsencode('XDG_RUNTIME_DIR='+str(runtime))
    def owned():
        result=[]
        for process in Path('/proc').iterdir():
            if not process.name.isdigit() or int(process.name)==os.getpid():continue
            try:
                if process.stat().st_uid==os.getuid() and marker in (process/'environ').read_bytes().split(b'\0'):
                    result.append(int(process.name))
            except (OSError,PermissionError):pass
        return result
    def send(pid,number):
        # Recheck exact session membership immediately before signalling.
        if pid in owned():
            try:os.kill(pid,number)
            except ProcessLookupError:pass
    stopped=owned()
    for pid in stopped:send(pid,signal.SIGTERM)
    deadline=time.monotonic()+grace
    while owned() and time.monotonic()<deadline:time.sleep(.05)
    forced=owned()
    for pid in forced:send(pid,signal.SIGKILL)
    deadline=time.monotonic()+1
    while owned() and time.monotonic()<deadline:time.sleep(.05)
    return dict(terminated=stopped,forced=forced,remaining=owned())
