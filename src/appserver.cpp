#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiManager.h>
#include <ESPmDNS.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <esp_task_wdt.h>
#include <esp_wifi.h>
#include <nvs_flash.h>

#include "appserver.h"
#include "webpage.h"
#include "renderer.h"
#include "snake.h"
#include "pixelart.h"

#define DEFAULT_MDNS_DOMAIN "digiclk"

AppServer::AppServer(AppSettings *settings, Renderer *renderer)
    : settings(settings), renderer(renderer)
{
    wifiManager.setConfigPortalBlocking(false);
    wifiManager.setBreakAfterConfig(true);

    wifiManager.setSaveConfigCallback([]() {
        Serial.println("WiFi configuration saved - rebooting device");
        delay(1500);
        ESP.restart();
    });

    if (!wifiManager.autoConnect("DotMatrix Clock"))
    {
        Serial.println("Config portal running - connect to 'DotMatrix Clock' AP");
    }
    else
    {
        startNetworkServices();
    }
}

AppServer::~AppServer()
{
    if (server != nullptr)
    {
        server->stop();
        delete server;
        server = nullptr;
    }
}

void AppServer::attachModules(Snake *snakeModule, PixelArt *pixelArtModule, SettingsCallback onSettingsChanged)
{
    snake = snakeModule;
    pixelArt = pixelArtModule;
    settingsCallback = onSettingsChanged;
}

void AppServer::startNetworkServices()
{
    if (servicesStarted)
    {
        return;
    }

    startMDNS();

    server = new WebServer(80);
    const char *headerKeys[] = {"Content-Length", "X-Firmware-Size"};
    server->collectHeaders(headerKeys, 2);

    setupRoutes();
    server->begin();

    setupArduinoOTA();

    servicesStarted = true;
    Serial.printf("HTTP server & OTA ready at http://%s.local/ (%s)\n",
                  settings->getMdnsDomain(),
                  WiFi.localIP().toString().c_str());
}

void AppServer::startMDNS()
{
    const char *mdnsDomain = settings->getMdnsDomain();
    if (strlen(mdnsDomain) == 0)
    {
        mdnsDomain = DEFAULT_MDNS_DOMAIN;
    }

    if (!MDNS.begin(mdnsDomain))
    {
        MDNS.begin(DEFAULT_MDNS_DOMAIN);
    }
    MDNS.addService("http", "tcp", 80);
}

void AppServer::setupArduinoOTA()
{
    const char *mdnsDomain = settings->getMdnsDomain();
    if (strlen(mdnsDomain) == 0)
    {
        mdnsDomain = DEFAULT_MDNS_DOMAIN;
    }

    ArduinoOTA.setHostname(mdnsDomain);

    ArduinoOTA.onStart([this]() {
        otaInProgress = true;
        otaLastPercent = 255;
        esp_task_wdt_reset();
        Serial.println("ArduinoOTA: Start updating firmware");
        if (renderer != nullptr)
        {
            renderer->showOtaProgress(0);
        }
    });

    ArduinoOTA.onProgress([this](unsigned int progress, unsigned int total) {
        esp_task_wdt_reset();
        if (total > 0 && renderer != nullptr)
        {
            uint8_t pct = static_cast<uint8_t>((progress * 100UL) / total);
            if (pct != otaLastPercent)
            {
                otaLastPercent = pct;
                renderer->showOtaProgress(pct);
            }
        }
    });

    ArduinoOTA.onEnd([this]() {
        esp_task_wdt_reset();
        if (renderer != nullptr)
        {
            renderer->showOtaProgress(100);
        }
        Serial.println("\nArduinoOTA: Update complete");
        otaInProgress = false;
    });

    ArduinoOTA.onError([this](ota_error_t error) {
        otaInProgress = false;
        Serial.printf("ArduinoOTA Error[%u]\n", error);
    });

    ArduinoOTA.begin();
}

