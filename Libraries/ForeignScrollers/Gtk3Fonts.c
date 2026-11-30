/* The GTK button owns the original binding and the application's font filter.
 * The GNUstep font panel owns selection, preview, and the acceptance action.
 * GPL-2.0-or-later. */
#include "../NativeUI/NativeUI.h"
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include <pango/pangofc-font.h>

const char *nextspace_gtk3_foreign_parent(uintptr_t surface);
char *nextspace_gtk3_foreign_activation(void *window);
void nextspace_gtk3_observe_activation(void);
static void (*original_clicked)(GtkButton *);

typedef struct {
  GtkFontFilterFunc accepts;
  gpointer data;
} FontFilter;

typedef struct {
  GtkFontChooser *chooser;
  NXSFontDialog *dialog;
  GHashTable *faces;
  char *initial_name;
  PangoFontDescription *initial;
} FontSession;

static FontSession *edit;

void nextspace_gtk3_font_filter(GtkFontChooser *chooser,GtkFontFilterFunc accepts,gpointer data)
{
  if (!GTK_IS_FONT_BUTTON(chooser)) return;
  FontFilter *filter=NULL;
  if (accepts) {
    filter=g_new(FontFilter,1);
    *filter=(FontFilter){accepts,data};
  }
  g_object_set_data_full(G_OBJECT(chooser),"nextspace-font-filter",filter,g_free);
}

/* The Cairo GNUstep backend names faces by the Fontconfig PostScript name,
 * then family plus style. Compare the face identity, never localized labels. */
static char *native_name(PangoFont *font)
{
  if (!font || !PANGO_IS_FC_FONT(font)) return NULL;
  FcPattern *pattern=pango_fc_font_get_pattern(PANGO_FC_FONT(font));
  FcChar8 *name,*family,*style;
  if (FcPatternGetString(pattern,FC_POSTSCRIPT_NAME,0,&name)==FcResultMatch)
    return g_strdup((const char *)name);
  if (FcPatternGetString(pattern,FC_FAMILY,0,&family)!=FcResultMatch) return NULL;
  if (FcPatternGetString(pattern,FC_STYLE,0,&style)!=FcResultMatch)
    return g_strdup((const char *)family);
  return g_strconcat((const char *)family,"-",(const char *)style,NULL);
}

static GHashTable *available_faces(PangoContext *context,const FontFilter *filter,gboolean choose_style)
{
  GHashTable *faces=g_hash_table_new_full(g_str_hash,g_str_equal,g_free,
      (GDestroyNotify)pango_font_description_free);
  g_autofree PangoFontFamily **families=NULL;
  int count;
  pango_context_list_families(context,&families,&count);
  for (int i=0;i<count;i++) {
    PangoFontFace *regular=choose_style ? NULL : pango_font_family_get_face(families[i],NULL);
    g_autofree PangoFontFace **family_faces=NULL;
    int face_count;
    pango_font_family_list_faces(families[i],&family_faces,&face_count);
    for (int j=0;j<face_count;j++) {
      PangoFontFace *face=family_faces[j];
      if (!choose_style && face!=regular) continue;
      if (filter && !filter->accepts(families[i],face,filter->data)) continue;
      g_autoptr(PangoFontDescription) description=pango_font_face_describe(face);
      pango_font_description_set_size(description,12*PANGO_SCALE);
      g_autoptr(PangoFont) font=pango_context_load_font(context,description);
      g_autofree char *name=native_name(font);
      if (name && !g_hash_table_contains(faces,name))
        g_hash_table_insert(faces,g_steal_pointer(&name),pango_font_describe(font));
    }
  }
  return faces;
}

static int supported_face(const char *name,void *data)
{
  FontSession *session=data;
  return g_hash_table_contains(session->faces,name);
}

static void release_session(FontSession *session)
{
  if (session->dialog) nxs_font_dialog_destroy(session->dialog);
  g_clear_object(&session->chooser);
  g_hash_table_unref(session->faces);
  g_free(session->initial_name);
  pango_font_description_free(session->initial);
  g_free(session);
}

