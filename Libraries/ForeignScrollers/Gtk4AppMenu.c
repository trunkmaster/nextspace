/* Export GTK4's application menu model to the shared GNUstep menu host.
 * GPL-2.0-or-later. */
#include "GtkAppMenu.h"
#include <libdbusmenu-glib/server.h>

typedef enum { ACTION_GROUP, CUSTOM_BUTTON, MENU_ROW } CommandKind;

typedef struct {
  GWeakRef owner;
  GWeakRef window;
  char *name;
  char *hidden_when;
  GVariant *target;
  CommandKind kind;
} Command;

typedef struct {
  GtkWindow *window;
  GWeakRef source;
  struct org_kde_kwin_appmenu *surface;
  DbusmenuServer *server;
  GPtrArray *models;
  char *path;
  guint refresh;
  guint item_count;
  gboolean hidden;
} WindowMenu;

static GList *menus;
static guint next_menu;

static void command_free(gpointer data)
{
  Command *command = data;
  g_weak_ref_clear(&command->owner);
  g_weak_ref_clear(&command->window);
  g_free(command->name);
  g_free(command->hidden_when);
  g_clear_pointer(&command->target, g_variant_unref);
  g_free(command);
}

static gboolean command_available(Command *command, GObject *owner,
                                  gboolean *exists, GVariant **state)
{
  *exists = owner != NULL;
  if (!owner)
    return FALSE;
  if (command->kind != ACTION_GROUP) {
    GtkWidget *button = GTK_WIDGET(owner);
    *exists = gtk_widget_get_visible(button);
    if (command->kind == MENU_ROW)
      *exists = *exists && gtk_widget_get_parent(button) != NULL;
    if (command->kind == CUSTOM_BUTTON) {
      /* The exported menu itself is deliberately hidden. Visibility inside
       * its custom content still controls which actions can be offered. */
      for (GtkWidget *parent = gtk_widget_get_parent(button);
           *exists && parent && !GTK_IS_POPOVER(parent); parent = gtk_widget_get_parent(parent))
        *exists = gtk_widget_get_visible(parent);
    }
    if (state && GTK_IS_TOGGLE_BUTTON(button))
      *state = g_variant_ref_sink(g_variant_new_boolean(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(button))));
    return *exists && gtk_widget_is_sensitive(button);
  }
  gboolean enabled = FALSE;
  const GVariantType *parameter = NULL;
  *exists = g_action_group_query_action(G_ACTION_GROUP(owner), command->name,
      &enabled, &parameter, NULL, NULL, state);
  return *exists && enabled && (parameter
    ? command->target && g_variant_is_of_type(command->target, parameter)
    : !command->target);
}

static void update_item(DbusmenuMenuitem *item)
{
  Command *command = g_object_get_data(G_OBJECT(item), "nextspace-gtk4-command");
  g_autoptr(GObject) owner = g_weak_ref_get(&command->owner);
  g_autoptr(GVariant) state = NULL;
  gboolean exists;
  gboolean enabled = command_available(command, owner, &exists, &state);
  gboolean visible = g_strcmp0(command->hidden_when, "action-disabled") == 0 ? enabled :
      (command->kind != ACTION_GROUP || g_strcmp0(command->hidden_when, "action-missing") == 0)
        ? exists : TRUE;
  dbusmenu_menuitem_property_set_bool(item, DBUSMENU_MENUITEM_PROP_ENABLED, enabled);
  dbusmenu_menuitem_property_set_bool(item, DBUSMENU_MENUITEM_PROP_VISIBLE, visible);
  const char *toggle = NULL;
  gboolean checked = FALSE;
  if (command->kind == MENU_ROW && owner) {
    GParamSpec *spec = g_object_class_find_property(G_OBJECT_GET_CLASS(owner), "role");
    if (G_IS_PARAM_SPEC_ENUM(spec)) {
      int value;
      g_object_get(owner, "role", &value, "active", &checked, NULL);
      GEnumValue *role = g_enum_get_value(G_PARAM_SPEC_ENUM(spec)->enum_class, value);
      if (role && g_str_equal(role->value_nick, "radio"))
        toggle = DBUSMENU_MENUITEM_TOGGLE_RADIO;
      else if (role && g_str_equal(role->value_nick, "check"))
        toggle = DBUSMENU_MENUITEM_TOGGLE_CHECK;
    }
  } else if (command->kind == CUSTOM_BUTTON && GTK_IS_CHECK_BUTTON(owner)) {
    GtkCheckButton *button = GTK_CHECK_BUTTON(owner);
    toggle = gtk_widget_has_css_class(GTK_WIDGET(button), "grouped")
        ? DBUSMENU_MENUITEM_TOGGLE_RADIO : DBUSMENU_MENUITEM_TOGGLE_CHECK;
    checked = gtk_check_button_get_active(button);
  } else if (state && command->kind == ACTION_GROUP && command->target) {
    toggle = DBUSMENU_MENUITEM_TOGGLE_RADIO;
    checked = g_variant_equal(state, command->target);
  } else if (state && g_variant_is_of_type(state, G_VARIANT_TYPE_BOOLEAN)) {
    toggle = DBUSMENU_MENUITEM_TOGGLE_CHECK;
    checked = g_variant_get_boolean(state);
  }
  if (toggle) {
    dbusmenu_menuitem_property_set(item, DBUSMENU_MENUITEM_PROP_TOGGLE_TYPE, toggle);
    dbusmenu_menuitem_property_set_int(item, DBUSMENU_MENUITEM_PROP_TOGGLE_STATE, checked);
  } else {
    dbusmenu_menuitem_property_remove(item, DBUSMENU_MENUITEM_PROP_TOGGLE_TYPE);
    dbusmenu_menuitem_property_remove(item, DBUSMENU_MENUITEM_PROP_TOGGLE_STATE);
  }
}

