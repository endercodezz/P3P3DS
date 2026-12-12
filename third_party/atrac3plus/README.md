# ATRAC3plus decoder (LGPL-2.1-or-later)

The sound of P3P's opening movie is ATRAC3plus. There is no public
specification of the format; the only open decoder is Maxim Poliakovski's
reverse-engineered one in [FFmpeg](https://ffmpeg.org). This folder is that
decoder as a separate module, under its own licence: the **GNU Lesser General
Public License, version 2.1 or later** ([`COPYING.LGPLv2.1`](COPYING.LGPLv2.1)).
The rest of P3P3DS stays under the MIT License (maintainer decision,
2026-12-12, #200).

## What is here

| Path | Origin | Licence |
| :--- | :--- | :--- |
| `ffmpeg/` | FFmpeg **n5.1.6**, `libavcodec/`, unchanged (table below) | LGPL-2.1-or-later, © Maxim Poliakovski and the FFmpeg developers |
| `compat/` | P3P3DS: the FFmpeg headers those files include, cut down to what they use | LGPL-2.1-or-later |
| `p3p_compat.c` | P3P3DS: memory and logging, float DSP (C versions), sine windows, single-level VLC tables, inverse MDCT (rotations as in FFmpeg's `mdct_template.c`, own radix-2 FFT) | LGPL-2.1-or-later |
| `p3p_atrac3plus.c`, `include/p3p_atrac3plus.h` | P3P3DS: the C interface | LGPL-2.1-or-later |
| `atrac3plus.cmake` | P3P3DS: the `p3p_atrac3plus` static library | LGPL-2.1-or-later |

n5.1.6 is the last FFmpeg release whose ATRAC3plus decoder uses the old
`FFTContext` MDCT; later ones use `av_tx`, a much larger library. Upstream
files, SHA-256 of the copies here (byte-identical to
`https://raw.githubusercontent.com/FFmpeg/FFmpeg/n5.1.6/libavcodec/<file>`):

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

- Keep `ffmpeg/` byte-identical to upstream. A fix needed there is a minimal
  patch commented `P3P3DS: <reason>` and listed in this README, as for other
  third-party code (AGENTS.md section 5).
- Code added here is LGPL-2.1-or-later: it is linked into one library with
  the upstream files.
- Nothing outside this folder includes its private headers, except
  `tests/test_atrac3plus.cpp`, which tests the MDCT through `compat/fft.h`.

## Binaries

`p3p3ds.3dsx` links this module statically. A binary distribution must carry
the LGPL text, say that the decoder is LGPL code, and let users relink it
with a changed decoder. The Builder release does this: it ships
`COPYING.LGPLv2.1.txt`, a notice in `README.txt`, and the module as its own
`sdk/lib/libp3p_atrac3plus.a`, which the Builder links on the user's
computer; all sources are public in this repository.

## Verification

- `tests/test_atrac3plus.cpp` (CTest `p3p_atrac3plus`): the inverse MDCT
  against a direct DFT, the C interface, the PSMF AU header.
- `tools/movie_reference.py` compares our decode of a movie (`decoded.wav`
  from `p3p_mpeg_dump`) with FFmpeg's (`reference.wav`). On both P3P movies
  with FFmpeg 7.1.1: every frame decodes, at most 1 apart, SNR 108.6 and
  109.6 dB (`docs/CURRENT_STATE.md`).
