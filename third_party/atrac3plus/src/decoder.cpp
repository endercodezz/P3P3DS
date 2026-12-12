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

/**
 * @file
 * Sony ATRAC3+ compatible decoder.
 *
 * Technical description of this codec can be found here:
 * http://wiki.multimedia.cx/index.php?title=ATRAC3plus
 *
 * Kudos to Benjamin Larsson and Michael Karcher
 * for their precious technical help!
 */

// P3P3DS: C++ port of FFmpeg n5.1.6 libavcodec/atrac3plusdec.c (#202): the
// same frame decoding behind p3p3ds::atrac3plus::Decoder instead of FFmpeg's
// codec API; output is interleaved S16. LGPL-2.1-or-later as the original;
// see ../README.md.

#include "p3p3ds/atrac3plus.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "atrac3plus.hpp"

namespace p3p3ds::atrac3plus {

namespace {

constexpr uint8_t channel_map[8][8] = {
    { 0, },
    { 0, 1, },
    { 0, 1, 2, },
    { 0, 1, 2, 3, },
    { 0, },
    { 0, 1, 2, 4, 5, 3, },
    { 0, 1, 2, 4, 5, 6, 3, },
    { 0, 1, 2, 4, 5, 6, 7, 3, },
};

} // namespace

struct Decoder::State {
    alignas(32) float samples[2][ATRAC3P_FRAME_SAMPLES];  ///< quantized MDCT spectrum
    alignas(32) float mdct_buf[2][ATRAC3P_FRAME_SAMPLES]; ///< output of the IMDCT
    alignas(32) float time_buf[2][ATRAC3P_FRAME_SAMPLES]; ///< output of the gain compensation
    alignas(32) float outp_buf[2][ATRAC3P_FRAME_SAMPLES];

    AtracGCContext gainc_ctx;   ///< gain compensation context
    Imdct mdct{8, -1.0};        ///< subband IMDCT (ff_atrac3p_init_imdct)
    Imdct ipqf_dct{5, 32.0 / 32768.0}; ///< IDCT used by IPQF

    std::vector<Atrac3pChanUnitCtx> ch_units; ///< global channel units

    int num_channel_blocks;     ///< number of channel blocks
    uint8_t channel_blocks[5];  ///< channel configuration descriptor
    const uint8_t *channel_map; ///< channel layout map

