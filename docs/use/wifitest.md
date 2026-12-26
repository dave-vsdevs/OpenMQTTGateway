---
description: "Build and use the Seeed Studio XIAO ESP32-C5 dual-band Wi-Fi connectivity and ping tester with OpenMQTTGateway, MQTT, and Home Assistant discovery."
---
# Dual-band Wi-Fi connectivity and ping tests

The `seeed-xiao-esp32-c5-wifitest` environment turns a Seeed Studio XIAO ESP32-C5 into an OpenMQTTGateway node that periodically joins configured 2.4 GHz and 5 GHz SSIDs, records association metrics, pings the DHCP gateway and an internet host, then reports the results over MQTT.

The XIAO ESP32-C5 has one radio, so each test cycle leaves the management Wi-Fi, tests every target, then reconnects to the OpenMQTTGateway Wi-Fi and MQTT broker before publishing.

## Build and flash

Install [PlatformIO](https://platformio.org/) and build from the repository root:

```bash
pio run -e seeed-xiao-esp32-c5-wifitest
pio run -e seeed-xiao-esp32-c5-wifitest -t upload
pio device monitor
```

This environment uses `pioarduino/platform-espressif32` 55.03.39 and the board definition `seeed_xiao_esp32c5`. It does **not** apply the Theengs `framework-arduinoespressif32-libs` override, because that package does not include ESP32-C5 libraries.

On first boot, join the WiFiManager access point (`OMG_XIAO_C5_WIFI` by default) and set the **management** SSID, password, and MQTT broker. That management network is the one OpenMQTTGateway uses between test cycles.

## Configure target networks

Use separate SSIDs for 2.4 GHz and 5 GHz. Each target has an `id`, optional `name`, `ssid`, `password`, and optional expected `band` (`2.4GHz` or `5GHz`).

### Compile-time defaults

Copy the commented block from `prod_env.ini.example` into `prod_env.ini` and set:

- `WIFITEST_T0_ID` / `WIFITEST_T0_NAME` / `WIFITEST_T0_SSID` / `WIFITEST_T0_PASS` / `WIFITEST_T0_BAND`
- `WIFITEST_T1_*` through `WIFITEST_T7_*` for additional targets
- `WIFITEST_INTERVAL_SEC` (default `300`)
- `WIFITEST_INTERNET_PING` (default `1.1.1.1`)
- `WIFITEST_CONNECT_TIMEOUT_SEC` (default `18`)
- `WIFITEST_PING_COUNT` (default `4`)

Then rebuild. Saved MQTT configuration in NVS overrides these defaults after the first successful `save`.

### Runtime configuration over MQTT

Publish JSON to:

`home/OMG_XIAO_C5_WIFI/commands/MQTTtoWifiTest/config`

Set or replace targets (passwords are stored in NVS and omitted from published state):

```bash
mosquitto_pub -t "home/OMG_XIAO_C5_WIFI/commands/MQTTtoWifiTest/config" -m '{
  "interval": 300,
  "internet_ping": "1.1.1.1",
  "connect_timeout": 18,
  "ping_count": 4,
  "targets": [
    {"id": "home24", "name": "Home 2.4GHz", "ssid": "MySSID-2G", "password": "MyPassword", "band": "2.4GHz"},
    {"id": "home5", "name": "Home 5GHz", "ssid": "MySSID-5G", "password": "MyPassword", "band": "5GHz"}
  ],
  "save": true
}'
```

If a later update omits `password` or sends `"***"`, the previously stored password for that `id` is kept.

Other useful commands:

```bash
# Change the automatic interval (seconds). 0 disables automatic runs.
mosquitto_pub -t "home/OMG_XIAO_C5_WIFI/commands/MQTTtoWifiTest/config" -m '{"interval":300,"save":true}'

# Change the internet ping host
mosquitto_pub -t "home/OMG_XIAO_C5_WIFI/commands/MQTTtoWifiTest/config" -m '{"internet_ping":"8.8.8.8","save":true}'

# Run a test immediately
mosquitto_pub -t "home/OMG_XIAO_C5_WIFI/commands/MQTTtoWifiTest/config" -m '{"cmd":"test"}'

# Erase NVS Wi-Fi test settings and restore compile-time defaults
mosquitto_pub -t "home/OMG_XIAO_C5_WIFI/commands/MQTTtoWifiTest/config" -m '{"erase":true}'
```

Current settings, without passwords, are published to `home/OMG_XIAO_C5_WIFI/WifiTesttoMQTT`.

## Result topics

After the gateway is back on the management network, it publishes one retained JSON payload per target:

`home/OMG_XIAO_C5_WIFI/WifiTesttoMQTT/<id>`

Example:

```json
{
  "id": "home5",
  "name": "Home 5GHz",
  "ssid": "MySSID-5G",
  "status": "ok",
  "connected": true,
  "connect_ms": 1820,
  "ip": "192.168.1.42",
  "gw": "192.168.1.1",
  "rssi": -48,
  "channel": 36,
  "band": "5GHz",
  "expected_band": "5GHz",
  "bssid": "AA:BB:CC:DD:EE:FF",
  "inet": "1.1.1.1",
  "gw_sent": 4,
  "gw_recv": 4,
  "gw_loss": 0.0,
  "gw_avg": 2.4,
  "gw_min": 1.9,
  "gw_max": 3.1,
  "inet_sent": 4,
  "inet_recv": 4,
  "inet_loss": 0.0,
  "inet_avg": 17.8,
  "inet_min": 16.2,
  "inet_max": 19.5
}
```

`status` is one of `ok`, `connect_failed`, `dhcp_failed`, `no_gateway`, `gateway_ping_failed`, or `internet_ping_failed`. A summary is also published to `home/OMG_XIAO_C5_WIFI/WifiTesttoMQTT`.

## Home Assistant

With `ZmqttDiscovery="HADiscovery"` (enabled by default), Home Assistant receives MQTT discovery for:

- **WiFiTest: Run test** button
- **WiFiTest: Interval** number
- Per target: status, connectivity, gateway ping average RTT (ms), gateway packet loss (%), internet ping average RTT (ms), internet packet loss (%), RSSI (dBm), channel, and band

Discovery is republished after the target list changes.
