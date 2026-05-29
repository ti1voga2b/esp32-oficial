#include "audio_pipeline.h"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"

struct audio_pipeline_s {
    audio_config_t config;
    bool running;
};

static const char *TAG = "AUDIO_PIPELINE";

audio_pipeline_handle_t audio_pipeline_init(const audio_config_t *config)
{
    audio_pipeline_handle_t pipeline = calloc(1, sizeof(*pipeline));
    if (!pipeline) {
        ESP_LOGE(TAG, "Sem memoria para audio pipeline");
        return NULL;
    }

    if (config) {
        memcpy(&pipeline->config, config, sizeof(*config));
    }

    ESP_LOGW(TAG, "Audio/RTP preparado sem hardware I2S ativo. TODO: configurar I2S, codec e buffers RTP");
    return pipeline;
}

esp_err_t audio_pipeline_start(audio_pipeline_handle_t pipeline)
{
    if (!pipeline) {
        return ESP_ERR_INVALID_ARG;
    }
    pipeline->running = true;
    ESP_LOGW(TAG, "audio_pipeline_start: TODO iniciar I2S e sockets RTP");
    return ESP_OK;
}

esp_err_t audio_pipeline_stop(audio_pipeline_handle_t pipeline)
{
    if (!pipeline) {
        return ESP_ERR_INVALID_ARG;
    }
    pipeline->running = false;
    ESP_LOGW(TAG, "audio_pipeline_stop: TODO parar I2S e RTP");
    return ESP_OK;
}

esp_err_t audio_pipeline_send_rtp(audio_pipeline_handle_t pipeline, const uint8_t *payload, size_t len)
{
    if (!pipeline || (!payload && len > 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    return pipeline->running ? ESP_OK : ESP_ERR_INVALID_STATE;
}

esp_err_t audio_pipeline_receive_rtp(audio_pipeline_handle_t pipeline, uint8_t *payload, size_t len)
{
    if (!pipeline || (!payload && len > 0)) {
        return ESP_ERR_INVALID_ARG;
    }
    return pipeline->running ? ESP_OK : ESP_ERR_INVALID_STATE;
}
