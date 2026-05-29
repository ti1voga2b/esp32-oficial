#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include <stdbool.h>
#include <stdint.h>
#include "app_config.h"
#include "esp_err.h"
#include "esp_netif_ip_addr.h"
#include "lwip/sockets.h"

esp_err_t wifi_manager_init(void);
esp_err_t wifi_manager_start(const ata_config_t *config);
esp_err_t wifi_manager_start_config_ap(void);
bool wifi_manager_is_connected(void);
esp_err_t wifi_manager_wait_connected(uint32_t timeout_ms);
bool wifi_manager_is_config_ap_active(void);
esp_err_t get_my_ip(uint32_t *ip_addr);
esp_err_t get_my_ip_addr(struct in_addr *ip_addr);
const char *wifi_manager_get_ip_string(void);

#endif