static void group_changed(GActionGroup *group, const char *name, DbusmenuMenuitem *item)
{
  update_item(item);
}

static void group_enabled(GActionGroup *group, const char *name, gboolean enabled, DbusmenuMenuitem *item)
{
  update_item(item);
}

static void group_state(GActionGroup *group, const char *name, GVariant *state, DbusmenuMenuitem *item)
{
  update_item(item);
}

static const char *custom_button_label(GtkWidget *widget)
{
  const char *tooltip = gtk_widget_get_tooltip_text(widget);
  if (tooltip && *tooltip)
    return tooltip;
  if (GTK_IS_CHECK_BUTTON(widget))
    return gtk_check_button_get_label(GTK_CHECK_BUTTON(widget));
  return gtk_button_get_label(GTK_BUTTON(widget));
}

static GtkLabel *custom_button_caption(GtkWidget *widget)
{
  if (!GTK_IS_BUTTON(widget) || gtk_button_get_label(GTK_BUTTON(widget)))
    return NULL;
  GtkWidget *child = gtk_button_get_child(GTK_BUTTON(widget));
  return GTK_IS_LABEL(child) ? GTK_LABEL(child) : NULL;
}

static void button_changed(GtkWidget *widget, GParamSpec *property, DbusmenuMenuitem *item)
{
  Command *command = g_object_get_data(G_OBJECT(item), "nextspace-gtk4-command");
  g_autoptr(GtkWidget) button = g_weak_ref_get(&command->owner);
  if (!button)
    return;
  update_item(item);
  const char *label = custom_button_label(button);
  GtkLabel *caption = custom_button_caption(button);
  g_autofree char *detail = NULL;
  if (label && caption && *gtk_label_get_text(caption)) {
    detail = g_strdup_printf("%s (%s)", label, gtk_label_get_text(caption));
    label = detail;
  }
  if (label && *label) {
    g_auto(GStrv) parts = g_strsplit(label, "_", -1);
    g_autofree char *escaped = g_strjoinv("__", parts);
    dbusmenu_menuitem_property_set(item, DBUSMENU_MENUITEM_PROP_LABEL, escaped);
  }
}

static void row_changed(GtkWidget *widget, GParamSpec *property, DbusmenuMenuitem *item)
{
  update_item(item);
}

