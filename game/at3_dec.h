/* popn2 -- ATRAC3 / ATRAC3+ block decoder (libavcodec). */
#ifndef POPN2_AT3_DEC_H
#define POPN2_AT3_DEC_H

#include <stdint.h>

typedef struct at3_dec at3_dec;

at3_dec *at3_open(int codec_atrac3p, int channels, int sample_rate, int block_align,
                  const uint8_t *extradata, int extradata_size);

int at3_decode(at3_dec *d, const uint8_t *block, int size, int16_t *out, int out_cap_frames);

void at3_flush(at3_dec *d);

void at3_close(at3_dec *d);

#endif
