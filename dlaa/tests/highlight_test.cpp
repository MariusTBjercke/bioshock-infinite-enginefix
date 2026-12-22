// How much light of small, very bright lamps is left after DLAA, for different exposures given to DLSS.
//
//   highlight-test.exe <dir with nvngx_dlss.dll> <dir for the log>
//
// Rows of round lamps of different size and strength on a dark wall, and thin dark bars before a bright
// sky for the edges. The picture is a plain point sample at the jittered place, as the game draws it.
// "light" is the light of a row after DLAA divided by the same row averaged over many samples; the
// average over time without DLAA is 1. "after tone" is the same after the game's tone mapping.

#include <windows.h>
#include <DirectXPackedVector.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/d3d12_util.h"
#include "../src/log.h"
#include "../src/ngx_d3d12.h"
#include "../src/ngx_trust.h"
#include "../src/sr_d3d12.h"
#include "synthetic_scene.h"

using namespace dsf_dlss5;
using DirectX::PackedVector::XMConvertFloatToHalf;
using DirectX::PackedVector::XMConvertHalfToFloat;

namespace {

constexpr int kWidth = 960, kHeight = 540, kFrames = 64, kRowHeight = 40;
constexpr float kWall = 0.05f, kSky = 0.6f, kSpacing = 12.37f;
constexpr int kRows = 9;
constexpr float kRadius[3] = {0.7f, 1.5f, 3.0f}, kPower[3] = {2, 8, 20};

float Scene(float x, float y) {
  const int row = static_cast<int>(std::floor(y / kRowHeight));
  if (row >= 0 && row < kRows) {
    const float r = kRadius[row / 3];
    const float dx = x - (std::floor(x / kSpacing) + 0.5f) * kSpacing, dy = y - (row + 0.5f) * kRowHeight;
    return dx * dx + dy * dy < r * r ? kPower[row % 3] : kWall;
  }
  const float u = x + 0.21f * y;   // leaning bars, 1.3 pixels wide
  return u - std::floor(u / 9.0f) * 9.0f < 1.3f ? 0.02f : kSky;
}

// The game's curve, with the exposure of an outdoor scene.
float Tone(float c) { c *= 2.0f; return std::fmin(1.0f, 1.035f * c / (c + 0.187f)); }

struct Way { const char* name; bool automatic; float exposure, scale; };

}  // namespace

