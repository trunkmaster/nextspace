/* One shared window-shadow renderer for server-decorated applications. MIT. */
enum { WINDOW_SHADOW_MARGIN = 16, WINDOW_SHADOW_TILE = 64 };
enum { SHADOW_CACHE_BYTES = 512 * 1024, SHADOW_MASK_BYTES = 128 * 1024 };

struct window_shadow_mask {
  struct wl_list link;
  struct wlr_fbox crop;
  int width, height;
  pixman_image_t *image;
  size_t bytes;
};

static void window_shadow_evict_mask(struct decoration_buffer *buffer)
{
  struct window_shadow_mask *mask = wl_container_of(buffer->shadow_masks.prev, mask, link);
  wl_list_remove(&mask->link);
  buffer->shadow_mask_bytes -= mask->bytes;
  pixman_image_unref(mask->image);
  free(mask);
}

static void window_shadow_drop_masks(struct decoration_buffer *buffer)
{
  while (!wl_list_empty(&buffer->shadow_masks)) window_shadow_evict_mask(buffer);
}

static pixman_image_t *window_shadow_mask(struct decoration_buffer *buffer, pixman_image_t *source,
    const struct wlr_fbox *crop, int width, int height)
{
  struct window_shadow_mask *mask;
  wl_list_for_each(mask, &buffer->shadow_masks, link) {
    if (mask->width == width && mask->height == height && wlr_fbox_equal(&mask->crop, crop)) {
      wl_list_remove(&mask->link);
      wl_list_insert(&buffer->shadow_masks, &mask->link);
      return mask->image;
    }
  }

  mask = calloc(1, sizeof(*mask));
  if (!mask) return NULL;
  mask->image = pixman_image_create_bits_no_clear(PIXMAN_a8, width, height, NULL, 0);
  if (!mask->image) { free(mask); return NULL; }
  /* Match the stock Pixman pass's fixed-point sampling of the cropped strip. */
  struct pixman_transform transform;
  pixman_transform_init_scale(&transform, pixman_double_to_fixed(crop->width / width),
    pixman_double_to_fixed(crop->height / height));
  pixman_transform_translate(&transform, NULL, pixman_int_to_fixed(crop->x), pixman_int_to_fixed(crop->y));
  if (!pixman_image_set_transform(source, &transform)) {
    pixman_image_unref(mask->image);
    free(mask);
    return NULL;
  }
  pixman_image_set_filter(source, PIXMAN_FILTER_BILINEAR, NULL, 0);
  pixman_image_composite32(PIXMAN_OP_SRC, source, NULL, mask->image, 0, 0, 0, 0, 0, 0, width, height);
  pixman_image_set_transform(source, NULL);
  mask->crop = *crop;
  mask->width = width;
  mask->height = height;
  mask->bytes = (size_t)pixman_image_get_stride(mask->image) * height;
  while (buffer->shadow_mask_bytes + mask->bytes > SHADOW_CACHE_BYTES) window_shadow_evict_mask(buffer);
  buffer->shadow_mask_bytes += mask->bytes;
  wl_list_insert(&buffer->shadow_masks, &mask->link);
  return mask->image;
}

struct window_shadow_renderer {
  struct wlr_renderer base;
  struct wlr_renderer *pixman;
  struct nextspace_server *server;
  pixman_image_t *black;
};

struct window_shadow_pass {
  struct wlr_render_pass base;
  struct wlr_render_pass *pixman;
  struct window_shadow_renderer *renderer;
  pixman_image_t *destination;
};

static bool window_shadow_pass_submit(struct wlr_render_pass *pass)
{
  struct window_shadow_pass *shadow = wl_container_of(pass, shadow, base);
  bool submitted = wlr_render_pass_submit(shadow->pixman);
  free(shadow);
  return submitted;
}

static void window_shadow_pass_rect(struct wlr_render_pass *pass,
    const struct wlr_render_rect_options *options)
{
  struct window_shadow_pass *shadow = wl_container_of(pass, shadow, base);
  wlr_render_pass_add_rect(shadow->pixman, options);
}

