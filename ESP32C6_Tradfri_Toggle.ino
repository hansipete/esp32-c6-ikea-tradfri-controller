/*
 * Minimal IKEA Tradfri Lamp Control for Seeeduino XIAO ESP32-C6
 * 
 * This sketch toggles an IKEA Tradfri lamp ON/OFF every 5 seconds
 * using Zigbee communication.
 * 
 * Hardware: Seeeduino XIAO ESP32-C6
 * 
 * Setup Instructions:
 * 1. Install ESP32 board support in Arduino IDE (esp32 by Espressif Systems v3.0.0+)
 * 2. Select Board: "XIAO_ESP32C6" 
 * 3. Upload this sketch
 * 4. Put your Tradfri lamp in pairing mode (turn on/off 6 times quickly)
 * 5. The ESP32-C6 will automatically pair with the lamp
 */

#include "esp_zigbee_core.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TOGGLE_INTERVAL 5000  // Toggle every 5 seconds
#define BUTTON_PIN 9          // Optional: Use button on GPIO9 to manually toggle

static bool lamp_state = false;  // Track lamp state (false = OFF, true = ON)
static uint8_t lamp_endpoint = 1;

// Zigbee signal handler (required by the stack)
extern "C" void esp_zb_app_signal_handler(esp_zb_app_signal_t *signal_struct) {
    uint32_t *p_sg_p = signal_struct->p_app_signal;
    esp_err_t err_status = signal_struct->esp_err_status;
    esp_zb_app_signal_type_t sig_type = (esp_zb_app_signal_type_t)*p_sg_p;
    
    switch (sig_type) {
        case ESP_ZB_ZDO_SIGNAL_SKIP_STARTUP:
            Serial.println("Zigbee stack initialized");
            break;
        case ESP_ZB_BDB_SIGNAL_DEVICE_FIRST_START:
        case ESP_ZB_BDB_SIGNAL_DEVICE_REBOOT:
            if (err_status == ESP_OK) {
                Serial.println("Device started up in factory-reset mode");
                Serial.println("Start network formation");
                esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_NETWORK_FORMATION);
            } else {
                Serial.println("Failed to initialize Zigbee stack (status: " + String(err_status) + ")");
            }
            break;
        case ESP_ZB_BDB_SIGNAL_FORMATION:
            if (err_status == ESP_OK) {
                esp_zb_ieee_addr_t extended_pan_id;
                esp_zb_get_extended_pan_id(extended_pan_id);
                Serial.println("Formed network successfully (Extended PAN ID: " +
                             String((uint32_t)(extended_pan_id[7] << 24 | extended_pan_id[6] << 16 |
                                              extended_pan_id[5] << 8 | extended_pan_id[4]), HEX) +
                             String((uint32_t)(extended_pan_id[3] << 24 | extended_pan_id[2] << 16 |
                                              extended_pan_id[1] << 8 | extended_pan_id[0]), HEX) +
                             ", PAN ID: 0x" + String(esp_zb_get_pan_id(), HEX) + ")");
                esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_NETWORK_STEERING);
            } else {
                Serial.println("Restart network formation (status: " + String(err_status) + ")");
                esp_zb_scheduler_alarm((esp_zb_callback_t)esp_zb_bdb_start_top_level_commissioning,
                                      ESP_ZB_BDB_MODE_NETWORK_FORMATION, 1000);
            }
            break;
        case ESP_ZB_BDB_SIGNAL_STEERING:
            if (err_status == ESP_OK) {
                Serial.println("Network steering started");
            }
            break;
        case ESP_ZB_ZDO_SIGNAL_DEVICE_ANNCE:
            Serial.println("New device joined the network");
            break;
        default:
            Serial.println("ZDO signal: " + String(sig_type) + ", status: " + String(err_status));
            break;
    }
}

// Zigbee attribute handler
static esp_err_t zb_attribute_handler(const esp_zb_zcl_set_attr_value_message_t *message) {
    return ESP_OK;
}

// Zigbee action handler
static esp_err_t zb_action_handler(esp_zb_core_action_callback_id_t callback_id, const void *message) {
    esp_err_t ret = ESP_OK;
    switch (callback_id) {
        case ESP_ZB_CORE_SET_ATTR_VALUE_CB_ID:
            ret = zb_attribute_handler((esp_zb_zcl_set_attr_value_message_t *)message);
            break;
        default:
            break;
    }
    return ret;
}