static void activate_item(DbusmenuMenuitem *item, guint timestamp, gpointer unused)
{
  Command *command = g_object_get_data(G_OBJECT(item), "nextspace-gtk4-command");
  g_autoptr(GObject) owner = g_weak_ref_get(&command->owner);
  g_autoptr(GtkWidget) window = g_weak_ref_get(&command->window);
  gboolean exists;
  if (!window || !gtk_widget_get_mapped(window) || !command_available(command, owner, &exists, NULL))
    return;
  if (command->kind != ACTION_GROUP) {
    if (gtk_widget_get_root(GTK_WIDGET(owner)) != GTK_ROOT(window))
      return;
    /* Keep the popup's own scoped action and activation callbacks. */
    if (GTK_IS_CHECK_BUTTON(owner))
      gtk_widget_activate(GTK_WIDGET(owner));
    else
      g_signal_emit_by_name(owner, "clicked");
  } else {
    g_action_group_activate_action(G_ACTION_GROUP(owner), command->name, command->target);
  }
}

static DbusmenuMenuitem *append_item(WindowMenu *menu, DbusmenuMenuitem *parent, const char *label)
{
  if (menu->item_count == 4096)
    return NULL;
  menu->item_count++;
  DbusmenuMenuitem *item = dbusmenu_menuitem_new();
  dbusmenu_menuitem_property_set(item, DBUSMENU_MENUITEM_PROP_LABEL, label);
  dbusmenu_menuitem_child_append(parent, item);
  g_object_unref(item);
  return item;
}

static void set_shortcut(WindowMenu *menu, DbusmenuMenuitem *item,
                         const char *name, GVariant *target)
{
  GtkApplication *app = gtk_window_get_application(menu->window);
  if (!app || !name)
    return;
  g_autofree char *detailed = g_action_print_detailed_name(name, target);
  g_auto(GStrv) accelerators = gtk_application_get_accels_for_action(app, detailed);
  if (!accelerators || !accelerators[0])
    return;
  guint key;
  GdkModifierType modifiers;
  if (!gtk_accelerator_parse(accelerators[0], &key, &modifiers) || !key)
    return;
  const char *key_name = gdk_keyval_name(gdk_keyval_to_lower(key));
  if (!key_name)
    return;
  GVariantBuilder sequence;
  g_variant_builder_init(&sequence, G_VARIANT_TYPE("as"));
  if (modifiers & GDK_SHIFT_MASK) g_variant_builder_add(&sequence, "s", "Shift");
  if (modifiers & GDK_CONTROL_MASK) g_variant_builder_add(&sequence, "s", "Control");
  if (modifiers & GDK_ALT_MASK) g_variant_builder_add(&sequence, "s", "Alt");
  if (modifiers & GDK_SUPER_MASK) g_variant_builder_add(&sequence, "s", "Super");
  if (modifiers & GDK_META_MASK) g_variant_builder_add(&sequence, "s", "Meta");
  g_variant_builder_add(&sequence, "s", key_name);
  dbusmenu_menuitem_property_set_variant(item, DBUSMENU_MENUITEM_PROP_SHORTCUT,
      g_variant_new_array(G_VARIANT_TYPE("as"), (GVariant *[]){g_variant_builder_end(&sequence)}, 1));
}

