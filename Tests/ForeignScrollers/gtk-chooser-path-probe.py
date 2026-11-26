"""Expose the standard chooser's directory and button geometry to the desktop seat test."""
import json
import os
from pathlib import Path
import sys

import gi

major, action, directory = sys.argv[1:]
directory = Path(directory)
gtk4 = major == '4'
gi.require_version('Gtk', major + '.0')
from gi.repository import Gio, GLib, Gtk

if gtk4:
    Gtk.init()
window = Gtk.Window()
window.set_title(f'GTK{major} {action} path test')
chooser = Gtk.FileChooserWidget(action=getattr(Gtk.FileChooserAction, action))
if gtk4:
    window.set_child(chooser)
else:
    window.add(chooser)
leaf = directory / 'Parent folder' / 'Résumé'
leaf.mkdir(parents=True, exist_ok=True)
chooser.set_current_folder(Gio.File.new_for_path(str(leaf)) if gtk4 else str(leaf))
if gtk4:
    window.present()
else:
    window.show_all()

def children(widget):
    if gtk4:
        child = widget.get_first_child()
        while child:
            yield child
            child = child.get_next_sibling()
    elif isinstance(widget, Gtk.Container):
        yield from widget.get_children()

def walk(widget):
    yield widget
    for child in children(widget):
        yield from walk(child)

loop = GLib.MainLoop()
def sample():
    if (directory / 'finish').exists():
        loop.quit()
        return False
    path = next((w for w in walk(chooser) if w.__gtype__.name == 'GtkPathBar'), None)
    buttons = {}
    if path:
        for w in walk(path):
            if not isinstance(w, Gtk.ToggleButton) or not w.get_mapped():
                continue
            label = next((child.get_text() for child in walk(w) if isinstance(child, Gtk.Label)), '/')
            if gtk4:
                ok, r = w.compute_bounds(window)
                if not ok:
                    continue
                bounds = [r.get_x(), r.get_y(), r.get_width(), r.get_height()]
                clip = w.get_ancestor(Gtk.ScrolledWindow)
                if clip:
                    ok, viewport = clip.compute_bounds(window)
                    if ok:
                        left = max(r.get_x(), viewport.get_x())
                        right = min(r.get_x()+r.get_width(), viewport.get_x()+viewport.get_width())
                        bounds = [left, r.get_y(), max(0, right-left), r.get_height()]
            else:
                origin = w.translate_coordinates(window, 0, 0)
                if origin is None:
                    continue
                bounds = [*origin, w.get_allocated_width(), w.get_allocated_height()]
            buttons[label] = dict(rect=bounds, active=w.get_active(), focus=w.has_focus())
    folder = chooser.get_current_folder()
    if gtk4 and folder:
        folder = folder.get_path()
    found, color = chooser.get_style_context().lookup_color('base_color')
    state = dict(folder=folder, buttons=buttons, theme=os.environ.get('GTK_THEME'),
                 base_rgb=[round(c * 255) for c in (color.red, color.green, color.blue)] if found else None)
    temporary = directory / 'state.tmp'
    temporary.write_text(json.dumps(state))
    temporary.replace(directory / 'state.json')
    return True
GLib.timeout_add(100, sample)
GLib.timeout_add_seconds(180, loop.quit)
loop.run()
