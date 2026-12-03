#ifndef PIXEL_ART_H
#define PIXEL_ART_H

#include <Arduino.h>
#include <ArduinoJson.h>

#define PIXELART_COLS 32
#define PIXELART_MAX_FRAMES 8
#define PIXELART_DEFAULT_DELAY_MS 250
#define PIXELART_PREVIEW_TIMEOUT_MS 60000

class PixelArt
{
public:
    PixelArt();

    uint8_t *getFrame();

    // Persistent card animation controls
    bool saveAnimation(const uint8_t newFrames[PIXELART_MAX_FRAMES][PIXELART_COLS], uint8_t newFrameCount, uint16_t newFrameDelayMs);
    uint8_t getFrameCount() const { return frameCount; }
    uint16_t getFrameDelayMs() const { return frameDelayMs; }
    const uint8_t *getStoredFrame(uint8_t index) const;

    // Live preview controls (from web painter, no NVS wear)
    void setPreviewActive(bool active);
    void updatePreviewFrame(const uint8_t frame[PIXELART_COLS]);
    bool isPreviewActive();

    void toJson(JsonDocument &doc) const;
    static void clearStorage();

private:
    void loadFromNvs();
    void loadDefaultArt();

    uint8_t frames[PIXELART_MAX_FRAMES][PIXELART_COLS];
    uint8_t frameCount = 1;
    uint16_t frameDelayMs = PIXELART_DEFAULT_DELAY_MS;
    uint8_t currentFrame = 0;
    unsigned long lastFrameSwitchMs = 0;

    bool previewActive = false;
    uint8_t previewBuffer[PIXELART_COLS];
    unsigned long lastPreviewTouchMs = 0;
};

#endif // PIXEL_ART_H
