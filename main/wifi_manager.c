#include "wifi_manager.h"

#include <string.h>
#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT BIT1
#define WIFI_MAX_RETRY 10

static const char *TAG = "WIFI_MANAGER";
static EventGroupHandle_t s_wifi_event_group;
static esp_netif_t *s_sta_netif;
static esp_netif_t *s_ap_netif;
static esp_ip4_addr_t s_ip_addr;
static char s_ip_string[16] = "0.0.0.0";
static int s_retry_count;
static bool s_started;
static bool s_wifi_started;
static bool s_config_ap_active;

static esp_err_t configure_ap_ip(void)
{
    esp_netif_ip_info_t ip_info = { 0 };
    IP4_ADDR(&ip_info.ip, 192, 168, 4, 1);
    IP4_ADDR(&ip_info.gw, 192, 168, 4, 1);
    IP4_ADDR(&ip_info.netmask, 255, 255, 255, 0);

    esp_err_t err = esp_netif_dhcps_stop(s_ap_netif);
    if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
        ESP_LOGE(TAG, "Falha ao parar DHCP server do AP: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_netif_set_ip_info(s_ap_netif, &ip_info);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao configurar IP do AP: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_netif_dhcps_start(s_ap_netif);
    if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) {
        ESP_LOGE(TAG, "Falha ao iniciar DHCP server do AP: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "AP configurado com IP 192.168.4.1/24");
    return ESP_OK;
}

esp_err_t wifi_manager_start_config_ap(void)
{
    if (!s_ap_netif) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
        if (!s_ap_netif) {
            return ESP_FAIL;
        }
        ESP_RETURN_ON_ERROR(configure_ap_ip(), TAG, "Falha configurando IP do AP");
    }

    if (s_wifi_started) {
        ESP_LOGW(TAG, "Parando Wi-Fi antes de iniciar AP de configuracao");
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_disconnect());
        ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_stop());
        s_wifi_started = false;
    }

    wifi_config_t ap_config = { 0 };
    strlcpy((char *)ap_config.ap.ssid, "VOICA-CONFIG", sizeof(ap_config.ap.ssid));
    strlcpy((char *)ap_config.ap.password, "12345678", sizeof(ap_config.ap.password));
    ap_config.ap.ssid_len = strlen((char *)ap_config.ap.ssid);
    ap_config.ap.channel = 1;
    ap_config.ap.max_connection = 4;
    ap_config.ap.authmode = WIFI_AUTH_WPA_WPA2_PSK;

    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "Falha set_mode AP");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &ap_config), TAG, "Falha set_config AP");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "Falha ao iniciar Wi-Fi AP");

    s_wifi_started = true;
    s_config_ap_active = true;
    ESP_LOGW(TAG, "AP de configuracao ativo: SSID=VOICA-CONFIG senha=12345678 IP=192.168.4.1");
    return ESP_OK;
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base, int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "Wi-Fi STA iniciado, conectando");
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        s_ip_addr.addr = 0;
        strlcpy(s_ip_string, "0.0.0.0", sizeof(s_ip_string));
        xEventGroupClearBits(s_wifi_event_group, WIFI_CONNECTED_BIT);

        if (s_retry_count < WIFI_MAX_RETRY) {
            s_retry_count++;
            ESP_LOGW(TAG, "Wi-Fi desconectado, tentativa %d/%d", s_retry_count, WIFI_MAX_RETRY);
            esp_wifi_connect();
        } else {
            ESP_LOGE(TAG, "Falha ao conectar Wi-Fi; fallback AP sera iniciado pela aplicacao");
            xEventGroupSetBits(s_wifi_event_group, WIFI_FAIL_BIT);
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        s_retry_count = 0;
        s_ip_addr = event->ip_info.ip;
        snprintf(s_ip_string, sizeof(s_ip_string), IPSTR, IP2STR(&s_ip_addr));
        ESP_LOGI(TAG, "IP obtido: %s", s_ip_string);
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

esp_err_t wifi_manager_init(void)
{
    if (s_started) {
        return ESP_OK;
    }

    s_wifi_event_group = xEventGroupCreate();
    if (!s_wifi_event_group) {
        return ESP_ERR_NO_MEM;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (!s_sta_netif) {
        return ESP_FAIL;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL));

    s_started = true;
    return ESP_OK;
}

esp_err_t wifi_manager_start(const ata_config_t *config)
{
    esp_err_t err = wifi_manager_init();
    if (err != ESP_OK) {
        return err;
    }

    if (!app_config_has_wifi(config)) {
        ESP_LOGW(TAG, "Sem Wi-Fi salvo; iniciando AP de configuracao");
        return wifi_manager_start_config_ap();
    }

    wifi_config_t sta_config = { 0 };
    strlcpy((char *)sta_config.sta.ssid, config->wifi_ssid, sizeof(sta_config.sta.ssid));
    strlcpy((char *)sta_config.sta.password, config->wifi_password, sizeof(sta_config.sta.password));
    sta_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    sta_config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;

    ESP_LOGI(TAG, "Conectando ao Wi-Fi SSID=%s", config->wifi_ssid);
    s_config_ap_active = false;
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "Falha set_mode STA");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &sta_config), TAG, "Falha set_config STA");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "Falha ao iniciar Wi-Fi STA");
    s_wifi_started = true;
    return ESP_OK;
}

bool wifi_manager_is_connected(void)
{
    return (xEventGroupGetBits(s_wifi_event_group) & WIFI_CONNECTED_BIT) != 0;
}

esp_err_t wifi_manager_wait_connected(uint32_t timeout_ms)
{
    EventBits_t bits = xEventGroupWaitBits(
        s_wifi_event_group,
        WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
        pdFALSE,
        pdFALSE,
        pdMS_TO_TICKS(timeout_ms));

    if (bits & WIFI_CONNECTED_BIT) {
        return ESP_OK;
    }
    return ESP_FAIL;
}

bool wifi_manager_is_config_ap_active(void)
{
    return s_config_ap_active;
}

esp_err_t get_my_ip(uint32_t *ip_addr)
{
    if (!ip_addr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_ip_addr.addr == 0) {
        ESP_LOGW(TAG, "IP local ainda indisponivel");
        return ESP_ERR_INVALID_STATE;
    }
    *ip_addr = s_ip_addr.addr;
    return ESP_OK;
}

esp_err_t get_my_ip_addr(struct in_addr *ip_addr)
{
    if (!ip_addr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_ip_addr.addr == 0) {
        ESP_LOGW(TAG, "IP local ainda indisponivel");
        return ESP_ERR_INVALID_STATE;
    }
    ip_addr->s_addr = s_ip_addr.addr;
    return ESP_OK;
}

const char *wifi_manager_get_ip_string(void)
{
    return s_ip_string;
}
