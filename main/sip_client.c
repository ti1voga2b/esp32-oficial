#include "sip_client.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "mbedtls/md5.h"
#include "wifi_manager.h"

#define SIP_LOCAL_PORT 5060
#define SIP_DEFAULT_EXPIRES 300
#define SIP_RX_BUFFER 2048
#define SIP_TX_BUFFER 2048

struct sip_client_s {
    ata_config_t config;
    int sock;
    struct sockaddr_in server_addr;
    TaskHandle_t task;
    volatile bool running;
    sip_registration_state_t state;
    uint32_t cseq;
    uint32_t auth_nc;
    int expires;
    int64_t next_register_ms;
    char local_ip[16];
    char call_id[96];
    char from_tag[32];
    char realm[96];
    char nonce[160];
    char opaque[160];
    char qop[32];
};

static const char *TAG = "SIP_CLIENT";

static void sip_task(void *arg);
static esp_err_t sip_create_socket(sip_client_handle_t client);
static bool parse_header(const char *msg, const char *name, char *out, size_t out_len);
static bool parse_auth_param(const char *header, const char *name, char *out, size_t out_len);
static const char *find_case_insensitive(const char *haystack, const char *needle);
static void md5_hex(const char *input, char out[33]);
static int64_t now_ms(void);

sip_client_handle_t sip_client_init(const ata_config_t *config)
{
    if (!config || !app_config_has_sip(config)) {
        ESP_LOGE(TAG, "Configuracao SIP invalida");
        return NULL;
    }

    sip_client_handle_t client = calloc(1, sizeof(*client));
    if (!client) {
        return NULL;
    }

    memcpy(&client->config, config, sizeof(*config));
    if (client->config.sip_port == 0) {
        client->config.sip_port = 5060;
    }
    if (client->config.sip_domain[0] == '\0') {
        strlcpy(client->config.sip_domain, client->config.sip_server, sizeof(client->config.sip_domain));
    }

    client->sock = -1;
    client->state = SIP_STATE_UNREGISTERED;
    client->cseq = 1;
    client->expires = SIP_DEFAULT_EXPIRES;
    snprintf(client->call_id, sizeof(client->call_id), "%08lx%08lx@esp32", esp_random(), esp_random());
    snprintf(client->from_tag, sizeof(client->from_tag), "%08lx", esp_random());

    ESP_LOGI(TAG, "SIP init: servidor=%s:%u usuario=%s dominio=%s",
             client->config.sip_server, client->config.sip_port,
             client->config.sip_user, client->config.sip_domain);
    return client;
}

esp_err_t sip_client_start(sip_client_handle_t handle)
{
    if (!handle) {
        return ESP_ERR_INVALID_ARG;
    }
    if (handle->running) {
        return ESP_OK;
    }

    handle->running = true;
    if (xTaskCreate(sip_task, "sip_client", 6144, handle, 5, &handle->task) != pdPASS) {
        handle->running = false;
        ESP_LOGE(TAG, "Falha ao criar task SIP");
        return ESP_FAIL;
    }
    return ESP_OK;
}

esp_err_t sip_client_stop(sip_client_handle_t handle)
{
    if (!handle) {
        return ESP_ERR_INVALID_ARG;
    }

    handle->running = false;
    if (handle->sock >= 0) {
        shutdown(handle->sock, SHUT_RDWR);
        close(handle->sock);
        handle->sock = -1;
    }
    handle->state = SIP_STATE_UNREGISTERED;
    ESP_LOGW(TAG, "SIP parado");
    return ESP_OK;
}

