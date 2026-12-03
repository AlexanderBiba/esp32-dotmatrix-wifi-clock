#include "pixelart.h"
#include <Preferences.h>
#include <string.h>

static const char *PIXELART_NVS_NAMESPACE = "pixelart";

PixelArt::PixelArt()
{
    memset(frames, 0, sizeof(frames));
    memset(previewBuffer, 0, sizeof(previewBuffer));
    loadFromNvs();
}

void PixelArt::loadDefaultArt()
{
    memset(frames, 0, sizeof(frames));

    // Cute 2-frame classic Space Invader + blinking stars centered on 32x8
    // Bit 0 = top row, bit 7 = bottom row
    const uint8_t invaderF1[11] = {
        0x70, // ..xxx... (arms down)
        0x18, // ...xx...
        0x7D, // x.xxxxx.
        0xB6, // .xx.xx.x
        0x3C, // ..xxxx..
        0x3C, // ..xxxx..
        0x3C, // ..xxxx..
        0xB6, // .xx.xx.x
        0x7D, // x.xxxxx.
        0x18, // ...xx...
        0x70  // ..xxx...
    };
    const uint8_t invaderF2[11] = {
        0x1E, // .xxxx... (arms up)
        0xB8, // ...xxx.x
        0x7D, // x.xxxxx.
        0x36, // .xx.xx..
        0x3C, // ..xxxx..
        0x3C, // ..xxxx..
        0x3C, // ..xxxx..
        0x36, // .xx.xx..
        0x7D, // x.xxxxx.
        0xB8, // ...xxx.x
        0x1E  // .xxxx...
    };

    const uint8_t startCol = 10;
    for (uint8_t i = 0; i < 11; i++)
    {
        frames[0][startCol + i] = invaderF1[i];
        frames[1][startCol + i] = invaderF2[i];
    }

    // Little twinkling stars on the sides
    frames[0][3] = 0x04;
    frames[0][28] = 0x20;
    frames[1][5] = 0x40;
    frames[1][26] = 0x02;

    frameCount = 2;
    frameDelayMs = 400;
    currentFrame = 0;
}

void PixelArt::loadFromNvs()
{
    Preferences prefs;
    if (!prefs.begin(PIXELART_NVS_NAMESPACE, true))
    {
        loadDefaultArt();
        return;
    }

    uint8_t savedCount = prefs.getUChar("count", 0);
    uint16_t savedDelay = prefs.getUShort("delay", PIXELART_DEFAULT_DELAY_MS);

    if (savedCount == 0 || savedCount > PIXELART_MAX_FRAMES)
    {
        prefs.end();
        loadDefaultArt();
        return;
    }

    size_t expectedBytes = savedCount * PIXELART_COLS;
    size_t readBytes = prefs.getBytes("frames", frames, expectedBytes);
    prefs.end();

    if (readBytes != expectedBytes)
    {
        loadDefaultArt();
        return;
    }

    frameCount = savedCount;
    frameDelayMs = constrain(savedDelay, (uint16_t)60, (uint16_t)5000);
    currentFrame = 0;
}

bool PixelArt::saveAnimation(const uint8_t newFrames[PIXELART_MAX_FRAMES][PIXELART_COLS], uint8_t newFrameCount, uint16_t newFrameDelayMs)
{
    if (newFrameCount < 1)
    {
        newFrameCount = 1;
    }
    else if (newFrameCount > PIXELART_MAX_FRAMES)
    {
        newFrameCount = PIXELART_MAX_FRAMES;
    }

    newFrameDelayMs = constrain(newFrameDelayMs, (uint16_t)60, (uint16_t)5000);

    memcpy(frames, newFrames, newFrameCount * PIXELART_COLS);
    if (newFrameCount < PIXELART_MAX_FRAMES)
    {
        memset(&frames[newFrameCount], 0, (PIXELART_MAX_FRAMES - newFrameCount) * PIXELART_COLS);
    }

    frameCount = newFrameCount;
    frameDelayMs = newFrameDelayMs;
    currentFrame = 0;
    lastFrameSwitchMs = millis();

    Preferences prefs;
    if (!prefs.begin(PIXELART_NVS_NAMESPACE, false))
    {
        Serial.println("Failed to open NVS namespace for pixelart");
        return false;
    }

    prefs.putUChar("count", frameCount);
    prefs.putUShort("delay", frameDelayMs);
    size_t written = prefs.putBytes("frames", frames, frameCount * PIXELART_COLS);
    prefs.end();

    return written == (size_t)(frameCount * PIXELART_COLS);
}

const uint8_t *PixelArt::getStoredFrame(uint8_t index) const
{
    if (index >= frameCount)
    {
        index = 0;
    }
    return frames[index];
}

void PixelArt::setPreviewActive(bool active)
{
    previewActive = active;
    if (active)
    {
        lastPreviewTouchMs = millis();
    }
}

void PixelArt::updatePreviewFrame(const uint8_t frame[PIXELART_COLS])
{
    memcpy(previewBuffer, frame, PIXELART_COLS);
    previewActive = true;
    lastPreviewTouchMs = millis();
}

bool PixelArt::isPreviewActive()
{
    if (previewActive && (millis() - lastPreviewTouchMs > PIXELART_PREVIEW_TIMEOUT_MS))
    {
        previewActive = false;
    }
    return previewActive;
}

uint8_t *PixelArt::getFrame()
{
    if (isPreviewActive())
    {
        return previewBuffer;
    }

    if (frameCount > 1)
    {
        unsigned long now = millis();
        if (now - lastFrameSwitchMs >= frameDelayMs)
        {
            lastFrameSwitchMs = now;
            currentFrame = (currentFrame + 1) % frameCount;
        }
    }
    else
    {
        currentFrame = 0;
    }

    return frames[currentFrame];
}

void PixelArt::toJson(JsonDocument &doc) const
{
    doc["frameCount"] = frameCount;
    doc["frameDelayMs"] = frameDelayMs;
    doc["previewActive"] = previewActive;

    JsonArray framesArr = doc["frames"].to<JsonArray>();
    for (uint8_t f = 0; f < frameCount; f++)
    {
        JsonArray colArr = framesArr.add<JsonArray>();
        for (uint8_t c = 0; c < PIXELART_COLS; c++)
        {
            colArr.add(frames[f][c]);
        }
    }
}

void PixelArt::clearStorage()
{
    Preferences prefs;
    if (prefs.begin(PIXELART_NVS_NAMESPACE, false))
    {
        prefs.clear();
        prefs.end();
    }
}