static void bind_command(WindowMenu *menu, DbusmenuMenuitem *item, GObject *owner,
                         const char *name, GVariant *target, const char *hidden_when,
                         CommandKind kind)
{
  Command *command = g_new0(Command, 1);
  g_weak_ref_init(&command->owner, owner);
  g_weak_ref_init(&command->window, menu->window);
  command->hidden_when = g_strdup(hidden_when);
  command->target = target ? g_variant_ref(target) : NULL;
  command->kind = kind;
  g_object_set_data_full(G_OBJECT(item), "nextspace-gtk4-command", command, command_free);
  g_signal_connect(item, DBUSMENU_MENUITEM_SIGNAL_ITEM_ACTIVATED, G_CALLBACK(activate_item), NULL);
  if (kind == MENU_ROW) {
    const char *signals[] = { "notify::sensitive", "notify::visible", "notify::parent",
                             "notify::active", "notify::role" };
    for (guint i = 0; i < G_N_ELEMENTS(signals); i++)
      g_signal_connect_object(owner, signals[i], G_CALLBACK(row_changed), item, 0);
    set_shortcut(menu, item, name, target);
  } else if (kind == CUSTOM_BUTTON) {
    g_signal_connect_object(owner, "notify::sensitive", G_CALLBACK(button_changed), item, 0);
    g_signal_connect_object(owner, "notify::visible", G_CALLBACK(button_changed), item, 0);
    g_signal_connect_object(owner, "notify::tooltip-text", G_CALLBACK(button_changed), item, 0);
    g_signal_connect_object(owner, "notify::label", G_CALLBACK(button_changed), item, 0);
    if (GTK_IS_TOGGLE_BUTTON(owner) || GTK_IS_CHECK_BUTTON(owner))
      g_signal_connect_object(owner, "notify::active", G_CALLBACK(button_changed), item, 0);
    GtkLabel *caption = custom_button_caption(GTK_WIDGET(owner));
    if (caption)
      g_signal_connect_object(caption, "notify::label", G_CALLBACK(button_changed), item, 0);
    for (GtkWidget *parent = gtk_widget_get_parent(GTK_WIDGET(owner));
         parent && !GTK_IS_POPOVER(parent); parent = gtk_widget_get_parent(parent))
      g_signal_connect_object(parent, "notify::visible", G_CALLBACK(button_changed), item, 0);
    set_shortcut(menu, item, gtk_actionable_get_action_name(GTK_ACTIONABLE(owner)), target);
  } else {
    const char *dot = strchr(name, '.');
    command->name = g_strdup(dot + 1);
    const char *signals[] = { "action-added", "action-removed", "action-enabled-changed", "action-state-changed" };
    const GCallback callbacks[] = { G_CALLBACK(group_changed), G_CALLBACK(group_changed),
                                    G_CALLBACK(group_enabled), G_CALLBACK(group_state) };
    for (guint i = 0; i < G_N_ELEMENTS(signals); i++) {
      g_autofree char *detail = g_strconcat(signals[i], "::", command->name, NULL);
      g_signal_connect_object(owner, detail, callbacks[i], item, 0);
    }
    set_shortcut(menu, item, name, target);
  }
  update_item(item);
}

static GObject *action_owner(WindowMenu *menu, const char *action)
{
  if (action && g_str_has_prefix(action, "app."))
    return G_OBJECT(gtk_window_get_application(menu->window));
  if (action && g_str_has_prefix(action, "win.") && G_IS_ACTION_GROUP(menu->window))
    return G_OBJECT(menu->window);
  return NULL;
}

static guint count_label(GMenuModel *model, const char *label, guint depth)
{
  if (depth > 16)
    return 2;
  guint count = 0;
  for (int i = 0; i < g_menu_model_get_n_items(model) && count < 2; i++) {
    g_autofree char *text = NULL;
    if (g_menu_model_get_item_attribute(model, i, G_MENU_ATTRIBUTE_LABEL, "s", &text) &&
        g_str_equal(text, label))
      count++;
    const char *links[] = { G_MENU_LINK_SECTION, G_MENU_LINK_SUBMENU };
    for (guint link = 0; link < G_N_ELEMENTS(links) && count < 2; link++) {
      g_autoptr(GMenuModel) child = g_menu_model_get_item_link(model, i, links[link]);
      if (child)
        count += count_label(child, label, depth + 1);
    }
  }
  return count;
}

static gboolean find_menu_row(GtkWidget *widget, const char *label, GtkWidget **row)
{
  GObject *tracker = g_object_get_data(G_OBJECT(widget), "GtkMenuTrackerItem");
  if (g_str_equal(G_OBJECT_TYPE_NAME(widget), "GtkModelButton") && tracker &&
      g_str_equal(G_OBJECT_TYPE_NAME(tracker), "GtkMenuTrackerItem")) {
    g_autofree char *text = NULL;
    g_object_get(tracker, "label", &text, NULL);
    if (g_strcmp0(text, label) == 0) {
      if (*row)
        return FALSE;
      *row = widget;
    }
  }
  for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
       child = gtk_widget_get_next_sibling(child)) {
    if (!find_menu_row(child, label, row))
      return FALSE;
  }
  return TRUE;
}

static GtkWidget *scoped_menu_row(GtkWidget *popover, const char *label)
{
  if (!GTK_IS_POPOVER_MENU(popover))
    return NULL;
  /* GTK's widget actions and inserted groups resolve in the menu's widget
   * scope. The menu already owns their targets, sensitivity and checkmarks.
   * Match a row only when its label identifies one model item and one row. */
  GMenuModel *model = gtk_popover_menu_get_menu_model(GTK_POPOVER_MENU(popover));
  GtkWidget *row = NULL;
  if (!model || count_label(model, label, 0) != 1 || !find_menu_row(popover, label, &row))
    return NULL;
  return row;
}