esp_err_t sip_get_local_ip(char *out, size_t out_len)
{
    if (!out || out_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    const char *ip = wifi_manager_get_ip_string();
    if (!ip || strcmp(ip, "0.0.0.0") == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    strlcpy(out, ip, out_len);
    return ESP_OK;
}

esp_err_t sip_send_register(sip_client_handle_t handle, bool with_auth)
{
    if (!handle || handle->sock < 0) {
        return ESP_ERR_INVALID_STATE;
    }

    char auth_header[768] = "";
    if (with_auth) {
        esp_err_t err = sip_build_authorization_header(handle, auth_header, sizeof(auth_header));
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Nao foi possivel montar Authorization");
            return err;
        }
    }

    char branch[48];
    snprintf(branch, sizeof(branch), "z9hG4bK%08lx%08lx", esp_random(), esp_random());

    char request_uri[96];
    snprintf(request_uri, sizeof(request_uri), "sip:%s", handle->config.sip_domain);

    char tx[SIP_TX_BUFFER];
    int len = snprintf(tx, sizeof(tx),
        "REGISTER %s SIP/2.0\r\n"
        "Via: SIP/2.0/UDP %s:%u;branch=%s;rport\r\n"
        "Max-Forwards: 70\r\n"
        "From: \"%s\" <sip:%s@%s>;tag=%s\r\n"
        "To: <sip:%s@%s>\r\n"
        "Call-ID: %s\r\n"
        "CSeq: %lu REGISTER\r\n"
        "Contact: <sip:%s@%s:%u>\r\n"
        "Expires: %d\r\n"
        "%s"
        "Allow: INVITE, ACK, CANCEL, OPTIONS, BYE\r\n"
        "User-Agent: ESP32-ATA/0.1\r\n"
        "Content-Length: 0\r\n"
        "\r\n",
        request_uri,
        handle->local_ip, SIP_LOCAL_PORT, branch,
        handle->config.sip_user, handle->config.sip_user, handle->config.sip_domain, handle->from_tag,
        handle->config.sip_user, handle->config.sip_domain,
        handle->call_id,
        (unsigned long)handle->cseq++,
        handle->config.sip_user, handle->local_ip, SIP_LOCAL_PORT,
        handle->expires,
        auth_header);

    if (len <= 0 || len >= (int)sizeof(tx)) {
        ESP_LOGE(TAG, "Buffer insuficiente para REGISTER");
        return ESP_ERR_NO_MEM;
    }

    int sent = sendto(handle->sock, tx, len, 0, (struct sockaddr *)&handle->server_addr, sizeof(handle->server_addr));
    if (sent < 0) {
        ESP_LOGE(TAG, "Erro ao enviar REGISTER: errno=%d", errno);
        return ESP_FAIL;
    }

    handle->state = SIP_STATE_REGISTERING;
    ESP_LOGI(TAG, "REGISTER enviado para %s:%u auth=%d cseq=%lu",
             handle->config.sip_server, handle->config.sip_port, with_auth, (unsigned long)(handle->cseq - 1));
    ESP_LOGD(TAG, "SIP TX:\n%s", tx);
    return ESP_OK;
}

esp_err_t sip_build_authorization_header(sip_client_handle_t handle, char *out, size_t out_len)
{
    if (!handle || !out || out_len == 0 || handle->realm[0] == '\0' || handle->nonce[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }

    char uri[96];
    char a1[224];
    char a2[128];
    char ha1[33];
    char ha2[33];
    char response_input[512];
    char response[33];
    char cnonce[32];
    char nc[9];

    snprintf(uri, sizeof(uri), "sip:%s", handle->config.sip_domain);
    snprintf(a1, sizeof(a1), "%s:%s:%s", handle->config.sip_user, handle->realm, handle->config.sip_password);
    snprintf(a2, sizeof(a2), "REGISTER:%s", uri);
    md5_hex(a1, ha1);
    md5_hex(a2, ha2);

    handle->auth_nc++;
    snprintf(nc, sizeof(nc), "%08lx", (unsigned long)handle->auth_nc);
    snprintf(cnonce, sizeof(cnonce), "%08lx", esp_random());

    if (handle->qop[0] != '\0') {
        snprintf(response_input, sizeof(response_input), "%s:%s:%s:%s:auth:%s",
                 ha1, handle->nonce, nc, cnonce, ha2);
        md5_hex(response_input, response);
        snprintf(out, out_len,
                 "Authorization: Digest username=\"%s\", realm=\"%s\", nonce=\"%s\", uri=\"%s\", "
                 "response=\"%s\", algorithm=MD5, qop=auth, nc=%s, cnonce=\"%s\"%s%s%s\r\n",
                 handle->config.sip_user, handle->realm, handle->nonce, uri, response, nc, cnonce,
                 handle->opaque[0] ? ", opaque=\"" : "",
                 handle->opaque[0] ? handle->opaque : "",
                 handle->opaque[0] ? "\"" : "");
    } else {
        snprintf(response_input, sizeof(response_input), "%s:%s:%s", ha1, handle->nonce, ha2);
        md5_hex(response_input, response);
        snprintf(out, out_len,
                 "Authorization: Digest username=\"%s\", realm=\"%s\", nonce=\"%s\", uri=\"%s\", "
                 "response=\"%s\", algorithm=MD5%s%s%s\r\n",
                 handle->config.sip_user, handle->realm, handle->nonce, uri, response,
                 handle->opaque[0] ? ", opaque=\"" : "",
                 handle->opaque[0] ? handle->opaque : "",
                 handle->opaque[0] ? "\"" : "");
    }
    return ESP_OK;
}

esp_err_t sip_handle_response(sip_client_handle_t handle, const char *response)
{
    if (!handle || !response) {
        return ESP_ERR_INVALID_ARG;
    }

    int status = 0;
    if (sscanf(response, "SIP/2.0 %d", &status) != 1) {
        ESP_LOGW(TAG, "Mensagem SIP recebida nao e resposta: %.32s", response);
        return ESP_OK;
    }

    char cseq[64] = "";
    parse_header(response, "CSeq", cseq, sizeof(cseq));
    ESP_LOGI(TAG, "Resposta SIP: %d CSeq=%s", status, cseq);
    ESP_LOGD(TAG, "SIP RX:\n%s", response);

    if (strstr(cseq, "REGISTER") == NULL) {
        ESP_LOGW(TAG, "Resposta para metodo ainda nao tratado: %s", cseq);
        return ESP_OK;
    }

    if (status == 401 || status == 407) {
        char auth[512] = "";
        const char *hdr = status == 401 ? "WWW-Authenticate" : "Proxy-Authenticate";
        if (!parse_header(response, hdr, auth, sizeof(auth))) {
            ESP_LOGE(TAG, "%d sem header de autenticacao", status);
            handle->state = SIP_STATE_UNREGISTERED;
            return ESP_FAIL;
        }

        parse_auth_param(auth, "realm", handle->realm, sizeof(handle->realm));
        parse_auth_param(auth, "nonce", handle->nonce, sizeof(handle->nonce));
        parse_auth_param(auth, "opaque", handle->opaque, sizeof(handle->opaque));
        parse_auth_param(auth, "qop", handle->qop, sizeof(handle->qop));
        if (handle->qop[0] != '\0' && strstr(handle->qop, "auth") == NULL) {
            handle->qop[0] = '\0';
        }

        ESP_LOGW(TAG, "401/407 recebido: realm=%s nonce=%s qop=%s", handle->realm, handle->nonce, handle->qop);
        return sip_send_register(handle, true);
    }

    if (status == 200) {
        char expires_hdr[32] = "";
        if (parse_header(response, "Expires", expires_hdr, sizeof(expires_hdr))) {
            int parsed = atoi(expires_hdr);
            if (parsed > 0) {
                handle->expires = parsed;
            }
        }
        int renew_in = handle->expires > 60 ? handle->expires - 30 : handle->expires / 2;
        if (renew_in < 30) {
            renew_in = 30;
        }
        handle->next_register_ms = now_ms() + (int64_t)renew_in * 1000;
        handle->state = SIP_STATE_REGISTERED;
        ESP_LOGI(TAG, "SIP REGISTERED. Renovacao em %d s", renew_in);
        return ESP_OK;
    }

    if (status >= 300) {
        handle->state = SIP_STATE_UNREGISTERED;
        handle->next_register_ms = now_ms() + 30000;
        ESP_LOGE(TAG, "REGISTER falhou com status %d; nova tentativa em 30 s", status);
    }
    return ESP_OK;
}

sip_registration_state_t sip_client_get_state(sip_client_handle_t handle)
{
    return handle ? handle->state : SIP_STATE_UNREGISTERED;
}

static void sip_task(void *arg)
{
    sip_client_handle_t client = (sip_client_handle_t)arg;

    if (sip_get_local_ip(client->local_ip, sizeof(client->local_ip)) != ESP_OK) {
        ESP_LOGE(TAG, "Sem IP local real; SIP nao sera iniciado");
        client->running = false;
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "IP local para SIP: %s", client->local_ip);

    if (sip_create_socket(client) != ESP_OK) {
        client->running = false;
        vTaskDelete(NULL);
        return;
    }

    sip_send_register(client, false);
    client->next_register_ms = now_ms() + 30000;

    char rx[SIP_RX_BUFFER];
    while (client->running) {
        fd_set readfds;
        FD_ZERO(&readfds);
        FD_SET(client->sock, &readfds);

        struct timeval timeout = {
            .tv_sec = 1,
            .tv_usec = 0,
        };

        int ready = select(client->sock + 1, &readfds, NULL, NULL, &timeout);
        if (ready < 0) {
            if (errno != EBADF) {
                ESP_LOGE(TAG, "Erro no select SIP: errno=%d", errno);
            }
            continue;
        }

        if (ready > 0 && FD_ISSET(client->sock, &readfds)) {
            struct sockaddr_in from;
            socklen_t from_len = sizeof(from);
            int len = recvfrom(client->sock, rx, sizeof(rx) - 1, 0, (struct sockaddr *)&from, &from_len);
            if (len > 0) {
                rx[len] = '\0';
                sip_handle_response(client, rx);
            } else if (len < 0 && errno != EAGAIN) {
                ESP_LOGE(TAG, "Erro recvfrom SIP: errno=%d", errno);
            }
        }

        if (client->running && now_ms() >= client->next_register_ms) {
            ESP_LOGI(TAG, "Renovando registro SIP. Estado atual=%d", client->state);
            sip_send_register(client, client->realm[0] != '\0');
            client->next_register_ms = now_ms() + 30000;
        }
    }

    if (client->sock >= 0) {
        close(client->sock);
        client->sock = -1;
    }
    client->task = NULL;
    vTaskDelete(NULL);
}

static esp_err_t sip_create_socket(sip_client_handle_t client)
{
    struct addrinfo hints = {
        .ai_family = AF_INET,
        .ai_socktype = SOCK_DGRAM,
    };
    struct addrinfo *res = NULL;
    char port[8];
    snprintf(port, sizeof(port), "%u", client->config.sip_port);

    int gai = getaddrinfo(client->config.sip_server, port, &hints, &res);
    if (gai != 0 || !res) {
        ESP_LOGE(TAG, "DNS SIP falhou para %s:%s err=%d", client->config.sip_server, port, gai);
        return ESP_FAIL;
    }
    memcpy(&client->server_addr, res->ai_addr, sizeof(client->server_addr));
    freeaddrinfo(res);

    client->sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (client->sock < 0) {
        ESP_LOGE(TAG, "Erro criando socket UDP SIP: errno=%d", errno);
        return ESP_FAIL;
    }

    struct sockaddr_in local = {
        .sin_family = AF_INET,
        .sin_port = htons(SIP_LOCAL_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };

    int enable = 1;
    setsockopt(client->sock, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));

    if (bind(client->sock, (struct sockaddr *)&local, sizeof(local)) < 0) {
        ESP_LOGE(TAG, "Erro bind UDP %d: errno=%d", SIP_LOCAL_PORT, errno);
        close(client->sock);
        client->sock = -1;
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Socket SIP UDP criado em %s:%d -> %s:%u",
             client->local_ip, SIP_LOCAL_PORT, client->config.sip_server, client->config.sip_port);
    return ESP_OK;
}

static bool parse_header(const char *msg, const char *name, char *out, size_t out_len)
{
    size_t name_len = strlen(name);
    const char *line = msg;

    while (line && *line) {
        const char *next = strstr(line, "\r\n");
        size_t line_len = next ? (size_t)(next - line) : strlen(line);

        if (line_len > name_len && strncasecmp(line, name, name_len) == 0 && line[name_len] == ':') {
            const char *value = line + name_len + 1;
            while (*value == ' ' || *value == '\t') {
                value++;
            }
            size_t value_len = line_len - (size_t)(value - line);
            if (value_len >= out_len) {
                value_len = out_len - 1;
            }
            memcpy(out, value, value_len);
            out[value_len] = '\0';
            return true;
        }

        if (!next) {
            break;
        }
        line = next + 2;
    }
    return false;
}

static bool parse_auth_param(const char *header, const char *name, char *out, size_t out_len)
{
    size_t name_len = strlen(name);
    const char *p = header;

    while ((p = find_case_insensitive(p, name)) != NULL) {
        if ((p == header || p[-1] == ' ' || p[-1] == ',' || p[-1] == '\t') && p[name_len] == '=') {
            p += name_len + 1;
            if (*p == '"') {
                p++;
                const char *end = strchr(p, '"');
                if (!end) {
                    return false;
                }
                size_t len = (size_t)(end - p);
                if (len >= out_len) {
                    len = out_len - 1;
                }
                memcpy(out, p, len);
                out[len] = '\0';
                return true;
            }

            const char *end = p;
            while (*end && *end != ',' && *end != ' ' && *end != '\t' && *end != '\r') {
                end++;
            }
            size_t len = (size_t)(end - p);
            if (len >= out_len) {
                len = out_len - 1;
            }
            memcpy(out, p, len);
            out[len] = '\0';
            return true;
        }
        p += name_len;
    }
    out[0] = '\0';
    return false;
}

static const char *find_case_insensitive(const char *haystack, const char *needle)
{
    size_t needle_len = strlen(needle);
    if (needle_len == 0) {
        return haystack;
    }

    for (const char *p = haystack; *p; p++) {
        if (strncasecmp(p, needle, needle_len) == 0) {
            return p;
        }
    }
    return NULL;
}

static void md5_hex(const char *input, char out[33])
{
    unsigned char digest[16];
    mbedtls_md5((const unsigned char *)input, strlen(input), digest);
    for (int i = 0; i < 16; i++) {
        snprintf(out + (i * 2), 3, "%02x", digest[i]);
    }
    out[32] = '\0';
}

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}