int wmain(int argc, wchar_t** argv) {
  SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS);
  if (argc < 3) return 2;
  OpenLogFile((std::wstring(argv[2]) + L"\\highlight-test.log").c_str());
  VerifiedRuntime runtime;
  std::string error;
  if (!runtime.Verify(std::wstring(argv[1]) + L"\\nvngx_dlss.dll", kDlssRuntime, {}, &error)) { Log("%s", error.c_str()); return 3; }
  Gpu gpu;
  NgxD3D12 ngx;
  SrD3D12 sr;
  if (!gpu.Create(LUID{}, &error) || !ngx.Initialize(gpu.Device(), runtime.Directory(), argv[2], false) || !sr.Initialize(ngx, runtime)) return 6;

  const auto kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
  const auto kWrite = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
  auto color = gpu.CreateTexture(kWidth, kHeight, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D12_RESOURCE_FLAG_NONE, kRead);
  auto output = gpu.CreateTexture(kWidth, kHeight, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, kWrite);
  auto depth = gpu.CreateTexture(kWidth, kHeight, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_NONE, kRead);
  auto motion = gpu.CreateTexture(kWidth, kHeight, DXGI_FORMAT_R16G16_FLOAT, D3D12_RESOURCE_FLAG_NONE, kRead);
  auto exposure = gpu.CreateTexture(1, 1, DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_FLAG_NONE, kRead);
  if (!color || !output || !depth || !motion || !exposure) return 5;

  const size_t n = static_cast<size_t>(kWidth) * kHeight;
  std::vector<float> flat(n, 0.99f);
  std::vector<uint16_t> pixels(n * 4), vectors(n * 2);
  const Way ways[] = {{"automatic", true, 1, 1},       {"automatic, scale 0.25", true, 1, 0.25f}, {"automatic, scale 0.05", true, 1, 0.05f},
                      {"fixed 4", false, 4, 1},        {"fixed 1", false, 1, 1},                  {"fixed 0.25", false, 0.25f, 1},
                      {"fixed 0.1", false, 0.1f, 1},   {"fixed 0.03", false, 0.03f, 1},           {"fixed 0.01", false, 0.01f, 1}};
  auto put = [&](ID3D12GraphicsCommandList* list, ID3D12Resource* t, const void* data, uint32_t size) {
    Gpu::Transition(list, t, kRead, D3D12_RESOURCE_STATE_COPY_DEST);
    gpu.Upload(t, data, size);
    Gpu::Transition(list, t, D3D12_RESOURCE_STATE_COPY_DEST, kRead);
  };

  for (int moving = 0; moving < 2; ++moving) {
    const float speed = moving ? 0.37f : 0.0f;   // pixels a frame to the right
    std::vector<float> truth(n, 0.0f);
    for (int y = 0; y < kHeight; ++y)
      for (int x = 0; x < kWidth; ++x)
        for (int s = 0; s < 256; ++s)
          truth[y * kWidth + x] += Scene(x + (s % 16 + 0.5f) / 16 - speed * (kFrames - 1), y + (s / 16 + 0.5f) / 16) / 256;
    Log("%s; light left for radius 0.7, 1.5 and 3 pixels, each with strength 2, 8 and 20", moving ? "moving" : "still");
    for (const Way& w : ways) {
      ID3D12GraphicsCommandList* list = gpu.Begin();
      put(list, depth.Get(), flat.data(), 4);
      for (size_t i = 0; i < n; ++i) { vectors[i * 2] = XMConvertFloatToHalf(-speed); vectors[i * 2 + 1] = 0; }
      put(list, motion.Get(), vectors.data(), 4);
      put(list, exposure.Get(), &w.exposure, 4);
      if (!sr.CreateFeature(list, kWidth, kHeight, 0, 0, 0, 0, false, w.automatic) || !gpu.SubmitAndWait()) return 7;
      std::vector<float> now(n), before;
      double shimmer[2] = {};
      int steps = 0;
      for (int f = 0; f < kFrames; ++f) {
        SrSettings s;
        synthetic::HaltonJitter(f % 16, &s.jitter[0], &s.jitter[1]);
        for (int y = 0; y < kHeight; ++y)
          for (int x = 0; x < kWidth; ++x) {
            uint16_t* p = &pixels[(static_cast<size_t>(y) * kWidth + x) * 4];
            p[0] = p[1] = p[2] = XMConvertFloatToHalf(Scene(x + 0.5f - s.jitter[0] - speed * f, y + 0.5f - s.jitter[1]));
            p[3] = XMConvertFloatToHalf(1.0f);
          }
        s.reset = f == 0;
        s.exposureScale = w.scale;
        s.exposure = w.automatic ? nullptr : exposure.Get();
        list = gpu.Begin();
        put(list, color.Get(), pixels.data(), 8);
        const bool done = sr.Evaluate(list, {color.Get(), output.Get(), motion.Get(), depth.Get()}, s);
        if (!gpu.SubmitAndWait() || !done) { Log("frame %d: %s", f, sr.LastError().c_str()); return 8; }
        if (f < kFrames - 16) continue;
        std::vector<uint8_t> raw;
        list = gpu.Begin();
        Gpu::Transition(list, output.Get(), kWrite, D3D12_RESOURCE_STATE_COPY_SOURCE);
        if (!gpu.SubmitAndWait() || !gpu.Readback(output.Get(), 8, &raw)) return 8;
        list = gpu.Begin();
        Gpu::Transition(list, output.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, kWrite);
        gpu.SubmitAndWait();
        const uint16_t* h = reinterpret_cast<const uint16_t*>(raw.data());
        for (size_t i = 0; i < n; ++i) now[i] = XMConvertHalfToFloat(h[i * 4]);
        if (!before.empty() && !moving) {
          for (size_t i = 0; i < n; ++i) shimmer[i >= static_cast<size_t>(kRows) * kRowHeight * kWidth] += std::fabs(Tone(now[i]) - Tone(before[i]));
          ++steps;
        }
        before = now;
      }
      char line[400];
      int at = 0;
      double toned[2] = {}, edges = 0;
      for (int row = 0; row < kRows; ++row) {
        double got = 0, want = 0;
        for (int y = row * kRowHeight; y < (row + 1) * kRowHeight; ++y)
          for (int x = 40; x < kWidth - 40; ++x) {
            const size_t i = static_cast<size_t>(y) * kWidth + x;
            got += now[i] - kWall;
            want += truth[i] - kWall;
            toned[0] += Tone(now[i]) - Tone(kWall);
            toned[1] += Tone(truth[i]) - Tone(kWall);
          }
        at += sprintf_s(line + at, sizeof line - at, "%s%.2f", row % 3 ? " " : "  ", got / want);
      }
      size_t count = 0;
      for (int y = kRows * kRowHeight + 8; y < kHeight - 8; ++y)
        for (int x = 40; x < kWidth - 40; ++x, ++count) {
          const size_t i = static_cast<size_t>(y) * kWidth + x;
          edges += std::fabs(Tone(now[i]) - Tone(truth[i]));
        }
      const double all = static_cast<double>(kWidth) * kHeight * (steps ? steps : 1) / 255;
      Log("%-22s %s | after tone %.2f | bars: error %.2f/255 | change a frame: lamps %.3f, bars %.3f", w.name, line, toned[0] / toned[1],
          edges / count * 255, shimmer[0] / all, shimmer[1] / all);
      sr.ReleaseFeature();
    }
  }
  sr.Shutdown();
  ngx.Shutdown();
  return 0;
}