/* PopoverMenu exposes the model, but GTK4 has no public custom-child getter.
 * Resolve a GTK4 slot only for a custom model entry. An unfamiliar widget
 * keeps the whole original menu available. */
static GtkWidget *find_slot(GtkWidget *widget, const char *id)
{
  if (g_strcmp0(g_object_get_data(G_OBJECT(widget), "slot-id"), id) == 0)
    return gtk_widget_get_first_child(widget);
  for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
       child = gtk_widget_get_next_sibling(child)) {
    GtkWidget *result = find_slot(child, id);
    if (result)
      return result;
  }
  return NULL;
}

static gboolean project_custom(WindowMenu *menu, DbusmenuMenuitem *parent,
                               GtkWidget *widget, guint depth)
{
  if (depth > 16)
    return FALSE;
  if (GTK_IS_BUTTON(widget) || GTK_IS_CHECK_BUTTON(widget)) {
    const char *label = custom_button_label(widget);
    if (!label || !*label)
      return FALSE;
    DbusmenuMenuitem *item = append_item(menu, parent, label);
    if (!item)
      return FALSE;
    bind_command(menu, item, G_OBJECT(widget), NULL,
        gtk_actionable_get_action_target_value(GTK_ACTIONABLE(widget)), NULL, CUSTOM_BUTTON);
    button_changed(widget, NULL, item);
    return TRUE;
  }
  GType bin = g_type_from_name("AdwBin");
  gboolean is_overlay = GTK_IS_OVERLAY(widget);
  if (!GTK_IS_BOX(widget) && !is_overlay && !(bin && G_TYPE_CHECK_INSTANCE_TYPE(widget, bin)))
    return FALSE;
  for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
       child = gtk_widget_get_next_sibling(child)) {
    /* Images layered over buttons may show selection in the original GTK
     * menu. The exported button carries that state as a checkmark. */
    if (is_overlay && child != gtk_overlay_get_child(GTK_OVERLAY(widget)) &&
        GTK_IS_IMAGE(child) && !gtk_widget_get_focusable(child))
      continue;
    if (!project_custom(menu, parent, child, depth + 1))
      return FALSE;
  }
  return TRUE;
}

static void queue_refresh(WindowMenu *menu);

static void model_changed(GMenuModel *model, int position, int removed, int added, WindowMenu *menu)
{
  queue_refresh(menu);
}

static gboolean project_model(WindowMenu *menu, DbusmenuMenuitem *parent,
                               GMenuModel *model, GtkWidget *popover, guint depth)
{
  if (depth > 16)
    return FALSE;
  if (g_menu_model_is_mutable(model) && !g_ptr_array_find(menu->models, model, NULL)) {
    g_ptr_array_add(menu->models, g_object_ref(model));
    g_signal_connect(model, "items-changed", G_CALLBACK(model_changed), menu);
  }
  for (int i = 0; i < g_menu_model_get_n_items(model); i++) {
    g_autoptr(GMenuModel) section = g_menu_model_get_item_link(model, i, G_MENU_LINK_SECTION);
    if (section) {
      if (!g_menu_model_get_n_items(section))
        continue;
      if (dbusmenu_menuitem_get_children(parent)) {
        DbusmenuMenuitem *separator = append_item(menu, parent, "");
        if (!separator)
          return FALSE;
        dbusmenu_menuitem_property_set(separator, DBUSMENU_MENUITEM_PROP_TYPE, "separator");
      }
      if (!project_model(menu, parent, section, popover, depth + 1))
        return FALSE;
      continue;
    }
    g_autofree char *custom = NULL;
    if (g_menu_model_get_item_attribute(model, i, "custom", "s", &custom)) {
      GtkWidget *slot = popover ? find_slot(popover, custom) : NULL;
      guint first_command = menu->item_count;
      if (!slot || !project_custom(menu, parent, slot, 0) || menu->item_count == first_command)
        return FALSE;
      continue;
    }
    g_autofree char *label = NULL;
    if (!g_menu_model_get_item_attribute(model, i, G_MENU_ATTRIBUTE_LABEL, "s", &label))
      return FALSE;
    DbusmenuMenuitem *item = append_item(menu, parent, label);
    if (!item)
      return FALSE;
    g_autoptr(GMenuModel) submenu = g_menu_model_get_item_link(model, i, G_MENU_LINK_SUBMENU);
    if (submenu) {
      g_autoptr(GVariant) action = g_menu_model_get_item_attribute_value(model, i, "submenu-action", NULL);
      dbusmenu_menuitem_property_set(item, DBUSMENU_MENUITEM_PROP_CHILD_DISPLAY, DBUSMENU_MENUITEM_CHILD_DISPLAY_SUBMENU);
      if (action || !project_model(menu, item, submenu, popover, depth + 1))
        return FALSE;
      continue;
    }
    g_autofree char *action = NULL;
    g_autofree char *hidden = NULL;
    g_menu_model_get_item_attribute(model, i, G_MENU_ATTRIBUTE_ACTION, "s", &action);
    g_menu_model_get_item_attribute(model, i, "hidden-when", "s", &hidden);
    g_autoptr(GVariant) target = g_menu_model_get_item_attribute_value(model, i, G_MENU_ATTRIBUTE_TARGET, NULL);
    GtkWidget *row = action ? scoped_menu_row(popover, label) : NULL;
    if (row) {
      bind_command(menu, item, G_OBJECT(row), action, target, hidden, MENU_ROW);
      continue;
    }
    GObject *owner = action_owner(menu, action);
    if (!owner)
      return FALSE;
    bind_command(menu, item, owner, action, target, hidden, ACTION_GROUP);
  }
  return TRUE;
}

