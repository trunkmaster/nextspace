/* Use the current GNUstep field bezel around toolkit-owned editable content.
 * GTK's CSS box also owns the text, icon, IME and pointer layout in this path.
 * GPL-2.0-or-later. */
#include "GtkNativeImage.h"
#include "GtkEntryModel.h"
#include <math.h>
#include <string.h>

static void attach_document_selection(GtkWidget *widget)
{
#if GTK_MAJOR_VERSION >= 4
  GdkDisplay *display=gtk_widget_get_display(widget);
#else
  GdkScreen *display=gtk_widget_get_screen(widget);
#endif
  if (!g_object_get_data(G_OBJECT(display),"nextspace-document-selection")) {
    NXSControl *view=nxs_control_create(NXS_TEXTAREA,NULL,NULL,NULL);
    if (!view) return;
    NXSFieldAppearance face={.size=sizeof(face)};
    gboolean ready=nxs_control_field_appearance(view,&face);
    nxs_control_destroy(view);
    if (!ready) return;
    GtkCssProvider *css=gtk_css_provider_new();
    g_autofree char *rules=g_strdup_printf(".nextspace-document-editor text selection {"
        " color: #%06x; background-color: #%06x; }",face.selected_text,face.selection);
    /* GtkSettings supplies the selected theme at SETTINGS priority.
     * Application and user styles can still override the desktop default. */
#if GTK_MAJOR_VERSION >= 4
    gtk_css_provider_load_from_string(css,rules);
    gtk_style_context_add_provider_for_display(display,GTK_STYLE_PROVIDER(css),GTK_STYLE_PROVIDER_PRIORITY_SETTINGS+1);
#else
    gtk_css_provider_load_from_data(css,rules,-1,NULL);
    gtk_style_context_add_provider_for_screen(display,GTK_STYLE_PROVIDER(css),GTK_STYLE_PROVIDER_PRIORITY_SETTINGS+1);
#endif
    g_object_set_data_full(G_OBJECT(display),"nextspace-document-selection",css,g_object_unref);
  }
#if GTK_MAJOR_VERSION >= 4
  gtk_widget_add_css_class(widget,"nextspace-document-editor");
#else
  gtk_style_context_add_class(gtk_widget_get_style_context(widget),"nextspace-document-editor");
#endif
}

static void append_field_typography(GString *css,NXSControl *field)
{
  NXSFieldAppearance face={.size=sizeof(face)};
  if (!nxs_control_field_appearance(field,&face)) return;
  g_string_append_printf(css,".nextspace-entry-frame { color: #%06x; font-size: %dpx;",
      face.text,(int)lround(face.font_size));
  if (!strpbrk(face.font_family,"\\\"\n\r\f"))
    g_string_append_printf(css,"font-family: \"%s\";",face.font_family);
  g_string_append_printf(css,"} .nextspace-entry-frame:not(.flat) {"
      "min-height: %dpx; padding-top: 0; padding-bottom: 0; border-width: 1px; }"
      ".nextspace-entry-frame:disabled { color: #%06x; }"
      ".nextspace-entry-frame selection { color: #%06x; background-color: #%06x; }\n",
      MAX(0,(int)ceil(face.height)-2),face.disabled_text,face.selected_text,face.selection);
}

#if GTK_MAJOR_VERSION >= 4
static void css_error(GtkCssProvider *provider,GtkCssSection *section,GError *error,gpointer data)
{
  if (error->domain==GTK_CSS_PARSER_ERROR) *(gboolean *)data=FALSE;
}

static gboolean add_frame_rules(GdkDisplay *display,const char *key,const char *rules)
{
  gboolean parsed=TRUE;
  GtkCssProvider *provider=gtk_css_provider_new();
  gulong handler=g_signal_connect(provider,"parsing-error",G_CALLBACK(css_error),&parsed);
  gtk_css_provider_load_from_string(provider,rules);
  g_signal_handler_disconnect(provider,handler);
  if (!parsed) {
    g_object_unref(provider);
    return FALSE;
  }
  gtk_style_context_add_provider_for_display(display,GTK_STYLE_PROVIDER(provider),
      GTK_STYLE_PROVIDER_PRIORITY_APPLICATION+1);
  g_object_set_data_full(G_OBJECT(display),key,provider,g_object_unref);
  return TRUE;
}

