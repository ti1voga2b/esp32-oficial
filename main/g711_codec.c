#include "g711_codec.h"

#define ULAW_BIAS 0x84
#define ULAW_CLIP 32635

static int16_t clamp_pcm(int32_t sample)
{
    if (sample > 32767) {
        return 32767;
    }
    if (sample < -32768) {
        return -32768;
    }
    return (int16_t)sample;
}

uint8_t linear16_to_ulaw(int16_t pcm)
{
    uint8_t sign = 0;
    int32_t sample = pcm;

    if (sample < 0) {
        sign = 0x80;
        sample = -sample;
        if (sample > 32767) {
            sample = 32767;
        }
    }
    if (sample > ULAW_CLIP) {
        sample = ULAW_CLIP;
    }

    sample += ULAW_BIAS;

    uint8_t exponent = 7;
    for (uint16_t exp_mask = 0x4000; (sample & exp_mask) == 0 && exponent > 0; exp_mask >>= 1) {
        exponent--;
    }

    uint8_t mantissa = (sample >> (exponent + 3)) & 0x0f;
    return (uint8_t)~(sign | (exponent << 4) | mantissa);
}

int16_t ulaw_to_linear16(uint8_t ulaw)
{
    ulaw = ~ulaw;
    int32_t sample = ((ulaw & 0x0f) << 3) + ULAW_BIAS;
    sample <<= (ulaw & 0x70) >> 4;
    sample -= ULAW_BIAS;
    return (ulaw & 0x80) ? clamp_pcm(-sample) : clamp_pcm(sample);
}

uint8_t linear16_to_alaw(int16_t pcm)
{
    int32_t sample = pcm;
    uint8_t mask;

    if (sample >= 0) {
        mask = 0xd5;
    } else {
        mask = 0x55;
        sample = -sample - 1;
    }

    if (sample > 32635) {
        sample = 32635;
    }

    uint8_t compressed;
    if (sample < 256) {
        compressed = (uint8_t)(sample >> 4);
    } else {
        uint8_t exponent = 7;
        for (uint16_t exp_mask = 0x4000; (sample & exp_mask) == 0 && exponent > 0; exp_mask >>= 1) {
            exponent--;
        }
        uint8_t mantissa = (sample >> (exponent + 3)) & 0x0f;
        compressed = (uint8_t)((exponent << 4) | mantissa);
    }

    return compressed ^ mask;
}

int16_t alaw_to_linear16(uint8_t alaw)
{
    alaw ^= 0x55;

    int32_t sample = (alaw & 0x0f) << 4;
    uint8_t exponent = (alaw & 0x70) >> 4;

    if (exponent == 0) {
        sample += 8;
    } else {
        sample += 0x108;
        sample <<= exponent - 1;
    }

    return (alaw & 0x80) ? clamp_pcm(sample) : clamp_pcm(-sample);
}

size_t g711_encode(uint8_t *g711_data, const int16_t *pcm_data, size_t sample_count, g711_type_t type)
{
    if (!g711_data || !pcm_data) {
        return 0;
    }

    for (size_t i = 0; i < sample_count; i++) {
        g711_data[i] = (type == G711_ALAW) ? linear16_to_alaw(pcm_data[i]) : linear16_to_ulaw(pcm_data[i]);
    }
    return sample_count;
}

size_t g711_decode(int16_t *pcm_data, const uint8_t *g711_data, size_t sample_count, g711_type_t type)
{
    if (!g711_data || !pcm_data) {
        return 0;
    }

    for (size_t i = 0; i < sample_count; i++) {
        pcm_data[i] = (type == G711_ALAW) ? alaw_to_linear16(g711_data[i]) : ulaw_to_linear16(g711_data[i]);
    }
    return sample_count * sizeof(int16_t);
}
