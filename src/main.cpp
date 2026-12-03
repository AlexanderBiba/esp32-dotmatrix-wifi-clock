#include <ctime>
#include <cstring>
#include <ctype.h>
#include <Arduino.h>
#include <ArduinoJson.h>
#include <EEPROM.h>
#include <esp_idf_version.h>
#include <esp_task_wdt.h>
#include <WiFi.h>

#include "main.h"
#include "clock.h"
#include "stock.h"
#include "appserver.h"
#include "renderer.h"
#include "settings.h"
#include "weather.h"
#include "card.h"
#include "snake.h"
#include "rain.h"
#include "countdown.h"
#include "pixelart.h"

#define PRINT_CALLBACK 0
#define DEBUG 1
#define LED_HEARTBEAT 0
#define WATCHDOG_TIMEOUT 30 // 30 seconds

AppSettings *settings;
Clock *clk;
AppServer *appServer;
Renderer *renderer;
Stock *stock;
Weather *weather;
Snake *snake;
Rain *rain;
Countdown *countdown;
PixelArt *pixelArt;

void setup(void)
{
    Serial.begin(115200);
    delay(1000);

    EEPROM.begin(0x400);
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
    esp_task_wdt_config_t wdt_config = {
        .timeout_ms = WATCHDOG_TIMEOUT * 1000,
        .idle_core_mask = 0,
        .trigger_panic = true,
    };
    if (esp_task_wdt_reconfigure(&wdt_config) != ESP_OK)
    {
        esp_task_wdt_init(&wdt_config);
    }
#else
    esp_task_wdt_init(WATCHDOG_TIMEOUT, true);
#endif
    esp_task_wdt_add(NULL);

    settings = new AppSettings();
    renderer = new Renderer(settings);
    appServer = new AppServer(settings, renderer);

    // WiFi-dependent components created when WiFi connects
    clk = nullptr;
    weather = nullptr;
    stock = nullptr;
    snake = nullptr;
    rain = nullptr;
    countdown = nullptr;
    pixelArt = nullptr;

    esp_task_wdt_reset();
}

// Cleanup function to prevent memory leaks
void cleanup(void)
{
    if (pixelArt)
        delete pixelArt;
    if (rain)
        delete rain;
    if (snake)
        delete snake;
    if (stock)
        delete stock;
    if (weather)
        delete weather;
    if (countdown)
        delete countdown;
    if (clk)
        delete clk;
    if (renderer)
        delete renderer;
    if (appServer)
        delete appServer;
    if (settings)
        delete settings;
}

// Helper function to identify scrolling modes
bool isScrollingMode(OperationMode mode)
{
    return mode == OperationMode::MESSAGE || mode == OperationMode::IP_ADDRESS;
}

