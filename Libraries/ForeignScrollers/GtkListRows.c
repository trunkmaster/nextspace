/* Keep GTK's row contents, accessibility and selection model. Source colors
 * from the GNUstep control that presents the same kind of rows.
 * GPL-2.0-or-later. */
#include "GtkNativeImage.h"

#if GTK_MAJOR_VERSION >= 4
/* GtkTreeView stretches CSS URL images to fill the entire row height.
 * A theme icon keeps its own size. Cache both densities from the current
 * GNUstep theme so GTK can resolve them through its normal icon loader. */
static char *cache_outline_icon(NXSControl *button,const NXSControlConfig *config,
                                const char *directory)
{
  g_autoptr(GBytes) standard=NULL;
  g_autoptr(GBytes) high=NULL;
  g_autoptr(GChecksum) digest=g_checksum_new(G_CHECKSUM_SHA256);
  for (int scale=1;scale<=2;scale++) {
    g_autoptr(GdkPixbuf) image=nextspace_gtk_control_image(button,config,scale);
    char *data=NULL;
    gsize length=0;
    if (!image || !gdk_pixbuf_save_to_buffer(image,&data,&length,"png",NULL,NULL)) return NULL;
    g_checksum_update(digest,(const guchar *)data,length);
    if (scale==1) standard=g_bytes_new_take(data,length);
    else high=g_bytes_new_take(data,length);
  }
  g_autofree char *name=g_strdup_printf("nextspace-outline-%s",g_checksum_get_string(digest));
  g_autofree char *filename=g_strconcat(name,".png",NULL);
  for (int scale=1;scale<=2;scale++) {
    g_autofree char *folder=g_build_filename(directory,"hicolor",scale==1?"16x16":"16x16@2",
                                             "actions",NULL);
    g_autofree char *path=g_build_filename(folder,filename,NULL);
    if (g_file_test(path,G_FILE_TEST_IS_REGULAR)) continue;
    gsize length=0;
    const char *data=g_bytes_get_data(scale==1?standard:high,&length);
    if (g_mkdir_with_parents(folder,0700)!=0 || !g_file_set_contents(path,data,length,NULL))
      return NULL;
  }
  return g_strdup_printf("-gtk-icontheme(\"%s\")",name);
}
#endif

static char *outline_image(NXSControl *button,const char *resource,const char *directory)
{
  NXSControlConfig config={.size=sizeof(config),.width=16,.height=16,.enabled=1,
      .flags=NXS_CONTROL_BORDERLESS_BUTTON,.image_name=resource};
#if GTK_MAJOR_VERSION >= 4
  return cache_outline_icon(button,&config,directory);
#else
  (void)directory;
  g_autofree char *name=g_strconcat("nextspace-outline-",resource,NULL);
  for (int scale=1;scale<=2;scale++) {
    g_autoptr(GdkPixbuf) image=nextspace_gtk_control_image(button,&config,scale);
    if (!image) return NULL;
    gtk_icon_theme_add_builtin_icon(name,16*scale,image);
  }
  return g_strdup_printf("-gtk-icontheme(\"%s\")",name);
#endif
}

static char *outline_disclosures(GtkWidget *widget)
{
  NXSControl *button=nxs_control_create(NXS_BUTTON,NULL,NULL,NULL);
  if (!button) return NULL;
#if GTK_MAJOR_VERSION >= 4
  g_autofree char *directory=g_build_filename(g_get_user_cache_dir(),"nextspace","outline-icons",NULL);
  /* GTK includes the last pixel in the expander's render allocation. */
  const char *size="min-width: 15px; min-height: 15px;";
#else
  (void)widget;
  const char *directory=NULL;
  const char *size="";
#endif
  g_autofree char *right=outline_image(button,"common_ArrowRightH",directory);
  g_autofree char *left=outline_image(button,"common_ArrowLeftH",directory);
  g_autofree char *down=outline_image(button,"common_ArrowDownH",directory);
  nxs_control_destroy(button);
  if (!right || !left || !down) return NULL;
#if GTK_MAJOR_VERSION >= 4
  gtk_icon_theme_add_search_path(gtk_icon_theme_get_for_display(gtk_widget_get_display(widget)),
                                 directory);
#endif
  return g_strdup_printf(
      "treeview.nextspace-native-outline.expander { %s -gtk-icon-source: %s; }"
      "treeview.nextspace-native-outline.expander:dir(rtl):not(:checked) { -gtk-icon-source: %s; }"
      "treeview.nextspace-native-outline.expander:checked { -gtk-icon-source: %s; }",
      size,right,left,down);
}

