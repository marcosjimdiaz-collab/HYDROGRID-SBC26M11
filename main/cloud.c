#include <stdbool.h>
#include <stdatomic.h>
#include "cloud.h"
#include "config.h"
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_sntp.h"
#include "esp_crt_bundle.h"
#include "mqtt_client.h"
#include "nvs_flash.h"

static const char *TAG = "NUBE";
static esp_mqtt_client_handle_t client;
static atomic_bool online, ip_ready;
static QueueHandle_t latest;
typedef struct {
    int state;
    char payload[CLOUD_PAYLOAD_SIZE];
} cloud_message_t;

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_ready = true;
        ESP_LOGI(TAG,"WiFi conectado");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        ip_ready = false;
        const wifi_event_sta_disconnected_t *event = data;
        ESP_LOGW(TAG, "WiFi desconectado. Motivo %d", event ? event->reason : -1);
    }
}
static void mqtt_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (id == MQTT_EVENT_CONNECTED) {
        online = true;
        ESP_LOGI(TAG,"ThingsBoard conectado");
    } else if (id == MQTT_EVENT_DISCONNECTED || id == MQTT_EVENT_ERROR) {
        online = false;
        ESP_LOGW(TAG,"Revisar red, servidor y token");
    }
}
#define CHECK_NET(call) do { esp_err_t e_ = (call); if(e_ != ESP_OK) { \
 ESP_LOGE(TAG,"%s: %s", #call, esp_err_to_name(e_)); return; } } while(0)

static void run_network(void)
{
    esp_log_level_set("wifi", ESP_LOG_NONE);
    CHECK_NET(nvs_flash_init());
    CHECK_NET(esp_netif_init());
    CHECK_NET(esp_event_loop_create_default());
    if (!esp_netif_create_default_wifi_sta()) return;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    CHECK_NET(esp_wifi_init(&init));
    CHECK_NET(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    CHECK_NET(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, wifi_event, NULL));
    CHECK_NET(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event, NULL));
    wifi_config_t wifi = { .sta = { .ssid = WIFI_NAME, .password = WIFI_KEY } };
    CHECK_NET(esp_wifi_set_mode(WIFI_MODE_STA));
    CHECK_NET(esp_wifi_set_config(WIFI_IF_STA, &wifi));
    CHECK_NET(esp_wifi_start());
    bool clock_started = false;
    int previous = -1;
    unsigned ticks = 0;
    for (;;) {
        if (!ip_ready) {
            esp_wifi_connect();
        } else if (!clock_started) {
            esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "pool.ntp.org");
            esp_sntp_setservername(1, "time.google.com");
            esp_sntp_init();
            clock_started = true;
            ESP_LOGI(TAG,"Sincronizando hora para TLS");
        } else if (!client && time(NULL) > 1704067200) {
            esp_mqtt_client_config_t mqtt = {
                .broker.address.uri = TB_URI,
                .broker.verification.crt_bundle_attach = esp_crt_bundle_attach,
                .credentials.username = TB_TOKEN,
                .outbox.limit = 8192
            };
            client = esp_mqtt_client_init(&mqtt);
            if (!client) { ESP_LOGE(TAG,"No se pudo iniciar MQTT"); return; }
            CHECK_NET(esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event, NULL));
            CHECK_NET(esp_mqtt_client_start(client));
        }
        if (!ip_ready || !client || !online) {
            previous = -1;
            vTaskDelay(pdMS_TO_TICKS(3000));
            continue;
        }
        cloud_message_t message;
        if (xQueueReceive(latest, &message, pdMS_TO_TICKS(1200)) != pdPASS) {
            continue;
        }
        if (!online || !ip_ready) {
            previous = -1;
            continue;
        }
        if (previous == message.state && ++ticks < 5) {
            continue;
        }
        int id = esp_mqtt_client_enqueue(client, "v1/devices/me/telemetry",
                                         message.payload, 0, 1, 0, true);
        if (id >= 0) {
            previous = message.state;
            ticks = 0;
        } else {
            ESP_LOGW(TAG, "MQTT no ha aceptado la telemetria (%d)", id);
            previous = -1;
        }
    }
}
static void task(void *arg)
{
    run_network();
    vTaskDelete(NULL);
}

void cloud_start(void)
{
    latest = xQueueCreate(1, sizeof(cloud_message_t));
    if (!latest || xTaskCreate(task, "hydro_wifi", 5120, NULL, 3, NULL) != pdPASS) {
        if (latest) {
            vQueueDelete(latest);
            latest = NULL;
        }
        ESP_LOGE(TAG, "Sin memoria para WiFi");
    }
}

void cloud_send(const char *payload, int state)
{
    if (!latest) return;
    cloud_message_t message = {.state = state};
    size_t len = strlen(payload);
    if (len >= sizeof(message.payload)) return;
    memcpy(message.payload, payload, len + 1);
    xQueueOverwrite(latest, &message);
}
