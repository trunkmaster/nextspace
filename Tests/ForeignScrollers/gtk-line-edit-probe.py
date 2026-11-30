"""Expose field geometry and editing state for the packaged GTK3 and GTK4 seat tests."""
import argparse
import json
from pathlib import Path

import gi


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('major', type=int, choices=(3, 4))
    parser.add_argument('directory', type=Path)
    parser.add_argument('--reference-background', help='Hex RGB of the independent native window')
    args = parser.parse_args()
    gtk4 = args.major == 4
    gi.require_version('Gtk', f'{args.major}.0')
    from gi.repository import GLib, Gtk

    class DerivedEntry(Gtk.Entry):
        pass

    if gtk4:
        Gtk.init()
    window = Gtk.Window()
    window.set_title(f'NXS Shared Field GTK{args.major}')
    box = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=4)
    if args.reference_background:
        from gi.repository import Gdk
        color = Gdk.RGBA()
        if not color.parse(args.reference_background):
            parser.error('Invalid reference background')
        css = Gtk.CssProvider()
        rule = f'window.background {{ background: {color.to_string()}; }}'
        if gtk4:
            css.load_from_string(rule)
            Gtk.StyleContext.add_provider_for_display(window.get_display(), css, Gtk.STYLE_PROVIDER_PRIORITY_USER)
        else:
            css.load_from_data(rule.encode())
            Gtk.StyleContext.add_provider_for_screen(window.get_screen(), css, Gtk.STYLE_PROVIDER_PRIORITY_USER)
        # Keep the field clear of the window manager's frame in pixel comparisons.
        box.set_margin_start(11)
        box.set_margin_end(11)
        box.set_margin_top(11)
        box.set_margin_bottom(11)
    if gtk4:
        window.set_child(box)
    else:
        window.add(box)

    def append(container, child):
        if gtk4:
            container.append(child)
        else:
            container.pack_start(child, False, False, 0)
            child.show()

    fields = {}
    for role in ('derived', 'icon', 'password', 'disabled', 'rtl', 'natural', 'search', 'secure'):
        if role == 'derived':
            field = DerivedEntry()
        elif role == 'search':
            field = Gtk.SearchEntry()
            if not gtk4:
                history = Gtk.ListStore(str)
                history.append(['foxdelta'])
                completion = Gtk.EntryCompletion()
                completion.set_model(history)
                completion.set_text_column(0)
                completion.set_minimum_key_length(3)
                completion.set_inline_completion(True)
                field.set_completion(completion)
        elif role == 'secure' and gtk4:
            field = Gtk.PasswordEntry()
        else:
            field = Gtk.Entry()

        if role == 'password' or (role == 'secure' and not gtk4):
            field.set_visibility(False)
        elif role == 'disabled':
            field.set_sensitive(False)
        elif role == 'rtl':
            field.set_direction(Gtk.TextDirection.RTL)
            field.set_alignment(1)
        elif role == 'icon':
            position = Gtk.EntryIconPosition.PRIMARY
            field.set_icon_from_icon_name(position, 'edit-find-symbolic')
            field.set_icon_activatable(position, True)
            field.connect('icon-press', lambda entry, *unused: entry.set_text('clicked'))

        fields[role] = field
        field.set_text('sample')
        field.set_size_request(220, -1 if role == 'natural' else 36)
        if role == 'natural':
            row = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=4)
            sibling = Gtk.Button(label='Tall')
            sibling.set_size_request(-1, 42)
            append(row, field)
            append(row, sibling)
            append(box, row)
        else:
            append(box, field)

    def add_after_show():
        if not window.get_mapped():
            return GLib.SOURCE_CONTINUE
        field = DerivedEntry()
        field.set_text('sample')
        field.set_size_request(220, 36)
        append(box, field)
        fields['late'] = field
        return GLib.SOURCE_REMOVE

    loop = GLib.MainLoop()
    def sample():
        if (args.directory / 'finish').exists():
            loop.quit()
            return GLib.SOURCE_REMOVE
        rows = {}
        focused = window.get_focus()
        for role, field in fields.items():
            if gtk4:
                ok, rect = field.compute_bounds(window)
                if not ok:
                    return GLib.SOURCE_CONTINUE
                bounds = [round(v) for v in (rect.get_x(), rect.get_y(), rect.get_width(), rect.get_height())]
                framed = field.has_css_class('nextspace-entry-frame')
            else:
                origin = field.translate_coordinates(window, 0, 0)
                if origin is None:
                    return GLib.SOURCE_CONTINUE
                bounds = [*origin, field.get_allocated_width(), field.get_allocated_height()]
                framed = field.get_style_context().has_class('nextspace-entry-frame')
            value = field.get_text()
            rows[role] = dict(rect=bounds, frame=framed, value=len(value) if role in ('password', 'secure') else value,
                              focus=field.has_focus() or bool(focused and focused.is_ancestor(field)),
                              selection=field.get_selection_bounds(), type=field.__gtype__.name)
        temporary = args.directory / 'state.tmp'
        temporary.write_text(json.dumps(rows))
        temporary.replace(args.directory / 'state.json')
        return GLib.SOURCE_CONTINUE

    args.directory.mkdir(exist_ok=True)
    if gtk4:
        window.present()
    else:
        window.show_all()
    GLib.idle_add(add_after_show)
    GLib.timeout_add(60, sample)
    GLib.timeout_add_seconds(150, loop.quit)
    loop.run()


if __name__ == '__main__':
    main()
