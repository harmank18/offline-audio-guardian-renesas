#ifndef APP_CONFIG_H
#define APP_CONFIG_H

// mic: INMP441 / ICS-43434 style I2S mic, 24 bit data in 32 bit slots
#define MIC_CHANNEL          0     // 0 = left slot (mic L/R pin to GND), 1 = right
#define MIC_GAIN_SHIFT       3     // pcm = s24 >> (8 - shift). raise if the pk value on screen sits below about -30 dBFS when talking
#define MIC_RING_LEN         4096u // power of two, 256 ms of slack while the net runs

#define INFER_EVERY_FRAMES   12    // 12 x 20ms = run the net every 240ms
#define VAD_PEAK_DBFS        (-20) // below this we don't bother running the net

// threshold/votes/lockout are starting values, still need tuning
#define KWS_THRESHOLD        0.70f
#define KWS_VOTES            2
#define KWS_REFRACTORY_MS    1200

// link to the ESP32 actuator node
// 1 = through the kit's DA16600 Wi-Fi Pmod (AT commands over SCI9 on PMOD1), UDP to the ESP32's own access point
// 0 = plain UART wire from SCI9 TX straight to the ESP32 (fallback, unplug the DA16600)
#define LINK_VIA_WIFI        1
#define WIFI_SSID            "AudioGuardian"     // must match the ESP32 sketch
#define WIFI_PASS            "guardian123"
#define WIFI_PEER_IP         "192.168.4.1"       // ESP32 soft-AP default address
#define WIFI_PEER_PORT       5005
#define WIFI_LOCAL_PORT      5006

#define LINK_HEARTBEAT_MS    1000
#define LINK_LOG_DETECTIONS  1

#define STATUS_PERIOD_MS     250   // how often the display/status line refreshes

// order has to match labels.txt:
// _silence_ _unknown_ yes no up down left right on off stop go
#define KWS_CMD_MAP { \
    CMD_NONE, \
    CMD_NONE, \
    CMD_CURTAIN_OPEN, \
    CMD_CURTAIN_CLOSE, \
    CMD_FAN_UP, \
    CMD_FAN_DOWN, \
    CMD_FAN_CCW, \
    CMD_FAN_CW, \
    CMD_LIGHT_ON, \
    CMD_LIGHT_OFF, \
    CMD_STOP, \
    CMD_GO               }

#endif
