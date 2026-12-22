// SPDX-License-Identifier: MIT
//
// A small CPU ray-traced street scene with exact guides: colour, hardware depth and
// screen-space motion vectors for a moving camera, so the DLSS 5 pass can be fed a real
// temporal sequence without a game. Conventions match what the helper expects from the
// game (research/dlss5-helper.md, "Inputs"):
//  - colour is display-encoded (sRGB) SDR in [0,1];
//  - depth is z/w of a D3D-style left-handed projection, 0 at the near plane, 1 at far;
//  - motion is previous minus current position, in pixels, +x right, +y down, without
//    jitter;
//  - the sample of pixel (x, y) is taken at (x + 0.5 - jitterX, y + 0.5 - jitterY).

#pragma once

#include <cstdint>
#include <vector>

namespace synthetic {

struct Frame {
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<float> color;   // RGBA
  std::vector<float> depth;   // 1 channel
  std::vector<float> motion;  // RG
  std::vector<float> linear;  // RGBA, the scene's linear values before ToneMap (DLAA's HDR input)
};

// frame is the index along the camera path; jitter is in pixels.
void Render(uint32_t width, uint32_t height, int frame, float jitterX, float jitterY, Frame* out);

// The camera of a frame: position, right, up, forward; vertical field of view as tan(half).
struct View {
  float position[3], right[3], up[3], forward[3];
  float tanHalf, nearZ, farZ;
};
View ViewAt(int frame);

// Another way through the scene, at an even speed: 0 the usual one, 1 still, 2 turning, 3 sideways,
// 4 turning by a fifth of a pixel in each frame; 5 still and 6 sideways, with somebody walking by.
void SetPath(int path);

// The two boxes of the one who walks by, body and arm: lowest and highest corner of each.
void WalkerAt(int frame, float corners[12]);

// Halton (2, 3) sample minus 0.5, the jitter sequence Remix and the DLSS samples use.
void HaltonJitter(int index, float* x, float* y);

// The tone map from linear to colour (ACES fit, then sRGB encoding).
float ToneMapValue(float linear);

}  // namespace synthetic
