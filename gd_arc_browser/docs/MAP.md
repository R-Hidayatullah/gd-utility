# `.map` — level maps

22 files, and the largest assets the game ships: `world001.map` is 818 MB
decompressed, against 1 MB for `mainmenu_mainmenu.map`. Magic is `"MAP"`
followed by the version byte `0x09`, the same three-characters-plus-version
shape `MSH` and `ANM` use.

This was the last of the five undecoded formats to stay a header. It is still
not fully decoded — most of a level is terrain lattice and sector layers, and
neither is read here — but three things are, and between them they are enough to
draw: the head, the region minimaps, and every object placement.

`GAME::Level::Load(void const*, int, bool, bool)` at `Engine.dll` RVA
`0012AF60` is the loader. It reads through a `BinaryReader` from beginning to
end, with no table of contents anywhere in the file, which is why this is
partly recovered by scanning rather than wholly by walking: a stream format
gives up nothing until every field before the one you want is understood.

---

## Head

```
+0x00  char[3]  "MAP"
+0x03  u8       version, 9
+0x04  u32      1,098 – 1,479,967        unknown, tracks file size loosely
+0x08  u32      27 on every file
+0x0C  u32      4 – 14,819               unknown
+0x10  u32      questCount
+0x14  questCount x { u32 len, char path[len] }
       u32      17
```

The quest list is what pins the head down. `+0x10` is one of several
count-shaped fields near the front, and picking the wrong one is not obviously
wrong — until you read that many strings and check what you land on. Reading
exactly `questCount` length-prefixed strings lands on the constant `17` in every
shipped file, at `0x18` in `mainmenu_mainmenu.map` (which has no quests at all)
and at `0x23F1` in `world001.map` (which has 255):

```
Quests/bounties/bl/bq_bl01.qst
Quests/bounties/bl/bq_bl02.qst
...
```

Nothing else in the head reads consistently across both, so it stops there.

## Region minimaps

```
u16 width
u16 height
u16 32                    bits per pixel
width * height x BGRA     top-down
```

`GAME::Region::LoadRegionIcon` and `SetMinimapData(unsigned, unsigned)` are the
loaders. All shipped ones are 256x256.

The bit depth constant is the cheap filter when scanning for these; what makes a
false positive essentially impossible is the alpha column. A minimap uses alpha
as a mask — a pixel is either part of the region or it is not — so **every**
alpha byte across the whole surface is `0x00` or `0xFF`. Requiring that of all
`width * height` of them, rather than of a sample, is what took the count on
`world001.map` from 56 (mostly nonsense dimensions like 24x6931) to 2.

## Placements

The structure that makes a map viewable. `GAME::InstanceGroup::Load` at RVA
`00124320`:

```
u32 nameCount
nameCount x { u32 len, char path[len] }      records/level art/....dbr
u32 instanceCount
instanceCount x 56 bytes:
    +0x00  u32     nameIndex        into the name list above
    +0x04  float   rot[9]           3x3 orientation, row major
    +0x28  float   pos[3]           position
    +0x34  u32     flags            0 on every shipped instance
```

So one group is a palette of records and a list of placements of them:

```
group @0x404A0   58 names, 88 instances
  [ 0] records/ui/mainmenu/skysun_flare01.dbr
  [ 1] records/fx/lights/light_sun.dbr
  [ 3] records/level art/terrain/cliff_slate_20x20_01.dbr
  [ 4] records/level art/flora/trees/treespruce_dead01b.dbr
   inst 0  name=0  pos=(59.39, 28.32, 68.10)
   inst 1  name=1  pos=(51.37, 26.32, 58.52)
   inst 3  name=3  pos=(51.22, 11.54, 67.99)
```

**Positions are region-local, not world.** Every group's placements fall in
roughly `0..150` on each axis, in `world001.map` as much as in the one-region
main menu, so a group is one region's worth of objects and the transform that
puts a region into the world is elsewhere. The viewer therefore shows one group
at a time.

### Why the signature is safe to scan for

The two counts have to be exact and the records have to be well formed, which
together leave nothing to chance:

- the `nameCount` strings must tile their span exactly and be printable ASCII
- every `nameIndex` must land inside the name list
- every one of the three rows of every orientation matrix must be unit length
  to within 4%
- every position component must be finite and inside `1e6`

Checking the first few records is enough to find the real groups but not enough
to reject the false ones: an 818 MB file has offsets where eight records read as
plausible and the rest is noise. Validating the whole array is what took
`world001.map` from 538 groups (and world bounds of `±1e38`) to 152 groups with
bounds of `-10.5 .. 137.6`.

## What is not decoded

Terrain lattices (`GAME::Terrain::Load`, `TerrainPatch::Read`), sector layers
(`SectorLayers::Load`, and the fourteen `SectorDataManager::Read*Data` methods —
fog, climate, ambient, boss, riftgate, PvP, level limit, view distance, damage,
day/night, bloom, adjustment, challenge, name), the grid lattice
(`GridRegion::ReadLatticeChunk`) and navigation. On `world001.map` the
recognised structures account for **0.2%** of the file; on
`mainmenu_mainmenu.map`, 24.8%.

Those percentages are the honest measure of how far this goes. The viewer says
so too rather than presenting the placements as if they were the level.

The reason the percentage is so much lower on `world001.map` than on the main
menu is not that less was recovered — it is that a real level is mostly terrain
and streaming data, and the main menu is a single small region that is mostly
its minimap.

## Census

`tools/maptest.cpp` runs the parser over every `.map` in an archive:

```bash
build/maptest.exe "C:/GOG Games/Grim Dawn/resources/Levels.arc" --all
build/maptest.exe extracted/mainmenu_mainmenu.map --names
```

Across all 22 shipped maps — base game, both expansions, both survival modes and
the bundled mod:

| check | result |
|---|---|
| maps parsed | 22, **0 failures** |
| heads that landed on the constant 17 | 22 of 22 |
| quest references read | 999 |
| region minimaps decoded | 38 |
| placement groups | 837 |
| object placements | 102,023 |

Per file, the ones worth naming:

| file | size | quests | minimaps | groups | placements | recognised |
|---|---|---|---|---|---|---|
| `mainmenu_mainmenu.map` | 1.0 MB | 0 | 1 | 1 | 88 | 24.8% |
| `world001.map` (base) | 818 MB | 255 | 2 | 152 | 17,927 | 0.2% |
| `world001.map` (gdx1) | 1.13 GB | 345 | 3 | 209 | 27,256 | 0.3% |
| `world001.map` (gdx2) | 1.99 GB | 399 | 29 | 387 | 51,925 | 0.6% |
| `survivalworld_g.map` | 7.1 MB | 0 | 0 | 6 | 1,578 | 1.7% |

The 1.99 GB one scans in about 7 seconds, which is every byte of it with both
signatures tried at every offset.

## Where to look next

The head stops at the constant `17`. What follows it differs between the two
files — `mainmenu` continues with eleven more `u32` and then its level name
`MenuLvl`, `world001` with a short list of named entries (`QP_GazerA01`,
`Unique Entities`) — so the next field is conditional on something already read.
Decompiling `Level::Load` would settle it; that is the one thing here that
guessing cannot do, because a stream format has no redundancy to check a guess
against until the guess is already right.
