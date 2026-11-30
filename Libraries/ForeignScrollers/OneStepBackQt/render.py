"""Regenerate the Qt style artwork with GTK3 and the shipped OneStepBack theme.

Run inside a graphical session with PyGObject and Pycairo. No window is shown.
"""
import os
from pathlib import Path

directory = Path(__file__).resolve().parent
os.environ['GTK_THEME'] = 'OneStepBack'
os.environ['XDG_DATA_DIRS'] = str(directory.parent) + ':' + os.environ.get('XDG_DATA_DIRS', '/usr/local/share:/usr/share')

import cairo
import gi
gi.require_version('Gtk', '3.0')
from gi.repository import Gtk, GObject

# Row order matches OneStepBackStyle.cpp. Use GTK's CSS node names, including
# ancestor classes for toolbar buttons and the four notebook header positions.
nodes = [
    'window.background', 'toolbar', 'toolbar button', 'button', 'menu', 'menubar',
    'treeview header button', 'entry', 'notebook',
    *['notebook header.' + side + ' tabs tab' for side in ('top', 'bottom', 'left', 'right')],
]
flags = Gtk.StateFlags
states = [flags.NORMAL, flags.PRELIGHT, flags.ACTIVE | flags.PRELIGHT,
          flags.CHECKED, flags.CHECKED | flags.PRELIGHT, flags.INSENSITIVE,
          flags.INSENSITIVE | flags.CHECKED]
colors = ['base_color', 'lighter_color', 'darker_color', 'black_color', 'white_color',
          'scale_color', 'inset_lighter_color']
cell, scale = 16, 4
atlas = cairo.ImageSurface(cairo.FORMAT_ARGB32, len(states)*cell*scale, (len(nodes)+1)*cell*scale)
cr = cairo.Context(atlas)
cr.scale(scale, scale)

def context(node_path, state):
    path = Gtk.WidgetPath()
    for node in node_path.split():
        name, *classes = node.split('.')
        index = path.append_type(GObject.TYPE_NONE)
        path.iter_set_object_name(index, name)
        for cls in classes:
            path.iter_add_class(index, cls)
    path.iter_set_state(-1, state)
    style = Gtk.StyleContext()
    style.set_path(path)
    style.set_state(state)
    return style

window = context('window.background', flags.NORMAL)
for column, key in enumerate(colors):
    found, color = window.lookup_color(key)
    if not found:
        raise RuntimeError('Missing OneStepBack theme color ' + key)
    cr.set_source_rgb(color.red, color.green, color.blue)
    cr.rectangle(column*cell, len(nodes)*cell, cell, cell)
    cr.fill()
for row, node in enumerate(nodes):
    for column, state in enumerate(states):
        cr.save()
        cr.translate(column*cell, row*cell)
        cr.rectangle(0, 0, cell, cell)
        cr.clip()
        Gtk.render_background(window, cr, 0, 0, cell, cell)
        style = context(node if node.startswith('window') else 'window.background ' + node, state)
        Gtk.render_background(style, cr, 0, 0, cell, cell)
        Gtk.render_frame(style, cr, 0, 0, cell, cell)
        cr.restore()
atlas.write_to_png(str(directory/'controls.png'))