void AppServer::setupRoutes()
{
    server->on("/", HTTP_GET, [this]() { handleRoot(); });

    // OTA Firmware Update endpoints (support both /api/ota and /update)
    server->on(
        "/api/ota", HTTP_POST,
        [this]() { handleOtaComplete(); },
        [this]() { handleOtaUpload(); });
    server->on(
        "/update", HTTP_POST,
        [this]() { handleOtaComplete(); },
        [this]() { handleOtaUpload(); });

    // Interactive Snake Arcade API
    server->on("/api/snake/state", HTTP_GET, [this]() { handleSnakeState(); });
    server->on("/api/snake/control", HTTP_POST, [this]() { handleSnakeControl(); });

    // Pixel Painter API
    server->on("/api/pixelart", HTTP_GET, [this]() { handlePixelArtGet(); });
    server->on("/api/pixelart/preview", HTTP_POST, [this]() { handlePixelArtPreview(); });
    server->on("/api/pixelart/save", HTTP_POST, [this]() { handlePixelArtSave(); });

    // Legacy /&... routes handled via onNotFound for full backward compatibility
    server->onNotFound([this]() { handleLegacyRoutes(); });
}

void AppServer::processWiFi()
{
    wifiManager.process();

    if (WiFi.status() == WL_CONNECTED)
    {
        if (!servicesStarted)
        {
            startNetworkServices();
        }
        ArduinoOTA.handle();
        if (server != nullptr)
        {
            server->handleClient();
        }
    }

    if (pendingReboot && millis() >= rebootAtMs)
    {
        pendingReboot = false;
        Serial.println("Executing scheduled reboot...");
        ESP.restart();
    }
}

void AppServer::scheduleReboot(unsigned long delayMs)
{
    pendingReboot = true;
    rebootAtMs = millis() + delayMs;
}