#if GTK_MAJOR_VERSION < 4
static gboolean outline_key(GtkWidget *widget,GdkEventKey *event,gpointer unused)
{
  if ((event->keyval!=GDK_KEY_Left && event->keyval!=GDK_KEY_Right) ||
      (event->state & gtk_accelerator_get_default_mod_mask()) ||
      !gtk_widget_has_focus(widget) ||
      g_object_get_data(G_OBJECT(widget),"nextspace-original-control"))
    return GDK_EVENT_PROPAGATE;

  GtkTreeView *outline=GTK_TREE_VIEW(widget);
  if (!gtk_tree_view_get_show_expanders(outline)) return GDK_EVENT_PROPAGATE;
  GtkTreeSelection *selection=gtk_tree_view_get_selection(outline);
  GtkTreeModel *model=NULL;
  GList *rows=gtk_tree_selection_get_selected_rows(selection,&model);
  if (!rows) return GDK_EVENT_PROPAGATE;
  g_autoptr(GtkTreePath) path=gtk_tree_path_copy(rows->data);
  g_list_free_full(rows,(GDestroyNotify)gtk_tree_path_free);

  GtkTreeIter row;
  if (!model || !gtk_tree_model_get_iter(model,&row,path)) return GDK_EVENT_PROPAGATE;
  gboolean has_children=gtk_tree_model_iter_has_child(model,&row);
  gboolean has_parent=gtk_tree_path_get_depth(path)>1;
  if (!has_children && !has_parent) return GDK_EVENT_PROPAGATE;

  /* Follow NSOutlineView's disclosure keys with GTK's original rows and
   * expansion signals. Flat tables and modified keys keep their GTK bindings. */
  gboolean expand=(event->keyval==GDK_KEY_Right) !=
                  (gtk_widget_get_direction(widget)==GTK_TEXT_DIR_RTL);
  if (expand) {
    if (has_children) gtk_tree_view_expand_row(outline,path,FALSE);
  } else if (gtk_tree_view_row_expanded(outline,path)) {
    gtk_tree_view_collapse_row(outline,path);
  } else if (has_parent && gtk_tree_path_up(path)) {
    gtk_tree_view_set_cursor(outline,path,NULL,FALSE);
    gtk_tree_view_scroll_to_cell(outline,path,NULL,FALSE,0,0);
  }
  return GDK_EVENT_STOP;
}
#endif

void nextspace_gtk_attach_list_rows(GtkWidget *widget)
{
  gboolean outline=GTK_IS_TREE_VIEW(widget);
  if (!outline && !GTK_IS_LIST_BOX(widget)
#if GTK_MAJOR_VERSION >= 4
      && !GTK_IS_LIST_VIEW(widget)
#endif
  ) return;
  if (g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"),"off")==0 ||
      g_object_get_data(G_OBJECT(widget),"nextspace-original-control")) return;
#if GTK_MAJOR_VERSION >= 4
  GdkDisplay *display=gtk_widget_get_display(widget);
#else
  GdkScreen *display=gtk_widget_get_screen(widget);
#endif
  const char *provider_key=outline?"nextspace-outline-provider":"nextspace-list-provider";
  const char *style_class=outline?"nextspace-native-outline":"nextspace-native-list";
  if (!g_object_get_data(G_OBJECT(display),provider_key)) {
    NXSListAppearance face={.size=sizeof(face)};
    if (!(outline?nxs_control_outline_appearance(&face):nxs_control_list_appearance(&face))) return;
    g_autofree char *rules=outline?g_strdup_printf(
        "treeview.nextspace-native-outline { background-color: #%06x; color: #%06x; }"
        "treeview.nextspace-native-outline:selected { background-image: none;"
        " background-color: #%06x; color: #%06x; }"
        "treeview.nextspace-native-outline:disabled { color: #%06x; }",
        face.background,face.text,face.selection,face.text,face.disabled_text):g_strdup_printf(
        ".nextspace-native-list, .nextspace-native-list > row {"
        " background-color: #%06x; color: #%06x; }"
        ".nextspace-native-list > row:selected {"
        " background-image: none; background-color: #%06x; color: #%06x; }"
        ".nextspace-native-list > row:selected label { color: #%06x; }"
        ".nextspace-native-list > row:disabled, .nextspace-native-list > row label:disabled {"
        " color: #%06x; }",face.background,face.text,face.selection,face.text,face.text,face.disabled_text);
    g_autofree char *disclosures=outline?outline_disclosures(widget):NULL;
    g_autofree char *css=g_strconcat(rules,disclosures,NULL);
    GtkCssProvider *provider=gtk_css_provider_new();
#if GTK_MAJOR_VERSION >= 4
    gtk_css_provider_load_from_string(provider,css);
    gtk_style_context_add_provider_for_display(display,GTK_STYLE_PROVIDER(provider),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION+1);
#else
    if (!gtk_css_provider_load_from_data(provider,css,-1,NULL)) {
      g_object_unref(provider);
      return;
    }
    gtk_style_context_add_provider_for_screen(display,GTK_STYLE_PROVIDER(provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION+1);
#endif
    g_object_set_data_full(G_OBJECT(display),provider_key,provider,g_object_unref);
  }
#if GTK_MAJOR_VERSION >= 4
  gtk_widget_add_css_class(widget,style_class);
#else
  GtkStyleContext *context=gtk_widget_get_style_context(widget);
  if (outline && !gtk_style_context_has_class(context,style_class))
    g_signal_connect(widget,"key-press-event",G_CALLBACK(outline_key),NULL);
  gtk_style_context_add_class(context,style_class);
#endif
}
