#pragma once
#include "sdkconfig.h"

#define APP_NAME                 "NM4ESP32Wroom"
#define APP_VERSION              "0.1.0"
#define APP_NVS_NAMESPACE        "nm4cfg"
#define APP_NVS_KEY_WIFI_SSID    "wifi_ssid"
#define APP_NVS_KEY_WIFI_PASS    "wifi_pass"
#define APP_WIFI_MAX_RETRY       10
#define APP_HTTP_PORT            80
#define APP_DEFAULT_NTP_SERVER   "pool.ntp.org"

#ifndef CONFIG_APP_WIFI_SSID
#define CONFIG_APP_WIFI_SSID ""
#endif
#ifndef CONFIG_APP_WIFI_PASSWORD
#define CONFIG_APP_WIFI_PASSWORD ""
#endif
#ifndef CONFIG_APP_POOL_HOST
#define CONFIG_APP_POOL_HOST ""
#endif
#ifndef CONFIG_APP_POOL_PORT
#define CONFIG_APP_POOL_PORT 3333
#endif
#ifndef CONFIG_APP_WALLET
#define CONFIG_APP_WALLET ""
#endif
#ifndef CONFIG_APP_POOL_PASSWORD
#define CONFIG_APP_POOL_PASSWORD "x"
#endif