static pixman_image_t *window_shadow_pass_mask(struct window_shadow_pass *pass,
    const struct wlr_render_texture_options *options)
{
  const struct wlr_fbox *crop = &options->src_box;
  const struct wlr_box *box = &options->dst_box;
  if ((crop->width != 1 && crop->height != 1) ||
      (crop->width == box->width && crop->height == box->height) ||
      options->transform != WL_OUTPUT_TRANSFORM_NORMAL ||
      options->blend_mode != WLR_RENDER_BLEND_MODE_PREMULTIPLIED ||
      options->filter_mode != WLR_SCALE_FILTER_BILINEAR ||
      (options->alpha && *options->alpha != 1) ||
      box->width <= 0 || box->height <= 0 ||
      (size_t)box->height > SHADOW_MASK_BYTES / (((size_t)box->width + 3) & ~(size_t)3) ||
      !wlr_texture_is_pixman(options->texture)) return NULL;

  pixman_image_t *source = wlr_pixman_texture_get_image(options->texture);
  if (pixman_image_get_format(source) != PIXMAN_a8r8g8b8) return NULL;
  const void *pixels = pixman_image_get_data(source);
  struct decoration_buffer *buffer;
  wl_list_for_each(buffer, &pass->renderer->server->shadow_buffers, shadow_link) {
    if (pixels == cairo_image_surface_get_data(buffer->image))
      return window_shadow_mask(buffer, source, crop, box->width, box->height);
  }
  return NULL;
}

static void window_shadow_pass_texture(struct wlr_render_pass *pass,
    const struct wlr_render_texture_options *options)
{
  struct window_shadow_pass *shadow = wl_container_of(pass, shadow, base);
  pixman_image_t *mask = window_shadow_pass_mask(shadow, options);
  if (!mask) { wlr_render_pass_add_texture(shadow->pixman, options); return; }
  const struct wlr_box *box = &options->dst_box;
  pixman_image_set_clip_region32(shadow->destination, (pixman_region32_t *)options->clip);
  pixman_image_composite32(PIXMAN_OP_OVER, shadow->renderer->black, mask, shadow->destination,
    0, 0, 0, 0, box->x, box->y, box->width, box->height);
  pixman_image_set_clip_region32(shadow->destination, NULL);
}

static const struct wlr_render_pass_impl window_shadow_pass_impl = {
  .submit = window_shadow_pass_submit,
  .add_texture = window_shadow_pass_texture,
  .add_rect = window_shadow_pass_rect,
};

static struct wlr_render_pass *window_shadow_begin_pass(struct wlr_renderer *renderer,
    struct wlr_buffer *buffer, const struct wlr_buffer_pass_options *options)
{
  struct window_shadow_renderer *shadow = wl_container_of(renderer, shadow, base);
  struct wlr_render_pass *pass = wlr_renderer_begin_buffer_pass(shadow->pixman, buffer, options);
  if (!pass || wl_list_empty(&shadow->server->shadow_buffers)) return pass;
  pixman_image_t *destination = wlr_pixman_renderer_get_buffer_image(shadow->pixman, buffer);
  if (!destination) return pass;
  pixman_format_code_t format = pixman_image_get_format(destination);
  if (format != PIXMAN_x8r8g8b8 && format != PIXMAN_a8r8g8b8) return pass;
  struct window_shadow_pass *wrapped = calloc(1, sizeof(*wrapped));
  if (!wrapped) return pass;
  wrapped->pixman = pass;
  wrapped->renderer = shadow;
  wrapped->destination = destination;
  wlr_render_pass_init(&wrapped->base, &window_shadow_pass_impl);
  return &wrapped->base;
}