static uint8_t hexVal(char c)
{
    c = toupper(c);
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

String AppServer::urlDecode(const String &src)
{
    String out;
    out.reserve(src.length());
    for (size_t i = 0; i < src.length(); i++)
    {
        char c = src[i];
        if (c == '%' && i + 2 < src.length() && isxdigit(src[i + 1]) && isxdigit(src[i + 2]))
        {
            char decoded = (hexVal(src[i + 1]) << 4) | hexVal(src[i + 2]);
            out += decoded;
            i += 2;
        }
        else if (c == '+')
        {
            out += ' ';
        }
        else
        {
            out += c;
        }
    }
    return out;
}

const char *AppServer::formatUptime(unsigned long uptime)
{
    static char uptimeString[32];
    unsigned long seconds = uptime / 1000;
    unsigned long minutes = seconds / 60;
    unsigned long hours = minutes / 60;
    unsigned long days = hours / 24;

    if (days > 0)
    {
        snprintf(uptimeString, sizeof(uptimeString), "%lud %luh %lum", days, hours % 24, minutes % 60);
    }
    else if (hours > 0)
    {
        snprintf(uptimeString, sizeof(uptimeString), "%luh %lum %lus", hours, minutes % 60, seconds % 60);
    }
    else if (minutes > 0)
    {
        snprintf(uptimeString, sizeof(uptimeString), "%lum %lus", minutes, seconds % 60);
    }
    else
    {
        snprintf(uptimeString, sizeof(uptimeString), "%lus", seconds);
    }

    return uptimeString;
}

void AppServer::handleRoot()
{
    server->sendHeader("Content-Encoding", "gzip");
    server->sendHeader("Cache-Control", "no-cache");
    server->send_P(200, "text/html", reinterpret_cast<const char *>(WebPageGz), WebPageGzLen);
}

void AppServer::handleGetSettings()
{
    JsonDocument doc;
    settings->toJson(doc);
    String json;
    serializeJson(doc, json);
    server->send(200, "application/json", json);
}

void AppServer::handleGetSysInfo()
{
    JsonDocument doc;

    doc["wifi_connected"] = WiFi.status() == WL_CONNECTED;
    doc["ip_address"] = WiFi.localIP().toString();
    doc["wifi_rssi"] = WiFi.RSSI();
    doc["wifi_ssid"] = WiFi.SSID();

    doc["uptime_seconds"] = millis() / 1000;
    doc["uptime_formatted"] = formatUptime(millis());

    doc["free_heap"] = ESP.getFreeHeap();
    doc["total_heap"] = ESP.getHeapSize();
    doc["min_free_heap"] = ESP.getMinFreeHeap();
    doc["max_alloc_heap"] = ESP.getMaxAllocHeap();

    doc["free_psram"] = ESP.getFreePsram();
    doc["flash_size"] = ESP.getFlashChipSize();

    doc["chip_model"] = ESP.getChipModel();
    doc["chip_revision"] = ESP.getChipRevision();
    doc["cpu_freq_mhz"] = ESP.getCpuFreqMHz();
    doc["sdk_version"] = ESP.getSdkVersion();
    doc["firmware_built"] = __DATE__ " " __TIME__;
    doc["mdns_domain"] = settings->getMdnsDomain();

    String json;
    serializeJson(doc, json);
    server->send(200, "application/json", json);
}

void AppServer::handleReboot()
{
    server->send(200, "application/json", "{\"status\":\"rebooting\"}");
    scheduleReboot(800);
}

void AppServer::handleFactoryReset()
{
    server->send(200, "application/json", "{\"status\":\"factory_reset_complete\"}");
    delay(250);

    Serial.println("Starting complete factory reset...");
    PixelArt::clearStorage();

    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    esp_wifi_restore();
    nvs_flash_erase();

    settings->factoryReset();

    Serial.println("Factory reset completed - rebooting...");
    scheduleReboot(500);
}

void AppServer::handleFlipDisplay()
{
    bool currentFlipped = settings->getFlipped();
    settings->setFlipped(!currentFlipped);
    Serial.printf("Display orientation flipped to: %s\n", !currentFlipped ? "flipped" : "normal");
    server->send(200, "application/json", "{\"status\":\"display_flipped\"}");
    scheduleReboot(800);
}

void AppServer::handleControlPayload(const String &payload)
{
    Serial.printf("Control request: %s\n", payload.c_str());
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);
    if (error)
    {
        Serial.printf("Control deserializeJson() failed: %s\n", error.c_str());
        server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid JSON\"}");
        return;
    }

    bool updateWeather = false;
    bool updateTimezone = false;
    bool updateCountdown = false;

    if (doc["brightness"].is<int>())
    {
        settings->setBrightness(doc["brightness"].as<uint8_t>());
        if (renderer != nullptr)
        {
            renderer->updateBrightness();
        }
    }
    if (doc["timezone"].is<const char *>())
    {
        settings->setTimezone(doc["timezone"].as<const char *>());
        updateTimezone = true;
    }
    if (doc["latitude"].is<float>() || doc["latitude"].is<double>())
    {
        settings->setLatitude(doc["latitude"].as<float>());
        updateWeather = true;
    }
    if (doc["longitude"].is<float>() || doc["longitude"].is<double>())
    {
        settings->setLongitude(doc["longitude"].as<float>());
        updateWeather = true;
    }
    if (doc["weatherUnits"].is<const char *>())
    {
        const char *u = doc["weatherUnits"].as<const char *>();
        settings->setWeatherUnits(!strcmp(u, "c") ? 'c' : 'f');
        updateWeather = true;
    }
    if (doc["dateFormat"].is<const char *>())
    {
        const char *fmt = doc["dateFormat"].as<const char *>();
        settings->setDateFormat(!strcmp(fmt, "ddmm") ? 'd' : 'm');
    }
    if (doc["mdnsDomain"].is<const char *>())
    {
        settings->setMdnsDomain(doc["mdnsDomain"].as<const char *>());
    }
    if (doc["message"].is<const char *>())
    {
        settings->setMessage(doc["message"].as<const char *>());
    }
    if (doc["countdownTargetDate"].is<long>())
    {
        settings->setCountdownTargetDate(doc["countdownTargetDate"].as<time_t>());
        updateCountdown = true;
    }
    if (doc["cardOrder"].is<JsonArray>())
    {
        JsonArray orderArray = doc["cardOrder"].as<JsonArray>();
        if (orderArray.size() == OPERATION_MODE_LENGTH)
        {
            uint8_t newOrder[OPERATION_MODE_LENGTH];
            bool seen[OPERATION_MODE_LENGTH] = {false};
            bool valid = true;
            for (int i = 0; i < OPERATION_MODE_LENGTH; i++)
            {
                uint8_t idx = orderArray[i].as<uint8_t>();
                if (idx >= OPERATION_MODE_LENGTH || seen[idx])
                {
                    valid = false;
                    break;
                }
                seen[idx] = true;
                newOrder[i] = idx;
            }
            if (valid)
            {
                settings->setCardOrder(newOrder);
            }
        }
    }
    if (doc["cardDurations"].is<JsonArray>())
    {
        JsonArray durationsArray = doc["cardDurations"].as<JsonArray>();
        if (durationsArray.size() == OPERATION_MODE_LENGTH)
        {
            uint16_t newDurations[OPERATION_MODE_LENGTH];
            for (int i = 0; i < OPERATION_MODE_LENGTH; i++)
            {
                newDurations[i] = durationsArray[i].as<uint16_t>();
            }
            settings->setCardDurations(newDurations);
        }
    }

    if (settingsCallback)
    {
        settingsCallback(updateWeather, updateTimezone, updateCountdown);
    }

    server->send(200, "application/json", "{\"status\":\"ok\"}");
}

