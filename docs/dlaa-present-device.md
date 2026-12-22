# Present, device and shaders in the game's renderer

Where the game's Direct3D 11 renderer keeps its device and swap chain, and which functions end a frame,
resize, make shaders and draw. Used by `dlaa/game/d3d_hooks.c` and `insert_point.c`. All addresses are RVAs in Steam build 26635214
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

## Shader state and drawing: the insert point

Hooked only with `[roundtrip] enabled=1`. Each is a slot in the same table, and the table is the only reference to
the function.

| Slot | RVA | Function | First bytes |
|---|---|---|---|
| `+0x134` | `0x650CA0` | Set shader state (state), `ret 4` | `53 55 56 8B 74 24 10 57` |
| `+0x1FC` | `0x6471E0` | Draw indexed (index buffer, type, ... 9 arguments), `ret 24h` | `53 55 56 8B 74 24 10 8B` |
| `+0x218` | `0x6472C0` | Draw indexed from memory (type, ... 8 arguments), `ret 20h` | `83 EC 0C 53 55 8B 6C 24` |

- **State object** (the argument minus 8): input layout `+0x34`, vertex shader `+0x38`, pixel shader `+0x3C`, then hull,
  domain and geometry shader. The function hands them straight to the context.
- **`+0x1FC` and `+0x218` hold the renderer's only calls of `DrawIndexed`** (`0x6472AA`, `0x6473E1`). `+0x200` (`0x6473F0`)
  only jumps to slot `+0x1FC`. The draw before the bloom picture is `DrawIndexed n=6 start=0 base=0`, which fits the one
  from memory; the traces do not tell, so both are hooked and the log names the one.
- **Textures are bound before the draw function is called.** The functions that set them call the context at once
  (for example slot `+0x144`, call at `0x652398`). What waits for the draw is only constants (`0x6438D0`), index buffer,
  topology, and for `+0x218` the vertex buffer.
- So the first hook compares the pixel shader's hash, and the draw hooks look at one variable. The bytecode of
  `554103251cc8923d` has `FilterTexture` in slot 0 and `SceneDepthTexture` in slot 1.

## Camera: the call and the slot for DLAA

Hooked with `bypass=0` or a debug setting of `[dlaa]`, all or none, after the build and the bytes were checked.

| Where | RVA | What | Bytes |
|---|---|---|---|
| Call in BeginRenderingViewFamily | `0x4A54F6` | Makes the scene renderer (`0x4951C0`, `ret 0Ch`). Returns to `0x4A54FB`. | from `0x4A54F2`: `8B CA 50 57 E8 C5 FC FE FF` |
| Slot `+0x1AC` | `0x652620` | RHISetViewParameters (view, matrix, origin), `ret 0Ch` | `55 8B EC 83 E4 F0 81 EC` |

- Only the target of this one call is changed (4 bytes). The constructor's other callers, `0x4A5619` (a family without
  a scene), `0x4AB93D` and `0x3E7797` (captures), are left alone, so captures get no jitter. Shadows do not come this way.
- The slot tells which view the drawing thread uses. It passes everything on.

At the same place the renderer's copy of the view can get a smaller rectangle: `+0x3C`, `+0x40`, `+0x5C`, `+0x60`,
`+0x4F0` in the view, `+0xB0` and `+0xB4` in the renderer. The insert point puts them back
([dlaa-upscaling.md](dlaa-upscaling.md)).

One more slot is hooked at the first frame that is planned small with DLSS, never with DLAA alone:

| Where | RVA | What | Bytes |
|---|---|---|---|
| Slot `+0x168` (`0xF6B944`) | `0x651CA0` | Set texture and sampler for the pixel shader (shader, texture slot, sampler slot, sampler, texture, bias, largest and smallest level), `ret 20h` | `51 53 8B 5C 24 1C 8D 54` |

## Constants: where the bones are read

`[dlaa] characters=1` reads the renderer's own copy of the constants after a draw. Nothing is hooked for it. The code
below is compared first; when it differs, characters keep the camera's motion.

| RVA | Code | Tells |
|---|---|---|
| `0x6438E0` | `8B 86 D8 03 00 00 8B 1C` | Renderer `+0x3D8`: list of six constant buffer objects of the vertex shader |
| `0x643859` | `8B 4E 2C 8B 56 44 D1 E9` | Object `+0x2C`: size in bytes |
| `0x643894` | `51 FF 76 34 8B 3A 6A 00` | Object `+0x34`: the memory given to `UpdateSubresource` |
| `0x64727C` | `8B 95 C8 00 00 00 8B 08` | Renderer `+0xC8`: number of instances |

- `0x6438D0` runs at the start of both draw functions and hands over what has changed (`0x643830`). It does not clear
  the memory, so after the draw it holds what was drawn with.
- Slot 0 has `LocalToWorld` at 0 and the two mesh constants, slot 1 the view's matrix, slot 3 the bones. The first 64
  bytes of slot 1 have to be the matrix the game set for the view: that leaves out shadow maps, and is a check
  of these offsets in every draw.
- Draw indexed takes: index buffer, type (0: triangles), base vertex, lowest index, vertices, start, triangles.

## Why not the context

The other way would have been our own function table on the context in every frame. It costs something at every draw
and has to come off before Present each time. This way does not touch the context at all.

The renderer code (`0x641000` to `0x655000`) has no call of `CreateDeferredContext`.

## Not known

- On which thread the end of a frame and the resize run. The plugin works for the same thread and for two;
  its log names the thread of the first frame.
- Whether the start movies end their frames through the same slot. A trace is only asked for with a key, so
  nothing depends on it.
