#!/usr/bin/env python3
"""Verify that a GIO worker can wake the native menu host's external poll."""
import select
import sys
import threading
from pathlib import Path

from gi.repository import GLib

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "Experiments/DBusMenus"))
from glib_loop import GLibLoop

loop = GLibLoop()
try:
    for _ in range(3):
        loop.pump()
        readers, _, _ = loop.poll()
        delivered = []
        worker = threading.Thread(target=GLib.idle_add, args=(lambda: delivered.append(True),))
        worker.start()
        worker.join()
        assert select.select(list(readers), [], [], 0.5)[0], "Worker reply did not wake the host"
        loop.pump()
        assert delivered == [True]
finally:
    loop.close()
assert not loop.context.is_owner()
