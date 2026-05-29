#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "app_config.h"
#include "audio_pipeline.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "sip_client.h"
#include "wifi_manager.h"

#define GPIO_RESET_BUTTON 0
#define GPIO_BUZZER 19
#define GPIO_BTN_CLEAR 25
#define GPIO_BTN_ANSWER 34
#define GPIO_BTN_HANGUP 35

static const char *TAG = "VOICA";
static ata_config_t s_config;
static httpd_handle_t s_server;
static sip_client_handle_t s_sip;
static audio_pipeline_handle_t s_audio;

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(1500));
    esp_restart();
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static void url_decode(char *value)
{
    char *src = value;
    char *dst = value;
    while (*src) {
        if (*src == '+') {
            *dst++ = ' ';
            src++;
        } else if (*src == '%' && isxdigit((unsigned char)src[1]) && isxdigit((unsigned char)src[2])) {
            *dst++ = (char)((hex_value(src[1]) << 4) | hex_value(src[2]));
            src += 3;
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

static void set_field(char *dst, size_t dst_len, const char *value)
{
    if (dst_len == 0) {
        return;
    }
    strlcpy(dst, value ? value : "", dst_len);
}

static esp_err_t root_get_handler(httpd_req_t *req)
{
    ESP_LOGI(TAG, "HTTP GET /");

    static const char *html =
        "<!doctype html><html><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>VOICA Config</title></head><body>"
        "<h1>VOICA Config</h1>"
        "<form method='POST' action='/save'>"
        "<p><label>Wi-Fi SSID <input name='wifi_ssid' required maxlength='31'></label></p>"
        "<p><label>Wi-Fi Password <input type='password' name='wifi_pass' maxlength='63'></label></p>"
        "<p><label>SIP Server <input name='sip_server' required maxlength='63'></label></p>"
        "<p><label>SIP Port <input type='number' name='sip_port' value='5060' min='1' max='65535'></label></p>"
        "<p><label>SIP User <input name='sip_user' required maxlength='31'></label></p>"
        "<p><label>SIP Password <input type='password' name='sip_pass' maxlength='63'></label></p>"
        "<p><label>SIP Domain <input name='sip_domain' maxlength='63'></label></p>"
        "<p><button type='submit'>Salvar</button></p>"
        "</form></body></html>";

    httpd_resp_set_type(req, "text/html; charset=utf-8");
    esp_err_t err = httpd_resp_send(req, html, HTTPD_RESP_USE_STRLEN);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Erro ao enviar HTTP GET /: %s", esp_err_to_name(err));
    } else {
        ESP_LOGI(TAG, "HTTP GET / enviado com sucesso");
    }

    return ESP_OK;
}

static esp_err_t favicon_get_handler(httpd_req_t *req)
{
    ESP_LOGI(TAG, "HTTP GET /favicon.ico");
    httpd_resp_set_status(req, "204 No Content");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

static esp_err_t save_handler(httpd_req_t *req)
{
    ESP_LOGI(TAG, "HTTP POST /save");
    char body[1024];
    int received = 0;
    while (received < req->content_len && received < (int)sizeof(body) - 1) {
        int ret = httpd_req_recv(req, body + received, sizeof(body) - 1 - received);
        if (ret <= 0) {
            return ESP_FAIL;
        }
        received += ret;
    }
    body[received] = '\0';

    ata_config_t new_config;
    app_config_set_defaults(&new_config);

    char *saveptr = NULL;
    for (char *token = strtok_r(body, "&", &saveptr); token; token = strtok_r(NULL, "&", &saveptr)) {
        char *eq = strchr(token, '=');
        if (!eq) {
            continue;
        }
        *eq = '\0';
        char *key = token;
        char *value = eq + 1;
        url_decode(key);
        url_decode(value);

        if (strcmp(key, "wifi_ssid") == 0) {
            set_field(new_config.wifi_ssid, sizeof(new_config.wifi_ssid), value);
        } else if (strcmp(key, "wifi_pass") == 0) {
            set_field(new_config.wifi_password, sizeof(new_config.wifi_password), value);
        } else if (strcmp(key, "sip_server") == 0) {
            set_field(new_config.sip_server, sizeof(new_config.sip_server), value);
        } else if (strcmp(key, "sip_port") == 0) {
            int port = atoi(value);
            new_config.sip_port = (port > 0 && port <= 65535) ? (uint16_t)port : 5060;
        } else if (strcmp(key, "sip_user") == 0) {
            set_field(new_config.sip_user, sizeof(new_config.sip_user), value);
        } else if (strcmp(key, "sip_pass") == 0) {
            set_field(new_config.sip_password, sizeof(new_config.sip_password), value);
        } else if (strcmp(key, "sip_domain") == 0) {
            set_field(new_config.sip_domain, sizeof(new_config.sip_domain), value);
        }
    }

    if (new_config.sip_domain[0] == '\0') {
        strlcpy(new_config.sip_domain, new_config.sip_server, sizeof(new_config.sip_domain));
    }
    new_config.configured = app_config_has_wifi(&new_config) && app_config_has_sip(&new_config);

    esp_err_t err = app_config_save(&new_config);
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Falha ao salvar configuracao");
        return ESP_FAIL;
    }

    memcpy(&s_config, &new_config, sizeof(s_config));
    httpd_resp_sendstr(req, "Configuracoes salvas. Reiniciando para aplicar Wi-Fi/SIP...");
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static esp_err_t reset_handler(httpd_req_t *req)
{
    app_config_erase();
    httpd_resp_sendstr(req, "Configuracoes apagadas. Reiniciando...");
    xTaskCreate(restart_task, "restart", 2048, NULL, 5, NULL);
    return ESP_OK;
}

static void start_web_server(void)
{
    if (s_server) {
        ESP_LOGW(TAG, "Servidor web ja esta rodando");
        return;
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;

    esp_err_t err = httpd_start(&s_server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao iniciar servidor web: %s", esp_err_to_name(err));
        s_server = NULL;
        return;
    }

    httpd_uri_t root = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = root_get_handler,
        .user_ctx = NULL
    };
    httpd_uri_t favicon = {
        .uri = "/favicon.ico",
        .method = HTTP_GET,
        .handler = favicon_get_handler,
        .user_ctx = NULL
    };
    httpd_uri_t save = { .uri = "/save", .method = HTTP_POST, .handler = save_handler, .user_ctx = NULL };
    httpd_uri_t reset = { .uri = "/reset", .method = HTTP_GET, .handler = reset_handler, .user_ctx = NULL };

    err = httpd_register_uri_handler(s_server, &root);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Erro ao registrar rota /: %s", esp_err_to_name(err));
    }
    err = httpd_register_uri_handler(s_server, &favicon);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Erro ao registrar rota /favicon.ico: %s", esp_err_to_name(err));
    }
    err = httpd_register_uri_handler(s_server, &save);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Erro ao registrar rota /save: %s", esp_err_to_name(err));
    }
    err = httpd_register_uri_handler(s_server, &reset);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Erro ao registrar rota /reset: %s", esp_err_to_name(err));
    }
    ESP_LOGI(TAG, "Servidor web iniciado");
}