void AppServer::handleCardOrderPayload(const String &payload)
{
    JsonDocument doc;
    if (deserializeJson(doc, payload))
    {
        server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid JSON\"}");
        return;
    }
    if (!doc["cardOrder"].is<JsonArray>() || doc["cardOrder"].as<JsonArray>().size() != OPERATION_MODE_LENGTH)
    {
        server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid cardOrder\"}");
        return;
    }
    uint8_t newOrder[OPERATION_MODE_LENGTH];
    bool seen[OPERATION_MODE_LENGTH] = {false};
    JsonArray arr = doc["cardOrder"].as<JsonArray>();
    for (int i = 0; i < OPERATION_MODE_LENGTH; i++)
    {
        uint8_t idx = arr[i].as<uint8_t>();
        if (idx >= OPERATION_MODE_LENGTH || seen[idx])
        {
            server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid card order\"}");
            return;
        }
        seen[idx] = true;
        newOrder[i] = idx;
    }
    settings->setCardOrder(newOrder);
    server->send(200, "application/json", "{\"status\":\"card_order_updated\"}");
}

void AppServer::handleCardDurationsPayload(const String &payload)
{
    JsonDocument doc;
    if (deserializeJson(doc, payload))
    {
        server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid JSON\"}");
        return;
    }
    if (!doc["cardDurations"].is<JsonArray>() || doc["cardDurations"].as<JsonArray>().size() != OPERATION_MODE_LENGTH)
    {
        server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid cardDurations\"}");
        return;
    }
    uint16_t newDurations[OPERATION_MODE_LENGTH];
    JsonArray arr = doc["cardDurations"].as<JsonArray>();
    for (int i = 0; i < OPERATION_MODE_LENGTH; i++)
    {
        newDurations[i] = arr[i].as<uint16_t>();
    }
    settings->setCardDurations(newDurations);
    server->send(200, "application/json", "{\"status\":\"card_durations_updated\"}");
}

