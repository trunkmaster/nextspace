set pagination off
set debuginfod enabled off
set confirm off
set debuginfod enabled off
python
# Inferior calls can allocate. Let the GUI thread leave application code
# before inspecting widgets, especially if it was interrupted inside malloc.
import gdb
inferior = gdb.selected_inferior()
main = next(t for t in inferior.threads() if t.ptid[1] == inferior.pid)
main.switch()
frame = gdb.newest_frame()
waiting = False
while frame:
    name = (frame.name() or '').lstrip('_')
    if name in ('poll', 'ppoll', 'g_poll', 'GI___poll', 'GI___ppoll'):
        waiting = True
        break
    frame = frame.older()
if not waiting:
    stops = []
    try:
        for name in ('g_poll', 'poll', 'ppoll'):
            try:
                gdb.parse_and_eval('(void*)'+name)
            except gdb.error:
                continue
            stop = gdb.Breakpoint(name, internal=True)
            stop.thread = main.global_num
            stops.append(stop)
        if not stops: raise gdb.GdbError('No event-loop polling symbol for GTK observation')
        gdb.execute('continue', to_string=True)
    finally:
        for stop in stops: stop.delete()
end
python
# Read GTK's local widget and ATK trees when a helper has its own session bus.
# Attach only to the verified application PID in the packaged preview.
import gdb
import json
from collections import Counter, defaultdict

def call(name, arguments='', result='void*'):
    return gdb.parse_and_eval('({}){}({})'.format(result, name, arguments))

def argument(pointer):
    return hex(int(pointer))

def string(pointer):
    return pointer.string(errors='replace') if pointer else ''

def children(container):
    head = call('gtk_container_get_children', argument(container))
    try:
        link = head
        while link:
            row = link.cast(gdb.lookup_type('void').pointer().pointer())
            yield row[0]
            link = row[1]
    finally:
        call('g_list_free', argument(head), 'void')

def instance(pointer, kind):
    return bool(call('g_type_check_instance_is_a', '{},{}'.format(argument(pointer), kind), 'int'))

def typename(pointer):
    return string(call('g_type_name_from_instance', argument(pointer), 'char*'))

def gtk_base_type(widget_type):
    kind = int(call('g_type_from_name', json.dumps(widget_type), 'unsigned long'))
    while kind:
        name = string(call('g_type_name', str(kind), 'char*'))
        if name.startswith('Gtk'):
            return name
        kind = int(call('g_type_parent', str(kind), 'unsigned long'))
    return None

def widget_family(widget_type, base_type):
    kind = int(call('g_type_from_name', json.dumps(widget_type), 'unsigned long'))
    # GtkEntry is the shared hook for ordinary, search and spin entries.
    if call('g_type_is_a', '{},{}'.format(kind, gtypes['gtk_entry']), 'int'):
        return 'GtkEntry'
    return base_type or widget_type

def widget_name(pointer):
    return string(call('gtk_buildable_get_name', argument(pointer), 'char*'))

def role(pointer):
    value = int(call('atk_object_get_role', argument(pointer), 'int'))
    return string(call('atk_role_get_name', str(value), 'char*'))

gtypes = {name: int(call(name + '_get_type', result='unsigned long')) for name in
          ('gtk_container','gtk_notebook','gtk_menu_button','gtk_popover','gtk_accessible','gtk_entry')}
seen = set()
widgets = []
def inspect_widget(widget, parent, edge):
    address = argument(widget)
    if address in seen:
        return
    seen.add(address)
    accessible = call('gtk_widget_get_accessible', address)
    is_visible = bool(call('gtk_widget_get_visible', address, 'int'))
    widget_type = typename(widget)
    item = dict(widget=address, parent=parent, edge=edge, type=widget_type,
                id=widget_name(widget), visible=is_visible,
                mapped=bool(call('gtk_widget_get_mapped', address, 'int')),
                sensitive=bool(call('gtk_widget_is_sensitive', address, 'int')),
                focusable=bool(call('gtk_widget_get_can_focus', address, 'int')),
                qualification='untested')
    if accessible:
        item['accessible'] = argument(accessible)
        item['role'] = role(accessible)
        item['name'] = string(call('atk_object_get_name', argument(accessible), 'char*'))
    widgets.append(item)
    if instance(widget, gtypes['gtk_container']):
        for child in children(widget):
            inspect_widget(child, address, 'child')
            if instance(widget, gtypes['gtk_notebook']):
                tab = call('gtk_notebook_get_tab_label', address + ',' + argument(child))
                if tab:
                    inspect_widget(tab, address, 'tab label')
    if instance(widget, gtypes['gtk_menu_button']):
        for getter, edge in [('gtk_menu_button_get_popover','popover'), ('gtk_menu_button_get_popup','menu')]:
            surface = call(getter, address)
            if surface:
                inspect_widget(surface, address, edge)

