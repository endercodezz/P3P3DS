# ATRAC3plus decoder (LGPL-2.1-or-later)

The sound of P3P's opening movie is ATRAC3plus. There is no public
specification of the format; the only open decoder is Maxim Poliakovski's
reverse-engineered one in [FFmpeg](https://ffmpeg.org). This folder is a C++
port of that decoder, a separate module under its own licence: the **GNU
Lesser General Public License, version 2.1 or later**
([`COPYING.LGPLv2.1`](COPYING.LGPLv2.1)), because it is a derivative of the
FFmpeg code. The rest of P3P3DS is under the GPL-3.0-or-later (#231), with
which this licence is compatible (maintainer decisions, 2026-12-12: #200 for
the module, #202 for the port to C++).

## What is here

The public interface is `include/p3p3ds/atrac3plus.hpp`:
`p3p3ds::atrac3plus::Decoder::create(channels, block_align)` and
`Decoder::decode(frame, out)`, which writes 2048 interleaved S16 samples per
channel. Everything in `src/` is private to the module.

| Path | Origin | Licence |
| :--- | :--- | :--- |
| `src/unpack.cpp` | port of `atrac3plus.c` (bitstream unpacking, VLC tables) | LGPL-2.1-or-later, © Maxim Poliakovski |
| `src/dsp.cpp` | port of `atrac3plusdsp.c` (tones, power compensation, IMDCT, IPQF) and of the sine windows of `sinewin_tablegen.h` | LGPL-2.1-or-later, © Maxim Poliakovski, the FFmpeg developers |
| `src/decoder.cpp` | port of `atrac3plusdec.c` (frame decoding) behind the `Decoder` class | LGPL-2.1-or-later, © Maxim Poliakovski |
| `src/atrac.cpp` | port of the gain compensation of `atrac.c` | LGPL-2.1-or-later, © Maxim Poliakovski, Benjamin Larsson |
| `src/atrac3plus.hpp`, `src/atrac3plus_data.hpp` | ports of `atrac3plus.h`, `atrac.h` and `atrac3plus_data.h` | LGPL-2.1-or-later, © Maxim Poliakovski |
| `src/bitreader.hpp` | P3P3DS: bit reader and single-level VLC tables with the semantics of FFmpeg's `get_bits.h` and `ff_init_vlc_from_lengths` | LGPL-2.1-or-later |
| `src/imdct.hpp`, `src/imdct.cpp` | P3P3DS: inverse MDCT with the rotations of FFmpeg's `mdct_template.c` around an own radix-2 FFT | LGPL-2.1-or-later |
| `include/p3p3ds/atrac3plus.hpp` | P3P3DS: the interface | LGPL-2.1-or-later |
| `atrac3plus.cmake` | P3P3DS: the `p3p_atrac3plus` static library | LGPL-2.1-or-later |

The port keeps FFmpeg's algorithm and arithmetic: the same tables, the same
order of float operations, double where FFmpeg computes in double. FFmpeg's
codec framework (`AVCodecContext`, `AVFrame`, logging, the float DSP and FFT
contexts) is replaced by the `Decoder` class and plain C++. On both P3P movies
the port's output is byte-identical to the unmodified FFmpeg C files linked
with P3P3DS glue (#200) `[VERIFIED]` (Verification below).

### Source

FFmpeg **n5.1.6**, `libavcodec/`: the last release whose ATRAC3plus decoder
uses the old `FFTContext` MDCT; later ones use `av_tx`, a much larger
library. SHA-256 of the files ported
(`https://raw.githubusercontent.com/FFmpeg/FFmpeg/n5.1.6/libavcodec/<file>`;
the unmodified copies are in the history of this folder, commit `d2bac1b`):

| File | SHA-256 |
| :--- | :--- |
| `atrac.c` | `39e9aa98d9558b24e435fe96c7125a8f6fb7c95a9f5447884047101b1d09b956` |
| `atrac.h` | `92a1c929473bccda38454d3c145f679c82ee1ac7ee010841c0a88a54469c850c` |
| `atrac3plus.c` | `eabb592407fccc475bba4db79112d04da1e074ef2c1ed35c4d1568221f76d681` |
| `atrac3plus.h` | `9cedbfb13727c7b6050408aaecb7f04aa7d28ef41cfb29d7e506bbc3ad6fc0dd` |
| `atrac3plus_data.h` | `4d4b01fe20383ae4339809f5a68d43e7f3278706ad705e80e6e405545cad4045` |
| `atrac3plusdec.c` | `e87f4d0a559e2d5a8502bcc85ab0d266eb8a945b2a531051dc6d937d0320c915` |
| `atrac3plusdsp.c` | `96f361aec8d900c6b337c36c2f857e0e6a07a5924b015942076af09430cd5186` |

PPSSPP's `ext/at3_standalone` and jpcsp's Java port derive from the same
decoder; neither was used (PPSSPP's copy mixes in GPL project code).

## Rules

- Everything here is LGPL-2.1-or-later and keeps its FFmpeg copyright
  headers. A ported file says what it was ported from.
- A change to the decoding must keep `decoded.wav` of both movies equal to
  the hashes under Verification, or say in its pull request why not.
- Nothing outside this folder includes `src/`, except
  `tests/test_atrac3plus.cpp`, which tests the inverse MDCT through
  `src/imdct.hpp`.

## Binaries

`p3p3ds.3dsx` links this module statically. A binary distribution must carry
the LGPL text, say that the decoder is LGPL code, and let users relink it
with a changed decoder. The Builder release does this: it ships
`COPYING.LGPLv2.1.txt`, a notice in `README.txt`, and the module as its own
`sdk/lib/libp3p_atrac3plus.a`, which the Builder links on the user's
computer; all sources are public in this repository.

## Verification

- `tests/test_atrac3plus.cpp` (CTest `p3p_atrac3plus`): the inverse MDCT
  against a direct DFT, the `Decoder` interface, the PSMF AU header.
- `tools/movie_reference.py` compares our decode of a movie (`decoded.wav`
  from `p3p_mpeg_dump`) with FFmpeg's (`reference.wav`). On both P3P movies
  with FFmpeg 7.1.1: every frame decodes, at most 1 apart, SNR 108.6 and
  109.6 dB (`docs/CURRENT_STATE.md`). The C++ port's `decoded.wav` has the
  same SHA-256 as that of the C files it replaced (#202), also under
  trap-mode UBSan:

  | Movie | `decoded.wav` SHA-256 |
  | :--- | :--- |
  | `P3OPMV_P3P.pmsf` | `39d8e7702bd1e27503ada1bc47bd8c9990adefb4ba2349fd97b787227f6849fe` |
  | `P3OPMV_P3PB.pmsf` | `a174bdcd70c7bba64a5e4835bc5048baad0732933384e674b12508cf14353234` |