void AppServer::handleLegacyRoutes()
{
    String uri = server->uri();

    if (uri.indexOf("/&SETT") >= 0)
    {
        handleGetSettings();
        return;
    }
    if (uri.indexOf("/&SYSINFO") >= 0)
    {
        handleGetSysInfo();
        return;
    }
    if (uri.indexOf("/&REBOOT") >= 0)
    {
        handleReboot();
        return;
    }
    if (uri.indexOf("/&FACTORY_RESET") >= 0)
    {
        handleFactoryReset();
        return;
    }
    if (uri.indexOf("/&FLIP_DISPLAY") >= 0)
    {
        handleFlipDisplay();
        return;
    }

    int idx = uri.indexOf("/&CNTL");
    if (idx >= 0)
    {
        int start = idx + 6;
        if (start < (int)uri.length() && uri[start] == '=')
        {
            start++;
        }
        int end = uri.indexOf("/&", start);
        String raw = (end >= 0) ? uri.substring(start, end) : uri.substring(start);
        handleControlPayload(urlDecode(raw));
        return;
    }

    idx = uri.indexOf("/&CARD_ORDER");
    if (idx >= 0)
    {
        int start = idx + 12;
        if (start < (int)uri.length() && uri[start] == '=') start++;
        int end = uri.indexOf("/&", start);
        String raw = (end >= 0) ? uri.substring(start, end) : uri.substring(start);
        handleCardOrderPayload(urlDecode(raw));
        return;
    }

    idx = uri.indexOf("/&CARD_DURATIONS");
    if (idx >= 0)
    {
        int start = idx + 16;
        if (start < (int)uri.length() && uri[start] == '=') start++;
        int end = uri.indexOf("/&", start);
        String raw = (end >= 0) ? uri.substring(start, end) : uri.substring(start);
        handleCardDurationsPayload(urlDecode(raw));
        return;
    }

    // Check active card mode flags
    bool newActiveCards[OPERATION_MODE_LENGTH] = {false};
    bool isModeRequest = false;
    bool countdownUpdated = false;

    if (uri.indexOf("/&CLOCK") >= 0)
    {
        newActiveCards[static_cast<int>(OperationMode::CLOCK)] = true;
        isModeRequest = true;
    }
    if (uri.indexOf("/&DATE") >= 0)
    {
        newActiveCards[static_cast<int>(OperationMode::DATE)] = true;
        isModeRequest = true;
    }
    if (uri.indexOf("/&WEATHER") >= 0)
    {
        newActiveCards[static_cast<int>(OperationMode::WEATHER)] = true;
        isModeRequest = true;
    }
    if (uri.indexOf("/&SNAKE") >= 0)
    {
        newActiveCards[static_cast<int>(OperationMode::SNAKE)] = true;
        isModeRequest = true;
    }
    if (uri.indexOf("/&RAIN") >= 0)
    {
        newActiveCards[static_cast<int>(OperationMode::RAIN)] = true;
        isModeRequest = true;
    }
    if (uri.indexOf("/&IP") >= 0)
    {
        newActiveCards[static_cast<int>(OperationMode::IP_ADDRESS)] = true;
        isModeRequest = true;
    }
    if (uri.indexOf("/&PIXEL_ART") >= 0)
    {
        newActiveCards[static_cast<int>(OperationMode::PIXEL_ART)] = true;
        isModeRequest = true;
    }

    idx = uri.indexOf("/&MESSAGE=");
    if (idx >= 0)
    {
        int start = idx + 10;
        int end = uri.indexOf("/&", start);
        String msg = urlDecode((end >= 0) ? uri.substring(start, end) : uri.substring(start));
        if (msg.length() > 0)
        {
            settings->setMessage(msg.c_str());
        }
        newActiveCards[static_cast<int>(OperationMode::MESSAGE)] = true;
        isModeRequest = true;
    }

    idx = uri.indexOf("/&COUNTDOWN=");
    if (idx >= 0)
    {
        int start = idx + 12;
        int end = uri.indexOf("/&", start);
        String tsStr = urlDecode((end >= 0) ? uri.substring(start, end) : uri.substring(start));
        if (tsStr.length() > 0)
        {
            time_t ts = atol(tsStr.c_str());
            settings->setCountdownTargetDate(ts);
            countdownUpdated = true;
        }
        newActiveCards[static_cast<int>(OperationMode::COUNTDOWN)] = true;
        isModeRequest = true;
    }

    if (isModeRequest)
    {
        settings->setActiveCards(newActiveCards);
        if (countdownUpdated && settingsCallback)
        {
            settingsCallback(false, false, true);
        }
        server->send(200, "application/json", "{\"status\":\"modes_updated\"}");
        return;
    }

    // Fallback: serve main web UI for unknown GET routes
    handleRoot();
}

