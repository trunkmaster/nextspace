/* Check the native ramp through wlroots output color transforms. MIT. */
#include <assert.h>
#include "../../Applications/Compositor/src/output-gamma.h"

static void sample(const struct wlr_output_state *state, float input, float output[3])
{
  const float rgb[] = {input, input, input};
  wlr_color_transform_eval(state->color_transform, output, rgb);
}

static void expect(const struct wlr_output_state *state, float input, uint16_t r, uint16_t g, uint16_t b)
{
  float output[3];
  sample(state, input, output);
  assert(lroundf(output[0] * UINT16_MAX) == r);
  assert(lroundf(output[1] * UINT16_MAX) == g);
  assert(lroundf(output[2] * UINT16_MAX) == b);
}

int main(void)
{
  struct wlr_output_state state;
  wlr_output_state_init(&state);
  struct output_gamma identity = {1, 1, 1, 1};
  assert(!output_gamma_state(&state, 0, identity));
  assert(!output_gamma_state(&state, 1, identity));
  assert(!output_gamma_state(&state, 65537, identity));
  assert(!(state.committed & WLR_OUTPUT_STATE_COLOR_TRANSFORM));
  assert(output_gamma_state(&state, 5, identity));
  const uint16_t linear[] = {0, 16383, 32767, 49151, 65535};
  for (size_t i = 0; i < 5; i++) expect(&state, i / 4.f, linear[i], linear[i], linear[i]);
  assert(output_gamma_state(&state, 5, (struct output_gamma){0.5, 1, 2, 0.75}));
  expect(&state, 0, 0, 0, 0);
  expect(&state, 0.25, 24575, 12287, 3071);
  expect(&state, 1, 49151, 49151, 49151);

  struct wlr_color_transform *previous = state.color_transform;
  struct output_gamma invalid[] = {{NAN,1,1,1}, {1,INFINITY,1,1}, {1,1,0,1},
    {1,1,-1,1}, {1,1,11,1}, {1,1,1,-0.1}, {1,1,1,2.1}};
  for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
    assert(!output_gamma_state(&state, 5, invalid[i]));
    assert(state.color_transform == previous);
  }
  assert(output_gamma_state(&state, 257, (struct output_gamma){1,1,1,2}));
  expect(&state, 0, 0, 0, 0);
  expect(&state, 0.5, UINT16_MAX, UINT16_MAX, UINT16_MAX);
  float before[3] = {0};
  for (size_t i = 1; i < 257; i++) {
    float after[3];
    sample(&state, i / 256.f, after);
    for (size_t channel = 0; channel < 3; channel++) {
      assert(after[channel] >= before[channel]);
      before[channel] = after[channel];
    }
  }
  assert(output_gamma_state(&state, 257, (struct output_gamma){1,1,1,0}));
  for (size_t i = 0; i < 257; i++) expect(&state, i / 256.f, 0, 0, 0);
  wlr_output_state_finish(&state);
  return 0;
}
