# `.ssh` — shader collections

Version 4, from `GraphicsShader2::Initialize`. All 271 shipped shaders are
version 4.

Implementation: [`../src/shaderpack.hpp`](../src/shaderpack.hpp),
[`../src/shaderpack.cpp`](../src/shaderpack.cpp).

## Layout

A list of per-hardware profiles:

```
"SSH" u8 version(4)
repeat: u32 nameLen, char name[nameLen], u32 blockSize, u8 block[blockSize]
```

The list runs to the end of the file; there is no count.

## Profiles

Shipped files carry, in this order: `GeForce3`, `GeForce4`, `GeForce5`,
`GeForce6`, `R200`, `Radeon9000`, `DirectX11`, `XBoxOne`.

Everything up to `Radeon9000` holds legacy D3D9 token streams and is of
historical interest only — the game has not used those paths in years.

**`DirectX11` is the one that matters.** It holds real DXBC containers compiled
as `vs_5_0` / `ps_5_0`, which D3D11 consumes directly with no `d3dcompiler`
involved. All 271 shaders carry a DirectX11 profile; 4,807 DXBC blobs in total,
around 30 per file.

## DXBC reflection

Enough of the DXBC container is parsed to bind a shader without the compiler:

| chunk | used for |
|---|---|
| `RDEF` | constant buffers and bound resources — names, offsets, sizes, slots |
| `ISGN` | input signature, which drives the D3D11 input layout |

Constants are written **by reflected variable name** — `worldToScreenMatrix`,
`objectToRegionMatrix`, `lightDirection` and so on — rather than by hard-coded
offset, so a shader whose cbuffer is laid out differently still binds.

## Inside the DirectX11 block

The block is **not** a bare pile of DXBC. It is three length-prefixed records:

```
repeat: u32 tag, u32 size, u8 payload[size]
```

and those three tile the block **exactly** in all 271 shipped shaders, which is
what establishes the framing — a wrong reading either overruns or leaves a
remainder, and neither happens anywhere.

| tag | size (typical) | contents |
|---|---|---|
| 1 | 97,328 | the shader programs, and their DXBC |
| 0 | 2,468 | the parameter table |
| 2 | 5,125 | the style table |

`GraphicsShader2::Initialize` reads exactly this: it walks `{tag, size}` pairs
and dispatches tag 1, tag 2 and tag 0 to three handlers, skipping any other tag
by `size`. The decompilation is in `../../gd_re/reports/decomp_sections.c`.

### tag 0 — the parameter table

```
u32 count
repeat: u32 nameLen, char name[nameLen], u32 type, u32 arrayCount, float default[4]
```

Parses to the exact end of the record in **271 of 271** files. The type codes
are the same enum `.msh` materials use — 7 string, 8 float2, 9 float3, 10 float
— which is what ties a material's parameters to the shader's:

```
[ 0] objectToScreenMatrix
[ 2] time                  float
[ 3] baseTexture           string
[ 4] xColorScrollSpeed     float
```

Codes outside 7..10 appear (matrices, float4) and are reported as their number
rather than guessed at; the bind records below give the width anyway.

### tag 1 — the shader programs

```
u32 count
per program: u32 stage, u32 bindCount,
             bindCount x { u32 kind, u32 offset, u32 size, u32 flags, u32 param },
             u32 dxbcSize, u8 dxbc[dxbcSize]
```

`stage` is 5 for a vertex program and 6 for a pixel one (2,321 and 2,402 of them
across the shipped shaders). A bind says **write parameter `param` at byte
`offset` of the constant buffer, `size` bytes wide** — so the constants can be
filled from the file rather than by matching reflected names:

```
[0] vs_5_0  9460 bytes
      time                  +4    4 bytes
      diffuseColor          +32  16 bytes
      objectToScreenMatrix  +48  64 bytes
      xColorScrollSpeed     +156  4 bytes
```

Pass-level data sits between programs and is not decoded, so programs are found
by signature rather than by walking: the declared `dxbcSize` has to land on a
DXBC container whose own total size agrees. Anything that scan does not claim is
still picked up by a plain container sweep, so the blob count is unchanged at
4,807.

### tag 2 — the style table

```
u32 count
per style: u32 nameLen, char name[nameLen], <body>
```

The names are what `FindStyleByName` looks up. Across the shipped shaders the
common ones are `ambientLightStyle` (149 files), `emissiveStyle` (46), `normal`
(23), `postRenderStyle` (17), `depthMapStyle` (11).

## What is still not decoded

**A style's body**, and therefore which programs a named style runs. The body is
a run of small integer records — offsets and indices that look like parameter
slots and render state — but unlike the framing above there is no tiling
constraint to check a reading against, so it is left alone rather than guessed.

The consequence: the viewer can name every style but cannot yet select one, so
`View > Use game shaders` (F8) takes the first vertex/pixel **pair** — one pass,
rather than the first vertex and the first pixel program independently, which
could pair shaders from two different passes. That is an improvement, not a
solution, and the flag is still off by default.

Finishing this means decompiling the three handlers `GraphicsShader2::Initialize`
dispatches to — `sub_1800E8590` (tag 1), `sub_1800E8960` (tag 0) and
`sub_1800E8C30` (tag 2) — which needs the `Engine.dll` database open in IDA.

## Measured

| check | result |
|---|---|
| shaders parsed | 271, **0 failures** |
| with a DirectX11 profile | 271 of 271 |
| DXBC blobs | 4,807 |
| DirectX11 blocks that tile into three records | 271 of 271 |
| parameter tables parsing to the exact end | 271 of 271 |
| shader programs recovered with their constant bindings | 4,734 |
| vertex / pixel programs | 2,321 / 2,402 |
