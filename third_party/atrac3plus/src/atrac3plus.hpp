/*
 * ATRAC3+ compatible decoder
 *
 * Copyright (c) 2010-2013 Maxim Poliakovski
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */
// P3P3DS: C++ port of FFmpeg n5.1.6 libavcodec/atrac3plus.h and atrac.h (#202): the same
// declarations in namespace p3p3ds::atrac3plus, without FFmpeg's codec API.
// LGPL-2.1-or-later as the original; see ../README.md.

/**
 * @file
 * Global structures, constants and data for ATRAC3+ decoder.
 */
#pragma once

#include <cstdint>
#include <vector>

#include "bitreader.hpp"
#include "imdct.hpp"

namespace p3p3ds::atrac3plus {

/** Gain control parameters for one subband (FFmpeg libavcodec/atrac.h). */
struct AtracGainInfo {
    int   num_points;   ///< number of gain control points
    int   lev_code[7];  ///< level at corresponding control point
    int   loc_code[7];  ///< location of gain control points
};

/** Gain compensation context structure. */
struct AtracGCContext {
    float   gain_tab1[16];  ///< gain compensation level table
    float   gain_tab2[31];  ///< gain compensation interpolation table
    int     id2exp_offset;  ///< offset for converting level index into level exponent
    int     loc_scale;      ///< scale of location code = 2^loc_scale samples
    int     loc_size;       ///< size of location code in samples
};

void init_gain_compensation(AtracGCContext *gctx, int id2exp_offset, int loc_scale);
void gain_compensation(AtracGCContext *gctx, float *in, float *prev,
                       AtracGainInfo *gc_now, AtracGainInfo *gc_next,
                       int num_samples, float *out);

/** Global unit sizes */
constexpr int ATRAC3P_SUBBANDS = 16; //< number of PQF subbands
constexpr int ATRAC3P_SUBBAND_SAMPLES = 128; //< number of samples per subband
constexpr int ATRAC3P_FRAME_SAMPLES = (ATRAC3P_SUBBAND_SAMPLES * ATRAC3P_SUBBANDS);
constexpr int ATRAC3P_PQF_FIR_LEN = 12; //< length of the prototype FIR of the PQF

/** Global constants */
constexpr int ATRAC3P_POWER_COMP_OFF = 15; //< disable power compensation

/** ATRAC3+ channel unit types */
enum Atrac3pChannelUnitTypes {
    CH_UNIT_MONO       = 0, ///< unit containing one coded channel
    CH_UNIT_STEREO     = 1, ///< unit containing two jointly-coded channels
    CH_UNIT_EXTENSION  = 2, ///< unit containing extension information
    CH_UNIT_TERMINATOR = 3  ///< unit sequence terminator
};

/** Per-channel IPQF history */
struct Atrac3pIPQFChannelCtx {
    alignas(32) float buf1[ATRAC3P_PQF_FIR_LEN * 2][8];
    alignas(32) float buf2[ATRAC3P_PQF_FIR_LEN * 2][8];
    int pos;
};

/** Amplitude envelope of a group of sine waves */
struct Atrac3pWaveEnvelope {
    int has_start_point;    ///< indicates start point within the GHA window
    int has_stop_point;     ///< indicates stop point within the GHA window
    int start_pos;          ///< start position expressed in n*4 samples
    int stop_pos;           ///< stop  position expressed in n*4 samples
};

/** Parameters of a group of sine waves */
struct Atrac3pWavesData {
    Atrac3pWaveEnvelope pend_env;   ///< pending envelope from the previous frame
    Atrac3pWaveEnvelope curr_env;   ///< group envelope from the current frame
    int num_wavs;           ///< number of sine waves in the group
    int start_index;        ///< start index into global tones table for that subband
};

/** Parameters of a single sine wave */
struct Atrac3pWaveParam {
    int   freq_index;   ///< wave frequency index
    int   amp_sf;       ///< quantized amplitude scale factor
    int   amp_index;    ///< quantized amplitude index
    int   phase_index;  ///< quantized phase index
};

/** Sound channel parameters */
struct Atrac3pChanParams {
    int ch_num;
    int num_coded_vals;         ///< number of transmitted quant unit values
    int fill_mode;
    int split_point;
    int table_type;             ///< table type: 0 - tone?, 1- noise?
    int qu_wordlen[32];         ///< array of word lengths for each quant unit
    int qu_sf_idx[32];          ///< array of scale factor indexes for each quant unit
    int qu_tab_idx[32];         ///< array of code table indexes for each quant unit
    int16_t spectrum[2048];     ///< decoded IMDCT spectrum
    uint8_t power_levs[5];      ///< power compensation levels

    /* imdct window shape history (2 frames) for overlapping. */
    uint8_t wnd_shape_hist[2][ATRAC3P_SUBBANDS];    ///< IMDCT window shape, 0=sine/1=steep
    uint8_t *wnd_shape;         ///< IMDCT window shape for current frame
    uint8_t *wnd_shape_prev;    ///< IMDCT window shape for previous frame

