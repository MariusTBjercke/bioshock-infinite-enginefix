// SPDX-License-Identifier: MIT
// A 32-bit stand-in for the game that measures what DLSS costs it: inputs stay on the GPU, nothing is
// read back while timing, and the process's address space is counted before and after.
//   bench.exe --helper <exe> --runtime <dir> --out <dir> [--render W H] [--output W H] [--quality N]
//             [--preset N] [--ldr] [--host-creates] [--frames N] [--check] [--interval ms]
// --check: still camera, compares the result with a supersampled reference at output size.
#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <DirectXPackedVector.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "dsf_dlss5_pipe.h"
#include "../src/image_io.h"
#include "synthetic_scene.h"
using Microsoft::WRL::ComPtr;
using namespace dsf_dlss5;
using DirectX::PackedVector::XMConvertFloatToHalf;
using DirectX::PackedVector::XMConvertHalfToFloat;
using Clock = std::chrono::steady_clock;

static double Ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }
static HANDLE H(uint64_t v) { return reinterpret_cast<HANDLE>(static_cast<uintptr_t>(v)); }
struct Space { double usedMb, largestFreeMb; };
static Space Measure() {
  MEMORY_BASIC_INFORMATION m; uint64_t p = 0, used = 0, largest = 0;
  while (p < 0xFFFF0000ull && VirtualQuery(reinterpret_cast<void*>(static_cast<uintptr_t>(p)), &m, sizeof m)) {
    if (m.State == MEM_FREE) largest = std::max<uint64_t>(largest, m.RegionSize); else used += m.RegionSize;
    p = reinterpret_cast<uintptr_t>(m.BaseAddress) + static_cast<uint64_t>(m.RegionSize);
  }
  return {used / 1048576.0, largest / 1048576.0};
}
static double Pct(std::vector<double> v, double p) { std::sort(v.begin(), v.end()); return v[static_cast<size_t>(p * (v.size() - 1))]; }
static std::wstring Full(const std::wstring& p) { wchar_t b[MAX_PATH]; GetFullPathNameW(p.c_str(), MAX_PATH, b, nullptr); return b; }

