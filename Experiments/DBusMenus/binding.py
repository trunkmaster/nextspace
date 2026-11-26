"""Application D-Bus model binding to existing native controls, reusable by hosts."""
import ctypes as C
from dataclasses import replace
from functools import lru_cache
import json
from pathlib import Path
import time
from gi.repository import Gio, GLib

from native_menus import MenuItem, MenuState, MENU_ENABLED_SNAPSHOT, MENU_STATE_SNAPSHOTS
from menu_model import MenuModel, flattened, replace_children
from menu_events import application_event as deliver_event

from types import SimpleNamespace
import re

SUBMENU_ACTION = 1 << 63

try:
    _xkb = C.CDLL('libxkbcommon.so.0')
except OSError:
    _xkb = None
if _xkb is not None:
    _xkb.xkb_keysym_from_name.argtypes = [C.c_char_p, C.c_int]
    _xkb.xkb_keysym_from_name.restype = C.c_uint32
    _xkb.xkb_keysym_to_utf32.argtypes = [C.c_uint32]
    _xkb.xkb_keysym_to_utf32.restype = C.c_uint32


@lru_cache(maxsize=256)
def shortcut_character(key):
    if len(key) == 1:
        return key
    if _xkb is None or not key.isascii():
        return ''
    # D-Bus menus can export a printable equivalent by its keysym name.
    symbol = _xkb.xkb_keysym_from_name(key.encode('ascii'), 0)
    character = chr(_xkb.xkb_keysym_to_utf32(symbol))
    return character if character.isprintable() else ''