    /* gain control data history (2 frames) for overlapping. */
    AtracGainInfo gain_data_hist[2][ATRAC3P_SUBBANDS];  ///< gain control data for all subbands
    AtracGainInfo *gain_data;       ///< gain control data for next frame
    AtracGainInfo *gain_data_prev;  ///< gain control data for previous frame
    int num_gain_subbands;      ///< number of subbands with gain control data

    /* tones data history (2 frames) for overlapping. */
    Atrac3pWavesData tones_info_hist[2][ATRAC3P_SUBBANDS];
    Atrac3pWavesData *tones_info;
    Atrac3pWavesData *tones_info_prev;
};

/* Per-unit sine wave parameters */
struct Atrac3pWaveSynthParams {
    int tones_present;                      ///< 1 - tones info present
    int amplitude_mode;                     ///< 1 - low range, 0 - high range
    int num_tone_bands;                     ///< number of PQF bands with tones
    uint8_t tone_sharing[ATRAC3P_SUBBANDS]; ///< 1 - subband-wise tone sharing flags
    uint8_t tone_master[ATRAC3P_SUBBANDS];  ///< 1 - subband-wise tone channel swapping
    uint8_t invert_phase[ATRAC3P_SUBBANDS]; ///< 1 - subband-wise phase inversion
    int tones_index;                        ///< total sum of tones in this unit
    Atrac3pWaveParam waves[48];
};

/** Channel unit parameters */
struct Atrac3pChanUnitCtx {
    /* channel unit variables */
    int unit_type;                          ///< unit type (mono/stereo)
    int num_quant_units;
    int num_subbands;
    int used_quant_units;                   ///< number of quant units with coded spectrum
    int num_coded_subbands;                 ///< number of subbands with coded spectrum
    int mute_flag;                          ///< mute flag
    int use_full_table;                     ///< 1 - full table list, 0 - restricted one
    int noise_present;                      ///< 1 - global noise info present
    int noise_level_index;                  ///< global noise level index
    int noise_table_index;                  ///< global noise RNG table index
    uint8_t swap_channels[ATRAC3P_SUBBANDS];    ///< 1 - perform subband-wise channel swapping
    uint8_t negate_coeffs[ATRAC3P_SUBBANDS];    ///< 1 - subband-wise IMDCT coefficients negation
    Atrac3pChanParams channels[2];

    /* Variables related to GHA tones */
    Atrac3pWaveSynthParams wave_synth_hist[2];     ///< waves synth history for two frames
    Atrac3pWaveSynthParams *waves_info;
    Atrac3pWaveSynthParams *waves_info_prev;

    Atrac3pIPQFChannelCtx ipqf_ctx[2];
    alignas(32) float prev_buf[2][ATRAC3P_FRAME_SAMPLES]; ///< overlapping buffer
};

/** Error codes, as negative ints like FFmpeg's AVERROR values. */
constexpr int kInvalidData = -1;
constexpr int kUnsupported = -2;

/** The VLC tables of the bitstream parser, built on first use. */
struct VlcTables {
    Vlc wl[4], sf[8], ct[4], spec[112], gain[11], tone[7];
    std::vector<VlcEntry> storage;
};
const VlcTables &vlc_tables();

/**
 * Decode bitstream data of a channel unit.
 *
 * @param[in]     gb            the bit reader
 * @param[in,out] ctx           ptr to the channel unit context
 * @param[in]     num_channels  number of channels to process
 * @return result code: 0 = OK, otherwise - error code
 */
int decode_channel_unit(BitReader &gb, Atrac3pChanUnitCtx *ctx, int num_channels);

/** Synthesize sine waves for a particular subband. */
void generate_tones(Atrac3pChanUnitCtx *ch_unit, int ch_num, int sb, float *out);

/** Perform power compensation aka noise dithering. */
void power_compensation(Atrac3pChanUnitCtx *ctx, int ch_index, float *sp, int rng_index, int sb_num);

/**
 * Regular IMDCT and windowing without overlapping,
 * with spectrum reversal in the odd subbands.
 */
void imdct(const Imdct &mdct, float *pIn, float *pOut, int wind_id, int sb);

/**
 * Subband synthesis filter based on the polyphase quadrature (pseudo-QMF)
 * filter bank.
 */
void ipqf(const Imdct &dct, Atrac3pIPQFChannelCtx *hist, const float *in, float *out);

extern const uint16_t qu_to_spec_pos[33];
extern const float sf_tab[64];
extern const float mant_tab[8];

/** Plain C versions of FFmpeg's float DSP functions (libavutil/float_dsp.c). */
inline void vector_fmul(float *dst, const float *src0, const float *src1, int len) {
    for (int i = 0; i < len; i++)
        dst[i] = src0[i] * src1[i];
}
inline void vector_fmac_scalar(float *dst, const float *src, float mul, int len) {
    for (int i = 0; i < len; i++)
        dst[i] += src[i] * mul;
}
inline void vector_fmul_scalar(float *dst, const float *src, float mul, int len) {
    for (int i = 0; i < len; i++)
        dst[i] = src[i] * mul;
}
inline void vector_fmul_reverse(float *dst, const float *src0, const float *src1, int len) {
    src1 += len - 1;
    for (int i = 0; i < len; i++)
        dst[i] = src0[i] * src1[-i];
}

} // namespace p3p3ds::atrac3plus
