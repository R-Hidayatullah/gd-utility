# `.wav` and `.ogg` — sound

Everything the game ships as sound is decoded in-process to interleaved 16-bit
PCM and played through `waveOut`, so playback does not depend on what codecs the
system happens to have.

Implementation: [`../src/audio.hpp`](../src/audio.hpp),
[`../src/audio.cpp`](../src/audio.cpp).
Census: [`../tools/mediatest.cpp`](../tools/mediatest.cpp).

## What the game ships

| kind | files | detail |
|---|---|---|
| `.wav` | 6,733 | RIFF/WAVE, all PCM |
| `.ogg` | 134 | Ogg Vorbis, all of them audio — none is video |

Total: 6,867 clips, 932.6 minutes.

### WAVE formats

| tag | bits | channels | files |
|---|---|---|---|
| 1 (PCM) | 16 | mono | 5,499 |
| 1 (PCM) | 16 | stereo | 1,045 |
| 1 (PCM) | 24 | mono | 125 |
| 1 (PCM) | 24 | stereo | 62 |
| 1 (PCM) | 8 | stereo | 2 |

No ADPCM, no float, no compressed WAVE anywhere.

**The 187 24-bit files are why this does its own conversion** rather than
handing the buffer to `PlaySound`: the default Windows wave mapper commonly
refuses 24-bit PCM, so those clips would not play.

## RIFF parsing

The chunk list is walked rather than assuming `fmt ` comes first and is 16 bytes
long. Chunks are word aligned, so an odd `size` is followed by a pad byte.

`WAVE_FORMAT_EXTENSIBLE` (`0xFFFE`) hides the real tag in the first two bytes of
its GUID at `+24` of the `fmt ` body; without unwrapping that, an extensible
24-bit file reads as an unknown codec and gets refused. None of the shipped
files use it, but the format allows it and the parser handles it.

## Sample conversion

Everything becomes signed 16-bit:

| source | conversion |
|---|---|
| 8-bit PCM | unsigned, centred on 128: `(s - 128) * 256` |
| 16-bit PCM | as is |
| 24-bit PCM | little endian, keep the top 16 bits |
| 32-bit PCM | keep the top 16 bits |
| IEEE float | scaled by 32767 and clamped |

## Vorbis

The 134 `.ogg` files are decoded by the vendored
[`../src/third_party/stb_vorbis.c`](../src/third_party/stb_vorbis.c) (public
domain, v1.22). This is the only third-party decoder in the project; the
reasoning is in the main README.

The video's soundtrack goes through the same decoder, but it lives in a
multiplexed Ogg that a plain Vorbis decoder will not read, so it is re-muxed
first — see [OGG.md](OGG.md#remuxing).

## Playback

`AudioOut` is a `waveOut` device fed by a pull callback on its own thread:

- four blocks of 32 ms, which is short enough that pause and seek feel immediate
  and long enough that the refill thread is nowhere near the wire;
- `CALLBACK_EVENT` plus a worker thread, rather than `CALLBACK_FUNCTION` —
  calling back into `waveOut*` from the callback is documented as risky;
- volume is applied to the samples on the way out rather than through
  `waveOutSetVolume`, which is a per-device control the user may share with
  other applications.

`ClipPlayer` sits on top with a play cursor, and supports play, pause, stop,
seek and loop while playing. A clip is decoded whole into memory; the largest
thing the game ships decodes to about 60 MB, and anything over 512 MB is
refused rather than attempted.

A peak envelope — one min/max pair per bucket, 4,096 buckets — is built once at
decode time so the waveform display never walks the samples while painting.

## Measured

| check | result |
|---|---|
| decoded | 6,867, **0 failures** |
| total | 932.6 minutes |
| PCM 16-bit | 6,544 |
| PCM 24-bit | 187 |
| PCM 8-bit | 2 |
| Ogg Vorbis | 134 |
