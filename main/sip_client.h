#ifndef SIP_CLIENT_H
#define SIP_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include "app_config.h"
#include "esp_err.h"

typedef struct sip_client_s *sip_client_handle_t;

typedef enum {
    SIP_STATE_UNREGISTERED = 0,
    SIP_STATE_REGISTERING,
    SIP_STATE_REGISTERED,
} sip_registration_state_t;

sip_client_handle_t sip_client_init(const ata_config_t *config);
esp_err_t sip_client_start(sip_client_handle_t handle);
esp_err_t sip_client_stop(sip_client_handle_t handle);
esp_err_t sip_send_register(sip_client_handle_t handle, bool with_auth);
esp_err_t sip_handle_response(sip_client_handle_t handle, const char *response);
esp_err_t sip_build_authorization_header(sip_client_handle_t handle, char *out, size_t out_len);
esp_err_t sip_get_local_ip(char *out, size_t out_len);
sip_registration_state_t sip_client_get_state(sip_client_handle_t handle);

#endif
