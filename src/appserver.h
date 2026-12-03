#ifndef APP_WIFI_H
#define APP_WIFI_H

#include <Arduino.h>
#include <WebServer.h>
#include <WiFiManager.h>
#include <functional>

#include "main.h"
#include "settings.h"

class Renderer;
class Snake;
class PixelArt;

class AppServer
{
public:
    using SettingsCallback = std::function<void(bool weatherChanged, bool timezoneChanged, bool countdownChanged)>;

    AppServer(AppSettings *settings, Renderer *renderer);
    ~AppServer();

    void attachModules(Snake *snake, PixelArt *pixelArt, SettingsCallback onSettingsChanged);
    void processWiFi();
    bool isOtaInProgress() const { return otaInProgress; }

private:
    void startNetworkServices();
    void startMDNS();
    void setupRoutes();
    void setupArduinoOTA();

    void handleRoot();
    void handleLegacyRoutes();
    void handleGetSettings();
    void handleGetSysInfo();
    void handleReboot();
    void handleFactoryReset();
    void handleFlipDisplay();
    void handleControlPayload(const String &payload);
    void handleCardOrderPayload(const String &payload);
    void handleCardDurationsPayload(const String &payload);

    // OTA HTTP handlers
    void handleOtaComplete();
    void handleOtaUpload();

    // Snake Arcade API handlers
    void handleSnakeState();
    void handleSnakeControl();

    // Pixel Painter API handlers
    void handlePixelArtGet();
    void handlePixelArtPreview();
    void handlePixelArtSave();

    static String urlDecode(const String &src);
    static const char *formatUptime(unsigned long uptime);
    void scheduleReboot(unsigned long delayMs = 800);

    WebServer *server = nullptr;
    AppSettings *settings = nullptr;
    Renderer *renderer = nullptr;
    Snake *snake = nullptr;
    PixelArt *pixelArt = nullptr;
    SettingsCallback settingsCallback;
    WiFiManager wifiManager;

    bool servicesStarted = false;
    bool pendingReboot = false;
    unsigned long rebootAtMs = 0;

    // OTA upload tracking
    bool otaInProgress = false;
    bool otaHasError = false;
    String otaError;
    size_t otaTotalSize = 0;
    size_t otaBytesWritten = 0;
    uint8_t otaLastPercent = 255;
};

#endif
