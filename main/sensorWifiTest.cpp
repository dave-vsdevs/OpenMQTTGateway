/*
  OpenMQTTGateway  - ESP8266 or Arduino program for home automation

   Act as a gateway between your 433mhz, infrared IR, BLE, LoRa signal and one interface like an MQTT broker
   Send and receiving command by MQTT

   Dual-band Wi-Fi connectivity and ICMP ping test addon.
   Connects sequentially to configured 2.4 GHz and 5 GHz SSIDs, records
   association metrics, pings the DHCP gateway and a configurable internet
   host, then restores the OpenMQTTGateway management Wi-Fi/MQTT session
   and publishes one JSON result per target.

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
#include "User_config.h"

#ifdef ZsensorWifiTest
#  include <WiFi.h>

#  include <memory>

#  include "TheengsCommon.h"
#  include "config_WifiTest.h"
#  include "lwip/ip_addr.h"
#  include "ping/ping_sock.h"

#  if !MQTT_BROKER_MODE
#    include <PicoMQTT.h>
extern std::unique_ptr<PicoMQTT::Client> mqtt;
#  endif

extern bool ProcessLock;

struct WifiTestTarget {
  char id[WIFITEST_ID_MAX];
  char name[WIFITEST_NAME_MAX];
  char ssid[WIFITEST_SSID_MAX];
  char password[WIFITEST_PASS_MAX];
  char band[WIFITEST_BAND_MAX];
};

struct WifiTestPing {
  uint32_t sent;
  uint32_t recv;
  float loss;
  float avg_ms;
  float min_ms;
  float max_ms;
  bool ran;
  bool ok;
};

struct WifiTestResult {
  char id[WIFITEST_ID_MAX];
  char name[WIFITEST_NAME_MAX];
  char ssid[WIFITEST_SSID_MAX];
  char status[WIFITEST_STATUS_MAX];
  char ip[WIFITEST_IP_MAX];
  char gateway[WIFITEST_IP_MAX];
  char band[WIFITEST_BAND_MAX];
  char expected_band[WIFITEST_BAND_MAX];
  char bssid[WIFITEST_BSSID_MAX];
  char internet_host[WIFITEST_IP_MAX];
  bool connected;
  uint32_t connect_ms;
  int32_t rssi;
  int32_t channel;
  WifiTestPing gateway_ping;
  WifiTestPing internet_ping;
};

static WifiTestTarget wifiTestTargets[WIFITEST_MAX_TARGETS];
static WifiTestResult wifiTestResults[WIFITEST_MAX_TARGETS];
static uint8_t wifiTestTargetCount = 0;
static uint8_t wifiTestResultCount = 0;
static uint32_t wifiTestIntervalSec = WIFITEST_INTERVAL_SEC;
static uint32_t wifiTestConnectTimeoutSec = WIFITEST_CONNECT_TIMEOUT_SEC;
static uint32_t wifiTestPingCount = WIFITEST_PING_COUNT;
static char wifiTestInternetHost[WIFITEST_IP_MAX] = WIFITEST_INTERNET_PING;
static unsigned long wifiTestLastCycleMs = 0;
static bool wifiTestPendingRun = false;
static bool wifiTestRunning = false;
static bool wifiTestResultsPending = false;
static bool wifiTestDiscoveryPending = false;
static char wifiTestPrevIds[WIFITEST_MAX_TARGETS][WIFITEST_ID_MAX];
static uint8_t wifiTestPrevIdCount = 0;

struct WifiTestPingAccum {
  volatile bool done;
  volatile uint32_t sent;
  volatile uint32_t recv;
  volatile uint32_t rttSum;
  volatile uint32_t rttMin;
  volatile uint32_t rttMax;
};

static WifiTestPingAccum wifiTestPingAccum;

static void wifiTestCopy(char* dst, size_t dstSize, const char* src) {
  if (!dst || dstSize == 0) return;
  if (!src) {
    dst[0] = '\0';
    return;
  }
  strncpy(dst, src, dstSize - 1);
  dst[dstSize - 1] = '\0';
}

static bool wifiTestValidId(const char* id) {
  if (!id || !id[0]) return false;
  for (const char* p = id; *p; p++) {
    char c = *p;
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    if (!ok) return false;
  }
  return strlen(id) < WIFITEST_ID_MAX;
}

static const char* wifiTestBandFromChannel(int32_t channel) {
  if (channel >= 1 && channel <= 14) return "2.4GHz";
  if (channel >= 32 && channel <= 177) return "5GHz";
  return "unknown";
}

static void wifiTestClearTarget(WifiTestTarget& t) {
  memset(&t, 0, sizeof(t));
}

static void wifiTestClearResult(WifiTestResult& r) {
  memset(&r, 0, sizeof(r));
  wifiTestCopy(r.status, sizeof(r.status), "connect_failed");
  r.rssi = 0;
  r.channel = 0;
}

static bool wifiTestAddTarget(const char* id, const char* name, const char* ssid, const char* password, const char* band) {
  if (wifiTestTargetCount >= WIFITEST_MAX_TARGETS) return false;
  if (!ssid || !ssid[0]) return false;
  WifiTestTarget& t = wifiTestTargets[wifiTestTargetCount];
  wifiTestClearTarget(t);
  if (id && wifiTestValidId(id)) {
    wifiTestCopy(t.id, sizeof(t.id), id);
  } else {
    snprintf(t.id, sizeof(t.id), "t%u", (unsigned)wifiTestTargetCount);
  }
  wifiTestCopy(t.name, sizeof(t.name), (name && name[0]) ? name : t.id);
  wifiTestCopy(t.ssid, sizeof(t.ssid), ssid);
  wifiTestCopy(t.password, sizeof(t.password), password ? password : "");
  wifiTestCopy(t.band, sizeof(t.band), band ? band : "");
  wifiTestTargetCount++;
  return true;
}

static void wifiTestLoadCompileTimeTargets() {
  wifiTestTargetCount = 0;
#  ifdef WIFITEST_T0_SSID
  wifiTestAddTarget(
#    ifdef WIFITEST_T0_ID
      WIFITEST_T0_ID,
#    else
      "t0",
#    endif
#    ifdef WIFITEST_T0_NAME
      WIFITEST_T0_NAME,
#    else
      "target0",
#    endif
      WIFITEST_T0_SSID,
#    ifdef WIFITEST_T0_PASS
      WIFITEST_T0_PASS,
#    else
      "",
#    endif
#    ifdef WIFITEST_T0_BAND
      WIFITEST_T0_BAND
#    else
      ""
#    endif
  );
#  endif
#  ifdef WIFITEST_T1_SSID
  wifiTestAddTarget(
#    ifdef WIFITEST_T1_ID
      WIFITEST_T1_ID,
#    else
      "t1",
#    endif
#    ifdef WIFITEST_T1_NAME
      WIFITEST_T1_NAME,
#    else
      "target1",
#    endif
      WIFITEST_T1_SSID,
#    ifdef WIFITEST_T1_PASS
      WIFITEST_T1_PASS,
#    else
      "",
#    endif
#    ifdef WIFITEST_T1_BAND
      WIFITEST_T1_BAND
#    else
      ""
#    endif
  );
#  endif
#  ifdef WIFITEST_T2_SSID
  wifiTestAddTarget(
#    ifdef WIFITEST_T2_ID
      WIFITEST_T2_ID,
#    else
      "t2",
#    endif
#    ifdef WIFITEST_T2_NAME
      WIFITEST_T2_NAME,
#    else
      "target2",
#    endif
      WIFITEST_T2_SSID,
#    ifdef WIFITEST_T2_PASS
      WIFITEST_T2_PASS,
#    else
      "",
#    endif
#    ifdef WIFITEST_T2_BAND
      WIFITEST_T2_BAND
#    else
      ""
#    endif
  );
#  endif
#  ifdef WIFITEST_T3_SSID
  wifiTestAddTarget(
#    ifdef WIFITEST_T3_ID
      WIFITEST_T3_ID,
#    else
      "t3",
#    endif
#    ifdef WIFITEST_T3_NAME
      WIFITEST_T3_NAME,
#    else
      "target3",
#    endif
      WIFITEST_T3_SSID,
#    ifdef WIFITEST_T3_PASS
      WIFITEST_T3_PASS,
#    else
      "",
#    endif
#    ifdef WIFITEST_T3_BAND
      WIFITEST_T3_BAND
#    else
      ""
#    endif
  );
#  endif
#  ifdef WIFITEST_T4_SSID
  wifiTestAddTarget(
#    ifdef WIFITEST_T4_ID
      WIFITEST_T4_ID,
#    else
      "t4",
#    endif
#    ifdef WIFITEST_T4_NAME
      WIFITEST_T4_NAME,
#    else
      "target4",
#    endif
      WIFITEST_T4_SSID,
#    ifdef WIFITEST_T4_PASS
      WIFITEST_T4_PASS,
#    else
      "",
#    endif
#    ifdef WIFITEST_T4_BAND
      WIFITEST_T4_BAND
#    else
      ""
#    endif
  );
#  endif
#  ifdef WIFITEST_T5_SSID
  wifiTestAddTarget(
#    ifdef WIFITEST_T5_ID
      WIFITEST_T5_ID,
#    else
      "t5",
#    endif
#    ifdef WIFITEST_T5_NAME
      WIFITEST_T5_NAME,
#    else
      "target5",
#    endif
      WIFITEST_T5_SSID,
#    ifdef WIFITEST_T5_PASS
      WIFITEST_T5_PASS,
#    else
      "",
#    endif
#    ifdef WIFITEST_T5_BAND
      WIFITEST_T5_BAND
#    else
      ""
#    endif
  );
#  endif
#  ifdef WIFITEST_T6_SSID
  wifiTestAddTarget(
#    ifdef WIFITEST_T6_ID
      WIFITEST_T6_ID,
#    else
      "t6",
#    endif
#    ifdef WIFITEST_T6_NAME
      WIFITEST_T6_NAME,
#    else
      "target6",
#    endif
      WIFITEST_T6_SSID,
#    ifdef WIFITEST_T6_PASS
      WIFITEST_T6_PASS,
#    else
      "",
#    endif
#    ifdef WIFITEST_T6_BAND
      WIFITEST_T6_BAND
#    else
      ""
#    endif
  );
#  endif
#  ifdef WIFITEST_T7_SSID
  wifiTestAddTarget(
#    ifdef WIFITEST_T7_ID
      WIFITEST_T7_ID,
#    else
      "t7",
#    endif
#    ifdef WIFITEST_T7_NAME
      WIFITEST_T7_NAME,
#    else
      "target7",
#    endif
      WIFITEST_T7_SSID,
#    ifdef WIFITEST_T7_PASS
      WIFITEST_T7_PASS,
#    else
      "",
#    endif
#    ifdef WIFITEST_T7_BAND
      WIFITEST_T7_BAND
#    else
      ""
#    endif
  );
#  endif
}

static bool wifiTestLoadFromNvs() {
  preferences.begin("omgWifiTest", true);
  String cfg = preferences.getString("cfg", "");
  preferences.end();
  if (cfg.length() == 0) return false;

  DynamicJsonDocument doc(JSON_MSG_BUFFER_MAX);
  DeserializationError err = deserializeJson(doc, cfg);
  if (err || !doc.is<JsonObject>()) {
    THEENGS_LOG_ERROR(F("[WifiTest] Failed to parse saved config" CR));
    return false;
  }

  if (doc.containsKey("interval")) wifiTestIntervalSec = doc["interval"].as<uint32_t>();
  if (doc.containsKey("connect_timeout")) wifiTestConnectTimeoutSec = doc["connect_timeout"].as<uint32_t>();
  if (doc.containsKey("ping_count")) wifiTestPingCount = doc["ping_count"].as<uint32_t>();
  if (doc.containsKey("internet_ping") && doc["internet_ping"].is<const char*>()) {
    wifiTestCopy(wifiTestInternetHost, sizeof(wifiTestInternetHost), doc["internet_ping"]);
  }
  if (wifiTestConnectTimeoutSec < 5) wifiTestConnectTimeoutSec = 5;
  if (wifiTestConnectTimeoutSec > 60) wifiTestConnectTimeoutSec = 60;
  if (wifiTestPingCount < 1) wifiTestPingCount = 1;
  if (wifiTestPingCount > 10) wifiTestPingCount = 10;

  if (doc.containsKey("targets") && doc["targets"].is<JsonArray>()) {
    wifiTestTargetCount = 0;
    for (JsonObject t : doc["targets"].as<JsonArray>()) {
      const char* ssid = t["ssid"] | "";
      if (!ssid[0]) continue;
      wifiTestAddTarget(t["id"] | "", t["name"] | "", ssid, t["password"] | "", t["band"] | "");
    }
  }
  THEENGS_LOG_NOTICE(F("[WifiTest] Loaded %u target(s) from NVS" CR), wifiTestTargetCount);
  return true;
}

static void wifiTestSaveToNvs() {
  DynamicJsonDocument doc(JSON_MSG_BUFFER_MAX);
  doc["interval"] = wifiTestIntervalSec;
  doc["connect_timeout"] = wifiTestConnectTimeoutSec;
  doc["ping_count"] = wifiTestPingCount;
  doc["internet_ping"] = wifiTestInternetHost;
  JsonArray arr = doc.createNestedArray("targets");
  for (uint8_t i = 0; i < wifiTestTargetCount; i++) {
    JsonObject t = arr.createNestedObject();
    t["id"] = wifiTestTargets[i].id;
    t["name"] = wifiTestTargets[i].name;
    t["ssid"] = wifiTestTargets[i].ssid;
    t["password"] = wifiTestTargets[i].password;
    t["band"] = wifiTestTargets[i].band;
  }
  String out;
  serializeJson(doc, out);
  preferences.begin("omgWifiTest", false);
  size_t written = preferences.putString("cfg", out);
  preferences.end();
  THEENGS_LOG_NOTICE(F("[WifiTest] Saved config to NVS (%u bytes)" CR), (unsigned)written);
}

static void wifiTestPublishConfig() {
  StaticJsonDocument<JSON_MSG_BUFFER> jsonBuffer;
  JsonObject data = jsonBuffer.to<JsonObject>();
  data["interval"] = wifiTestIntervalSec;
  data["connect_timeout"] = wifiTestConnectTimeoutSec;
  data["ping_count"] = wifiTestPingCount;
  data["internet_ping"] = wifiTestInternetHost;
  data["target_count"] = wifiTestTargetCount;
  JsonArray arr = data.createNestedArray("targets");
  for (uint8_t i = 0; i < wifiTestTargetCount; i++) {
    JsonObject t = arr.createNestedObject();
    t["id"] = wifiTestTargets[i].id;
    t["name"] = wifiTestTargets[i].name;
    t["ssid"] = wifiTestTargets[i].ssid;
    t["band"] = wifiTestTargets[i].band;
    t["password_set"] = wifiTestTargets[i].password[0] != '\0';
  }
  data["origin"] = subjectWifiTesttoMQTT;
  enqueueJsonObject(data);
}

static void wifiTestFeed() {
  delay(20);
}

static bool wifiTestWaitFor(bool (*pred)(), uint32_t timeoutMs) {
  unsigned long start = millis();
  while (!pred()) {
    if (millis() - start >= timeoutMs) return false;
    wifiTestFeed();
  }
  return true;
}

static bool wifiTestStaConnected() {
  return WiFi.status() == WL_CONNECTED;
}

static bool wifiTestHasIp() {
  return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress((uint32_t)0);
}

static void wifiTestOnPingSuccess(esp_ping_handle_t hdl, void* args) {
  (void)args;
  uint32_t elapsed = 0;
  esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &elapsed, sizeof(elapsed));
  wifiTestPingAccum.recv++;
  wifiTestPingAccum.rttSum += elapsed;
  if (wifiTestPingAccum.recv == 1 || elapsed < wifiTestPingAccum.rttMin) wifiTestPingAccum.rttMin = elapsed;
  if (elapsed > wifiTestPingAccum.rttMax) wifiTestPingAccum.rttMax = elapsed;
}

static void wifiTestOnPingTimeout(esp_ping_handle_t hdl, void* args) {
  (void)hdl;
  (void)args;
}

static void wifiTestOnPingEnd(esp_ping_handle_t hdl, void* args) {
  (void)args;
  uint32_t transmitted = 0;
  uint32_t received = 0;
  esp_ping_get_profile(hdl, ESP_PING_PROF_REQUEST, &transmitted, sizeof(transmitted));
  esp_ping_get_profile(hdl, ESP_PING_PROF_REPLY, &received, sizeof(received));
  wifiTestPingAccum.sent = transmitted;
  wifiTestPingAccum.recv = received;
  wifiTestPingAccum.done = true;
}

static void wifiTestRunPing(const char* host, WifiTestPing& out) {
  memset(&out, 0, sizeof(out));
  if (!host || !host[0]) return;

  ip_addr_t targetAddr;
  memset(&targetAddr, 0, sizeof(targetAddr));
  if (!ipaddr_aton(host, &targetAddr)) {
    THEENGS_LOG_WARNING(F("[WifiTest] Invalid ping host" CR));
    return;
  }

  wifiTestPingAccum.done = false;
  wifiTestPingAccum.sent = 0;
  wifiTestPingAccum.recv = 0;
  wifiTestPingAccum.rttSum = 0;
  wifiTestPingAccum.rttMin = 0;
  wifiTestPingAccum.rttMax = 0;

  esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();
  config.target_addr = targetAddr;
  config.count = wifiTestPingCount;
  config.interval_ms = WIFITEST_PING_INTERVAL_MS;
  config.timeout_ms = WIFITEST_PING_TIMEOUT_MS;

  esp_ping_callbacks_t cbs;
  memset(&cbs, 0, sizeof(cbs));
  cbs.on_ping_success = wifiTestOnPingSuccess;
  cbs.on_ping_timeout = wifiTestOnPingTimeout;
  cbs.on_ping_end = wifiTestOnPingEnd;

  esp_ping_handle_t ping = nullptr;
  if (esp_ping_new_session(&config, &cbs, &ping) != ESP_OK || ping == nullptr) {
    THEENGS_LOG_ERROR(F("[WifiTest] Failed to start ping session" CR));
    return;
  }
  if (esp_ping_start(ping) != ESP_OK) {
    THEENGS_LOG_ERROR(F("[WifiTest] Failed to start ping" CR));
    esp_ping_delete_session(ping);
    return;
  }

  uint32_t waitMs = wifiTestPingCount * (WIFITEST_PING_INTERVAL_MS + WIFITEST_PING_TIMEOUT_MS) + 2000;
  unsigned long start = millis();
  while (!wifiTestPingAccum.done && (millis() - start) < waitMs) {
    wifiTestFeed();
  }
  if (!wifiTestPingAccum.done) {
    THEENGS_LOG_WARNING(F("[WifiTest] Ping session timed out" CR));
    esp_ping_stop(ping);
    delay(50);
  }

  out.ran = true;
  out.sent = wifiTestPingAccum.sent ? wifiTestPingAccum.sent : wifiTestPingCount;
  out.recv = wifiTestPingAccum.recv;
  if (out.sent > 0) {
    out.loss = (100.0f * (float)(out.sent - out.recv)) / (float)out.sent;
  } else {
    out.loss = 100.0f;
  }
  if (out.recv > 0) {
    out.avg_ms = (float)wifiTestPingAccum.rttSum / (float)out.recv;
    out.min_ms = (float)wifiTestPingAccum.rttMin;
    out.max_ms = (float)wifiTestPingAccum.rttMax;
    out.ok = true;
  } else {
    out.avg_ms = 0;
    out.min_ms = 0;
    out.max_ms = 0;
    out.ok = false;
    out.loss = 100.0f;
  }
  esp_ping_delete_session(ping);
}

static void wifiTestDisconnectSta() {
  WiFi.disconnect(false, false);
  unsigned long start = millis();
  while (WiFi.status() == WL_CONNECTED && (millis() - start) < 3000) {
    wifiTestFeed();
  }
  delay(150);
}

static bool wifiTestConnectSta(const char* ssid, const char* password, uint32_t timeoutMs) {
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  return wifiTestWaitFor(wifiTestStaConnected, timeoutMs);
}

static bool wifiTestRestoreManagement(const String& ssid, const String& password) {
  THEENGS_LOG_NOTICE(F("[WifiTest] Restoring management Wi-Fi %s" CR), ssid.c_str());
  wifiTestDisconnectSta();
  WiFi.mode(WIFI_STA);
  if (ssid.length() > 0) {
    WiFi.begin(ssid.c_str(), password.c_str());
  } else {
    WiFi.begin();
  }
  bool wifiOk = wifiTestWaitFor(wifiTestHasIp, WIFITEST_MGMT_RECONNECT_TIMEOUT_SEC * 1000UL);
  if (!wifiOk) {
    THEENGS_LOG_ERROR(F("[WifiTest] Management Wi-Fi reconnect failed" CR));
    if (ssid.length() > 0) {
      WiFi.begin(ssid.c_str(), password.c_str());
    }
    return false;
  }

#  if !MQTT_BROKER_MODE
  unsigned long start = millis();
  while (mqtt && !mqtt->connected() && (millis() - start) < (WIFITEST_MQTT_RECONNECT_TIMEOUT_SEC * 1000UL)) {
    mqtt->loop();
    wifiTestFeed();
  }
  if (!mqtt || !mqtt->connected()) {
    THEENGS_LOG_WARNING(F("[WifiTest] MQTT not yet reconnected; results will publish when the broker is back" CR));
  } else {
    THEENGS_LOG_NOTICE(F("[WifiTest] Management MQTT session restored" CR));
  }
#  endif
  return true;
}

static void wifiTestFillPingJson(JsonObject obj, const char* prefix, const WifiTestPing& ping) {
  char key[16];
  snprintf(key, sizeof(key), "%s_sent", prefix);
  obj[key] = ping.sent;
  snprintf(key, sizeof(key), "%s_recv", prefix);
  obj[key] = ping.recv;
  snprintf(key, sizeof(key), "%s_loss", prefix);
  obj[key] = round(ping.loss * 10.0f) / 10.0;
  snprintf(key, sizeof(key), "%s_avg", prefix);
  obj[key] = round(ping.avg_ms * 10.0f) / 10.0;
  snprintf(key, sizeof(key), "%s_min", prefix);
  obj[key] = round(ping.min_ms * 10.0f) / 10.0;
  snprintf(key, sizeof(key), "%s_max", prefix);
  obj[key] = round(ping.max_ms * 10.0f) / 10.0;
}

static void wifiTestPublishResults() {
  for (uint8_t i = 0; i < wifiTestResultCount; i++) {
    const WifiTestResult& r = wifiTestResults[i];
    StaticJsonDocument<JSON_MSG_BUFFER> jsonBuffer;
    JsonObject data = jsonBuffer.to<JsonObject>();
    data["id"] = r.id;
    data["name"] = r.name;
    data["ssid"] = r.ssid;
    data["status"] = r.status;
    data["connected"] = r.connected;
    data["connect_ms"] = r.connect_ms;
    data["ip"] = r.ip;
    data["gw"] = r.gateway;
    data["rssi"] = r.rssi;
    data["channel"] = r.channel;
    data["band"] = r.band;
    if (r.expected_band[0]) data["expected_band"] = r.expected_band;
    data["bssid"] = r.bssid;
    data["inet"] = r.internet_host;
    wifiTestFillPingJson(data, "gw", r.gateway_ping);
    wifiTestFillPingJson(data, "inet", r.internet_ping);
    char origin[mqtt_topic_max_size];
    snprintf(origin, sizeof(origin), "%s/%s", subjectWifiTesttoMQTT, r.id);
    data["origin"] = origin;
    data["retain"] = true;
    enqueueJsonObject(data);
  }

  StaticJsonDocument<JSON_MSG_BUFFER> summaryBuffer;
  JsonObject summary = summaryBuffer.to<JsonObject>();
  summary["target_count"] = wifiTestResultCount;
  summary["interval"] = wifiTestIntervalSec;
  summary["internet_ping"] = wifiTestInternetHost;
  uint8_t okCount = 0;
  for (uint8_t i = 0; i < wifiTestResultCount; i++) {
    if (strcmp(wifiTestResults[i].status, "ok") == 0) okCount++;
  }
  summary["ok_count"] = okCount;
  summary["origin"] = subjectWifiTesttoMQTT;
  enqueueJsonObject(summary);
  wifiTestResultsPending = false;
}

static void wifiTestRunTarget(const WifiTestTarget& target, WifiTestResult& result) {
  wifiTestClearResult(result);
  wifiTestCopy(result.id, sizeof(result.id), target.id);
  wifiTestCopy(result.name, sizeof(result.name), target.name);
  wifiTestCopy(result.ssid, sizeof(result.ssid), target.ssid);
  wifiTestCopy(result.expected_band, sizeof(result.expected_band), target.band);
  wifiTestCopy(result.internet_host, sizeof(result.internet_host), wifiTestInternetHost);

  THEENGS_LOG_NOTICE(F("[WifiTest] Testing %s SSID %s" CR), target.id, target.ssid);
  wifiTestDisconnectSta();

  unsigned long connectStart = millis();
  bool associated = wifiTestConnectSta(target.ssid, target.password, wifiTestConnectTimeoutSec * 1000UL);
  result.connect_ms = millis() - connectStart;
  if (!associated) {
    wifiTestCopy(result.status, sizeof(result.status), "connect_failed");
    THEENGS_LOG_WARNING(F("[WifiTest] Connect failed for %s" CR), target.id);
    return;
  }

  if (!wifiTestWaitFor(wifiTestHasIp, WIFITEST_DHCP_TIMEOUT_SEC * 1000UL)) {
    wifiTestCopy(result.status, sizeof(result.status), "dhcp_failed");
    THEENGS_LOG_WARNING(F("[WifiTest] DHCP failed for %s" CR), target.id);
    return;
  }

  result.connected = true;
  wifiTestCopy(result.ip, sizeof(result.ip), WiFi.localIP().toString().c_str());
  IPAddress gw = WiFi.gatewayIP();
  wifiTestCopy(result.gateway, sizeof(result.gateway), gw.toString().c_str());
  result.rssi = WiFi.RSSI();
  result.channel = WiFi.channel();
  wifiTestCopy(result.band, sizeof(result.band), wifiTestBandFromChannel(result.channel));
  wifiTestCopy(result.bssid, sizeof(result.bssid), WiFi.BSSIDstr().c_str());

  THEENGS_LOG_NOTICE(F("[WifiTest] %s connected ip=%s gw=%s rssi=%d ch=%d band=%s" CR),
                     target.id, result.ip, result.gateway, result.rssi, result.channel, result.band);

  if (gw == IPAddress((uint32_t)0)) {
    wifiTestCopy(result.status, sizeof(result.status), "no_gateway");
    THEENGS_LOG_WARNING(F("[WifiTest] No DHCP gateway for %s" CR), target.id);
    return;
  }

  wifiTestRunPing(result.gateway, result.gateway_ping);
  wifiTestRunPing(wifiTestInternetHost, result.internet_ping);

  if (!result.gateway_ping.ok) {
    wifiTestCopy(result.status, sizeof(result.status), "gateway_ping_failed");
  } else if (!result.internet_ping.ok) {
    wifiTestCopy(result.status, sizeof(result.status), "internet_ping_failed");
  } else {
    wifiTestCopy(result.status, sizeof(result.status), "ok");
  }
}

static void wifiTestRunCycle() {
  if (wifiTestRunning) return;
  if (wifiTestTargetCount == 0) {
    THEENGS_LOG_WARNING(F("[WifiTest] No target networks configured" CR));
    wifiTestLastCycleMs = millis();
    return;
  }

  wifiTestRunning = true;
  ProcessLock = true;

  String mgmtSsid = WiFi.SSID();
  String mgmtPass = WiFi.psk();
  if (mgmtSsid.length() == 0) {
#  ifdef ESPWifiManualSetup
    mgmtSsid = wifi_ssid;
    mgmtPass = wifi_password;
#  endif
  }

  bool previousPersistent = true;
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);

  wifiTestResultCount = 0;
  for (uint8_t i = 0; i < wifiTestTargetCount; i++) {
    wifiTestRunTarget(wifiTestTargets[i], wifiTestResults[wifiTestResultCount]);
    wifiTestResultCount++;
  }

  wifiTestRestoreManagement(mgmtSsid, mgmtPass);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(previousPersistent);

  wifiTestResultsPending = true;
  wifiTestLastCycleMs = millis();
  wifiTestRunning = false;
  ProcessLock = false;

  THEENGS_LOG_NOTICE(F("[WifiTest] Cycle complete, %u result(s) buffered" CR), wifiTestResultCount);
}

void setupZsensorWifiTest() {
  wifiTestIntervalSec = WIFITEST_INTERVAL_SEC;
  wifiTestConnectTimeoutSec = WIFITEST_CONNECT_TIMEOUT_SEC;
  wifiTestPingCount = WIFITEST_PING_COUNT;
  wifiTestCopy(wifiTestInternetHost, sizeof(wifiTestInternetHost), WIFITEST_INTERNET_PING);
  wifiTestLoadCompileTimeTargets();
  wifiTestLoadFromNvs();
  wifiTestLastCycleMs = millis();
  THEENGS_LOG_NOTICE(F("[WifiTest] Ready with %u target(s), interval %u s" CR), wifiTestTargetCount, wifiTestIntervalSec);
}

void MeasureWifiTest() {
  if (wifiTestRunning) return;

#  if !MQTT_BROKER_MODE
  bool mqttReady = mqtt && mqtt->connected();
#  else
  bool mqttReady = true;
#  endif

  if (wifiTestResultsPending && mqttReady && WiFi.status() == WL_CONNECTED) {
    wifiTestPublishResults();
  }

#  ifdef ZmqttDiscovery
  if (wifiTestDiscoveryPending && mqttReady && SYSConfig.discovery) {
    pubWifiTest_HADiscovery();
    wifiTestDiscoveryPending = false;
  }
#  endif

  if (WiFi.status() != WL_CONNECTED || !mqttReady) return;

  bool due = wifiTestPendingRun;
  if (!due && wifiTestIntervalSec > 0 && (millis() - wifiTestLastCycleMs) >= (wifiTestIntervalSec * 1000UL)) {
    due = true;
  }
  if (!due) return;

  wifiTestPendingRun = false;
  wifiTestRunCycle();
}

void XtoWifiTest(const char* topicOri, JsonObject& WifiTestdata) {
  if (!cmpToMainTopic(topicOri, subjectMQTTtoWifiTest)) return;

  THEENGS_LOG_TRACE(F("[WifiTest] MQTT command received" CR));

  bool save = WifiTestdata["save"] | false;
  bool changed = false;

  if (WifiTestdata.containsKey("erase") && WifiTestdata["erase"].as<bool>()) {
    preferences.begin("omgWifiTest", false);
    preferences.clear();
    preferences.end();
    wifiTestLoadCompileTimeTargets();
    wifiTestIntervalSec = WIFITEST_INTERVAL_SEC;
    wifiTestConnectTimeoutSec = WIFITEST_CONNECT_TIMEOUT_SEC;
    wifiTestPingCount = WIFITEST_PING_COUNT;
    wifiTestCopy(wifiTestInternetHost, sizeof(wifiTestInternetHost), WIFITEST_INTERNET_PING);
    changed = true;
    THEENGS_LOG_NOTICE(F("[WifiTest] NVS config erased, compile-time defaults restored" CR));
  }

  if (WifiTestdata.containsKey("interval")) {
    wifiTestIntervalSec = WifiTestdata["interval"].as<uint32_t>();
    changed = true;
  }
  if (WifiTestdata.containsKey("connect_timeout")) {
    uint32_t v = WifiTestdata["connect_timeout"].as<uint32_t>();
    if (v < 5) v = 5;
    if (v > 60) v = 60;
    wifiTestConnectTimeoutSec = v;
    changed = true;
  }
  if (WifiTestdata.containsKey("ping_count")) {
    uint32_t v = WifiTestdata["ping_count"].as<uint32_t>();
    if (v < 1) v = 1;
    if (v > 10) v = 10;
    wifiTestPingCount = v;
    changed = true;
  }
  if (WifiTestdata.containsKey("internet_ping") && WifiTestdata["internet_ping"].is<const char*>()) {
    wifiTestCopy(wifiTestInternetHost, sizeof(wifiTestInternetHost), WifiTestdata["internet_ping"]);
    changed = true;
  }

  if (WifiTestdata.containsKey("targets") && WifiTestdata["targets"].is<JsonArray>()) {
    WifiTestTarget previous[WIFITEST_MAX_TARGETS];
    uint8_t previousCount = wifiTestTargetCount;
    memcpy(previous, wifiTestTargets, sizeof(previous));
    wifiTestPrevIdCount = wifiTestTargetCount;
    for (uint8_t i = 0; i < wifiTestTargetCount; i++) {
      wifiTestCopy(wifiTestPrevIds[i], WIFITEST_ID_MAX, wifiTestTargets[i].id);
    }
    wifiTestTargetCount = 0;
    for (JsonObject t : WifiTestdata["targets"].as<JsonArray>()) {
      const char* ssid = t["ssid"] | "";
      if (!ssid[0]) continue;
      const char* id = t["id"] | "";
      const char* password = t["password"] | "";
      char restoredPass[WIFITEST_PASS_MAX];
      restoredPass[0] = '\0';
      if (!password[0] || strcmp(password, "***") == 0) {
        for (uint8_t i = 0; i < previousCount; i++) {
          if (id[0] && strcmp(previous[i].id, id) == 0) {
            wifiTestCopy(restoredPass, sizeof(restoredPass), previous[i].password);
            break;
          }
        }
        password = restoredPass;
      }
      wifiTestAddTarget(id, t["name"] | "", ssid, password, t["band"] | "");
    }
    memset(previous, 0, sizeof(previous));
    changed = true;
    wifiTestDiscoveryPending = true;
    THEENGS_LOG_NOTICE(F("[WifiTest] Target list updated (%u)" CR), wifiTestTargetCount);
  }

  if (WifiTestdata.containsKey("cmd") && WifiTestdata["cmd"].is<const char*>()) {
    const char* cmd = WifiTestdata["cmd"];
    if (strcmp(cmd, "test") == 0 || strcmp(cmd, "run") == 0) {
      wifiTestPendingRun = true;
      THEENGS_LOG_NOTICE(F("[WifiTest] On-demand test requested" CR));
    }
  }
  if (WifiTestdata.containsKey("test") && WifiTestdata["test"].as<bool>()) {
    wifiTestPendingRun = true;
    THEENGS_LOG_NOTICE(F("[WifiTest] On-demand test requested" CR));
  }

  if (save && changed) {
    wifiTestSaveToNvs();
  }
  if (changed) {
    wifiTestPublishConfig();
  }
}

#  ifdef ZmqttDiscovery
#    include "config_mqttDiscovery.h"

static void wifiTestEraseTargetDiscovery(const char* id) {
  if (!id || !id[0]) return;
  const char* suffixes[] = {"status", "conn", "gw-avg", "gw-loss", "inet-avg", "inet-loss", "rssi", "channel", "band"};
  const char* types[] = {HASS_TYPE_SENSOR, HASS_TYPE_BINARY_SENSOR, HASS_TYPE_SENSOR, HASS_TYPE_SENSOR, HASS_TYPE_SENSOR, HASS_TYPE_SENSOR, HASS_TYPE_SENSOR, HASS_TYPE_SENSOR, HASS_TYPE_SENSOR};
  for (int i = 0; i < 9; i++) {
    char key[48];
    snprintf(key, sizeof(key), "wt-%s-%s", id, suffixes[i]);
    String uid = getUniqueId(key, "");
    eraseTopic(types[i], uid.c_str());
  }
}

void pubWifiTest_HADiscovery() {
  if (!SYSConfig.discovery) return;

  for (uint8_t i = 0; i < wifiTestPrevIdCount; i++) {
    bool stillPresent = false;
    for (uint8_t j = 0; j < wifiTestTargetCount; j++) {
      if (strcmp(wifiTestPrevIds[i], wifiTestTargets[j].id) == 0) {
        stillPresent = true;
        break;
      }
    }
    if (!stillPresent) wifiTestEraseTargetDiscovery(wifiTestPrevIds[i]);
  }
  wifiTestPrevIdCount = 0;

  String intervalUid = getUniqueId("wt-interval", "");
  static const int wifiTestIntervalMin = 0; // 0 disables automatic runs
  static const int wifiTestIntervalMax = 86400;
  createDiscovery(HASS_TYPE_NUMBER,
                  subjectWifiTesttoMQTT, "WiFiTest: Interval", intervalUid.c_str(),
                  will_Topic, "", "{{ value_json.interval }}",
                  "{\"interval\":{{value}},\"save\":true}", "", HASS_UNIT_SECOND,
                  0, Gateway_AnnouncementMsg, will_Message, true, subjectMQTTtoWifiTest,
                  "", "", "", "", false,
                  stateClassNone, nullptr, nullptr, nullptr, nullptr, false,
                  &wifiTestIntervalMin, &wifiTestIntervalMax);

  String runUid = getUniqueId("wt-run", "");
  createDiscovery(HASS_TYPE_BUTTON,
                  subjectWifiTesttoMQTT, "WiFiTest: Run test", runUid.c_str(),
                  will_Topic, "", "",
                  "{\"cmd\":\"test\"}", "", "",
                  0, Gateway_AnnouncementMsg, will_Message, true, subjectMQTTtoWifiTest,
                  "", "", "", "", false,
                  stateClassNone);

  for (uint8_t i = 0; i < wifiTestTargetCount; i++) {
    const char* id = wifiTestTargets[i].id;
    const char* label = wifiTestTargets[i].name[0] ? wifiTestTargets[i].name : id;
    char stateTopic[mqtt_topic_max_size];
    snprintf(stateTopic, sizeof(stateTopic), "%s/%s", subjectWifiTesttoMQTT, id);

    char key[48];
    char entityName[72];
    String uid;

    snprintf(key, sizeof(key), "wt-%s-status", id);
    snprintf(entityName, sizeof(entityName), "WiFi %s status", label);
    uid = getUniqueId(key, "");
    createDiscovery(HASS_TYPE_SENSOR, stateTopic, entityName, uid.c_str(),
                    will_Topic, "", "{{ value_json.status }}",
                    "", "", "",
                    0, Gateway_AnnouncementMsg, will_Message, true, "",
                    "", "", "", "", false, stateClassNone);

    snprintf(key, sizeof(key), "wt-%s-conn", id);
    snprintf(entityName, sizeof(entityName), "WiFi %s connectivity", label);
    uid = getUniqueId(key, "");
    createDiscovery(HASS_TYPE_BINARY_SENSOR, stateTopic, entityName, uid.c_str(),
                    will_Topic, HASS_CLASS_CONNECTIVITY, "{{ value_json.connected }}",
                    "true", "false", "",
                    0, Gateway_AnnouncementMsg, will_Message, true, "",
                    "", "", "", "", false, stateClassNone);

    snprintf(key, sizeof(key), "wt-%s-gw-avg", id);
    snprintf(entityName, sizeof(entityName), "WiFi %s gateway RTT", label);
    uid = getUniqueId(key, "");
    createDiscovery(HASS_TYPE_SENSOR, stateTopic, entityName, uid.c_str(),
                    will_Topic, "", "{{ value_json.gw_avg }}",
                    "", "", HASS_UNIT_MILLISECOND,
                    0, Gateway_AnnouncementMsg, will_Message, true, "",
                    "", "", "", "", false, stateClassMeasurement);

    snprintf(key, sizeof(key), "wt-%s-gw-loss", id);
    snprintf(entityName, sizeof(entityName), "WiFi %s gateway loss", label);
    uid = getUniqueId(key, "");
    createDiscovery(HASS_TYPE_SENSOR, stateTopic, entityName, uid.c_str(),
                    will_Topic, "", "{{ value_json.gw_loss }}",
                    "", "", HASS_UNIT_PERCENT,
                    0, Gateway_AnnouncementMsg, will_Message, true, "",
                    "", "", "", "", false, stateClassMeasurement);

    snprintf(key, sizeof(key), "wt-%s-inet-avg", id);
    snprintf(entityName, sizeof(entityName), "WiFi %s internet RTT", label);
    uid = getUniqueId(key, "");
    createDiscovery(HASS_TYPE_SENSOR, stateTopic, entityName, uid.c_str(),
                    will_Topic, "", "{{ value_json.inet_avg }}",
                    "", "", HASS_UNIT_MILLISECOND,
                    0, Gateway_AnnouncementMsg, will_Message, true, "",
                    "", "", "", "", false, stateClassMeasurement);

    snprintf(key, sizeof(key), "wt-%s-inet-loss", id);
    snprintf(entityName, sizeof(entityName), "WiFi %s internet loss", label);
    uid = getUniqueId(key, "");
    createDiscovery(HASS_TYPE_SENSOR, stateTopic, entityName, uid.c_str(),
                    will_Topic, "", "{{ value_json.inet_loss }}",
                    "", "", HASS_UNIT_PERCENT,
                    0, Gateway_AnnouncementMsg, will_Message, true, "",
                    "", "", "", "", false, stateClassMeasurement);

    snprintf(key, sizeof(key), "wt-%s-rssi", id);
    snprintf(entityName, sizeof(entityName), "WiFi %s RSSI", label);
    uid = getUniqueId(key, "");
    createDiscovery(HASS_TYPE_SENSOR, stateTopic, entityName, uid.c_str(),
                    will_Topic, HASS_CLASS_SIGNAL_STRENGTH, "{{ value_json.rssi }}",
                    "", "", HASS_UNIT_DBM,
                    0, Gateway_AnnouncementMsg, will_Message, true, "",
                    "", "", "", "", false, stateClassMeasurement);

    snprintf(key, sizeof(key), "wt-%s-channel", id);
    snprintf(entityName, sizeof(entityName), "WiFi %s channel", label);
    uid = getUniqueId(key, "");
    createDiscovery(HASS_TYPE_SENSOR, stateTopic, entityName, uid.c_str(),
                    will_Topic, "", "{{ value_json.channel }}",
                    "", "", "",
                    0, Gateway_AnnouncementMsg, will_Message, true, "",
                    "", "", "", "", false, stateClassNone);

    snprintf(key, sizeof(key), "wt-%s-band", id);
    snprintf(entityName, sizeof(entityName), "WiFi %s band", label);
    uid = getUniqueId(key, "");
    createDiscovery(HASS_TYPE_SENSOR, stateTopic, entityName, uid.c_str(),
                    will_Topic, "", "{{ value_json.band }}",
                    "", "", "",
                    0, Gateway_AnnouncementMsg, will_Message, true, "",
                    "", "", "", "", false, stateClassNone);
  }
}
#  endif
#endif