typedef struct { GtkWidget *widget; guint priority; gboolean ambiguous; } MenuSource;

static guint source_priority(GtkWidget *widget)
{
  if (g_object_get_data(G_OBJECT(widget), "nextspace-original-menu"))
    return 0;
  if (GTK_IS_POPOVER_MENU_BAR(widget))
    return 3;
  if (!GTK_IS_MENU_BUTTON(widget))
    return 0;
  GtkMenuButton *button = GTK_MENU_BUTTON(widget);
  if (gtk_menu_button_get_primary(button))
    return 2;
  return gtk_widget_get_ancestor(widget, GTK_TYPE_WINDOW_HANDLE) &&
    g_strcmp0(gtk_menu_button_get_icon_name(button), "open-menu-symbolic") == 0 ? 1 : 0;
}

static void find_source(GtkWidget *widget, MenuSource *source)
{
  if (!gtk_widget_get_mapped(widget) || GTK_IS_POPOVER(widget))
    return;
  guint priority = source_priority(widget);
  if (priority > source->priority)
    *source = (MenuSource){widget, priority, FALSE};
  else if (priority && priority == source->priority)
    source->ambiguous = TRUE;
  for (GtkWidget *child = gtk_widget_get_first_child(widget); child;
       child = gtk_widget_get_next_sibling(child))
    find_source(child, source);
}

static void restore(WindowMenu *menu)
{
  nextspace_gtk_app_menu_unbind(&menu->surface);
  if (menu->hidden) {
    g_autoptr(GtkWidget) source = g_weak_ref_get(&menu->source);
    menu->hidden = FALSE;
    if (source)
      gtk_widget_set_visible(source, TRUE);
  }
}

static void clear_models(WindowMenu *menu)
{
  for (guint i = 0; i < menu->models->len; i++)
    g_signal_handlers_disconnect_by_data(g_ptr_array_index(menu->models, i), menu);
  g_ptr_array_set_size(menu->models, 0);
}

static void window_menu_free(gpointer data)
{
  WindowMenu *menu = data;
  menus = g_list_remove(menus, menu);
  if (menu->refresh)
    g_source_remove(menu->refresh);
  nextspace_gtk_app_menu_unbind(&menu->surface);
  g_weak_ref_clear(&menu->source);
  clear_models(menu);
  g_ptr_array_unref(menu->models);
  g_clear_object(&menu->server);
  g_free(menu->path);
  g_free(menu);
}

static void source_changed(GtkWidget *source, GParamSpec *property, GtkWindow *window)
{
  WindowMenu *menu = g_object_get_data(G_OBJECT(window), "nextspace-gtk4-app-menu");
  if (menu)
    queue_refresh(menu);
}

