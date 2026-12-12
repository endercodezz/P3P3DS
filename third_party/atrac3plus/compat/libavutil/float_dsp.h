/* P3P3DS: stand-in for FFmpeg's libavutil/float_dsp.h, plain C only (LGPL-2.1-or-later module). */
#ifndef P3P_AT3P_FLOAT_DSP_H
#define P3P_AT3P_FLOAT_DSP_H

typedef struct AVFloatDSPContext {
    void (*vector_fmul)(float *dst, const float *src0, const float *src1, int len);
    void (*vector_fmac_scalar)(float *dst, const float *src, float mul, int len);
    void (*vector_fmul_scalar)(float *dst, const float *src, float mul, int len);
    void (*vector_fmul_reverse)(float *dst, const float *src0, const float *src1, int len);
} AVFloatDSPContext;

AVFloatDSPContext *avpriv_float_dsp_alloc(int strict);

#endif