static const struct wlr_drm_format_set *window_shadow_texture_formats(struct wlr_renderer *renderer,
    uint32_t caps)
{
  struct window_shadow_renderer *shadow = wl_container_of(renderer, shadow, base);
  return wlr_renderer_get_texture_formats(shadow->pixman, caps);
}

static const struct wlr_drm_format_set *window_shadow_render_formats(struct wlr_renderer *renderer)
{
  struct window_shadow_renderer *shadow = wl_container_of(renderer, shadow, base);
  return wlr_renderer_get_texture_formats(shadow->pixman, WLR_BUFFER_CAP_DATA_PTR);
}

static struct wlr_texture *window_shadow_texture(struct wlr_renderer *renderer, struct wlr_buffer *buffer)
{
  struct window_shadow_renderer *shadow = wl_container_of(renderer, shadow, base);
  return wlr_texture_from_buffer(shadow->pixman, buffer);
}

static void window_shadow_renderer_destroy(struct wlr_renderer *renderer)
{
  struct window_shadow_renderer *shadow = wl_container_of(renderer, shadow, base);
  pixman_image_unref(shadow->black);
  wlr_renderer_destroy(shadow->pixman);
  free(shadow);
}

static const struct wlr_renderer_impl window_shadow_renderer_impl = {
  .get_texture_formats = window_shadow_texture_formats,
  .get_render_formats = window_shadow_render_formats,
  .texture_from_buffer = window_shadow_texture,
  .begin_buffer_pass = window_shadow_begin_pass,
  .destroy = window_shadow_renderer_destroy,
};

/* Keep the stock scene graph, damage and Pixman renderer. At its render-pass
 * boundary, draw our immutable black strips with their cached alpha masks. */
static struct wlr_renderer *window_shadow_renderer(struct nextspace_server *server,
    struct wlr_renderer *renderer)
{
  if (!wlr_renderer_is_pixman(renderer)) return renderer;
  struct window_shadow_renderer *shadow = calloc(1, sizeof(*shadow));
  if (!shadow) return renderer;
  shadow->black = pixman_image_create_solid_fill(&(pixman_color_t){.alpha = UINT16_MAX});
  if (!shadow->black) { free(shadow); return renderer; }
  shadow->server = server;
  shadow->pixman = renderer;
  wlr_renderer_init(&shadow->base, &window_shadow_renderer_impl, renderer->render_buffer_caps);
  return &shadow->base;
}

static bool window_shadow_accepts_input(struct wlr_scene_buffer *buffer,
    double *x, double *y)
{ (void)buffer; (void)x; (void)y; return false; }

static struct decoration_buffer *window_shadow_render(int scale)
{
  struct decoration_buffer *buffer = calloc(1, sizeof(*buffer));
  if (!buffer) return NULL;
  int pixels = ns_buffer_extent(WINDOW_SHADOW_TILE, scale);
  buffer->image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels, pixels);
  if (cairo_surface_status(buffer->image) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(buffer->image); free(buffer); return NULL;
  }
  double *coverage = malloc(2 * (size_t)pixels * sizeof(*coverage));
  if (!coverage) {
    cairo_surface_destroy(buffer->image); free(buffer); return NULL;
  }
  unsigned char *data = cairo_image_surface_get_data(buffer->image);
  int stride = cairo_image_surface_get_stride(buffer->image);
  double *horizontal = coverage + pixels;
  /* The Gaussian integral is separable for a rectangle. Evaluate it once
   * in logical units, then stretch only its constant edges and center.
   * libc owns erf; there is no density table or per-application artwork. */
  const double sigma = 5, opacity = .35, divisor = sigma * M_SQRT2;
  for (int p = 0; p < pixels; p++) {
    double position = (p + .5) * 120. / scale;
    coverage[p] = .5 * (erf((position - 16) / divisor) - erf((position - 48) / divisor));
    horizontal[p] = 255 * opacity * coverage[p];
  }
  for (int y = 0; y < pixels; y++) {
    uint32_t *row = (uint32_t *)(data + y * stride);
    for (int x = 0; x < pixels; x++) {
      double alpha = horizontal[x] * coverage[y];
      /* Keep the half-alpha bit to round nonnegative values up on ties. */
      uint32_t doubled = (uint32_t)(2 * alpha);
      row[x] = ((doubled + 1) / 2) << 24;
    }
  }
  free(coverage);
  cairo_surface_mark_dirty(buffer->image);
  wlr_buffer_init(&buffer->base, &decoration_buffer_impl, pixels, pixels);
  return buffer;
}

