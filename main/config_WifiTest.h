/*
  OpenMQTTGateway  - ESP8266 or Arduino program for home automation

   Act as a gateway between your 433mhz, infrared IR, BLE, LoRa signal and one interface like an MQTT broker
   Send and receiving command by MQTT

   Configuration of the dual-band Wi-Fi connectivity and ping test addon.

    This file is part of OpenMQTTGateway.

    OpenMQTTGateway is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    OpenMQTTGateway is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
#ifndef config_WifiTest_h
#define config_WifiTest_h

extern void setupZsensorWifiTest();
extern void MeasureWifiTest();
extern void XtoWifiTest(const char* topicOri, JsonObject& WifiTestdata);
#ifdef ZmqttDiscovery
extern void pubWifiTest_HADiscovery();
#endif

#ifndef WIFITEST_MAX_TARGETS
#  define WIFITEST_MAX_TARGETS 8
#endif

#ifndef WIFITEST_INTERVAL_SEC
#  define WIFITEST_INTERVAL_SEC 300 // seconds between automatic test cycles; 0 disables automatic runs
#endif

#ifndef WIFITEST_CONNECT_TIMEOUT_SEC
#  define WIFITEST_CONNECT_TIMEOUT_SEC 18
#endif

#ifndef WIFITEST_DHCP_TIMEOUT_SEC
#  define WIFITEST_DHCP_TIMEOUT_SEC 8
#endif

#ifndef WIFITEST_PING_COUNT
#  define WIFITEST_PING_COUNT 4
#endif

#ifndef WIFITEST_PING_TIMEOUT_MS
#  define WIFITEST_PING_TIMEOUT_MS 1000
#endif

#ifndef WIFITEST_PING_INTERVAL_MS
#  define WIFITEST_PING_INTERVAL_MS 500
#endif

#ifndef WIFITEST_INTERNET_PING
#  define WIFITEST_INTERNET_PING "1.1.1.1"
#endif

#ifndef WIFITEST_MGMT_RECONNECT_TIMEOUT_SEC
#  define WIFITEST_MGMT_RECONNECT_TIMEOUT_SEC 25
#endif

#ifndef WIFITEST_MQTT_RECONNECT_TIMEOUT_SEC
#  define WIFITEST_MQTT_RECONNECT_TIMEOUT_SEC 20
#endif

#ifndef subjectWifiTesttoMQTT
#  define subjectWifiTesttoMQTT "/WifiTesttoMQTT"
#endif

#ifndef subjectMQTTtoWifiTest
#  define subjectMQTTtoWifiTest "/commands/MQTTtoWifiTest/config"
#endif

// Optional compile-time targets. Prefer prod_env.ini build flags, for example:
// '-DWIFITEST_T0_ID="home24"'
// '-DWIFITEST_T0_NAME="Home 2.4GHz"'
// '-DWIFITEST_T0_SSID="MySSID-2G"'
// '-DWIFITEST_T0_PASS="secret"'
// '-DWIFITEST_T0_BAND="2.4GHz"'

#define WIFITEST_ID_MAX     24
#define WIFITEST_NAME_MAX   32
#define WIFITEST_SSID_MAX   33
#define WIFITEST_PASS_MAX   65
#define WIFITEST_BAND_MAX   8
#define WIFITEST_IP_MAX     16
#define WIFITEST_BSSID_MAX  18
#define WIFITEST_STATUS_MAX 24

#endif