class MenuBinding:
    def __init__(self,load_native,*,service,path,owner,title,output,lifecycle=True,
                 embedding_pump=None,deferred=False,logger=None):
        a = SimpleNamespace(service=service,path=path,owner=owner,title=title,
            output=Path(output),lifecycle=lifecycle)
        a.output.mkdir(parents=True,exist_ok=True)
        if not Gio.dbus_is_name(service) or not GLib.Variant.is_object_path(path) or owner<=0:
            raise ValueError('Invalid advertised menu address or owner')
        def log(event, **values):
            logger(event,**values) if logger else print(json.dumps(dict(event=event,**values)),flush=True)


        bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)


        def bus_method(method, arguments, result_type):
            return bus.call_sync('org.freedesktop.DBus', '/org/freedesktop/DBus',
                'org.freedesktop.DBus', method, arguments, GLib.VariantType.new(result_type),
                Gio.DBusCallFlags.NONE, 3000, None).unpack()[0]


        # Pin all subsequent calls/signals to a unique owner. Re-resolving a well-known
        # name after replacement could send an action to a different application.
        owner = bus_method('GetNameOwner', GLib.Variant('(s)', (a.service,)), '(s)')
        actual_pid = bus_method('GetConnectionUnixProcessID', GLib.Variant('(s)', (owner,)), '(u)')
        if actual_pid != a.owner:
            raise ValueError(f'Menu service PID {actual_pid} does not match window owner {a.owner}')

        native = load_native()
        physical_modifier = getattr(native, 'nxs_physical_modifier', None)
        physical_names = {'Control': 4, 'Alt': 2, 'Meta': 8, 'Super': 8}
        physical_roles = {4: 4, 2: 8, 8: 1}
        if physical_modifier:
            physical_modifier.argtypes = [C.c_uint]
            physical_modifier.restype = C.c_uint
            configured_roles = {}
            # Match the GNUstep backend's role precedence.
            for modifier in (8, 1, 4):
                family = physical_modifier(modifier)
                if family:
                    configured_roles[family] = modifier
            if configured_roles:
                physical_roles = configured_roles
        Command = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint64, C.c_uint)
        Pump = C.CFUNCTYPE(None, C.c_void_p)
        native.nxs_menu_create.argtypes = [C.c_char_p, Command, Pump, C.c_void_p]
        native.nxs_menu_create.restype = C.c_void_p
        native.nxs_menu_items.argtypes = [C.c_void_p, C.POINTER(MenuItem), C.c_uint32]
        native.nxs_menu_items.restype = C.c_int
        native.nxs_menu_show.argtypes = [C.c_void_p, C.c_int]
        native.nxs_menu_show.restype = C.c_int
        native.nxs_menu_cancel.argtypes = [C.c_void_p]
        native.nxs_menu_cancel.restype = C.c_int
        native.nxs_menu_destroy.argtypes = [C.c_void_p]
        native.nxs_menu_destroy.restype = C.c_int
        native.nxs_menu_state.argtypes = [C.c_void_p, C.c_int]
        native.nxs_menu_state.restype = MenuState
        native.nxs_native_ui_dispatch_events.argtypes = [C.c_double]
        native.nxs_native_ui_dispatch_events.restype = C.c_double
        required=7 if a.lifecycle else 3
        if native.nxs_native_ui_menu_capabilities() & required != required:
            raise RuntimeError('Native menu model/cancellation/lifecycle support is required')

        context = GLib.MainContext.default()
        pumping = False
        model = MenuModel()
        native_root = pending_root = None
        menu = None
        alive, dirty, fetching = True, True, False
        detached = destroyed = False
        generation = 0
        revision = None
        commands = []
        retry_source = 0
        fetch_sequence = refreshed_sequence = 0
        has_native_key_registry = False
        primary_control = False

        def display_title(node):
            label = node.properties.get('label', '')
            # DBusMenu escapes literal underscores and marks access keys.
            return re.sub(r'__|_', lambda match: '_' if match[0] == '__' else '', label)

        def projected(root):
            result, indices = [], {}
            if submenu_action(root):
                result.append((-1, action_item(root)))
            for index,(parent,node) in enumerate(flattened(root)):
                if parent>=0 and parent not in indices:continue
                if node.properties.get('x-nextspace-key-only') and not shortcut(node.properties.get('shortcut'))[0]:continue
                indices[index] = len(result)
                result.append((indices[parent] if parent>=0 else -1,node))
                if submenu_action(node):
                    result.append((indices[index],action_item(node)))
            return result

        def submenu_action(node):
            # Qt can export an action with both an accelerator and a submenu.
            # Preserve that action inside the native menu's disclosure branch.
            return (a.path.startswith('/MenuBar/') and node
                    and node.properties.get('children-display') == 'submenu'
                    and shortcut(node.properties.get('shortcut'))[0])

        def action_item(node):
            properties = {key:value for key,value in node.properties.items() if key != 'children-display'}
            return replace(node, native=node.native | SUBMENU_ACTION, properties=properties, children=())

        def projection(root):
            result = []
            for parent,node in projected(root):
                values = node.properties
                flags = (1 if values.get('type')=='separator' else 0)
                flags |= 0 if values.get('enabled',True) else 2
                flags |= 4 if values.get('toggle-state')==1 else 8 if values.get('toggle-state')==-1 else 0
                flags |= 16 if values.get('children-display')=='submenu' or node.children else 0
                flags |= 32 if values.get('x-nextspace-key-only') else 0
                if not flags&1 and native.nxs_native_ui_menu_capabilities()&MENU_STATE_SNAPSHOTS:
                    flags |= MENU_ENABLED_SNAPSHOT
                key,modifiers = (b'',0) if submenu_action(node) else shortcut(values.get('shortcut'))
                result.append((parent,0 if flags&1 else node.native,display_title(node).encode(),key,modifiers,flags))
            return result


        def array_for(root):
            values = projection(root)
            return (MenuItem*len(values))(*(MenuItem(C.sizeof(MenuItem),*value) for value in values))


        def dump_states(*unused):
            states = []
            for index,(_,node) in enumerate(projected(native_root)):
                state = native.nxs_menu_state(menu,index)
                states.append(dict(index=index,command=node.native,remote=node.remote,title=display_title(node),
                    visible=state.visible,tracking=state.tracking,highlighted=state.highlighted,
                    frame=[state.item_frame.x,state.item_frame.y,state.item_frame.width,state.item_frame.height]))
            temporary = a.output/'native-items.next'
            temporary.write_text(json.dumps(states,indent=2)+'\n')
            temporary.replace(a.output/'native-items.json')


        def shortcut(value):
            """Translate protocol key metadata, never application command names."""
            if not value or len(value)!=1 or not value[0]:
                return b'',0
            sequence = value[0]
            key = shortcut_character(sequence[-1])
            if not key:
                return b'',0
            modifiers = 0
            source_modifiers = sequence[:-1]
            control_is_command = (primary_control and 'Control' in source_modifiers
                                  and all(modifier in ('Control', 'Shift') for modifier in source_modifiers))
            for modifier in source_modifiers:
                if modifier == 'Shift':
                    modifiers |= 2
                elif control_is_command and modifier == 'Control':
                    modifiers |= 1
                elif has_native_key_registry and modifier in ('Control', 'Super', 'Meta'):
                    modifiers |= 1
                elif has_native_key_registry and modifier == 'Alt':
                    modifiers |= 8
                elif modifier in physical_names:
                    role = physical_roles.get(physical_names[modifier])
                    if not role:return b'',0
                    modifiers |= role
                else:
                    return b'',0
            return (key.upper() if modifiers&2 else key.lower()).encode(),modifiers


        def complete_call(connection,result,label):
            try:
                connection.call_finish(result)
                log('application-replied',operation=label)
            except GLib.Error as error:
                log('application-error',operation=label,message=str(error))


        def event(identifier,name,callback=complete_call,data=None):
            bus.call(owner,a.path,'com.canonical.dbusmenu','Event',
                GLib.Variant('(isvu)',(identifier,name,GLib.Variant('i',0),0)),
                GLib.VariantType.new('()'),Gio.DBusCallFlags.NONE,3000,None,callback,data or name)


        def execute_command(identifier,phase,refreshed=False):
            try:
                if phase==1 and a.lifecycle and not refreshed:
                    refresh_layout()
                node = model.nodes.get(identifier)
                enabled = alive and node is not None and node.properties.get('enabled',True) and node.properties.get('visible',True)
                if enabled and phase==1:
                    if a.lifecycle:
                        remote = application_event(identifier,'clicked')
                        if remote is None:return 0
                    else:event(node.remote,'clicked')
                    log('application-command',identifier=remote if a.lifecycle else node.remote,native=identifier)
                return int(bool(enabled))
            except Exception as error:
                log('callback-error',message=str(error));return 0


        def command(unused,identifier,phase):
            nonlocal dirty
            if identifier & SUBMENU_ACTION:
                identifier &= ~SUBMENU_ACTION
                if not submenu_action(model.nodes.get(identifier)):
                    return 0
            if deferred and phase==1:
                node = model.nodes.get(identifier)
                if not alive or node is None or not node.properties.get('enabled',True) or not node.properties.get('visible',True):return 0
                # Validate after admission, without holding the embedding RPC
                # or discarding the key when a pre-dispatch refresh times out.
                # A read already in flight predates this command's admission.
                commands.append((identifier,fetch_sequence+1))
                dirty = True
                log('application-command-queued',native=identifier)
                return 1
            return execute_command(identifier,phase)


        def pump(unused):
            # Native input/tracking stays in GNUstep while descriptor work is serviced.
            nonlocal pumping
            if pumping:
                # The embedded dispatcher may enter a native submenu callback
                # while this binding is already pumping. Its D-Bus reply still
                # needs the GLib context before the outer pump can return.
                while context.pending():context.iteration(False)
                return
            pumping = True
            try:
                while context.pending():context.iteration(False)
                if embedding_pump:embedding_pump()
            finally:pumping = False


        def awaiting(method,parameters):
            response = {}
            def completed(connection,result,unused):
                try:response['value'] = connection.call_finish(result).unpack()
                except GLib.Error as error:response['error'] = error
            bus.call(owner,a.path,'com.canonical.dbusmenu',method,parameters,None,
                Gio.DBusCallFlags.NONE,3000,None,completed,None)
            deadline = time.monotonic()+3.2
            while alive and not response and time.monotonic()<deadline:
                pump(None);time.sleep(.001)
            if 'error' in response:raise response['error']
            if not alive or not response:
                raise RuntimeError('Menu owner unavailable or request expired')
            return response['value']


        def accept_layout(value):
            nonlocal pending_root,revision,has_native_key_registry,primary_control
            incoming,root = value
            if revision is not None and incoming<revision:return
            revision = incoming
            pending_root = model.reconcile(root)
            primary_control = pending_root.properties.get('x-nextspace-primary-control') is True
            has_native_key_registry = any(
                node.properties.get('x-nextspace-key-only') for _, node in flattened(pending_root))
            (a.output/'layout.json').write_text(json.dumps(dict(revision=revision,root=root),indent=2)+'\n')


        def refresh_layout():
            nonlocal generation,fetching,fetch_sequence,refreshed_sequence
            generation += 1;fetching = False
            fetch_sequence += 1
            sequence = fetch_sequence
            accept_layout(awaiting('GetLayout',GLib.Variant('(iias)',(0,-1,[]))))
            refreshed_sequence = sequence


        def application_event(token,name):
            return deliver_event(model,token,name,
                lambda remote,operation:awaiting('Event',GLib.Variant('(isvu)',(remote,operation,GLib.Variant('i',0),0))),
                refresh_layout,lambda operation,native,remote:log('stale-id-rejected',operation=operation,native=native,remote=remote))


        def lifecycle(unused,token,phase):
            nonlocal native_root,pending_root,generation,fetching,dirty
            try:
                if phase==1:
                    if alive:
                        refresh_layout()
                    remote = application_event(token,'closed') if alive else None
                    log('native-submenu-closed',native=token,remote=remote)
                    return 1
                node = model.nodes.get(token)
                if not alive or node is None:return 0
                # Invalidate earlier asynchronous root reads before this preparation.
                generation += 1;fetching = False
                if application_event(token,'opened') is None:return 0
                accept_layout(awaiting('GetLayout',GLib.Variant('(iias)',(0,-1,[]))))
                node = model.nodes.get(token)
                if node is None:
                    log('native-submenu-identity-replaced',native=token)
                    return 0
                branch = array_for(node)
                if not native.nxs_menu_branch_items(menu,token,branch,len(branch)):return 0
                native_root = replace_children(native_root,token,node.children)
                dirty = False
                log('native-submenu-prepared',native=token,remote=node.remote,count=len(branch),revision=revision)
                return 1
            except Exception as error:
                log('native-submenu-error',message=str(error));return 0


        def fetched(connection,result,request):
            nonlocal fetching,alive,dirty,retry_source,refreshed_sequence
            epoch,sequence = request
            try:
                value = connection.call_finish(result).unpack()
                if epoch==generation:
                    fetching = False
                    accept_layout(value)
                    refreshed_sequence = sequence
            except (GLib.Error,ValueError,TypeError) as error:
                if epoch==generation:
                    fetching = False
                    temporary = isinstance(error,GLib.Error) and (
                        error.matches(Gio.io_error_quark(),Gio.IOErrorEnum.TIMED_OUT) or
                        any(error.matches(Gio.dbus_error_quark(),code) for code in
                            (Gio.DBusError.NO_REPLY,Gio.DBusError.TIMEOUT,Gio.DBusError.TIMED_OUT)))
                    if temporary and alive:
                        # A delayed refresh is not an owner loss. Keep the
                        # original native items; actions still refresh and
                        # validate against the pinned owner before execution.
                        dirty = True
                        if not retry_source:retry_source = GLib.timeout_add(250,retry_layout)
                        log('layout-retry',message=str(error))
                        return
                    alive = False
                    native.nxs_menu_cancel(menu)
                    log('layout-error',message=str(error))


        def retry_layout():
            nonlocal retry_source
            retry_source = 0
            if alive:request_layout()
            return GLib.SOURCE_REMOVE


        def changed(*unused):
            nonlocal dirty
            dirty = True
            request_layout()


        def request_layout():
            nonlocal dirty,fetching,fetch_sequence
            if not alive or fetching or retry_source:return
            dirty,fetching = False,True
            fetch_sequence += 1
            bus.call(owner,a.path,'com.canonical.dbusmenu','GetLayout',
                GLib.Variant('(iias)',(0,-1,[])),None,Gio.DBusCallFlags.NONE,
                3000,None,fetched,(generation,fetch_sequence))


        def name_changed(connection,sender,path,interface,member,parameters,unused):
            nonlocal alive
            name,old,new = parameters.unpack()
            if not destroyed and name==owner and old and not new:
                alive = False
                native.nxs_menu_cancel(menu)
                log('owner-lost')


        command_callback,pump_callback = Command(command),Pump(pump)
        menu = native.nxs_menu_create(a.title.encode(),command_callback,pump_callback,None)
        if not menu:raise RuntimeError('Native menu host initialization failed')
        if a.lifecycle:
            Lifecycle = C.CFUNCTYPE(C.c_int,C.c_void_p,C.c_uint64,C.c_uint)
            lifecycle_callback = Lifecycle(lifecycle)
            native.nxs_menu_lifecycle.argtypes = [C.c_void_p,Lifecycle,C.c_void_p]
            native.nxs_menu_lifecycle.restype = C.c_int
            native.nxs_menu_branch_items.argtypes = [C.c_void_p,C.c_uint64,C.POINTER(MenuItem),C.c_uint32]
            native.nxs_menu_branch_items.restype = C.c_int
            assert native.nxs_menu_lifecycle(menu,lifecycle_callback,None)
        subscriptions = [bus.signal_subscribe(owner,'com.canonical.dbusmenu',member,a.path,None,
            Gio.DBusSignalFlags.NONE,changed,None) for member in ('LayoutUpdated','ItemsPropertiesUpdated')]
        subscriptions.append(bus.signal_subscribe('org.freedesktop.DBus','org.freedesktop.DBus',
            'NameOwnerChanged','/org/freedesktop/DBus',owner,Gio.DBusSignalFlags.NONE,name_changed,None))


        def stop(*unused):
            nonlocal alive,generation,fetching,retry_source
            if destroyed:return
            alive = False
            generation += 1;fetching = False
            if retry_source:
                GLib.source_remove(retry_source);retry_source = 0
            commands.clear()
            native.nxs_menu_cancel(menu)


        closed_handler = bus.connect('closed',lambda *unused:stop())

        def tick():
            nonlocal pending_root,native_root
            pump(None)
            if not alive:return
            # Called after the embedding RPC dispatcher returns its pending reply.
            while commands and alive:
                identifier,required = commands[0]
                if refreshed_sequence<required:break
                commands.pop(0)
                # Remove before Event: an uncertain application reply must not
                # replay an action that the original owner may have executed.
                execute_command(identifier,1,refreshed=True)
                if commands:
                    # The action may change command availability or identity.
                    # Revalidate its successor against the owner's new model.
                    following,required = commands[0]
                    commands[0] = (following,max(required,fetch_sequence+1))
            waiting = commands and commands[0][1]>refreshed_sequence
            if (dirty or waiting) and not fetching and not retry_source:
                request_layout()
            if pending_root is not None:
                if projection(pending_root)==projection(native_root):pending_root = None
                else:
                    array = array_for(pending_root)
                    if native.nxs_menu_items(menu,array,len(array)) and native.nxs_menu_show(menu,1):
                        native_root,pending_root = pending_root,None
                        dump_states()
                        log('native-menu',owner=owner,pid=actual_pid,count=len(array),revision=revision)

        def close():
            nonlocal detached,destroyed
            if destroyed:return True
            stop()
            if not detached:
                for subscription in subscriptions:bus.signal_unsubscribe(subscription)
                bus.disconnect(closed_handler)
                detached = True
            if not native.nxs_menu_destroy(menu):return False
            destroyed = True
            self.menu = None
            log('stopped')
            return True

        self.native,self.menu,self.owner,self.pid = native,menu,owner,actual_pid
        self._callbacks = (command_callback,pump_callback,lifecycle_callback if a.lifecycle else None)
        self.tick,self.stop,self.close,self.dump_states,self.pump = tick,stop,close,dump_states,pump
        self.is_alive = lambda:alive
        self.needs_tick = lambda:alive and bool(commands or (dirty and not fetching and not retry_source) or pending_root is not None)