// ============================================================
// OTA Firmware Update (HTTP POST multipart upload)
// ============================================================

void AppServer::handleOtaUpload()
{
    HTTPUpload &upload = server->upload();
    esp_task_wdt_reset();

    if (upload.status == UPLOAD_FILE_START)
    {
        otaInProgress = true;
        otaHasError = false;
        otaError = "";
        otaBytesWritten = 0;
        otaLastPercent = 255;

        otaTotalSize = 0;
        if (server->hasHeader("X-Firmware-Size"))
        {
            otaTotalSize = strtoul(server->header("X-Firmware-Size").c_str(), nullptr, 10);
        }
        else if (server->hasHeader("Content-Length"))
        {
            otaTotalSize = strtoul(server->header("Content-Length").c_str(), nullptr, 10);
        }

        Serial.printf("HTTP OTA Start: %s (expected %u bytes)\n", upload.filename.c_str(), (unsigned int)otaTotalSize);

        // Pause interactive modes during OTA
        if (snake != nullptr) snake->stopInteractive();
        if (pixelArt != nullptr) pixelArt->setPreviewActive(false);

        if (renderer != nullptr)
        {
            renderer->showOtaProgress(0);
        }

        if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH))
        {
            otaHasError = true;
            otaError = Update.errorString();
            Serial.printf("HTTP OTA begin failed: %s\n", otaError.c_str());
        }
    }
    else if (upload.status == UPLOAD_FILE_WRITE)
    {
        if (!otaHasError)
        {
            if (Update.write(upload.buf, upload.currentSize) != upload.currentSize)
            {
                otaHasError = true;
                otaError = Update.errorString();
                Serial.printf("HTTP OTA write failed: %s\n", otaError.c_str());
            }
            else
            {
                otaBytesWritten += upload.currentSize;
                if (renderer != nullptr)
                {
                    uint8_t pct = (otaTotalSize > 0)
                                      ? static_cast<uint8_t>(min<size_t>(99, (otaBytesWritten * 100UL) / otaTotalSize))
                                      : static_cast<uint8_t>((otaBytesWritten / 16384UL) % 100);
                    if (pct != otaLastPercent && (otaLastPercent == 255 || pct >= otaLastPercent + 2))
                    {
                        otaLastPercent = pct;
                        renderer->showOtaProgress(pct);
                    }
                }
            }
        }
    }
    else if (upload.status == UPLOAD_FILE_END)
    {
        if (!otaHasError)
        {
            if (Update.end(true))
            {
                Serial.printf("HTTP OTA Success: %u bytes written\n", (unsigned int)otaBytesWritten);
                if (renderer != nullptr)
                {
                    renderer->showOtaProgress(100);
                }
            }
            else
            {
                otaHasError = true;
                otaError = Update.errorString();
                Serial.printf("HTTP OTA end failed: %s\n", otaError.c_str());
            }
        }
        otaInProgress = false;
    }
    else if (upload.status == UPLOAD_FILE_ABORTED)
    {
        Update.abort();
        otaHasError = true;
        otaError = "Upload aborted";
        otaInProgress = false;
        Serial.println("HTTP OTA Aborted");
    }
}