int wmain(int argc, wchar_t** argv) {
  std::wstring helper, runtime, out;
  uint32_t rw = 3840, rh = 2160, ow = 3840, oh = 2160, quality = 2; int preset = 11, frames = 600, interval = 0;
  bool ldr = false, host = false, check = false;
  for (int i = 1; i < argc; ++i) {
    std::wstring a = argv[i]; auto n = [&] { return std::wstring(++i < argc ? argv[i] : L"0"); };
    if (a == L"--helper") helper = Full(n()); else if (a == L"--runtime") runtime = Full(n()); else if (a == L"--out") out = Full(n());
    else if (a == L"--render") { rw = _wtoi(n().c_str()); rh = _wtoi(n().c_str()); }
    else if (a == L"--output") { ow = _wtoi(n().c_str()); oh = _wtoi(n().c_str()); }
    else if (a == L"--quality") quality = _wtoi(n().c_str()); else if (a == L"--preset") preset = _wtoi(n().c_str());
    else if (a == L"--frames") frames = _wtoi(n().c_str()); else if (a == L"--interval") interval = _wtoi(n().c_str());
    else if (a == L"--ldr") ldr = true; else if (a == L"--host-creates") host = true; else if (a == L"--check") check = true;
    else return 2;
  }
  CreateDirectoryW(out.c_str(), nullptr);
  ComPtr<IDXGIFactory1> factory; CreateDXGIFactory1(IID_PPV_ARGS(&factory));
  ComPtr<IDXGIAdapter1> adapter; DXGI_ADAPTER_DESC1 ad = {};
  for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) { adapter->GetDesc1(&ad); if (ad.VendorId == 0x10DE) break; adapter.Reset(); }
  if (!adapter) return 3;
  ComPtr<ID3D11Device> d0; ComPtr<ID3D11DeviceContext> c0;
  D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
  if (FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &d0, nullptr, &c0))) return 3;
  ComPtr<ID3D11Device5> dev; ComPtr<ID3D11DeviceContext4> ctx; d0.As(&dev); c0.As(&ctx);
  if (!dev || !ctx) { printf("no D3D11.4 fences\n"); return 3; }

  // Inputs, rendered once: a short loop of frames kept in GPU textures.
  const DXGI_FORMAT cf = ldr ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R16G16B16A16_FLOAT;
  const DXGI_FORMAT fmt[4] = {cf, cf, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16G16_FLOAT};
  const int kLoop = check ? 32 : 4;
  std::vector<ComPtr<ID3D11Texture2D>> src[4]; std::vector<float> jx(kLoop), jy(kLoop);
  auto tex = [&](uint32_t w, uint32_t h, DXGI_FORMAT f, UINT bind, UINT misc, D3D11_USAGE u, UINT cpu, const void* data, UINT pitch) {
    D3D11_TEXTURE2D_DESC d = {w, h, 1, 1, f, {1, 0}, u, bind, cpu, misc}; D3D11_SUBRESOURCE_DATA s = {data, pitch, 0};
    ComPtr<ID3D11Texture2D> t; dev->CreateTexture2D(&d, data ? &s : nullptr, &t); return t; };
  for (int i = 0; i < kLoop; ++i) {
    synthetic::HaltonJitter(i, &jx[i], &jy[i]); synthetic::Frame s; synthetic::Render(rw, rh, check ? 10 : i, jx[i], jy[i], &s);
    if (check) std::fill(s.motion.begin(), s.motion.end(), 0.0f);
    std::vector<uint16_t> half(s.linear.size()), mv(s.motion.size()); std::vector<uint8_t> bytes(s.color.size());
    for (size_t k = 0; k < half.size(); ++k) { half[k] = XMConvertFloatToHalf(s.linear[k]); bytes[k] = (uint8_t)std::lround(std::clamp(s.color[k], 0.f, 1.f) * 255); }
    for (size_t k = 0; k < mv.size(); ++k) mv[k] = XMConvertFloatToHalf(s.motion[k]);
    src[0].push_back(tex(rw, rh, cf, D3D11_BIND_SHADER_RESOURCE, 0, D3D11_USAGE_DEFAULT, 0, ldr ? (void*)bytes.data() : (void*)half.data(), rw * (ldr ? 4 : 8)));
    src[2].push_back(tex(rw, rh, fmt[2], D3D11_BIND_SHADER_RESOURCE, 0, D3D11_USAGE_DEFAULT, 0, s.depth.data(), rw * 4));
    src[3].push_back(tex(rw, rh, fmt[3], D3D11_BIND_SHADER_RESOURCE, 0, D3D11_USAGE_DEFAULT, 0, mv.data(), rw * 4));
  }
  ComPtr<ID3D11Texture2D> back = tex(ow, oh, cf, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, D3D11_USAGE_DEFAULT, 0, nullptr, 0);
  ctx->Flush(); Sleep(300);
  const Space before = Measure();

  HANDLE self; DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &self, PROCESS_DUP_HANDLE | SYNCHRONIZE, TRUE, 0);
  std::wstring cmd = L"\"" + helper + L"\" --game-pid " + std::to_wstring(GetCurrentProcessId()) + L" --game-process " + std::to_wstring((uintptr_t)self) +
                     L" --runtime \"" + runtime + L"\" --log \"" + out + L"\\helper.log\"";
  STARTUPINFOW si = {sizeof si}; PROCESS_INFORMATION pi = {};
  if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return 4;
  wchar_t name[128]; swprintf_s(name, DSF_DLSS5_PIPE_FMT, GetCurrentProcessId()); HANDLE pipe = INVALID_HANDLE_VALUE;
  for (int i = 0; i < 200 && pipe == INVALID_HANDLE_VALUE; ++i) { pipe = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr); if (pipe == INVALID_HANDLE_VALUE) Sleep(50); }
  DsfDlss5Hello hello = {GetCurrentProcessId(), DSF_DLSS5_API_D3D11, ad.AdapterLuid.LowPart, ad.AdapterLuid.HighPart}; DsfDlss5HelloAck ha;
  if (!PipeSend(pipe, DSF_DLSS5_MSG_HELLO, hello, 30000) || !PipeReceive(pipe, DSF_DLSS5_MSG_HELLO_ACK, &ha, 30000) || ha.status) { printf("hello failed: %s\n", ha.message); return 5; }

  ComPtr<ID3D11Texture2D> slot[4];
  DsfDlss5Configure cfg = {}; cfg.width = rw; cfg.height = rh; cfg.output_width = ow; cfg.output_height = oh; cfg.quality = quality; cfg.preset = preset;
  cfg.feature = DSF_DLSS5_FEATURE_DLAA; cfg.flags = (host ? 0 : DSF_DLSS5_CONFIG_CLIENT_CREATES) | (ldr ? DSF_DLSS5_CONFIG_LDR : 0);
  for (int i = 0; i < 4; ++i) {
    cfg.formats[i] = fmt[i]; if (host) continue;
    slot[i] = tex(i == 1 ? ow : rw, i == 1 ? oh : rh, fmt[i], D3D11_BIND_SHADER_RESOURCE | (i == 1 ? D3D11_BIND_UNORDERED_ACCESS : 0),
                  D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE, D3D11_USAGE_DEFAULT, 0, nullptr, 0);
    ComPtr<IDXGIResource1> r; HANDLE h = nullptr; if (!slot[i] || FAILED(slot[i].As(&r)) || FAILED(r->CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr, &h))) { printf("share %d failed\n", i); return 6; }
    cfg.textures[i] = (uint64_t)(uintptr_t)h;
  }
  DsfDlss5ConfigureAck ca = {}; DsfDlss5Error err = {};
  if (!PipeSend(pipe, DSF_DLSS5_MSG_CONFIGURE, cfg, 15000) || !PipeReceive(pipe, DSF_DLSS5_MSG_CONFIGURE_ACK, &ca, 15000, &err) || ca.status) { printf("configure failed: %d %s %s\n", ca.status, ca.message, err.message); return 6; }
  for (uint64_t h : cfg.textures) if (h) CloseHandle(H(h));
  if (host) for (int i = 0; i < 4; ++i) { if (FAILED(dev->OpenSharedResource1(H(ca.textures[i]), IID_PPV_ARGS(&slot[i])))) return 6; CloseHandle(H(ca.textures[i])); }
  ComPtr<ID3D11Fence> fin, fout; if (FAILED(dev->OpenSharedFence(H(ca.fence_in), IID_PPV_ARGS(&fin))) || FAILED(dev->OpenSharedFence(H(ca.fence_out), IID_PPV_ARGS(&fout)))) return 6;

  std::vector<double> cpu, gpu; int bad = 0; double errSum = 0;
  for (int f = 0; f < frames; ++f) {
    const int k = f % kLoop; const uint64_t n = f + 1; const auto t0 = Clock::now();
    ctx->CopyResource(slot[0].Get(), src[0][k].Get()); ctx->CopyResource(slot[2].Get(), src[2][k].Get()); ctx->CopyResource(slot[3].Get(), src[3][k].Get());
    ctx->Signal(fin.Get(), n); ctx->Flush();
    DsfDlss5Frame fr = {}; fr.frame = n; fr.flags = DSF_DLSS5_FRAME_GPU_TIME | (f == 0 ? DSF_DLSS5_FRAME_RESET : 0); fr.jitter[0] = jx[k]; fr.jitter[1] = jy[k]; fr.mv_scale[0] = fr.mv_scale[1] = 1; fr.feature = DSF_DLSS5_FEATURE_DLAA;
    DsfDlss5FrameAck fa = {};
    if (!PipeSend(pipe, DSF_DLSS5_MSG_FRAME, fr, 4000) || !PipeReceive(pipe, DSF_DLSS5_MSG_FRAME_ACK, &fa, 4000, &err)) { printf("frame failed on the pipe\n"); return 7; }
    if (fa.status != 0 || fa.frame != n) { ++bad; continue; }
    ctx->Wait(fout.Get(), n); ctx->CopyResource(back.Get(), slot[1].Get()); ctx->Flush();
    if (f >= 30) { cpu.push_back(Ms(t0, Clock::now())); gpu.push_back(fa.gpu_ms); }
    if (interval) { const double left = interval - Ms(t0, Clock::now()); if (left > 1) Sleep((DWORD)left); }
  }
  const Space after = Measure();
  printf("%ux%u -> %ux%u preset %d %s, %s creates: %d frames, %d bad\n", rw, rh, ow, oh, preset, ldr ? "LDR" : "HDR", host ? "helper" : "game", frames, bad);
  if (!cpu.empty()) printf("  round trip ms: median %.2f, p95 %.2f, max %.2f | evaluate ms: median %.2f, p95 %.2f\n", Pct(cpu, .5), Pct(cpu, .95), Pct(cpu, 1), Pct(gpu, .5), Pct(gpu, .95));
  printf("  address space MB: %.0f -> %.0f (+%.0f), largest free block %.0f -> %.0f\n", before.usedMb, after.usedMb, after.usedMb - before.usedMb, before.largestFreeMb, after.largestFreeMb);

  if (check) {
    ComPtr<ID3D11Texture2D> st = tex(ow, oh, cf, 0, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ, nullptr, 0); ctx->CopyResource(st.Get(), back.Get());
    D3D11_MAPPED_SUBRESOURCE m; if (FAILED(ctx->Map(st.Get(), 0, D3D11_MAP_READ, 0, &m))) return 7;
    std::vector<float> ref((size_t)ow * oh * 3, 0.f); const int kRef = 32; synthetic::Frame s;
    for (int i = 0; i < kRef; ++i) { float a, b; synthetic::HaltonJitter(i, &a, &b); synthetic::Render(ow, oh, 10, a, b, &s); for (size_t p = 0; p < (size_t)ow * oh; ++p) for (int c = 0; c < 3; ++c) ref[p * 3 + c] += s.linear[p * 4 + c] / kRef; }
    synthetic::Render(ow, oh, 10, 0, 0, &s); synthetic::Frame lo; synthetic::Render(rw, rh, 10, 0, 0, &lo);
    double eD = 0, eN = 0, eB = 0; Rgba8Image iD{ow, oh, std::vector<uint8_t>((size_t)ow * oh * 4, 255)}, iR = iD, iB = iD, iN = iD;
    for (uint32_t y = 0; y < oh; ++y) for (uint32_t x = 0; x < ow; ++x) for (int c = 0; c < 3; ++c) {
      const size_t p = (size_t)y * ow + x; const uint8_t* row = (uint8_t*)m.pData + (size_t)y * m.RowPitch;
      const float d = ldr ? row[x * 4 + c] / 255.f : synthetic::ToneMapValue(XMConvertHalfToFloat(((const uint16_t*)row)[x * 4 + c]));
      const float r = synthetic::ToneMapValue(ref[p * 3 + c]), n1 = s.color[p * 4 + c];
      const float fx = std::clamp((x + .5f) * rw / ow - .5f, 0.f, rw - 1.001f), fy = std::clamp((y + .5f) * rh / oh - .5f, 0.f, rh - 1.001f); const uint32_t X = (uint32_t)fx, Y = (uint32_t)fy; const float u = fx - X, v = fy - Y;
      auto L = [&](uint32_t a, uint32_t b) { return lo.color[((size_t)std::min(b, rh - 1) * rw + std::min(a, rw - 1)) * 4 + c]; };
      const float bl = (L(X, Y) * (1 - u) + L(X + 1, Y) * u) * (1 - v) + (L(X, Y + 1) * (1 - u) + L(X + 1, Y + 1) * u) * v;
      eD += std::fabs(d - r); eN += std::fabs(n1 - r); eB += std::fabs(bl - r);
      auto B8 = [](float q) { return (uint8_t)std::lround(std::clamp(q, 0.f, 1.f) * 255); };
      iD.pixels[p * 4 + c] = B8(d); iR.pixels[p * 4 + c] = B8(r); iB.pixels[p * 4 + c] = B8(bl); iN.pixels[p * 4 + c] = B8(n1);
    }
    const double q = 255.0 / (3.0 * ow * oh); printf("  still picture, error against a 32-sample reference (0-255): DLSS %.3f, native without AA %.3f, plain upscale %.3f\n", eD * q, eN * q, eB * q);
    std::string e; SavePngRgba8(out + L"\\dlss.png", iD, &e); SavePngRgba8(out + L"\\reference.png", iR, &e); SavePngRgba8(out + L"\\upscale.png", iB, &e); SavePngRgba8(out + L"\\native.png", iN, &e);
  }
  PipeSendEmpty(pipe, DSF_DLSS5_MSG_SHUTDOWN, 3000); CloseHandle(pipe); WaitForSingleObject(pi.hProcess, 10000);
  DWORD code = 0; GetExitCodeProcess(pi.hProcess, &code); printf("  helper exit %lu\n", code); (void)errSum;
  return bad ? 8 : 0;
}