// Toggle lamp function
void toggle_lamp() {
    lamp_state = !lamp_state;
    
    // Create ON/OFF command
    esp_zb_zcl_on_off_cmd_t cmd_req;
    cmd_req.zcl_basic_cmd.src_endpoint = lamp_endpoint;
    cmd_req.address_mode = ESP_ZB_APS_ADDR_MODE_16_ENDP_PRESENT;
    cmd_req.zcl_basic_cmd.dst_addr_u.addr_short = 0xFFFF;  // Broadcast to all devices
    cmd_req.zcl_basic_cmd.dst_endpoint = lamp_endpoint;
    
    if (lamp_state) {
        cmd_req.on_off_cmd_id = ESP_ZB_ZCL_CMD_ON_OFF_ON_ID;
        Serial.println("Sending ON command");
    } else {
        cmd_req.on_off_cmd_id = ESP_ZB_ZCL_CMD_ON_OFF_OFF_ID;
        Serial.println("Sending OFF command");
    }
    
    esp_zb_zcl_on_off_cmd_req(&cmd_req);
}

// Zigbee task
static void esp_zb_task(void *pvParameters) {
    // Initialize Zigbee stack
    esp_zb_cfg_t zb_nwk_cfg = {
        .esp_zb_role = ESP_ZB_DEVICE_TYPE_COORDINATOR,
        .install_code_policy = false,
        .nwk_cfg = {
            .zczr_cfg = {
                .max_children = 10,
            },
        },
    };
    esp_zb_init(&zb_nwk_cfg);
    
    // Create endpoint list
    esp_zb_ep_list_t *esp_zb_ep_list = esp_zb_ep_list_create();
    
    // Create cluster list
    esp_zb_cluster_list_t *esp_zb_cluster_list = esp_zb_zcl_cluster_list_create();
    
    // Create on/off client cluster
    esp_zb_attribute_list_t *esp_zb_on_off_cluster = esp_zb_zcl_attr_list_create(ESP_ZB_ZCL_CLUSTER_ID_ON_OFF);
    esp_zb_cluster_list_add_on_off_cluster(esp_zb_cluster_list, esp_zb_on_off_cluster, ESP_ZB_ZCL_CLUSTER_CLIENT_ROLE);
    
    // Create endpoint config
    esp_zb_endpoint_config_t endpoint_config = {
        .endpoint = lamp_endpoint,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = ESP_ZB_HA_ON_OFF_SWITCH_DEVICE_ID,
        .app_device_version = 0
    };
    
    esp_zb_ep_list_add_ep(esp_zb_ep_list, esp_zb_cluster_list, endpoint_config);
    esp_zb_device_register(esp_zb_ep_list);
    esp_zb_core_action_handler_register(zb_action_handler);
    
    ESP_ERROR_CHECK(esp_zb_start(false));
    esp_zb_main_loop_iteration();
}

void setup() {
    Serial.begin(115200);
    pinMode(BUTTON_PIN, INPUT_PULLUP);
    
    Serial.println("\n=== IKEA Tradfri Controller ===");
    Serial.println("Put your Tradfri lamp in pairing mode now!");
    Serial.println("(Turn lamp on/off 6 times quickly)");
    
    // Initialize Zigbee platform
    esp_zb_radio_config_t radio_config = {
        .radio_mode = ZB_RADIO_MODE_NATIVE,
    };
    esp_zb_host_config_t host_config = {
        .host_connection_mode = ZB_HOST_CONNECTION_MODE_NONE,
    };
    esp_zb_platform_config_t config = {
        .radio_config = radio_config,
        .host_config = host_config,
    };
    ESP_ERROR_CHECK(esp_zb_platform_config(&config));
    
    // Start Zigbee task
    xTaskCreate(esp_zb_task, "Zigbee_main", 4096, NULL, 5, NULL);
    
    delay(3000);  // Wait for Zigbee to initialize
    Serial.println("Zigbee initialized. Starting auto-toggle...");
}

void loop() {
    static unsigned long last_toggle = 0;
    static bool last_button_state = HIGH;
    unsigned long current_time = millis();
    
    // Auto-toggle every TOGGLE_INTERVAL milliseconds
    if (current_time - last_toggle >= TOGGLE_INTERVAL) {
        toggle_lamp();
        last_toggle = current_time;
    }
    
    delay(100);
}