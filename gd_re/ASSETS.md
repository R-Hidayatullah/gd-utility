# Asset systems

Where each asset pipeline lives, with the entry points worth breakpointing.
Addresses are **RVAs** — add the module imagebase (`Engine.dll` loads at
`0x180000000` by default in IDA; the dump is rebase-independent).

Almost everything is in `Engine.dll`. `Game.dll` consumes these systems rather
than implementing them, and `Grim Dawn.exe` only wires them together.

Compression is LZ4, statically linked into **both** modules and re-exported by
each rather than shared — `Grim Dawn.exe` exports 25 `LZ4_*` symbols
(`LZ4_decompress_safe` @ `0x14026F410`, `LZ4_compress_default` @ `0x14026D400`)
and `Engine.dll` carries its own copy. Neither imports it from the other.
Archive and database decompression both bottom out in that code.

Third-party libraries shipped alongside, all loaded by `Engine.dll`:
`freeimage.dll` (image decode), `libogg.dll` (Ogg), `lua51.dll` (scripting),
`DS8Sound.dll` (DirectSound 8 backend), `DevIL.dll` (toolchain only, game root).

---

## Archive / virtual file system  (`.arc`)

`Engine.dll`, category `archive` — 191 functions, 30 classes.

| RVA | Symbol |
|---|---|
| `00038FF0` | `Archive::OpenRead(char const*)` |
| `000398C0` | `Archive::GetFileEntry(int) -> FileEntry const&` |
| `00039700` | `Archive::FindMatchingFiles(mem::vector<int>&, string const&)` |
| `000398B0` | `Archive::GetNumFiles() const` |
| `000390F0` | `Archive::Close(bool)` |

`Archive` is the raw container. It is wrapped by a file-system source:

| RVA | Symbol |
|---|---|
| `00081950` | `FileSourceArchive::Attach(char const*, char const*)` — mounts one `.arc` |
| `00081EF0` | `FileSourceArchive::OpenFile(char const*, FileMode, char const*)` |
| `00082070` | `FileSourceArchive::GetMatchingFiles(string const&, bool, vector<string>&)` |
| `000825D0` | `FileSourceArchive::FindFilePath(char const*, string&) const` |

and mounted into the searchable namespace by `FileSystem` (24 methods):

| RVA | Symbol |
|---|---|
| `00084980` | `FileSystem::AddSourceArchive(Partition, string const&, char const*, ...)` |
| `00084440` | `FileSystem::AddSource(Partition, string const&, char const*, ...)` |
| `00084C90` | `FileSystem::OpenFile(char const*, FileMode)` |
| `00085160` | `FileSystem::DoesFileExist(char const*)` |
| `00085300` | `FileSystem::DebugLog()` — dumps the mount table |

Resource lifetime sits on top of that in `BaseResourceManager` (20 methods,
`0003A9E0`): `LoadResource`, `UnloadUnreferencedResources`, `EvictOldResources`,
`MaintainBudget`, `WriteResourceLog`.

> The install ships `ArchiveTool.exe` at the game root, which packs and unpacks
> `.arc` officially — check it before writing an extractor.

## Database  (`.arz` / `.dbr` records)

`Engine.dll`, category `database` — 116 functions. `LoadTable` (37 methods,
`0013A900`) is the text/DBR view; `LoadTableBinary` (33 methods) is the packed
`database.arz` view.

| RVA | Symbol |
|---|---|
| `0013DBA0` | `LoadTableBinary::Deserialize(BinaryReader&)` — the `.arz` record parser |
| `0013DF80` | `LoadTableBinary::Serialize(_iobuf*) const` |
| `0013E1F0` | `LoadTableBinary::GetValue(char const*, char const*) const` |
| `0013E3C0` | `GetInt` / `0013E3E0` `GetFloat` / `0013E400` `GetBool` |
| `0013E5A0` | `GetArrayInt` / `0013E970` `GetArrayFloat` / `0013ED30` `GetArrayValue` |
| `0013F3F0` | `GetNumElementsForField(char const*) const` |

Reached from `Engine::GetDatabaseArchive` (`00076690`) and
`Engine::GetDatabaseArchiveChecksum` (`000766D0`). The EXE holds the string
`Error decompressing database record: %d` at `0x1402C23D8`, which is the
failure path of the LZ4 call above.

## 3D models  (`.msh`)

`Engine.dll`, category `model3d` — 372 functions. `GraphicsMesh` (67 methods)
is the resource; `GraphicsMeshInstance` (103 methods) is the per-entity view.

