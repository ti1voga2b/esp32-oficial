#ifndef AUDIO_PIPELINE_H
#define AUDIO_PIPELINE_H

#include <stddef.h>
#include <stdint.h>
#include "app_config.h"
#include "esp_err.h"

typedef struct audio_pipeline_s *audio_pipeline_handle_t;

audio_pipeline_handle_t audio_pipeline_init(const audio_config_t *config);
esp_err_t audio_pipeline_start(audio_pipeline_handle_t pipeline);
esp_err_t audio_pipeline_stop(audio_pipeline_handle_t pipeline);
esp_err_t audio_pipeline_send_rtp(audio_pipeline_handle_t pipeline, const uint8_t *payload, size_t len);
esp_err_t audio_pipeline_receive_rtp(audio_pipeline_handle_t pipeline, uint8_t *payload, size_t len);

#endif