void AppServer::handleOtaComplete()
{
    server->sendHeader("Connection", "close");
    if (!otaHasError && !Update.hasError() && otaBytesWritten > 0)
    {
        JsonDocument doc;
        doc["status"] = "ok";
        doc["bytes"] = otaBytesWritten;
        doc["message"] = "Firmware updated! Rebooting...";
        String json;
        serializeJson(doc, json);
        server->send(200, "application/json", json);
        scheduleReboot(800);
    }
    else
    {
        JsonDocument doc;
        doc["status"] = "error";
        doc["message"] = otaError.length() > 0 ? otaError : String(Update.errorString());
        String json;
        serializeJson(doc, json);
        server->send(500, "application/json", json);
    }
}

// ============================================================
// Interactive Snake Arcade API
// ============================================================

void AppServer::handleSnakeState()
{
    if (snake == nullptr)
    {
        server->send(503, "application/json", "{\"status\":\"error\",\"message\":\"Snake not ready\"}");
        return;
    }

    server->client().setNoDelay(true);
    server->sendHeader("Cache-Control", "no-store");

    if (snake->isInteractive())
    {
        snake->touchInteraction();
        snake->getSnake(); // Advance state before serializing so browser gets latest frame
    }

    JsonDocument doc;
    snake->toJson(doc);
    String json;
    serializeJson(doc, json);
    server->send(200, "application/json", json);
}

void AppServer::handleSnakeControl()
{
    if (snake == nullptr)
    {
        server->send(503, "application/json", "{\"status\":\"error\",\"message\":\"Snake not ready\"}");
        return;
    }

    server->client().setNoDelay(true);
    server->sendHeader("Cache-Control", "no-store");

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, server->arg("plain"));
    if (err)
    {
        server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid JSON\"}");
        return;
    }

    const char *action = doc["action"] | "";

    if (strcmp(action, "start") == 0)
    {
        if (pixelArt != nullptr)
        {
            pixelArt->setPreviewActive(false);
        }
        uint16_t speed = doc["speed"] | snake->getSpeedMs();
        bool wrap = doc["wrapWalls"] | snake->getWrapWalls();
        snake->startInteractive(speed, wrap);
    }
    else if (strcmp(action, "stop") == 0)
    {
        snake->stopInteractive();
    }
    else if (strcmp(action, "restart") == 0)
    {
        if (pixelArt != nullptr)
        {
            pixelArt->setPreviewActive(false);
        }
        if (doc["speed"].is<int>()) snake->setSpeed(doc["speed"].as<uint16_t>());
        if (doc["wrapWalls"].is<bool>()) snake->setWrapWalls(doc["wrapWalls"].as<bool>());
        snake->restartInteractive();
    }
    else if (strcmp(action, "pause") == 0)
    {
        snake->togglePause();
    }
    else if (strcmp(action, "dir") == 0)
    {
        const char *dir = doc["dir"] | "";
        if (!snake->isInteractive())
        {
            if (pixelArt != nullptr) pixelArt->setPreviewActive(false);
            snake->startInteractive(snake->getSpeedMs(), snake->getWrapWalls());
        }
        if (strcmp(dir, "up") == 0) snake->setDirection(Snake::UP);
        else if (strcmp(dir, "down") == 0) snake->setDirection(Snake::DOWN);
        else if (strcmp(dir, "left") == 0) snake->setDirection(Snake::LEFT);
        else if (strcmp(dir, "right") == 0) snake->setDirection(Snake::RIGHT);
    }
    else if (strcmp(action, "config") == 0)
    {
        if (doc["speed"].is<int>()) snake->setSpeed(doc["speed"].as<uint16_t>());
        if (doc["wrapWalls"].is<bool>()) snake->setWrapWalls(doc["wrapWalls"].as<bool>());
    }

    if (snake->isInteractive())
    {
        snake->getSnake();
    }

    JsonDocument resp;
    snake->toJson(resp);
    String json;
    serializeJson(resp, json);
    server->send(200, "application/json", json);
}

// ============================================================
// Pixel Painter API
// ============================================================

void AppServer::handlePixelArtGet()
{
    if (pixelArt == nullptr)
    {
        server->send(503, "application/json", "{\"status\":\"error\",\"message\":\"PixelArt not ready\"}");
        return;
    }

    JsonDocument doc;
    pixelArt->toJson(doc);
    String json;
    serializeJson(doc, json);
    server->send(200, "application/json", json);
}