| RVA | Symbol |
|---|---|
| `000B5810` | `GraphicsMesh::Initialize(string const&, void const*, int)` — **the MSH parser** |
| `000B34E0` | `GraphicsMesh::GetMIFData(bool) const` |
| `000BA420` | `GetNumVertices` / `0004E010` `GetNumFaces` / `000BA440` `GetNumFaceSets` |
| `000BA4C0` | `GetVertexBuffer` / `000BA4E0` `GetVertexDeclaration` / `000BA500` `GetIndexBuffer` |
| `000BC5B0` | `GetFaces(vector<LocalFace>&)` / `000BC610` `GetVerts(vector<LocalVertex>&)` |
| `000B9240` | `GetNumBones` / `000B9830` `GetBone(unsigned)` / `000B97D0` `GetBoneIndex(Name const&)` |
| `000B9260` | `GetNumHitBoxes` / `000B9420` `GetHitBox` |
| `000BA3F0` | `GetMaterial(unsigned)` / `000B9280` `GetNumMaterials` |
| `000BA4A0` | `GetBoundingBox` / `000BA3A0` `GetOBBox` |

`GetFaces` / `GetVerts` return decoded geometry into plain vectors — the
cleanest hook for a mesh exporter, no vertex-declaration decoding needed.

Related: `PhysicsMesh` / `PhysicsMesh_Bullet` (collision), `NavMeshBuilder`,
`Terrain` / `TerrainPatch`, `Decal`, `Billboard`.

## Animation  (`.anm`)

`Engine.dll`, category `animation` — 105 functions, 13 classes.

| RVA | Symbol |
|---|---|
| `00098A00` | `GraphicsAnim::LoadANMData(void const*, int, int)` — **the ANM parser** |
| `00099850` | `GraphicsAnim::Initialize(string const&, void const*, int)` |
| `00099EB0` | `GraphicsAnim::GetCreateEntity(unsigned) const` |

Runtime state: `SkeletalPose` (22 methods, `0000CE30`), `AnimChannel`
(17 methods, `0000CE80`), `FusedBone` (6), `JointDescription` (3).
`Actor` contributes 19 animation methods. Pose-to-world conversion is
`GraphicsMesh::GetAbsCoords(SkeletalPose const&, Coords* const)` at `000B9860`.

> `AnimationCompiler.exe` at the game root is the official ANM producer.

## Textures  (`.tex`)

`Engine.dll`, category `texture` — 190 functions, 53 classes.

| RVA | Symbol |
|---|---|
| `000EB3D0` | `GraphicsTexture::Initialize(string const&, void const*, int)` — **the TEX parser** |
| `000EB230` | `GraphicsTexture::GetDataLength(File*)` |
| `000EB660` | `GraphicsTexture::InitializeDefault()` |

`Image` (14 methods, `0011D7D0`) and `ImageResource` (6, `0004DFE0`) handle 2D
/ UI bitmaps and decode common formats through `freeimage.dll`; `NoiseTexture`
(14), `TerrainType` (7) and `WaterType` (14) are procedural or layered users.
`Engine::GetImageResourceManager` is at `000740B0`.

> `BitmapCreator.exe` at the game root builds `.tex` files.

## Sound

`Engine.dll`, category `sound` — 227 functions, 16 classes.

| Class | Methods | RVA |
|---|---|---|
| `SoundManager` | 77 | `0000E9F0` |
| `AmbianceManager` | 35 | `00031F80` |
| `Jukebox` (music) | 30 | `00031DA0` |
| `SoundPak` | 26 | `0000EA40`, `Load(LoadTable const&)` @ `001B7D50` |
| `SoundEntity` | 13 | `00049850` |
| `SoundDescriptor` | 9 | `0000BF50` |
| `SoundSystem` | 7 | `00008730` |
| `SoundStream` / `SoundSample` | 4 / 2 | `0000E660` / `0000E710` |

Backend is `DS8Sound.dll` (DirectSound 8, 81 exported symbols) — not FMOD.
`SoundManager::GetSoundResourceManager` is at `0005DA10`.

## Video

`TheoraVideoPlayer` (9 methods, `001D8AD0`) over `VideoPlayer` (2, `001D88B0`).
Ogg Theora via the shipped `libogg.dll`; the EXE references `video/intro.ogg`
at `0x14029C408`.

## Shaders and particles

`GraphicsShader2` — 25 methods at `000E6560`: `FindStyleByName`, `Begin`,
`SetTexture`, `Render`, `End`. Loaded via `GraphicsEngine::LoadShader2`.

Particles, category `particle` — 135 functions: `Emitter` (45, `000257E0`),
`EffectEntity` (31), `EmitterData` (24), `ColorPulse` (14), `PieOmatic` (10).

## World / level streaming

Category `world` — 825 functions, the largest engine subsystem. `World`,
`Region`, `RegionLoader`, `Level`, `Sector*`, `ZoneManager`, `GridSystem`,
`NavManager`, `FOWManager`, `WeatherManager`, `InstanceGroup*`.

> `MapCompiler.exe` builds the level data.

---

## Regenerating any of this

```bash
python gd_re/scripts/classindex.py Engine                    # all categories
python gd_re/scripts/report.py Engine archive texture        # full signatures
python gd_re/scripts/entrypoints.py Engine GraphicsMesh      # one class
```