static struct decoration_buffer *window_shadow_buffer(struct nextspace_server *server, int scale)
{
  struct decoration_buffer *buffer;
  wl_list_for_each(buffer, &server->shadow_buffers, shadow_link) {
    if (buffer->shadow_scale == scale) {
      wlr_buffer_lock(&buffer->base);
      return buffer;
    }
  }
  buffer = window_shadow_render(scale);
  if (!buffer) return NULL;
  buffer->shadow_scale = scale;
  wl_list_insert(&server->shadow_buffers, &buffer->shadow_link);
  wl_list_init(&buffer->shadow_masks);
  /* Scene nodes own the buffer. The list only indexes live buffers. */
  wlr_buffer_lock(&buffer->base);
  wlr_buffer_drop(&buffer->base);
  return buffer;
}

static void window_shadow_update(struct nextspace_decoration *frame,
    int width, int height, int scale)
{
  struct nextspace_toplevel *view = frame->view;
  bool visible = !view->fullscreen && !view->maximized && width > 0 && height > 0;
  if (!visible) {
    if (frame->shadow_visible) {
      for (int n = 0; n < 9; n++) wlr_scene_node_set_enabled(&frame->shadow[n]->node, false);
      frame->shadow_visible = false;
    }
    return;
  }
  if (frame->shadow_visible && frame->shadow_width == width &&
      frame->shadow_height == height && frame->shadow_scale == scale) return;
  if (frame->shadow_scale != scale) {
    struct decoration_buffer *buffer = window_shadow_buffer(view->server, scale);
    if (!buffer) {
      for (int n = 0; n < 9; n++) wlr_scene_node_set_enabled(&frame->shadow[n]->node, false);
      frame->shadow_visible = false;
      return;
    }
    for (int n = 0; n < 9; n++) wlr_scene_buffer_set_buffer(frame->shadow[n], &buffer->base);
    wlr_buffer_unlock(&buffer->base);
    frame->shadow_scale = scale;
  }
  int pixels = ns_buffer_extent(WINDOW_SHADOW_TILE, scale), middle = pixels / 2;
  double source[3] = {0, middle, middle + 1};
  double extent[3] = {middle, 1, pixels - middle - 1};
  int corner_x = width < 32 ? (width + 32) / 2 : 32;
  int corner_y = height < 32 ? (height + 32) / 2 : 32;
  int sizes_x[3] = {corner_x, width + 32 - 2 * corner_x, corner_x};
  int sizes_y[3] = {corner_y, height + 32 - 2 * corner_y, corner_y};
  int top = 3 - WINDOW_SHADOW_MARGIN;
  for (int row = 0; row < 3; row++) {
    int left = 3 - WINDOW_SHADOW_MARGIN;
    for (int col = 0; col < 3; col++) {
      struct wlr_scene_buffer *part = frame->shadow[row * 3 + col];
      struct wlr_fbox crop = {source[col], source[row], extent[col], extent[row]};
      wlr_scene_node_set_enabled(&part->node, sizes_x[col] > 0 && sizes_y[row] > 0);
      wlr_scene_buffer_set_source_box(part, &crop);
      wlr_scene_buffer_set_dest_size(part, sizes_x[col], sizes_y[row]);
      wlr_scene_node_set_position(&part->node, left, top);
      left += sizes_x[col];
    }
    top += sizes_y[row];
  }
  frame->shadow_width = width;
  frame->shadow_height = height;
  frame->shadow_visible = true;
}