void AppServer::handlePixelArtPreview()
{
    if (pixelArt == nullptr)
    {
        server->send(503, "application/json", "{\"status\":\"error\",\"message\":\"PixelArt not ready\"}");
        return;
    }

    server->client().setNoDelay(true);
    server->sendHeader("Cache-Control", "no-store");

    JsonDocument doc;
    if (deserializeJson(doc, server->arg("plain")))
    {
        server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid JSON\"}");
        return;
    }

    bool active = doc["active"] | true;
    if (!active)
    {
        pixelArt->setPreviewActive(false);
        server->send(200, "application/json", "{\"status\":\"ok\",\"previewActive\":false}");
        return;
    }

    if (snake != nullptr)
    {
        snake->stopInteractive();
    }

    if (doc["frame"].is<JsonArray>())
    {
        JsonArray arr = doc["frame"].as<JsonArray>();
        uint8_t frameBuf[PIXELART_COLS] = {0};
        for (uint8_t i = 0; i < PIXELART_COLS && i < arr.size(); i++)
        {
            frameBuf[i] = arr[i].as<uint8_t>();
        }
        pixelArt->updatePreviewFrame(frameBuf);
    }
    else
    {
        pixelArt->setPreviewActive(true);
    }

    server->send(200, "application/json", "{\"status\":\"ok\",\"previewActive\":true}");
}

void AppServer::handlePixelArtSave()
{
    if (pixelArt == nullptr)
    {
        server->send(503, "application/json", "{\"status\":\"error\",\"message\":\"PixelArt not ready\"}");
        return;
    }

    JsonDocument doc;
    if (deserializeJson(doc, server->arg("plain")))
    {
        server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid JSON\"}");
        return;
    }

    if (!doc["frames"].is<JsonArray>())
    {
        server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"Missing frames array\"}");
        return;
    }

    JsonArray framesArr = doc["frames"].as<JsonArray>();
    uint8_t count = framesArr.size();
    if (count < 1)
    {
        server->send(400, "application/json", "{\"status\":\"error\",\"message\":\"At least 1 frame required\"}");
        return;
    }
    if (count > PIXELART_MAX_FRAMES)
    {
        count = PIXELART_MAX_FRAMES;
    }

    uint16_t delayMs = doc["frameDelayMs"] | PIXELART_DEFAULT_DELAY_MS;
    uint8_t newFrames[PIXELART_MAX_FRAMES][PIXELART_COLS];
    memset(newFrames, 0, sizeof(newFrames));

    for (uint8_t f = 0; f < count; f++)
    {
        JsonArray colArr = framesArr[f].as<JsonArray>();
        for (uint8_t c = 0; c < PIXELART_COLS && c < colArr.size(); c++)
        {
            newFrames[f][c] = colArr[c].as<uint8_t>();
        }
    }

    bool ok = pixelArt->saveAnimation(newFrames, count, delayMs);
    if (!ok)
    {
        server->send(500, "application/json", "{\"status\":\"error\",\"message\":\"Failed to save to NVS\"}");
        return;
    }

    // Optionally enable PIXEL_ART card if requested
    if (doc["enableCard"] | false)
    {
        bool *activeCards = settings->getActiveCards();
        bool updatedCards[OPERATION_MODE_LENGTH];
        memcpy(updatedCards, activeCards, sizeof(updatedCards));
        updatedCards[static_cast<int>(OperationMode::PIXEL_ART)] = true;
        settings->setActiveCards(updatedCards);
    }

    JsonDocument resp;
    resp["status"] = "ok";
    resp["frameCount"] = pixelArt->getFrameCount();
    resp["frameDelayMs"] = pixelArt->getFrameDelayMs();
    String json;
    serializeJson(resp, json);
    server->send(200, "application/json", json);
}
