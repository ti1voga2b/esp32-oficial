#include "app_config.h"

#include <string.h>
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "APP_CONFIG";

static void read_str(nvs_handle_t nvs, const char *key, char *dst, size_t dst_len)
{
    size_t len = dst_len;
    esp_err_t err = nvs_get_str(nvs, key, dst, &len);
    if (err != ESP_OK) {
        dst[0] = '\0';
    }
}

void app_config_set_defaults(ata_config_t *config)
{
    if (!config) {
        return;
    }

    memset(config, 0, sizeof(*config));
    config->sip_port = 5060;
    config->configured = false;
}

esp_err_t app_config_load(ata_config_t *config)
{
    if (!config) {
        return ESP_ERR_INVALID_ARG;
    }

    app_config_set_defaults(config);

    nvs_handle_t nvs;
    esp_err_t err = nvs_open(APP_CONFIG_NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Configuracao NVS ausente (%s)", esp_err_to_name(err));
        return err;
    }

    uint8_t configured = 0;
    read_str(nvs, "wifi_ssid", config->wifi_ssid, sizeof(config->wifi_ssid));
    read_str(nvs, "wifi_pass", config->wifi_password, sizeof(config->wifi_password));
    read_str(nvs, "sip_server", config->sip_server, sizeof(config->sip_server));
    read_str(nvs, "sip_user", config->sip_user, sizeof(config->sip_user));
    read_str(nvs, "sip_pass", config->sip_password, sizeof(config->sip_password));
    read_str(nvs, "sip_domain", config->sip_domain, sizeof(config->sip_domain));
    nvs_get_u16(nvs, "sip_port", &config->sip_port);
    nvs_get_u8(nvs, "configured", &configured);
    nvs_close(nvs);

    if (config->sip_port == 0) {
        config->sip_port = 5060;
    }
    if (config->sip_domain[0] == '\0') {
        strlcpy(config->sip_domain, config->sip_server, sizeof(config->sip_domain));
    }
    config->configured = configured == 1 && app_config_has_wifi(config) && app_config_has_sip(config);

    ESP_LOGI(TAG, "Configuracao carregada: wifi=%s sip=%s:%u usuario=%s dominio=%s configured=%d",
             config->wifi_ssid, config->sip_server, config->sip_port, config->sip_user,
             config->sip_domain, config->configured);
    return ESP_OK;
}

esp_err_t app_config_save(const ata_config_t *config)
{
    if (!config) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t nvs;
    esp_err_t err = nvs_open(APP_CONFIG_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao abrir NVS para gravacao: %s", esp_err_to_name(err));
        return err;
    }

    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(nvs, "wifi_ssid", config->wifi_ssid));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(nvs, "wifi_pass", config->wifi_password));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(nvs, "sip_server", config->sip_server));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_u16(nvs, "sip_port", config->sip_port ? config->sip_port : 5060));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(nvs, "sip_user", config->sip_user));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(nvs, "sip_pass", config->sip_password));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(nvs, "sip_domain", config->sip_domain));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_u8(nvs, "configured", config->configured ? 1 : 0));

    err = nvs_commit(nvs);
    nvs_close(nvs);

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Configuracao salva na NVS");
    } else {
        ESP_LOGE(TAG, "Falha ao salvar NVS: %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t app_config_erase(void)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(APP_CONFIG_NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_erase_all(nvs);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    ESP_LOGW(TAG, "Configuracao apagada da NVS");
    return err;
}

bool app_config_has_wifi(const ata_config_t *config)
{
    return config && config->wifi_ssid[0] != '\0';
}

bool app_config_has_sip(const ata_config_t *config)
{
    return config && config->sip_server[0] != '\0' && config->sip_user[0] != '\0';
}

audio_config_t app_config_get_audio(void)
{
    audio_config_t config = {
        .i2s_port = 0,
        .i2s_bck_pin = 26,
        .i2s_ws_pin = 27,
        .i2s_data_out_pin = 22,
        .i2s_data_in_pin = 21,
    };
    ESP_LOGW(TAG, "Audio/I2S ainda nao inicializado; pinos sao placeholders configuraveis futuramente");
    return config;
}
