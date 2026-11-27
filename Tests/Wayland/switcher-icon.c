/* Switcher TIFF selection regression. SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdlib.h>
#include <unistd.h>
#include "switcher-icon.h"

static void write_representation(TIFF *file, uint32_t width, uint32_t height)
{
  uint16_t alpha = EXTRASAMPLE_UNASSALPHA;
  TIFFSetField(file, TIFFTAG_IMAGEWIDTH, width);
  TIFFSetField(file, TIFFTAG_IMAGELENGTH, height);
  TIFFSetField(file, TIFFTAG_BITSPERSAMPLE, 8);
  TIFFSetField(file, TIFFTAG_SAMPLESPERPIXEL, 4);
  TIFFSetField(file, TIFFTAG_EXTRASAMPLES, 1, &alpha);
  TIFFSetField(file, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
  TIFFSetField(file, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
  TIFFSetField(file, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);

  uint8_t row[width * 4];
  for (uint32_t x = 0; x < width; ++x) {
    row[x * 4] = 100;
    row[x * 4 + 1] = 40;
    row[x * 4 + 2] = 200;
    row[x * 4 + 3] = 128;
  }
  for (uint32_t y = 0; y < height; ++y)
    assert(TIFFWriteScanline(file, row, y, 0) == 1);
  assert(TIFFWriteDirectory(file));
}

static void expect(const char *path, int target, int width, int height)
{
  cairo_surface_t *image = switcher_tiff_image(path, target);
  assert(image && cairo_image_surface_get_width(image) == width &&
    cairo_image_surface_get_height(image) == height);
  const uint32_t *pixels = (const uint32_t *)cairo_image_surface_get_data(image);
  assert(pixels[0] == 0x80321464u);
  cairo_surface_destroy(image);
}

int main(void)
{
  char path[] = "/tmp/nextspace-switcher-icon-XXXXXX";
  int fd = mkstemp(path);
  assert(fd >= 0);
  TIFF *file = TIFFFdOpen(fd, path, "w");
  assert(file);
  write_representation(file, 24, 32);
  write_representation(file, 384, 384);
  write_representation(file, 72, 96);
  write_representation(file, 48, 64);
  TIFFClose(file);

  expect(path, 32, 24, 32);
  expect(path, 33, 24, 32);
  expect(path, 55, 48, 64);
  expect(path, 80, 48, 64);
  expect(path, 81, 72, 96);
  expect(path, 200, 72, 96);
  cairo_surface_t *source = switcher_tiff_image(path, 110);
  cairo_surface_t *fitted = switcher_fit_icon(source, 110);
  assert(fitted && fitted == source && cairo_image_surface_get_width(fitted) == 72 &&
    cairo_image_surface_get_height(fitted) == 96);
  cairo_surface_destroy(fitted);
  fitted = switcher_fit_icon(switcher_tiff_image(path, 86), 86);
  assert(fitted && cairo_image_surface_get_width(fitted) == 65 &&
    cairo_image_surface_get_height(fitted) == 86);
  cairo_surface_destroy(fitted);
  unlink(path);

  GdkPixbuf *pixbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 1, 1);
  gdk_pixbuf_fill(pixbuf, 0x6428c880u);
  cairo_surface_t *image = switcher_pixbuf_image(pixbuf);
  assert(image && cairo_image_surface_get_width(image) == 1);
  const uint32_t *pixels = (const uint32_t *)cairo_image_surface_get_data(image);
  assert(pixels[0] == 0x80321464u);
  cairo_surface_destroy(image);
  g_object_unref(pixbuf);
}