static void stop_web_server(void)
{
    if (!s_server) {
        return;
    }

    ESP_LOGW(TAG, "Parando servidor web");
    esp_err_t err = httpd_stop(s_server);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao parar servidor web: %s", esp_err_to_name(err));
    }
    s_server = NULL;
}

static void configure_gpio(void)
{
    gpio_config_t out = {
        .pin_bit_mask = 1ULL << GPIO_BUZZER,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&out);
    gpio_set_level(GPIO_BUZZER, 0);

    gpio_config_t in_pullup = {
        .pin_bit_mask = (1ULL << GPIO_RESET_BUTTON) | (1ULL << GPIO_BTN_CLEAR),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&in_pullup);

    gpio_config_t input_only = {
        .pin_bit_mask = (1ULL << GPIO_BTN_ANSWER) | (1ULL << GPIO_BTN_HANGUP),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&input_only);

    ESP_LOGI(TAG, "GPIO configurado. Buzzer em GPIO%d sem conflito com I2S placeholder", GPIO_BUZZER);
}

static void maybe_start_sip(void)
{
    if (!s_config.configured || !wifi_manager_is_connected()) {
        ESP_LOGW(TAG, "SIP nao iniciado: configured=%d wifi=%d", s_config.configured, wifi_manager_is_connected());
        return;
    }

    audio_config_t audio_config = app_config_get_audio();
    s_audio = audio_pipeline_init(&audio_config);
    s_sip = sip_client_init(&s_config);
    if (s_sip) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(sip_client_start(s_sip));
    }
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    app_config_load(&s_config);
    configure_gpio();
    ESP_ERROR_CHECK(wifi_manager_start(&s_config));

    if (wifi_manager_is_config_ap_active()) {
        ESP_LOGI(TAG, "AP de configuracao ativo; iniciando HTTP em http://192.168.4.1/");
        stop_web_server();
        start_web_server();
    } else if (s_config.configured) {
        if (wifi_manager_wait_connected(20000) == ESP_OK) {
            ESP_LOGI(TAG, "Wi-Fi conectado; IP local=%s", wifi_manager_get_ip_string());
            start_web_server();
            maybe_start_sip();
        } else {
            ESP_LOGW(TAG, "Wi-Fi nao conectou; iniciando fallback AP de configuracao");
            stop_web_server();
            ESP_ERROR_CHECK_WITHOUT_ABORT(wifi_manager_start_config_ap());
            if (wifi_manager_is_config_ap_active()) {
                start_web_server();
            }
        }
    }

    while (true) {
        if (gpio_get_level(GPIO_RESET_BUTTON) == 0) {
            vTaskDelay(pdMS_TO_TICKS(5000));
            if (gpio_get_level(GPIO_RESET_BUTTON) == 0) {
                ESP_LOGW(TAG, "Reset de fabrica solicitado pelo GPIO%d", GPIO_RESET_BUTTON);
                app_config_erase();
                esp_restart();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