static gboolean poll_font(gpointer data)
{
  FontSession *session=data;
  GtkWidget *widget=GTK_WIDGET(session->chooser);
  const char *name=NULL;
  double points=0;
  int result=NXS_FONT_CANCELLED;
  if (gtk_widget_get_mapped(widget) && gtk_widget_is_sensitive(widget)) {
    nxs_native_ui_dispatch_events(0);
    result=nxs_font_dialog_result(session->dialog,&name,&points);
  }
  if (result==NXS_FONT_PENDING) return G_SOURCE_CONTINUE;
  edit=NULL;
  g_autoptr(GtkFontChooser) chooser=g_object_ref(session->chooser);
  g_autoptr(PangoFontDescription) selected=NULL;
  if (result==NXS_FONT_ACCEPTED && name && points>0 && points<=G_MAXINT/PANGO_SCALE) {
    const PangoFontDescription *face=!g_strcmp0(name,session->initial_name) ?
        session->initial : g_hash_table_lookup(session->faces,name);
    if (face) {
      selected=pango_font_description_copy(face);
      pango_font_description_set_size(selected,(int)(points*PANGO_SCALE+0.5));
    }
  }
  release_session(session);
  if (selected && gtk_widget_get_mapped(widget) && gtk_widget_is_sensitive(widget)) {
    gtk_font_chooser_set_font_desc(chooser,selected);
    g_signal_emit_by_name(chooser,"font-set");
  }
  return G_SOURCE_REMOVE;
}

static gboolean open_panel(GtkButton *button)
{
  GtkWidget *widget=GTK_WIDGET(button);
  GtkFontChooser *chooser=GTK_FONT_CHOOSER(button);
  GtkFontChooserLevel level=gtk_font_chooser_get_level(chooser);
  gboolean choose_style=!!(level&GTK_FONT_CHOOSER_LEVEL_STYLE);
  if (gtk_widget_get_app_paintable(widget) ||
      g_object_get_data(G_OBJECT(widget),"nextspace-original-control") ||
      !gtk_widget_is_sensitive(widget) ||
      (level&~GTK_FONT_CHOOSER_LEVEL_STYLE)!=GTK_FONT_CHOOSER_LEVEL_SIZE ||
      gtk_font_chooser_get_font_map(chooser)) return FALSE;
  GtkWidget *top=gtk_widget_get_toplevel(widget);
  GdkWindow *window=gtk_widget_get_window(top);
  if (!window || !GDK_IS_WAYLAND_WINDOW(window)) return FALSE;
  g_autofree char *token=nextspace_gtk3_foreign_activation(window);
  if (edit) {
    if (token) nxs_font_dialog_activate(edit->dialog,token);
    return TRUE;
  }
  const char *parent=nextspace_gtk3_foreign_parent((uintptr_t)gdk_wayland_window_get_wl_surface(window));
  if (!parent) return FALSE;
  g_autoptr(PangoFontDescription) initial=gtk_font_chooser_get_font_desc(chooser);
  if (!initial || pango_font_description_get_size_is_absolute(initial) ||
      pango_font_description_get_size(initial)<=0) return FALSE;

  PangoContext *context=gtk_widget_get_pango_context(widget);
  g_autoptr(PangoFont) font=pango_context_load_font(context,initial);
  g_autofree char *name=native_name(font);
  if (!name) return FALSE;
  FontSession *session=g_new0(FontSession,1);
  session->chooser=g_object_ref(chooser);
  session->faces=available_faces(context,g_object_get_data(G_OBJECT(chooser),"nextspace-font-filter"),
                                 choose_style);
  session->initial_name=g_steal_pointer(&name);
  session->initial=g_steal_pointer(&initial);
  if (supported_face(session->initial_name,session)) {
    session->dialog=nxs_font_dialog_open(session->initial_name,
        (double)pango_font_description_get_size(session->initial)/PANGO_SCALE,
        gtk_font_button_get_title(GTK_FONT_BUTTON(button)),parent,supported_face,session);
  }
  if (!session->dialog) {
    release_session(session);
    return FALSE;
  }
  edit=session;
  if (token) nxs_font_dialog_activate(session->dialog,token);
  g_timeout_add(12,poll_font,session);
  return TRUE;
}

static void clicked(GtkButton *button)
{
  if (!open_panel(button)) original_clicked(button);
}

void nextspace_gtk3_init_font_buttons(void)
{
  GtkButtonClass *klass=g_type_class_ref(GTK_TYPE_FONT_BUTTON);
  original_clicked=klass->clicked;
  klass->clicked=clicked;
  nextspace_gtk3_observe_activation();
}
