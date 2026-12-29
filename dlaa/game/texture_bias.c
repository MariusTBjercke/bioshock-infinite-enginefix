// One slot of the game's renderer: set a texture and its sampler for the pixel shader.
//
// The game has a bias of its own (docs/dlaa-upscaling.md, section 4), but with that it makes a new
// sampler at every call. So its sampler description is copied, with our bias added, and the game's
// function gets the copy. It keeps samplers by what is in the description, so each is made once.
//
// Not for cube maps. The game's materials read the reflection probe at a level that they work out from how
// shiny they are, not from the size on screen, and Direct3D adds the bias to such a level too: metal then
// got sharper and brighter reflections than at full size.

#include <d3d11.h>
#include "texture_bias.h"
#include "game_build.h"
#include <string.h>

#pragma warning(disable: 4054)   // function pointers as void*

#define STATE_SIZE 0x3C          // 8 bytes, then a D3D11_SAMPLER_DESC. The game's pointers are to the latter.
#define STATE_BIAS 0x18

typedef void (__fastcall *set_texture_t)(void* renderer, void*, void* shader, UINT slot, UINT sampler_slot, const char* state,
                                         void* texture, float bias, float largest, float smallest);
static set_texture_t o_set_texture;
static float g_bias;

// The game's texture starts with its view.
static int is_cube(void* texture)
{
    ID3D11ShaderResourceView* v = texture ? *(ID3D11ShaderResourceView**)texture : NULL;
    D3D11_SHADER_RESOURCE_VIEW_DESC d;
    if (!v) return 0;
    ID3D11ShaderResourceView_GetDesc(v, &d);
    return d.ViewDimension == D3D11_SRV_DIMENSION_TEXTURECUBE || d.ViewDimension == D3D11_SRV_DIMENSION_TEXTURECUBEARRAY;
}

static void __fastcall set_texture(void* r, void* edx, void* shader, UINT slot, UINT sampler_slot, const char* state,
                                   void* texture, float bias, float largest, float smallest)
{
    char copy[STATE_SIZE];
    if (g_bias != 0 && state && !is_cube(texture)) {
        memcpy(copy, state - 8, sizeof copy);
        *(float*)(copy + STATE_BIAS) += g_bias;
        state = copy + 8;
    }
    o_set_texture(r, edx, shader, slot, sampler_slot, state, texture, bias, largest, smallest);
}

void texture_bias_set(float levels) { g_bias = levels; }
float texture_bias_now(void) { return o_set_texture ? g_bias : 0; }   // without the hook no texture has it

void texture_bias_hook(void)
{
    static const game_slot slot[] = {
        { "set texture", 0xF6B7DC + 0x168, 0x651CA0, 8, { 0x51, 0x53, 0x8B, 0x5C, 0x24, 0x1C, 0x8D, 0x54 }, (void*)set_texture, (void**)&o_set_texture },
    };
    static int tried;
    if (tried) return;
    tried = 1;
    if (!game_slots_patch(slot, 1)) logf_("small scene: textures stay as soft as at the small size");
}
