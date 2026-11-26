/* Bind Command shortcuts to the application's own GActions. GPL-2.0-or-later. */
#include <gtk/gtk.h>
#include "../NativeUI/NativeUI.h"

#if GTK_MAJOR_VERSION == 3
#define GDK_ALT_MASK GDK_MOD1_MASK
#endif

static GdkModifierType command_modifier(void)
{
  switch (nxs_physical_modifier(NXS_MENU_COMMAND)) {
    case NXS_ALT: return GDK_ALT_MASK;
    case NXS_CONTROL: return GDK_CONTROL_MASK;
    case NXS_SUPER: return GDK_SUPER_MASK;
    default: return 0;
  }
}

void nextspace_gtk_set_accels(GtkApplication *app, const char *action, const char *const *accels,
                              void (*set)(GtkApplication *, const char *, const char *const *))
{
  const char *policy = g_getenv("NEXTSPACE_SHORTCUTS");
  if (!action || !accels || !accels[0] || (policy && !g_str_equal(policy, "native"))) {
    set(app, action, accels);
    return;
  }
  guint key = 0;
  GdkModifierType modifiers = 0;
  gtk_accelerator_parse(accels[0], &key, &modifiers);
  key = gdk_keyval_to_lower(key);
  GdkModifierType command =
    key && (modifiers == GDK_CONTROL_MASK || modifiers == (GDK_CONTROL_MASK | GDK_SHIFT_MASK))
      ? command_modifier() : 0;
  if (!command) {
    set(app, action, accels);
    return;
  }
  GdkModifierType effective = command | (modifiers & GDK_SHIFT_MASK);
  g_autofree char *binding = gtk_accelerator_name(key, effective);
  g_auto(GStrv) owners = gtk_application_get_actions_for_accel(app, binding);
  if (owners && owners[0] && !g_str_equal(owners[0], action)) {
    set(app, action, accels);
    return;
  }
  GPtrArray *bindings = g_ptr_array_new();
  g_ptr_array_add(bindings, binding);
  for (size_t index = 0; accels[index]; index++) {
    guint original_key = 0;
    GdkModifierType original_mods = 0;
    gtk_accelerator_parse(accels[index], &original_key, &original_mods);
    if (gdk_keyval_to_lower(original_key) != key || original_mods != effective)
      g_ptr_array_add(bindings, (gpointer)accels[index]);
  }
  g_ptr_array_add(bindings, NULL);
  set(app, action, (const char *const *)bindings->pdata);
  g_ptr_array_unref(bindings);
}

#if GTK_MAJOR_VERSION == 4
typedef struct {
  GtkWidget *widget;
  GtkShortcut *shortcut;
} ShortcutCandidate;

static void release_candidate(gpointer data)
{
  ShortcutCandidate *candidate = data;
  g_object_unref(candidate->widget);
  g_object_unref(candidate->shortcut);
}

static gboolean trigger_has_key(GtkShortcutTrigger *trigger, guint key, GdkModifierType modifiers)
{
  if (GTK_IS_ALTERNATIVE_TRIGGER(trigger)) {
    GtkAlternativeTrigger *either = GTK_ALTERNATIVE_TRIGGER(trigger);
    return trigger_has_key(gtk_alternative_trigger_get_first(either), key, modifiers) ||
           trigger_has_key(gtk_alternative_trigger_get_second(either), key, modifiers);
  }
  return GTK_IS_KEYVAL_TRIGGER(trigger) &&
         gtk_keyval_trigger_get_keyval(GTK_KEYVAL_TRIGGER(trigger)) == key &&
         gtk_keyval_trigger_get_modifiers(GTK_KEYVAL_TRIGGER(trigger)) == modifiers;
}

static gboolean activate_application_binding(GtkWidget *widget, const char *detailed_action)
{
  g_autofree char *name = NULL;
  g_autoptr(GVariant) argument = NULL;
  return g_action_parse_detailed_name(detailed_action, &name, &argument, NULL) &&
         gtk_widget_activate_action_variant(widget, name, argument);
}

