/* Mirror single-line field state into the GNUstep field editor. GPL-2.0-or-later. */
#pragma once
#include "../NativeUI/NativeUI.h"
#include <gtk/gtk.h>

#if GTK_MAJOR_VERSION >= 4
static inline GtkWidget *nextspace_gtk4_entry_delegate(GtkWidget *field)
{
  if (!GTK_IS_EDITABLE(field) || GTK_IS_SPIN_BUTTON(field) || GTK_IS_EDITABLE_LABEL(field))
    return NULL;
  GtkEditable *delegate=gtk_editable_get_delegate(GTK_EDITABLE(field));
  if (!GTK_IS_TEXT(delegate) || gtk_widget_get_parent(GTK_WIDGET(delegate))!=field)
    return NULL;
  return GTK_WIDGET(delegate);
}
#endif

/* GTK positions count characters. NSString positions count UTF-16 units. */
static inline guint64 nextspace_entry_utf16_units(const char *text,int count)
{
  guint64 units=0;
  for (;count>0 && *text;count--,text=g_utf8_next_char(text))
    units+=g_utf8_get_char(text)>0xffff ? 2 : 1;
  return units;
}

static inline gboolean nextspace_gtk_sync_entry_text(NXSControl *native,GtkEditable *editable,
    const char *text,const char *placeholder,gboolean focused)
{
  int start,end;
  if (!gtk_editable_get_selection_bounds(editable,&start,&end))
    start=end=gtk_editable_get_position(editable);
  guint64 first=nextspace_entry_utf16_units(text,start);
  NXSTextModel model={.size=sizeof(model),.text=text,.selection_start=first,
                      .selection_length=nextspace_entry_utf16_units(g_utf8_offset_to_pointer(text,start),end-start),
                      .editable=gtk_editable_get_editable(editable)};
  if (nxs_control_focused(native)!=focused)
    nxs_control_focus(native,focused);
  nxs_control_text_placeholder(native,placeholder);
  return nxs_control_text_sync(native,&model);
}