static gboolean install_frames(GtkWidget *widget)
{
  GdkDisplay *display=gtk_widget_get_display(widget);
  if (g_object_get_data(G_OBJECT(display),"nextspace-entry-frame-provider")) return TRUE;
  NXSControl *field=nxs_control_create(NXS_TEXTFIELD,NULL,NULL,NULL);
  if (!field) return FALSE;
  GString *rules=g_string_new(NULL);
  append_field_typography(rules,field);
  /* The GtkText delegate clips to its allocated width. Give ordinary fields
   * the same editable inset as the text portion of the native search cell. */
  g_string_append(rules,".nextspace-entry-frame:not(.flat) { padding-left: 4px; padding-right: 4px; }");
  gboolean drawn=TRUE;
  for (int enabled=1;enabled>=0;enabled--) {
    NXSControlConfig config={.size=sizeof(config),.width=32,.height=24,.enabled=enabled};
    g_autofree char *image=nextspace_gtk_css_image(field,&config,NULL);
    g_autoptr(GdkPixbuf) face=nextspace_gtk_control_image(field,&config,1);
    if (!image || !face) {drawn=FALSE;break;}
    const guchar *center=gdk_pixbuf_read_pixels(face)+
        gdk_pixbuf_get_height(face)/2*gdk_pixbuf_get_rowstride(face)+
        gdk_pixbuf_get_width(face)/2*gdk_pixbuf_get_n_channels(face);
    g_string_append_printf(rules,
      ".nextspace-entry-frame:not(.flat)%s, .nextspace-search-frame:not(.flat)%s > text {"
      " border-radius: 0; box-shadow: none;"
      " outline-style: none; background-image: none; background-color: #%02x%02x%02x%02x;"
      " border-image-source: %s; border-image-slice: 3 fill;"
      " border-image-width: 3px; border-image-repeat: stretch; }\n",
      enabled?"":":disabled",enabled?"":":disabled",center[0],center[1],center[2],
      gdk_pixbuf_get_has_alpha(face)?center[3]:255,image);
  }
  nxs_control_destroy(field);
  /* A complete parent snapshot supplies its own antialiased bezel. A second
   * CSS bezel underneath would bleed through the outer fractional pixels. */
  g_string_append(rules,".nextspace-entry-frame.nextspace-native-parent:not(.flat),"
      ".nextspace-entry-frame.nextspace-native-parent:not(.flat):disabled {"
      " background-color: transparent; border-color: transparent; border-image-source: none; }");
  if (drawn) drawn=add_frame_rules(display,"nextspace-entry-frame-provider",rules->str);
  g_string_free(rules,TRUE);
  return drawn;
}

static gboolean install_search_frames(GdkDisplay *display)
{
  const char *key="nextspace-search-frame-provider";
  if (g_object_get_data(G_OBJECT(display),key)) return TRUE;
  NXSControl *search=nxs_control_create(NXS_SEARCHFIELD,NULL,NULL,NULL);
  if (!search) return FALSE;
  NXSControlConfig config={.size=sizeof(config),.width=96,.height=24,.enabled=1,
      .flags=NXS_CONTROL_EXTERNAL_SELECTION};
  /* A space exposes the real cancel cell without contributing a glyph. */
  NXSTextModel model={.size=sizeof(model),.text=" ",.editable=1};
  gboolean ready=nxs_control_sync(search,&config) && nxs_control_text_sync(search,&model);
  GString *rules=g_string_new(NULL);
  if (ready) {
    NXSSize size=nxs_control_size(search);
    g_string_append_printf(rules,
        "entry.nextspace-search-frame:not(.flat) { background: none; border: none;"
        " border-image: none; border-spacing: 0; padding: 0; min-height: %dpx; }"
        ".nextspace-search-frame:not(.flat) > text { padding: 0 4px; }",(int)ceil(size.height));
  }
  for (int enabled=1;ready && enabled>=0;enabled--) {
    config.enabled=enabled;
    g_autoptr(GdkPixbuf) face=nextspace_gtk_control_image(search,&config,1);
    if (!face) {ready=FALSE;break;}
    const guchar *corner=gdk_pixbuf_read_pixels(face);
    g_string_append_printf(rules,
        "entry.nextspace-search-frame:not(.flat)%s { background-color: #%02x%02x%02x%02x; }",
        enabled?"":":disabled",corner[0],corner[1],corner[2],
        gdk_pixbuf_get_has_alpha(face)?corner[3]:255);
    for (int part=NXS_SEARCH_BUTTON;part<=NXS_SEARCH_CANCEL;part++) {
      NXSRect rect=nxs_control_search_part(search,part);
      g_autofree char *image=nextspace_gtk_css_image(search,&config,&rect);
      if (!image) {ready=FALSE;break;}
      g_string_append_printf(rules,
          ".nextspace-search-frame:not(.flat)%s > image:%s-child {"
          " -gtk-icon-filter: opacity(0); -gtk-icon-size: %dpx; padding: 0; margin: 0;"
          " background: %s center / %dpx %dpx no-repeat; }",
          enabled?"":":disabled",part==NXS_SEARCH_BUTTON?"first":"last",(int)rect.width,
          image,(int)rect.width,(int)rect.height);
      if (enabled && part==NXS_SEARCH_CANCEL)
        g_string_append_printf(rules,
            ".nextspace-search-empty:not(.flat):dir(ltr) > text { margin-right: %dpx; }"
            ".nextspace-search-empty:not(.flat):dir(rtl) > text { margin-left: %dpx; }",
            (int)rect.width,(int)rect.width);
    }
  }
  nxs_control_destroy(search);
  if (ready) ready=add_frame_rules(display,key,rules->str);
  g_string_free(rules,TRUE);
  return ready;
}