static gboolean refresh_menu(gpointer data)
{
  WindowMenu *menu = data;
  GtkWidget *window = GTK_WIDGET(menu->window);
  menu->refresh = 0;
  if (!gtk_widget_get_mapped(window) || !nextspace_gtk_app_menu_available()) {
    restore(menu);
    return G_SOURCE_REMOVE;
  }
  g_autoptr(GtkWidget) previous = g_weak_ref_get(&menu->source);
  GtkWidget *source = previous;
  if (!source || gtk_widget_get_root(source) != GTK_ROOT(window)) {
    MenuSource selection = {0};
    find_source(window, &selection);
    source = selection.ambiguous ? NULL : selection.widget;
    g_weak_ref_set(&menu->source, source);
    if (source) {
      const char *signal = GTK_IS_MENU_BUTTON(source) ? "notify::popover" : "notify::menu-model";
      g_signal_connect_object(source, signal, G_CALLBACK(source_changed), window, 0);
    }
  }
  GtkApplication *app = gtk_window_get_application(menu->window);
  GtkWidget *popover = GTK_IS_MENU_BUTTON(source) ?
      GTK_WIDGET(gtk_menu_button_get_popover(GTK_MENU_BUTTON(source))) : NULL;
  GMenuModel *model = GTK_IS_POPOVER_MENU_BAR(source) ?
      gtk_popover_menu_bar_get_menu_model(GTK_POPOVER_MENU_BAR(source)) :
      GTK_IS_POPOVER_MENU(popover) ? gtk_popover_menu_get_menu_model(GTK_POPOVER_MENU(popover)) :
      !source && app ? gtk_application_get_menubar(app) : NULL;
  clear_models(menu);
  menu->item_count = 0;
  DbusmenuMenuitem *root = dbusmenu_menuitem_new();
  gboolean complete = model && project_model(menu, root, model, popover, 0) && menu->item_count;
  if (complete) {
    if (!menu->server)
      menu->server = dbusmenu_server_new(menu->path);
    dbusmenu_server_set_root(menu->server, root);
    if (!menu->surface)
      menu->surface = nextspace_gtk_app_menu_bind(window, menu->path);
    if (menu->surface && source && !menu->hidden) {
      menu->hidden = TRUE;
      gtk_widget_set_visible(source, FALSE);
    }
  } else {
    g_clear_object(&menu->server);
    restore(menu);
  }
  g_object_unref(root);
  return G_SOURCE_REMOVE;
}

static void queue_refresh(WindowMenu *menu)
{
  if (!menu->refresh)
    menu->refresh = g_idle_add(refresh_menu, menu);
}

static void availability_changed(void)
{
  for (GList *entry = menus; entry; entry = entry->next) {
    WindowMenu *menu = entry->data;
    if (nextspace_gtk_app_menu_available())
      queue_refresh(menu);
    else
      restore(menu);
  }
}

static void window_unmapped(GtkWidget *window, WindowMenu *menu)
{
  restore(menu);
}

void nextspace_gtk4_attach_menu(GtkWidget *widget)
{
  if (g_strcmp0(g_getenv("NEXTSPACE_NATIVE_MENUS"), "off") == 0 ||
      !(GTK_IS_APPLICATION_WINDOW(widget) || source_priority(widget)))
    return;
  GtkRoot *root = gtk_widget_get_root(widget);
  if (!GTK_IS_APPLICATION_WINDOW(root) ||
      !nextspace_gtk_app_menu_watch(gtk_widget_get_display(widget), availability_changed))
    return;
  WindowMenu *menu = g_object_get_data(G_OBJECT(root), "nextspace-gtk4-app-menu");
  if (!menu) {
    menu = g_new0(WindowMenu, 1);
    menu->window = GTK_WINDOW(root);
    g_weak_ref_init(&menu->source, NULL);
    menu->models = g_ptr_array_new_with_free_func(g_object_unref);
    menu->path = g_strdup_printf("/org/nextspace/Gtk4Menu/%u", ++next_menu);
    menus = g_list_prepend(menus, menu);
    g_object_set_data_full(G_OBJECT(root), "nextspace-gtk4-app-menu", menu, window_menu_free);
    g_signal_connect(root, "unmap", G_CALLBACK(window_unmapped), menu);
    GtkApplication *app = gtk_window_get_application(menu->window);
    if (app)
      g_signal_connect_object(app, "notify::menubar", G_CALLBACK(source_changed), root, 0);
  }
  queue_refresh(menu);
}