    int channels;
    int block_align;
    std::vector<std::vector<float>> planes; ///< decoded samples per output channel
    std::vector<uint8_t> packet;            ///< one frame plus kPadding zero bytes
};

namespace {

using State = Decoder::State;

bool set_channel_params(State *ctx, int channels)
{
    std::memset(ctx->channel_blocks, 0, sizeof(ctx->channel_blocks));

    switch (channels) {
    case 1:
        ctx->num_channel_blocks = 1;
        ctx->channel_blocks[0]  = CH_UNIT_MONO;
        break;
    case 2:
        ctx->num_channel_blocks = 1;
        ctx->channel_blocks[0]  = CH_UNIT_STEREO;
        break;
    case 3:
        ctx->num_channel_blocks = 2;
        ctx->channel_blocks[0]  = CH_UNIT_STEREO;
        ctx->channel_blocks[1]  = CH_UNIT_MONO;
        break;
    case 4:
        ctx->num_channel_blocks = 3;
        ctx->channel_blocks[0]  = CH_UNIT_STEREO;
        ctx->channel_blocks[1]  = CH_UNIT_MONO;
        ctx->channel_blocks[2]  = CH_UNIT_MONO;
        break;
    case 6:
        ctx->num_channel_blocks = 4;
        ctx->channel_blocks[0]  = CH_UNIT_STEREO;
        ctx->channel_blocks[1]  = CH_UNIT_MONO;
        ctx->channel_blocks[2]  = CH_UNIT_STEREO;
        ctx->channel_blocks[3]  = CH_UNIT_MONO;
        break;
    case 7:
        ctx->num_channel_blocks = 5;
        ctx->channel_blocks[0]  = CH_UNIT_STEREO;
        ctx->channel_blocks[1]  = CH_UNIT_MONO;
        ctx->channel_blocks[2]  = CH_UNIT_STEREO;
        ctx->channel_blocks[3]  = CH_UNIT_MONO;
        ctx->channel_blocks[4]  = CH_UNIT_MONO;
        break;
    case 8:
        ctx->num_channel_blocks = 5;
        ctx->channel_blocks[0]  = CH_UNIT_STEREO;
        ctx->channel_blocks[1]  = CH_UNIT_MONO;
        ctx->channel_blocks[2]  = CH_UNIT_STEREO;
        ctx->channel_blocks[3]  = CH_UNIT_STEREO;
        ctx->channel_blocks[4]  = CH_UNIT_MONO;
        break;
    default:
        return false;
    }

    ctx->channel_map = channel_map[channels - 1];

    return true;
}

void decode_residual_spectrum([[maybe_unused]] State *ctx, Atrac3pChanUnitCtx *ch_unit,
                                     float out[2][ATRAC3P_FRAME_SAMPLES],
                                     int num_channels)
{
    int i, sb, ch, qu, nspeclines, RNG_index;
    float *dst, q;
    int16_t *src;
    /* calculate RNG table index for each subband */
    int sb_RNG_index[ATRAC3P_SUBBANDS] = { 0 };

    if (ch_unit->mute_flag) {
        for (ch = 0; ch < num_channels; ch++)
            std::memset(out[ch], 0, ATRAC3P_FRAME_SAMPLES * sizeof(*out[ch]));
        return;
    }

    for (qu = 0, RNG_index = 0; qu < ch_unit->used_quant_units; qu++)
        RNG_index += ch_unit->channels[0].qu_sf_idx[qu] +
                     ch_unit->channels[1].qu_sf_idx[qu];

    for (sb = 0; sb < ch_unit->num_coded_subbands; sb++, RNG_index += 128)
        sb_RNG_index[sb] = RNG_index & 0x3FC;

    /* inverse quant and power compensation */
    for (ch = 0; ch < num_channels; ch++) {
        /* clear channel's residual spectrum */
        std::memset(out[ch], 0, ATRAC3P_FRAME_SAMPLES * sizeof(*out[ch]));

        for (qu = 0; qu < ch_unit->used_quant_units; qu++) {
            src        = &ch_unit->channels[ch].spectrum[qu_to_spec_pos[qu]];
            dst        = &out[ch][qu_to_spec_pos[qu]];
            nspeclines = qu_to_spec_pos[qu + 1] -
                         qu_to_spec_pos[qu];

            if (ch_unit->channels[ch].qu_wordlen[qu] > 0) {
                q = sf_tab[ch_unit->channels[ch].qu_sf_idx[qu]] *
                    mant_tab[ch_unit->channels[ch].qu_wordlen[qu]];
                for (i = 0; i < nspeclines; i++)
                    dst[i] = src[i] * q;
            }
        }

        for (sb = 0; sb < ch_unit->num_coded_subbands; sb++)
            power_compensation(ch_unit, ch, &out[ch][0],
                                          sb_RNG_index[sb], sb);
    }

    if (ch_unit->unit_type == CH_UNIT_STEREO) {
        for (sb = 0; sb < ch_unit->num_coded_subbands; sb++) {
            if (ch_unit->swap_channels[sb]) {
                for (i = 0; i < ATRAC3P_SUBBAND_SAMPLES; i++)
                    std::swap(out[0][sb * ATRAC3P_SUBBAND_SAMPLES + i], out[1][sb * ATRAC3P_SUBBAND_SAMPLES + i]);
            }

            /* flip coefficients' sign if requested */
            if (ch_unit->negate_coeffs[sb])
                for (i = 0; i < ATRAC3P_SUBBAND_SAMPLES; i++)
                    out[1][sb * ATRAC3P_SUBBAND_SAMPLES + i] = -(out[1][sb * ATRAC3P_SUBBAND_SAMPLES + i]);
        }
    }
}

void reconstruct_frame(State *ctx, Atrac3pChanUnitCtx *ch_unit,
                              int num_channels)
{
    int ch, sb;

    for (ch = 0; ch < num_channels; ch++) {
        for (sb = 0; sb < ch_unit->num_subbands; sb++) {
            /* inverse transform and windowing */
            imdct(ctx->mdct,
                             &ctx->samples[ch][sb * ATRAC3P_SUBBAND_SAMPLES],
                             &ctx->mdct_buf[ch][sb * ATRAC3P_SUBBAND_SAMPLES],
                             (ch_unit->channels[ch].wnd_shape_prev[sb] << 1) +
                             ch_unit->channels[ch].wnd_shape[sb], sb);

            /* gain compensation and overlapping */
            gain_compensation(&ctx->gainc_ctx,
                                       &ctx->mdct_buf[ch][sb * ATRAC3P_SUBBAND_SAMPLES],
                                       &ch_unit->prev_buf[ch][sb * ATRAC3P_SUBBAND_SAMPLES],
                                       &ch_unit->channels[ch].gain_data_prev[sb],
                                       &ch_unit->channels[ch].gain_data[sb],
                                       ATRAC3P_SUBBAND_SAMPLES,
                                       &ctx->time_buf[ch][sb * ATRAC3P_SUBBAND_SAMPLES]);
        }

        /* zero unused subbands in both output and overlapping buffers */
        std::memset(&ch_unit->prev_buf[ch][ch_unit->num_subbands * ATRAC3P_SUBBAND_SAMPLES],
               0,
               (ATRAC3P_SUBBANDS - ch_unit->num_subbands) *
               ATRAC3P_SUBBAND_SAMPLES *
               sizeof(ch_unit->prev_buf[ch][ch_unit->num_subbands * ATRAC3P_SUBBAND_SAMPLES]));
        std::memset(&ctx->time_buf[ch][ch_unit->num_subbands * ATRAC3P_SUBBAND_SAMPLES],
               0,
               (ATRAC3P_SUBBANDS - ch_unit->num_subbands) *
               ATRAC3P_SUBBAND_SAMPLES *
               sizeof(ctx->time_buf[ch][ch_unit->num_subbands * ATRAC3P_SUBBAND_SAMPLES]));

        /* resynthesize and add tonal signal */
        if (ch_unit->waves_info->tones_present ||
            ch_unit->waves_info_prev->tones_present) {
            for (sb = 0; sb < ch_unit->num_subbands; sb++)
                if (ch_unit->channels[ch].tones_info[sb].num_wavs ||
                    ch_unit->channels[ch].tones_info_prev[sb].num_wavs) {
                    generate_tones(ch_unit, ch, sb,
                                              &ctx->time_buf[ch][sb * 128]);
                }
        }

        /* subband synthesis and acoustic signal output */
        ipqf(ctx->ipqf_dct, &ch_unit->ipqf_ctx[ch],
                        &ctx->time_buf[ch][0], &ctx->outp_buf[ch][0]);
    }

    /* swap window shape and gain control buffers. */
    for (ch = 0; ch < num_channels; ch++) {
        std::swap(ch_unit->channels[ch].wnd_shape, ch_unit->channels[ch].wnd_shape_prev);
        std::swap(ch_unit->channels[ch].gain_data, ch_unit->channels[ch].gain_data_prev);
        std::swap(ch_unit->channels[ch].tones_info, ch_unit->channels[ch].tones_info_prev);
    }

    std::swap(ch_unit->waves_info, ch_unit->waves_info_prev);
}

int decode_frame(State *ctx, const uint8_t *data, int size)
{
    int i, ret, ch_unit_id, ch_block = 0, out_ch_index = 0, channels_to_process;
    BitReader gb(data, size);

    if (gb.bit()) {
        return kInvalidData;
    }

    while (gb.left() >= 2 &&
           (ch_unit_id = gb.bits(2)) != CH_UNIT_TERMINATOR) {
        if (ch_unit_id == CH_UNIT_EXTENSION) {
            return kUnsupported;
        }
        if (ch_block >= ctx->num_channel_blocks ||
            ctx->channel_blocks[ch_block] != ch_unit_id) {
            return kInvalidData;
        }

        ctx->ch_units[ch_block].unit_type = ch_unit_id;
        channels_to_process               = ch_unit_id + 1;

        if ((ret = decode_channel_unit(gb,
                                       &ctx->ch_units[ch_block],
                                       channels_to_process)) < 0)
            return ret;

        decode_residual_spectrum(ctx, &ctx->ch_units[ch_block], ctx->samples,
                                 channels_to_process);
        reconstruct_frame(ctx, &ctx->ch_units[ch_block],
                          channels_to_process);

        for (i = 0; i < channels_to_process; i++)
            std::memcpy(ctx->planes[ctx->channel_map[out_ch_index + i]].data(), ctx->outp_buf[i],
                        ATRAC3P_FRAME_SAMPLES * sizeof(float));

        ch_block++;
        out_ch_index += channels_to_process;
    }

    return std::min(ctx->block_align, size);
}

int16_t to_s16(float x)
{
    const long v = std::lrint(x * 32768.0f);
    return static_cast<int16_t>(std::clamp(v, -32768L, 32767L));
}

} // namespace

Decoder::Decoder(std::unique_ptr<State> state) : state_(std::move(state)) {}
Decoder::~Decoder() = default;

int Decoder::channels() const noexcept { return state_->channels; }

std::unique_ptr<Decoder> Decoder::create(int channels, int block_align)
{
    if (channels < 1 || channels > 8 || block_align <= 0)
        return nullptr;
    auto ctx = std::make_unique<State>();
    if (!set_channel_params(ctx.get(), channels))
        return nullptr;
    vlc_tables(); // build the shared tables now, not in the first decode
    init_gain_compensation(&ctx->gainc_ctx, 6, 2);
    ctx->channels = channels;
    ctx->block_align = block_align;
    ctx->planes.assign(static_cast<std::size_t>(channels), std::vector<float>(ATRAC3P_FRAME_SAMPLES, 0.0f));
    ctx->ch_units.resize(static_cast<std::size_t>(ctx->num_channel_blocks));

    for (auto &unit : ctx->ch_units) {
        for (int ch = 0; ch < 2; ch++) {
            unit.channels[ch].ch_num          = ch;
            unit.channels[ch].wnd_shape       = &unit.channels[ch].wnd_shape_hist[0][0];
            unit.channels[ch].wnd_shape_prev  = &unit.channels[ch].wnd_shape_hist[1][0];
            unit.channels[ch].gain_data       = &unit.channels[ch].gain_data_hist[0][0];
            unit.channels[ch].gain_data_prev  = &unit.channels[ch].gain_data_hist[1][0];
            unit.channels[ch].tones_info      = &unit.channels[ch].tones_info_hist[0][0];
            unit.channels[ch].tones_info_prev = &unit.channels[ch].tones_info_hist[1][0];
        }

        unit.waves_info      = &unit.wave_synth_hist[0];
        unit.waves_info_prev = &unit.wave_synth_hist[1];
    }
    return std::unique_ptr<Decoder>(new Decoder(std::move(ctx)));
}

int Decoder::decode(std::span<const std::uint8_t> frame, std::span<std::int16_t> out)
{
    State &s = *state_;
    if (frame.empty() || frame.size() > (1u << 26) ||
        out.size() < kFrameSamples * static_cast<std::size_t>(s.channels))
        return kInvalidData;
    s.packet.assign(frame.begin(), frame.end());
    s.packet.resize(frame.size() + kPadding, 0);
    const int ret = decode_frame(&s, s.packet.data(), static_cast<int>(frame.size()));
    if (ret < 0)
        return ret;
    for (std::size_t i = 0; i < kFrameSamples; i++)
        for (int ch = 0; ch < s.channels; ch++)
            out[i * static_cast<std::size_t>(s.channels) + static_cast<std::size_t>(ch)] = to_s16(s.planes[static_cast<std::size_t>(ch)][i]);
    return ret;
}

} // namespace p3p3ds::atrac3plus
