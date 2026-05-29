#ifndef G711_CODEC_H
#define G711_CODEC_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    G711_ULAW = 0,
    G711_ALAW = 1,
} g711_type_t;

uint8_t linear16_to_ulaw(int16_t pcm);
int16_t ulaw_to_linear16(uint8_t ulaw);
uint8_t linear16_to_alaw(int16_t pcm);
int16_t alaw_to_linear16(uint8_t alaw);

size_t g711_encode(uint8_t *g711_data, const int16_t *pcm_data, size_t sample_count, g711_type_t type);
size_t g711_decode(int16_t *pcm_data, const uint8_t *g711_data, size_t sample_count, g711_type_t type);

#endif
