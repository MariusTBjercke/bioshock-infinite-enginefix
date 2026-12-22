# Present, device and shaders in the game's renderer

Where the game's Direct3D 11 renderer keeps its device and swap chain, and which functions end a frame,
resize and make shaders. Used by `dlaa/game/d3d_hooks.c`. All addresses are RVAs in Steam build 26635214
(TimeDateStamp `6AF67D46`, SizeOfImage `0x14BB000`), read from the exe's code; the renderer's table is
described in [dlaa-view-matrices.md](dlaa-view-matrices.md), section 4.

## Why not hook Present

The first version of the plugin put its function in the Present slot of the swap chain's table. The game
then stopped 15 s after its start with a full stack: about 27,000 rounds of Steam's overlay, our function
and Present. Steam's overlay hooks both the real Present and the function it finds in the slot, and both
hooks go on to the same "original". Anybody else's function in that slot makes a circle. Steam's own log
shows that it does this for the device's table too ("Trying to detour d3d11 device").

So the plugin changes nothing in `dxgi.dll` or `d3d11.dll`, and hooks slots in the game's own table.

## Objects

| Object | Offset | What |
|---|---|---|
| Renderer (pointer at `0x131596C`, table at `0xF6B7DC`) | `+0x48` | `ID3D11Device*` |
| | `+0x4C` | `ID3D11DeviceContext*`, the immediate context |
| | `+0x50`, `+0x54` | list of viewports, count |
| Viewport | `+0x08` | renderer |
| | `+0x0C` | window |
| | `+0x10`, `+0x14`, `+0x18` | width, height, full screen |
| | `+0x20` | `IDXGISwapChain*` |
| | `+0x24` | back buffer surface (holds the references) |

The functions in the table get the address of the viewport **plus 8**.

`0x64C3E0` makes the device (`D3D11CreateDevice`, flags 0 or 2) and stores device and context.

## Functions

All are `__thiscall` with the renderer in `ecx`.

| Slot | RVA | Function | First bytes |
|---|---|---|---|
| `+0x0EC` | `0x647DB0` | End of frame (viewport, present, vsync) | `55 8B EC 83 E4 F0 83 EC 48` |
| `+0x114` | `0x650420` | Resize (viewport, width, height, full screen) | `8B 4C 24 04 FF 74 24 10` |
| `+0x020` | `0x644E00` | Make pixel shader (out, bytes) | `55 8B EC 6A FF 68` |
| `+0x024` | `0x646340` | Make vertex shader | `55 8B EC 6A FF 68` |
| `+0x030` | `0x644370` | Make shader state with its input layout (out, declaration, ... 8 arguments) | `55 8B EC 6A FF 68` |
| `+0x03C` | `0x644A80` | Make geometry shader | `55 8B EC 6A FF 68` |
| `+0x040` | `0x644450` | Make compute shader | `55 8B EC 6A FF 68` |

- **End of frame.** Clears the state of the context, unbinds shaders, textures and targets, and calls
  `0x64D630`, which holds the only Present call in the renderer (return address `0x64D6CF`, sync interval 0
  or 1). `0x64D630` has one caller. The slot has one direct user, at `0x38D922`. With "present" 0, Present is
  not called.
- **Resize.** Goes to `0x650260`, which has the only `ResizeBuffers` call in the renderer (`0x650393`: 1
  buffer, format 28, flags 2). The game drops its own back buffer first. A reference held by anybody else
  makes this call fail, and the game does not look at the result, so a trace holds none.
- **Making shaders.** "bytes" is a pointer and a size. The handle that comes back is the Direct3D shader
  plus 4; for a vertex shader it is an object that begins with the pointer to the shader. The input layout
  is at handle `+0x2C` of the shader state. A vertex declaration is up to 16 `D3D11_INPUT_ELEMENT_DESC` and
  a count at `+0x1C0`.

The renderer code (`0x641000` to `0x655000`) has no call of `CreateDeferredContext`.

## Not known

- On which thread the end of a frame and the resize run. The plugin works for the same thread and for two;
  its log names the thread of the first frame.
- Whether the start movies end their frames through the same slot. A trace is only asked for with a key, so
  nothing depends on it.
