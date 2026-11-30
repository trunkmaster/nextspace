/* Multi-resolution application artwork. SPDX-License-Identifier: MIT */
#pragma once

#include <cairo.h>
#include <gdk/gdk.h>
#include <stdint.h>
#include <tiffio.h>

static cairo_surface_t *switcher_pixbuf_image(GdkPixbuf *pixbuf)
{
  if (!pixbuf) return NULL;
  /* GDK supplies an image surface as the pattern source. Retain it directly
     so the displayless compositor does not draw a second bitmap. */
  cairo_surface_t *target = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 0, 0);
  cairo_t *cr = cairo_create(target);
  cairo_surface_destroy(target);
  gdk_cairo_set_source_pixbuf(cr, pixbuf, 0, 0);
  cairo_surface_t *image = NULL;
  if (cairo_pattern_get_surface(cairo_get_source(cr), &image) == CAIRO_STATUS_SUCCESS)
    cairo_surface_reference(image);
  cairo_destroy(cr);
  return image;
}

static cairo_surface_t *switcher_tiff_image(const char *path, uint32_t target)
{
  TIFF *file = TIFFOpen(path, "r");
  if (!file) return NULL;

  uint32_t best = 0, distance = UINT32_MAX, width = 0, height = 0;
  tdir_t directory = 0;
  do {
    uint32_t w, h;
    if (!TIFFGetField(file, TIFFTAG_IMAGEWIDTH, &w) ||
        !TIFFGetField(file, TIFFTAG_IMAGELENGTH, &h) || !w || !h) continue;
    uint32_t size = w > h ? w : h;
    if (size > 4096) continue;
    uint32_t delta = size > target ? size - target : target - size;
    /* A distant larger page costs more to decode with little visual gain. */
    if (delta < distance || (delta == distance && size < best)) {
      best = size;
      distance = delta;
      width = w;
      height = h;
      directory = TIFFCurrentDirectory(file);
      if (!delta) break;
    }
  } while (TIFFReadDirectory(file));

  cairo_surface_t *image = NULL;
  if (best && TIFFSetDirectory(file, directory)) {
    image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    uint32_t *pixels = (uint32_t *)cairo_image_surface_get_data(image);
    if (cairo_surface_status(image) != CAIRO_STATUS_SUCCESS ||
        !TIFFReadRGBAImageOriented(file, width, height, pixels, ORIENTATION_TOPLEFT, 1)) {
      cairo_surface_destroy(image);
      image = NULL;
    } else {
      /* libtiff gives premultiplied ABGR words. Cairo uses premultiplied ARGB. */
      for (uint32_t i = 0; i < width * height; ++i) {
        uint32_t pixel = pixels[i];
        pixels[i] = (pixel & 0xff00ff00u) |
          ((pixel & 0x000000ffu) << 16) | ((pixel & 0x00ff0000u) >> 16);
      }
      cairo_surface_mark_dirty(image);
    }
  }
  TIFFClose(file);
  return image;
}

/* Cap the cached bitmap at the draw size without enlarging the source. */
static cairo_surface_t *switcher_fit_icon(cairo_surface_t *source, int size)
{
  if (!source) return NULL;
  if (cairo_surface_status(source) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(source);
    return NULL;
  }
  int w = cairo_image_surface_get_width(source), h = cairo_image_surface_get_height(source);
  int edge = w > h ? w : h;
  if (edge <= size) return source;
  int width = (int)(((int64_t)w * size + edge / 2) / edge);
  int height = (int)(((int64_t)h * size + edge / 2) / edge);
  if (!width) width = 1;
  if (!height) height = 1;

  cairo_surface_t *image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
  cairo_t *cr = cairo_create(image);
  cairo_scale(cr, (double)width / w, (double)height / h);
  cairo_set_source_surface(cr, source, 0, 0);
  cairo_paint(cr);
  cairo_destroy(cr);
  cairo_surface_destroy(source);
  if (cairo_surface_status(image) == CAIRO_STATUS_SUCCESS) return image;
  cairo_surface_destroy(image);
  return NULL;
}