gboolean nextspace_gtk4_activate_widget_shortcut(GtkWindow *window, GdkEvent *event,
                                               gboolean terminal)
{
  const char *policy = g_getenv("NEXTSPACE_SHORTCUTS");
  if (policy && !g_str_equal(policy, "native"))
    return FALSE;

  guint key;
  GdkModifierType modifiers;
  if (!gdk_key_event_get_match(event, &key, &modifiers) ||
      !(modifiers & (GDK_ALT_MASK | GDK_SUPER_MASK)))
    return FALSE;
  GdkModifierType command = command_modifier();
  if ((modifiers & ~GDK_SHIFT_MASK) != command)
    return FALSE;

  GtkWidget *focus = gtk_window_get_focus(window);
  if (!focus)
    focus = GTK_WIDGET(window);
  GtkApplication *app = gtk_window_get_application(window);
  GdkModifierType primary = GDK_CONTROL_MASK | (modifiers & GDK_SHIFT_MASK);
  /* Terminal copy/paste use the shifted GTK bindings to leave Ctrl+C and
     Ctrl+V available to the terminal. Resolve Command through those same
     bindings so widget actions such as paste confirmation are preserved. */
  if (terminal && (key == GDK_KEY_c || key == GDK_KEY_v))
    primary |= GDK_SHIFT_MASK;
  g_auto(GStrv) primary_actions = NULL;
  if (app) {
    g_autofree char *primary_binding = gtk_accelerator_name(key, primary);
    primary_actions = gtk_application_get_actions_for_accel(app, primary_binding);
    g_autofree char *binding = gtk_accelerator_name(key, modifiers);
    g_auto(GStrv) actions = gtk_application_get_actions_for_accel(app, binding);
    if (actions && actions[0]) {
      /* Toolkit aliases must resolve actions from the focus widget. An action
         group can belong to a child even when its accelerator is global. */
      for (guint i = 0; primary_actions && actions[i]; i++)
        if (g_strv_contains((const char *const *)primary_actions, actions[i]) &&
            activate_application_binding(focus, actions[i]))
          return TRUE;
      return FALSE;
    }
  }

  // Widget-class bindings live in local shortcut controllers, including those
  // registered without gtk_application_set_accels_for_action().
  g_autoptr(GArray) candidates = g_array_new(FALSE, FALSE, sizeof(ShortcutCandidate));
  g_array_set_clear_func(candidates, release_candidate);
  for (GtkWidget *widget = focus; widget; widget = gtk_widget_get_parent(widget)) {
    if (!gtk_widget_is_drawable(widget) || !gtk_widget_is_sensitive(widget))
      continue;
    g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(widget);
    for (guint i = 0, n = g_list_model_get_n_items(controllers); i < n; i++) {
      g_autoptr(GtkEventController) controller = g_list_model_get_item(controllers, i);
      if (!GTK_IS_SHORTCUT_CONTROLLER(controller) ||
          gtk_shortcut_controller_get_scope(GTK_SHORTCUT_CONTROLLER(controller)) != GTK_SHORTCUT_SCOPE_LOCAL ||
          gtk_event_controller_get_propagation_phase(controller) == GTK_PHASE_NONE)
        continue;
      GListModel *shortcuts = G_LIST_MODEL(controller);
      for (guint j = 0, count = g_list_model_get_n_items(shortcuts); j < count; j++) {
        g_autoptr(GtkShortcut) shortcut = g_list_model_get_item(shortcuts, j);
        GtkShortcutTrigger *trigger = gtk_shortcut_get_trigger(shortcut);
        if (gtk_shortcut_trigger_trigger(trigger, event, FALSE) != GDK_KEY_MATCH_NONE)
          return FALSE; // GTK owns any existing binding for the actual chord.
        if (GTK_IS_NAMED_ACTION(gtk_shortcut_get_action(shortcut)) && trigger_has_key(trigger, key, primary)) {
          ShortcutCandidate candidate = {g_object_ref(widget), g_steal_pointer(&shortcut)};
          g_array_append_val(candidates, candidate);
        }
      }
    }
  }

  for (guint i = 0; i < candidates->len; i++) {
    ShortcutCandidate *candidate = &g_array_index(candidates, ShortcutCandidate, i);
    GtkShortcut *shortcut = candidate->shortcut;
    if (gtk_shortcut_action_activate(gtk_shortcut_get_action(shortcut), 0, candidate->widget,
                                     gtk_shortcut_get_arguments(shortcut)))
      return TRUE;
  }
  for (guint i = 0; primary_actions && primary_actions[i]; i++)
    if (activate_application_binding(focus, primary_actions[i]))
      return TRUE;
  return FALSE;
}
#endif
