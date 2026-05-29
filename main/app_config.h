#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define APP_CONFIG_WIFI_SSID_LEN 32
#define APP_CONFIG_WIFI_PASSWORD_LEN 64
#define APP_CONFIG_SIP_SERVER_LEN 64
#define APP_CONFIG_SIP_USER_LEN 32
#define APP_CONFIG_SIP_PASSWORD_LEN 64
#define APP_CONFIG_SIP_DOMAIN_LEN 64
#define APP_CONFIG_NVS_NAMESPACE "ata_config"

typedef enum {
    AUDIO_CODEC_PCMU = 0,
    AUDIO_CODEC_PCMA = 1,
} audio_codec_t;

typedef struct {
    int i2s_port;
    int i2s_bck_pin;
    int i2s_ws_pin;
    int i2s_data_out_pin;
    int i2s_data_in_pin;
} audio_config_t;

typedef struct {
    char wifi_ssid[APP_CONFIG_WIFI_SSID_LEN];
    char wifi_password[APP_CONFIG_WIFI_PASSWORD_LEN];
    char sip_server[APP_CONFIG_SIP_SERVER_LEN];
    uint16_t sip_port;
    char sip_user[APP_CONFIG_SIP_USER_LEN];
    char sip_password[APP_CONFIG_SIP_PASSWORD_LEN];
    char sip_domain[APP_CONFIG_SIP_DOMAIN_LEN];
    bool configured;
} ata_config_t;

void app_config_set_defaults(ata_config_t *config);
esp_err_t app_config_load(ata_config_t *config);
esp_err_t app_config_save(const ata_config_t *config);
esp_err_t app_config_erase(void);
bool app_config_has_wifi(const ata_config_t *config);
bool app_config_has_sip(const ata_config_t *config);
audio_config_t app_config_get_audio(void);

#endif