static void search_clear_visibility(GtkWidget *clear,GtkWidget *entry)
{
  if (gtk_widget_get_child_visible(clear)) gtk_widget_remove_css_class(entry,"nextspace-search-empty");
  else gtk_widget_add_css_class(entry,"nextspace-search-empty");
}

static void attach_search_frame(GtkWidget *entry)
{
  if (gtk_widget_has_css_class(entry,"nextspace-search-frame")) return;
  GtkWidget *first=gtk_widget_get_first_child(entry);
  GtkWidget *last=gtk_widget_get_last_child(entry);
  if (!GTK_IS_IMAGE(first) || !GTK_IS_IMAGE(last) || first==last ||
      !install_search_frames(gtk_widget_get_display(entry))) return;
  gtk_widget_add_css_class(entry,"nextspace-search-frame");
  g_signal_connect_object(last,"map",G_CALLBACK(search_clear_visibility),entry,0);
  g_signal_connect_object(last,"unmap",G_CALLBACK(search_clear_visibility),entry,0);
  search_clear_visibility(last,entry);
}
#else
gboolean nextspace_gtk3_paint_field(GtkWidget *,NXSControl *,cairo_t *,GdkRectangle);

/* The field adapter calls this before GTK draws its text, preedit and icons. */
void nextspace_gtk3_paint_entry_fallback(GtkWidget *widget,cairo_t *cr)
{
  if (!g_object_get_data(G_OBJECT(widget),"nextspace-entry-bezel") ||
      g_object_get_data(G_OBJECT(widget),"nextspace-original-control")) return;
  GtkStyleContext *style=gtk_widget_get_style_context(widget);
  if (!gtk_entry_get_has_frame(GTK_ENTRY(widget)) || gtk_style_context_has_class(style,"flat"))
    return;
  GdkScreen *screen=gtk_widget_get_screen(widget);
  NXSControl *field=g_object_get_data(G_OBJECT(screen),"nextspace-entry-frame");
  if (!field) return;
  NXSControlConfig config={.size=sizeof(config),.width=gtk_widget_get_allocated_width(widget),
    .height=gtk_widget_get_allocated_height(widget),.enabled=gtk_widget_is_sensitive(widget)};
  if (nxs_control_sync(field,&config))
    nextspace_gtk3_paint_field(widget,field,cr,(GdkRectangle){0,0,config.width,config.height});
}

static NXSControl *fallback_bezel(GtkWidget *widget)
{
  GdkScreen *screen=gtk_widget_get_screen(widget);
  NXSControl *field=g_object_get_data(G_OBJECT(screen),"nextspace-entry-frame");
  if (field) return field;
  field=nxs_control_create(NXS_TEXTFIELD,NULL,NULL,NULL);
  if (!field) return NULL;
  GtkCssProvider *css=gtk_css_provider_new();
  GString *rules=g_string_new(".nextspace-entry-frame:not(.flat) {"
      "background: transparent; border-color: transparent; border-image: none;"
      "border-radius: 0; outline-style: none; box-shadow: none; }");
  append_field_typography(rules,field);
  gtk_css_provider_load_from_data(css,rules->str,rules->len,NULL);
  g_string_free(rules,TRUE);
  gtk_style_context_add_provider_for_screen(screen,GTK_STYLE_PROVIDER(css),
      GTK_STYLE_PROVIDER_PRIORITY_APPLICATION+1);
  g_object_unref(css);
  g_object_set_data_full(G_OBJECT(screen),"nextspace-entry-frame",field,(GDestroyNotify)nxs_control_destroy);
  return field;
}
#endif

void nextspace_gtk_attach_entry_frame(GtkWidget *widget)
{
  if (g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"),"off")==0 ||
      g_object_get_data(G_OBJECT(widget),"nextspace-original-control")) return;
  if (GTK_IS_TEXT_VIEW(widget)) { attach_document_selection(widget);return; }
#if GTK_MAJOR_VERSION >= 4
  if (!nextspace_gtk4_entry_delegate(widget)) return;
  if (!install_frames(widget)) return;
  gtk_widget_add_css_class(widget,"nextspace-entry-frame");
  if (GTK_IS_SEARCH_ENTRY(widget)) attach_search_frame(widget);
#else
  if (!GTK_IS_ENTRY(widget) || GTK_IS_SPIN_BUTTON(widget) ||
      g_object_get_data(G_OBJECT(widget),"nextspace-entry-bezel") || !fallback_bezel(widget)) return;
  g_object_set_data(G_OBJECT(widget),"nextspace-entry-bezel",GINT_TO_POINTER(1));
  gtk_style_context_add_class(gtk_widget_get_style_context(widget),"nextspace-entry-frame");
#endif
  /* A taller sibling can stretch a single-line editor past its native cell
   * height. Keep application-requested heights, expansion and alignments. */
  int requested_height;
  gtk_widget_get_size_request(widget,NULL,&requested_height);
  if (requested_height<0 && gtk_widget_get_valign(widget)==GTK_ALIGN_FILL &&
      !gtk_widget_get_vexpand(widget))
    gtk_widget_set_valign(widget,GTK_ALIGN_CENTER);
}