void loop(void)
{
    esp_task_wdt_reset();

    appServer->processWiFi();

    // Let OTA progress bar own the display while flashing
    if (appServer->isOtaInProgress())
    {
        return;
    }

    if (WiFi.status() != WL_CONNECTED)
    {
        static unsigned long lastWiFiCheck = 0;
        static bool setWifiMessage = false;
        if (!setWifiMessage && (millis() - lastWiFiCheck > 1000))
        {
            lastWiFiCheck = millis();
            renderer->setMessage("Connect to 'DotMatrix Clock' AP wifi network to configure device");
            setWifiMessage = true;
        }
        renderer->scrollText();
        return;
    }

    static bool componentsCreated = false;
    if (!componentsCreated)
    {
        clk = new Clock(settings);
        weather = new Weather(settings);
        stock = new Stock(settings);
        snake = new Snake(settings);
        rain = new Rain(settings);
        countdown = new Countdown(settings);
        pixelArt = new PixelArt();

        appServer->attachModules(snake, pixelArt, [](bool weatherChanged, bool tzChanged, bool cdChanged) {
            if (tzChanged && clk != nullptr)
            {
                clk->updateTimezone();
            }
            if (cdChanged && countdown != nullptr)
            {
                countdown->updateCountdownData();
            }
            if (weatherChanged && weather != nullptr)
            {
                weather->updateWeatherData();
            }
        });

        componentsCreated = true;
    }

    // Handle live interactive overrides (Arcade Snake or Pixel Painter live canvas)
    static bool overrideWasActive = false;
    static unsigned long lastOverrideDrawMs = 0;
    static uint8_t lastOverrideFrame[MAX_DEVICES * 8] = {0};
    static bool hasLastOverrideFrame = false;

    if (snake != nullptr && snake->isInteractive())
    {
        if (!overrideWasActive)
        {
            hasLastOverrideFrame = false;
        }
        overrideWasActive = true;
        if (millis() - lastOverrideDrawMs >= 20)
        {
            lastOverrideDrawMs = millis();
            uint8_t *frame = snake->getSnake();
            if (!hasLastOverrideFrame || memcmp(lastOverrideFrame, frame, MAX_DEVICES * 8) != 0)
            {
                memcpy(lastOverrideFrame, frame, MAX_DEVICES * 8);
                hasLastOverrideFrame = true;
                renderer->setRawImmediate(frame);
            }
        }
        return;
    }

    if (pixelArt != nullptr && pixelArt->isPreviewActive())
    {
        if (!overrideWasActive)
        {
            hasLastOverrideFrame = false;
        }
        overrideWasActive = true;
        if (millis() - lastOverrideDrawMs >= 35)
        {
            lastOverrideDrawMs = millis();
            uint8_t *frame = pixelArt->getFrame();
            if (!hasLastOverrideFrame || memcmp(lastOverrideFrame, frame, MAX_DEVICES * 8) != 0)
            {
                memcpy(lastOverrideFrame, frame, MAX_DEVICES * 8);
                hasLastOverrideFrame = true;
                renderer->setRawImmediate(frame);
            }
        }
        return;
    }

    static Card *cards[OPERATION_MODE_LENGTH] = {
        new Card(OperationMode::CLOCK, 10000),      // Index 0
        new Card(OperationMode::DATE, 5000),        // Index 1
        new Card(OperationMode::WEATHER, 5000),     // Index 2
        new Card(OperationMode::MESSAGE, 5000),     // Index 3
        new Card(OperationMode::COUNTDOWN, 5000),   // Index 4
        new Card(OperationMode::SNAKE, 5000),       // Index 5
        new Card(OperationMode::RAIN, 5000),        // Index 6
        new Card(OperationMode::IP_ADDRESS, 5000),  // Index 7
        new Card(OperationMode::PIXEL_ART, 8000)    // Index 8
    };
    static const size_t numCards = sizeof(cards) / sizeof(cards[0]);
    static uint8_t currentState = 0;
    static OperationMode operationMode = cards[currentState]->getOperationMode();

    OperationMode prevOperationMode = operationMode;

    // Card switching logic
    static unsigned long curCardTime = 0;
    static unsigned long cardSwitchTime = 5000;
    if (millis() - curCardTime > cardSwitchTime)
    {
        curCardTime = millis();

        bool *activeCards = settings->getActiveCards();
        uint8_t *cardOrder = settings->getCardOrder();
        uint8_t activeCardCount = 0;
        uint8_t activeCardIndices[OPERATION_MODE_LENGTH];

        for (uint8_t orderIndex = 0; orderIndex < OPERATION_MODE_LENGTH; orderIndex++)
        {
            uint8_t cardIndex = cardOrder[orderIndex];
            if (cardIndex < numCards && activeCards[static_cast<int>(cards[cardIndex]->getOperationMode())])
            {
                activeCardIndices[activeCardCount] = cardIndex;
                activeCardCount++;
            }
        }

        if (activeCardCount == 0)
        {
            operationMode = OperationMode::IP_ADDRESS;
            cardSwitchTime = 5000;
        }
        else if (activeCardCount == 1)
        {
            currentState = activeCardIndices[0];
            operationMode = cards[currentState]->getOperationMode();
            uint16_t *cardDurations = settings->getCardDurations();
            cardSwitchTime = cardDurations[static_cast<int>(operationMode)] * 1000UL;
        }
        else
        {
            uint8_t currentActiveIndex = 0;
            for (uint8_t i = 0; i < activeCardCount; i++)
            {
                if (activeCardIndices[i] == currentState)
                {
                    currentActiveIndex = i;
                    break;
                }
            }

            currentActiveIndex = (currentActiveIndex + 1) % activeCardCount;
            currentState = activeCardIndices[currentActiveIndex];
            operationMode = cards[currentState]->getOperationMode();
            uint16_t *cardDurations = settings->getCardDurations();
            cardSwitchTime = cardDurations[static_cast<int>(operationMode)] * 1000UL;
        }
    }

    // Handle cards
    bool reset = (prevOperationMode != operationMode) || overrideWasActive;
    if (overrideWasActive)
    {
        overrideWasActive = false;
        curCardTime = millis();
    }

    if (reset)
    {
        if (isScrollingMode(prevOperationMode))
        {
            renderer->stopMessage();
        }
        renderer->setScrollContent(true);
    }

    static unsigned long prevTime = 0;
    unsigned long refreshInterval = (operationMode == OperationMode::PIXEL_ART) ? 50 : 100;
    if (reset || millis() - prevTime > refreshInterval)
    {
        prevTime = millis();
        try
        {
            switch (operationMode)
            {
            case OperationMode::MESSAGE:
                renderer->setMessage(settings->getMessage());
                break;
            case OperationMode::COUNTDOWN:
                if (countdown != nullptr)
                {
                    renderer->setRaw(countdown->getCountdown());
                }
                else
                {
                    renderer->setMessage("Countdown not available");
                }
                break;
            case OperationMode::CLOCK:
                if (clk != nullptr)
                {
                    renderer->setRaw(clk->getTime());
                }
                else
                {
                    renderer->setMessage("Clock not available");
                }
                break;
            case OperationMode::DATE:
                if (clk != nullptr)
                {
                    renderer->setRaw(clk->getDate());
                }
                else
                {
                    renderer->setMessage("Date not available");
                }
                break;
            case OperationMode::WEATHER:
                if (weather != nullptr)
                {
                    renderer->setRaw(weather->getWeather());
                }
                else
                {
                    renderer->setMessage("Weather not available");
                }
                break;
            case OperationMode::SNAKE:
                if (snake != nullptr)
                {
                    renderer->setRaw(snake->getSnake());
                }
                else
                {
                    renderer->setMessage("Snake not available");
                }
                break;
            case OperationMode::RAIN:
                if (rain != nullptr)
                {
                    renderer->setRaw(rain->getRain());
                }
                else
                {
                    renderer->setMessage("Rain not available");
                }
                break;
            case OperationMode::IP_ADDRESS:
            {
                static char ipMessage[64];
                snprintf(ipMessage, sizeof(ipMessage), "http://%s.local      %s",
                         settings->getMdnsDomain(), WiFi.localIP().toString().c_str());
                renderer->setMessage(ipMessage);
            }
            break;
            case OperationMode::PIXEL_ART:
                if (pixelArt != nullptr)
                {
                    renderer->setRaw(pixelArt->getFrame());
                }
                else
                {
                    renderer->setMessage("Pixel art not available");
                }
                break;
            default:
                break;
            }
        }
        catch (...)
        {
            Serial.printf("Error handling operation mode: %d\n", static_cast<int>(operationMode));
            operationMode = OperationMode::CLOCK;
        }
    }

    // Scroll if required
    try
    {
        renderer->scrollText();
    }
    catch (...)
    {
        Serial.println("Error in text scrolling");
    }
}
