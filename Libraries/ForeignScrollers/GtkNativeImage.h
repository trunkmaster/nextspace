/* Capture a GNUstep control at the toolkit's requested resolution.
 * GPL-2.0-or-later. */
#pragma once
#include "../NativeUI/NativeUI.h"
#include <gtk/gtk.h>

static inline GdkPixbuf *nextspace_gtk_control_image(NXSControl *control,
    const NXSControlConfig *config,int scale)
{
  if (!nxs_control_sync(control,config)) return NULL;
  NXSBitmap bitmap=nxs_control_draw(control,scale);
  if (!bitmap.pixels) return NULL;
  cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)bitmap.pixels,
      CAIRO_FORMAT_ARGB32,bitmap.width,bitmap.height,bitmap.stride);
  GdkPixbuf *image=gdk_pixbuf_get_from_surface(surface,0,0,bitmap.width,bitmap.height);
  cairo_surface_destroy(surface);
  return image;
}

#if GTK_MAJOR_VERSION >= 4
static inline char *nextspace_gtk_control_png(NXSControl *control,
    const NXSControlConfig *config,int scale,const NXSRect *part)
{
  g_autoptr(GdkPixbuf) image=nextspace_gtk_control_image(control,config,scale);
  g_autoptr(GdkPixbuf) crop=NULL;
  if (!image) return NULL;
  if (part) {
    int x=part->x*scale,y=part->y*scale,w=part->width*scale,h=part->height*scale;
    if (x<0 || y<0 || w<1 || h<1 || x+w>gdk_pixbuf_get_width(image) ||
        y+h>gdk_pixbuf_get_height(image)) return NULL;
    crop=gdk_pixbuf_new_subpixbuf(image,x,y,w,h);
  }
  g_autofree char *png=NULL;
  gsize length=0;
  if (!gdk_pixbuf_save_to_buffer(crop?crop:image,&png,&length,"png",NULL,NULL)) return NULL;
  return g_base64_encode((const guchar *)png,length);
}

static inline char *nextspace_gtk_css_image(NXSControl *control,const NXSControlConfig *config,
                                            const NXSRect *part)
{
  g_autofree char *normal=nextspace_gtk_control_png(control,config,1,part);
  g_autofree char *high=nextspace_gtk_control_png(control,config,2,part);
  if (!normal || !high) return NULL;
  return g_strdup_printf("-gtk-scaled(url(\"data:image/png;base64,%s\"),"
                         "url(\"data:image/png;base64,%s\"))",normal,high);
}
#endif
