# `.anm` — animations

3,139 files, all version 2. **Decoded.** This was the last Grim Dawn format
without a parser.

| check | result |
|---|---|
| files parsed | 3,139 of 3,139 |
| files fully accounted for | **3,139 of 3,139** |
| tracks / keyframes | 142,327 / **8,724,095** |
| rotation quaternion is unit | **8,724,095 of 8,724,095 (100%)** |
| stretch quaternion is unit | **8,724,095 of 8,724,095 (100%)** |
| scale is exactly (1,1,1) | 8,625,085 (98.87%) |
| frame rate | 30 on every file |
| events recovered | 10,900 |

Read out of `Engine.dll`, not inferred.

| RVA (Engine.dll, base `0x180000000`) | Symbol |
|---|---|
| `00098A00` | `GraphicsAnim::LoadANMData(void const*, int, int)` — the parser |
| `00097C20` | the per-track reader `LoadANMData` calls |
| `00060930` | the length-prefixed string reader |

`LoadANMData` is handed the buffer **past the four byte magic and version**, so
the offsets below are file offsets and the loader's own cursor starts at
`+0x10`.

## Header

```
+0x00  char[3]  "ANM"
+0x03  u8       version      2 on every shipped file
+0x04  u32      trackCount
+0x08  u32      frameCount
+0x0C  u32      frameRate    30 on every shipped file
+0x10           the first track
```

The census guessed `+0x04` was a "track or bone count" and `+0x08` a frame
count. Both are right, and the loader settles which is which: `+0x08` is passed
to the track reader as the number of keys to read, and `+0x04` sizes the track
array.

## Track

```
u32   nameLength
char  name[nameLength]
key   keys[frameCount]
```

**Every track is fully sampled.** There is no per-track key count and no
sparse-keyframe encoding: the reader allocates `56 * frameCount` bytes and
reads exactly that many, for every track. A 56-track, 60-frame clip therefore
carries 3,360 keys whether or not anything moves — which is why 25% of the
shipped tracks turn out to hold a constant pose.

## Key — 56 bytes, 14 floats

```
[ 0.. 2]  float3  translation
[ 3.. 6]  float4  rotation quaternion            x, y, z, w
[ 7.. 9]  float3  scale
[10..13]  float4  stretch quaternion             scale orientation
```

That grouping is not a guess about what the numbers look like; it is the
reader's own structure, and it survives a strong check across all 8.7 million
shipped keys: **both quaternion slots are unit length on 100% of them**, and
the scale slot is exactly `(1,1,1)` on 98.87% with the remainder being real
scales like `(0.81, 0.81, 0.81)` and `(1, 1, 0.86)`.

Translation, rotation, scale and a second "scale orientation" quaternion is
**Shoemake's affine decomposition** — `M = T · R · Sq · S · Sq⁻¹` — which is
what a 3ds Max exporter emits when it decomposes a node's matrix. The track
names confirm the toolchain: they are 3ds Max Biped names.

The loader **negates the vector part of both quaternions** as it reads them,
keeping `w`:

```
rotation = (-x, -y, -z, w)
stretch  = (-x, -y, -z, w)
```

a handedness flip, the same kind of conversion the mesh viewer's camera basis
needed. The browser shows the values the *file* holds, and `AnmKey` exposes
`engine_rotation()` / `engine_stretch()` for the loaded form.

The census previously read the first bytes after a track name as
`0,0,0 / -0,-0,-0 / 1,1,1,1 / 0,0,0,1` and called the grouping unknown. Under
the layout above it reads cleanly as translation `(0,0,0)`, rotation
`(-0,-0,-0,1)` — an identity quaternion whose vector part is already
negated — scale `(1,1,1)`, and stretch `(0,0,0,1)`.

## How a clip binds to a model

The file stores **no parent links and no bind pose**: a track is a name and a
list of transforms, nothing more. The binding is by name:

```
Target_CTRL                 2,971 files
Bip01 Spine1                1,583
Bip01 L Clavicle            1,583
Bip01 R Clavicle            1,583
Bip01 L UpperArm            1,583
Bip01 R UpperArm            1,583
Bip01 L Forearm             1,583
Bip01 R Forearm             1,583
Bip01 L Hand                1,583
Bip01 R Hand                1,583
```

These are the same names a `.msh` carries in **section 8**, where each bone is
`char name[32]` plus a 4x4 matrix — see [MSH.md](MSH.md). So the mesh supplies
the hierarchy and the bind matrices, and the animation supplies per-frame
transforms keyed by bone name. Neither file is usable for skinning without the
other.

`Target_CTRL` appears in 2,968 of 3,139 files and is the outlier: it is a
control node, not a Biped bone.

## The event script

Anything after the last key is **plain text**, and `LoadANMData` parses it
itself. 2,227 of the 3,139 files carry one; the other 912 end on the last
keyframe.

```
CallbackPoint { name = "..."  frame = N }
CreateEntity  { frame = N  entity = "..."  attach = "..." }
RagDollData   { effectType = "..."  direction = Push|Pull
                elevation = Upward|Downward  push = Left|Right }
```

| block | occurrences |
|---|---|
| `CallbackPoint` | 9,007 |
| `CreateEntity` | 1,466 |
| `RagDollData` | 427 |

`CallbackPoint` is a named animation event at a frame — the hook a footstep
sound or a hit-frame hangs off. `CreateEntity` spawns an entity at a frame and
attaches it to a named attach point, which is the same attach-point namespace
`.msh` section 3 declares. `RagDollData` describes the ragdoll impulse for a
death animation; the loader validates `direction` against `Push`/`Pull`,
`elevation` against `Upward`/`Downward` and `push` against `Left`/`Right`, and
logs `"animation - %s - illegal ragDoll..."` otherwise.

The browser keeps every `key = value` pair each block holds, not only the ones
the engine acts on, so a field this parser does not recognise is still shown.

## What is still unknown

- **version 1.** `LoadANMData` has a branch for it — a fixed 32 byte track name
  and 28 byte keys with no scale or stretch, the missing fields defaulted to
  identity. Nothing ships in that form, so there is no data to check a reading
  against and the parser refuses it rather than guessing.
- **the bind pose.** The clip has none; it lives in the `.msh`. Playing an
  animation therefore needs both files, and the mesh's bone matrices are what
  the per-frame transforms compose against.
- **whether `stretch` is ever non-identity in practice.** It is a unit
  quaternion on every key, but no census has yet asked how many are the
  identity.
