# `.pfx` — particle effects

3,668 files, the third most numerous asset after textures and meshes.
**Decoded.**

| check | result |
|---|---|
| files recognised and parsed | 3,668 of 3,668 |
| emitters accounting for the file exactly | **3,668 of 3,668** |
| emitters whose declared payload size matched the walk | **15,801 of 15,801** |
| emitters / curves / curve points | 15,801 / 410,826 / 1,033,736 |

Read out of `Engine.dll`, not inferred.

| RVA (Engine.dll, base `0x180000000`) | Symbol |
|---|---|
| `00061830` | `EffectData::BufferLoad(void const*, int)` — the entry point |
| `00067430` | `EmitterData::InternalBinaryRead(BinaryReader&)` |
| `001671E0` | `EmitterData::OldBinaryRead` — the pre-`PFX1` fallback |
| `00182F40` | `CurveData::BinaryRead(BinaryReader&)` |
| `000676D0` | `EmitterData::SetTextureName` — pins string index 0 |
| `00067730` | `EmitterData::GetShaderName` — pins string index 1 |

## Layout

```
u32 version == 101          else "LOAD_EFFECT:Wrong Version or Incompatible File."
repeat until the buffer is used up:
    string  emitterName
    char[4] "PFX1"
    u32     unknown         zero on every shipped emitter
    u32     payloadSize     bytes from here to the end of this emitter
    i32 n ; n x string      the property bag, read back by index
    i32 n ; n x u32         booleans
    i32 n ; n x i32         integers
    i32 n ; n x f32         floats
    i32 n ; n x curve

curve:
    f32 domain              CurveData::SetDomain
    f32 range               CurveData::SetRange
    i32 pointCount
    pointCount x { f32 x, f32 y }
```

Three things worth keeping:

**There is no file magic.** The version is the first field, and the `"PFX1"`
tag sits after each emitter's *name*, not at the start of the file. That is why
nothing identifies a `.pfx` by its first bytes, and why the browser sniffs it
by testing the whole shape: version 101, a plausible length-prefixed name, and
the tag exactly where the name ends. That test recognises all 3,668 and nothing
else.

**There is no emitter count.** `BufferLoad` reads emitters until the buffer is
consumed, so a file that is short by a byte fails to parse rather than
truncating silently.

**`payloadSize` is skipped by the loader.** `InternalBinaryRead` steps the
cursor over it without reading it — the toolchain writes it and nobody consults
it. That makes it an independent witness on the walk, the same role `+0x08`
plays in [QST.md](QST.md) and [CNV.md](CNV.md). It matches on all 15,801
emitters.

If the `"PFX1"` tag is absent, `BinaryRead` rewinds and calls `OldBinaryRead`
instead. No shipped file takes that path.

## The property bag

An emitter is not a struct: it is five indexed arrays, read back at runtime by
`EmitterData::GetString`, `GetBoolean`, `GetInteger`, `GetFloat` and
`GetCurve`, each taking an `int`. The counts are strikingly uniform:

| array | counts across the 15,801 shipped emitters |
|---|---|
| strings | 3 on 15,770, 2 on 31 |
| booleans | 13 on 9,593, 14 on 6,177, 12 on 31 |
| integers | 2 on every emitter |
| floats | 4 on every emitter |
| curves | **26 on every emitter** |

Two indices are pinned by their own accessors:

- **string 0 is the texture** — `SetTextureName` writes the string at
  `EmitterData+8`, which is index 0.
- **string 1 is the shader** — `GetShaderName` returns `EmitterData+40`, which
  at a 32 byte stride is index 1.

which matches what the files hold:

```
"FX\textures\dustcloudsandylightarc01.tex"
"Shaders\particle\softparticlecombine.ssh"
```

String 2 is non-empty on only 29 emitters and is not identified.

**The remaining indices are not named.** The engine reads them positionally and
nothing in the file labels them, so the browser reports them by number. What
can be said is what the *shipped editor* exposes: `PSEditor.exe` at the game
root is the official particle editor, and its control names enumerate the
parameter set —

> emitterLifeSpan, particleLifeSpan, emitterType, emitterSize, particleSize,
> particleColor, alpha, gravity, force, friction, emissionSpeed, rotationSpeed,
> twirlSpeed, velocityStretch, angle, xOffset / yOffset / zOffset,
> xRot / yRot / zRot, initialXRot / initialYRot / initialZRot,
> lightColor, lightRadius, lightEnabled, lightShadows, lightSimple,
> emitLocally, looping, motionOrient, orientVertically, randomOrientation,
> flattenMotion, simFlight, exactColor, debugLines, dropDecal

The boolean-looking half of that list is about the right length for the 13 or
14 booleans, and the curve-editor buttons are about the right count for the 26
curves. **That correspondence is suggestive, not established** — nothing here
maps a name onto an index, so the browser does not pretend to. Recovering the
mapping means reading the `GetCurve(n)` / `GetFloat(n)` call sites in
`Emitter::EmitParticle` and `Emitter::Update` and seeing what each index is
used for.

## Curves

Every emitter carries 26 of them, and they are what makes a particle system
animate: a curve is a polyline the engine samples over a particle's life.

```
domain    the x extent the curve is defined over -- 0.2, 2.2, 10, 360, 720 all appear
range     the y extent
points    (x, y) pairs, 1 to a few dozen
```

The browser draws each one as a sparkline next to its domain, range, point
count and file offset, so a page of 26 reads at a glance instead of as 26
tables of numbers.

## What is still unknown

- the `u32` after `"PFX1"` — zero on every shipped emitter.
- which index means what, for 1 string, all the booleans, both integers, all
  four floats and all 26 curves. Their **types and positions** are known, which
  is what makes the file parse; their meanings are not.
- what `OldBinaryRead` accepts. Nothing ships in that form, so there is no data
  to check a reading against.