manages = int(call('atk_state_type_for_name', '"manages-descendants"', 'int'))
seen_accessible = set()
accessible_nodes = []
# Set $inventory_virtual_page before sourcing to read another 256 children.
virtual_page = int(gdb.convenience_variable('inventory_virtual_page') or 0)
if virtual_page < 0:
    raise ValueError('inventory_virtual_page must be nonnegative')
def inspect_accessible(node, parent):
    address = argument(node)
    if address in seen_accessible:
        return
    seen_accessible.add(address)
    state = call('atk_object_ref_state_set', address)
    try:
        virtual = bool(call('atk_state_set_contains_state', argument(state) + ',' + str(manages), 'int'))
    finally:
        call('g_object_unref', argument(state), 'void')
    count = int(call('atk_object_get_n_accessible_children', address, 'int'))
    item = dict(accessible=address, parent=parent, role=role(node), virtual_children=virtual,
                name=string(call('atk_object_get_name', address, 'char*')), child_count=count, qualification='untested')
    if instance(node, gtypes['gtk_accessible']):
        widget = call('gtk_accessible_get_widget', address)
        if widget:
            item['widget'] = argument(widget)
    accessible_nodes.append(item)
    start, stop = 0, count
    if virtual:
        if count > 256:
            start = min(virtual_page * 256, count)
            stop = min(start + 256, count)
        item['child_range'] = [start, stop]
    for index in range(start, stop):
        child = call('atk_object_ref_accessible_child', address + ',' + str(index))
        if child:
            try:
                inspect_accessible(child, address)
            finally:
                call('g_object_unref', argument(child), 'void')

windows = []
head = call('gtk_window_list_toplevels')
try:
    link = head
    while link:
        row = link.cast(gdb.lookup_type('void').pointer().pointer())
        window = row[0]
        link = row[1]
        if not call('gtk_widget_get_mapped', argument(window), 'int'):
            continue
        windows.append(dict(widget=argument(window), title=string(call('gtk_window_get_title', argument(window), 'char*'))))
        inspect_widget(window, None, 'window')
        focus = call('gtk_window_get_focus', argument(window))
        if focus:
            form = call('gtk_widget_get_ancestor', argument(focus) + ',' + str(gtypes['gtk_popover']))
            if form:
                inspect_widget(form, argument(window), 'focused popover')
        accessible = call('gtk_widget_get_accessible', argument(window))
        if accessible:
            inspect_accessible(accessible, None)
finally:
    call('g_list_free', argument(head), 'void')
base_types = {}
widget_families = {}
families = defaultdict(lambda: {'classes': Counter(), 'mapped': 0, 'mapped_focusable': 0})
for widget in widgets:
    exact_type = widget['type']
    if exact_type not in base_types:
        base_types[exact_type] = gtk_base_type(exact_type)
        widget_families[exact_type] = widget_family(exact_type, base_types[exact_type])
    widget['gtk_base_type'] = base_types[exact_type]
    widget['widget_family'] = widget_families[exact_type]
    if widget['widget_family'] == 'GtkEntry':
        # Attachment is discovery evidence. A particular draw can still fall back.
        pointer = widget['widget']
        widget['entry_adapter_attached'] = bool(call('g_object_get_data',
                                                     pointer + ',"nextspace-native-entry"'))
    summary = families[widget['widget_family']]
    summary['classes'][exact_type] += 1
    summary['mapped'] += widget['mapped']
    summary['mapped_focusable'] += widget['mapped'] and widget['focusable']
print('INVENTORY ' + json.dumps(dict(windows=windows, widgets=widgets, accessible_nodes=accessible_nodes,
                                    widget_types=dict(sorted(families.items())))))
end
detach
