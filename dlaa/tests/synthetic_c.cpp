// The synthetic scene for the stand-in, which is C.
#include "synthetic_scene.h"
#include <cstring>

extern "C" void synthetic_view(int frame, float out[15]) {
  const synthetic::View v = synthetic::ViewAt(frame);
  static_assert(sizeof(v) == 15 * sizeof(float), "layout");
  std::memcpy(out, &v, sizeof(v));
}

// linear: 4 floats a pixel, depth: 1
extern "C" void synthetic_render(unsigned w, unsigned h, int frame, float jx, float jy, float* linear, float* depth) {
  static synthetic::Frame f;
  synthetic::Render(w, h, frame, jx, jy, &f);
  std::memcpy(linear, f.linear.data(), f.linear.size() * sizeof(float));
  std::memcpy(depth, f.depth.data(), f.depth.size() * sizeof(float));
}

extern "C" void synthetic_walker(int frame, float corners[12]) { synthetic::WalkerAt(frame, corners); }
extern "C" void synthetic_path(int path) { synthetic::SetPath(path); }
extern "C" float synthetic_tone(float linear) { return synthetic::ToneMapValue(linear); }
extern "C" void synthetic_jitter(int i, float* x, float* y) { synthetic::HaltonJitter(i, x, y); }
