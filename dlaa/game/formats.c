#include "formats.h"
#include <stdio.h>

static const struct { DXGI_FORMAT format; const char* name; int bytes; } k_formats[] = {
#define F(name, bytes) { DXGI_FORMAT_##name, #name, bytes }
    F(R32G32B32A32_TYPELESS, 16), F(R32G32B32A32_FLOAT, 16), F(R32G32B32A32_UINT, 16), F(R32G32B32A32_SINT, 16),
    F(R32G32B32_TYPELESS, 12), F(R32G32B32_FLOAT, 12), F(R32G32B32_UINT, 12), F(R32G32B32_SINT, 12),
    F(R16G16B16A16_TYPELESS, 8), F(R16G16B16A16_FLOAT, 8), F(R16G16B16A16_UNORM, 8), F(R16G16B16A16_UINT, 8),
    F(R16G16B16A16_SNORM, 8), F(R16G16B16A16_SINT, 8),
    F(R32G32_TYPELESS, 8), F(R32G32_FLOAT, 8), F(R32G32_UINT, 8), F(R32G32_SINT, 8),
    F(R32G8X24_TYPELESS, 8), F(D32_FLOAT_S8X24_UINT, 8), F(R32_FLOAT_X8X24_TYPELESS, 8), F(X32_TYPELESS_G8X24_UINT, 8),
    F(R10G10B10A2_TYPELESS, 4), F(R10G10B10A2_UNORM, 4), F(R10G10B10A2_UINT, 4), F(R11G11B10_FLOAT, 4),
    F(R8G8B8A8_TYPELESS, 4), F(R8G8B8A8_UNORM, 4), F(R8G8B8A8_UNORM_SRGB, 4), F(R8G8B8A8_UINT, 4),
    F(R8G8B8A8_SNORM, 4), F(R8G8B8A8_SINT, 4),
    F(R16G16_TYPELESS, 4), F(R16G16_FLOAT, 4), F(R16G16_UNORM, 4), F(R16G16_UINT, 4), F(R16G16_SNORM, 4), F(R16G16_SINT, 4),
    F(R32_TYPELESS, 4), F(D32_FLOAT, 4), F(R32_FLOAT, 4), F(R32_UINT, 4), F(R32_SINT, 4),
    F(R24G8_TYPELESS, 4), F(D24_UNORM_S8_UINT, 4), F(R24_UNORM_X8_TYPELESS, 4), F(X24_TYPELESS_G8_UINT, 4),
    F(R8G8_TYPELESS, 2), F(R8G8_UNORM, 2), F(R8G8_UINT, 2), F(R8G8_SNORM, 2), F(R8G8_SINT, 2),
    F(R16_TYPELESS, 2), F(R16_FLOAT, 2), F(D16_UNORM, 2), F(R16_UNORM, 2), F(R16_UINT, 2), F(R16_SNORM, 2), F(R16_SINT, 2),
    F(R8_TYPELESS, 1), F(R8_UNORM, 1), F(R8_UINT, 1), F(R8_SNORM, 1), F(R8_SINT, 1), F(A8_UNORM, 1),
    F(R9G9B9E5_SHAREDEXP, 4),
    F(BC1_TYPELESS, 0), F(BC1_UNORM, 0), F(BC1_UNORM_SRGB, 0), F(BC2_TYPELESS, 0), F(BC2_UNORM, 0), F(BC2_UNORM_SRGB, 0),
    F(BC3_TYPELESS, 0), F(BC3_UNORM, 0), F(BC3_UNORM_SRGB, 0), F(BC4_TYPELESS, 0), F(BC4_UNORM, 0), F(BC4_SNORM, 0),
    F(BC5_TYPELESS, 0), F(BC5_UNORM, 0), F(BC5_SNORM, 0), F(BC6H_UF16, 0), F(BC6H_SF16, 0), F(BC7_UNORM, 0), F(BC7_UNORM_SRGB, 0),
    F(B5G6R5_UNORM, 2), F(B5G5R5A1_UNORM, 2),
    F(B8G8R8A8_UNORM, 4), F(B8G8R8X8_UNORM, 4), F(B8G8R8A8_TYPELESS, 4), F(B8G8R8A8_UNORM_SRGB, 4),
    F(B8G8R8X8_TYPELESS, 4), F(B8G8R8X8_UNORM_SRGB, 4), F(UNKNOWN, 0),
#undef F
};

const char* format_name(unsigned format)
{
    static __declspec(thread) char other[16];
    int i;
    for (i = 0; i < (int)(sizeof k_formats / sizeof k_formats[0]); i++)
        if ((unsigned)k_formats[i].format == format) return k_formats[i].name;
    sprintf_s(other, sizeof other, "format%u", format);
    return other;
}

int format_bytes(unsigned format)
{
    int i;
    for (i = 0; i < (int)(sizeof k_formats / sizeof k_formats[0]); i++)
        if ((unsigned)k_formats[i].format == format) return k_formats[i].bytes;
    return 0;
}

unsigned format_typeless(unsigned format)
{
    switch (format) {
    case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24G8_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_TYPELESS;
    case DXGI_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_TYPELESS;
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32G8X24_TYPELESS;
    default: return format;
    }
}
