#ifndef __SNAKE_H__
#define __SNAKE_H__

#include <Arduino.h>
#include <ArduinoJson.h>
#include "settings.h"

#define RAW_SNAKE_BITMAP_SIZE 32
#define SNAKE_INTERACTIVE_TIMEOUT_MS 60000
#define SNAKE_GAMEOVER_RESTART_MS 1800

class Node
{
public:
    Node(uint8_t x, uint8_t y) : x(x), y(y) {};
    uint8_t x;
    uint8_t y;
    Node *next = nullptr;
    Node *prev = nullptr;
};

class Snake
{
public:
    enum Direction
    {
        UP = 0,
        DOWN = 1,
        LEFT = 2,
        RIGHT = 3
    };

    Snake(AppSettings *settings);
    ~Snake();

    uint8_t *getSnake();

    // Interactive Arcade controls
    void startInteractive(uint16_t speedMs = 200, bool wrap = false);
    void stopInteractive();
    void restartInteractive();
    void togglePause();
    void setDirection(Direction dir);
    void setSpeed(uint16_t speedMs);
    void setWrapWalls(bool wrap);
    void touchInteraction();

    bool isInteractive();
    bool isGameOver() const { return gameOver; }
    bool isPaused() const { return paused; }
    uint16_t getScore() const { return score; }
    uint16_t getHighScore() const { return highScore; }
    uint16_t getSpeedMs() const { return stepIntervalMs; }
    bool getWrapWalls() const { return wrapWalls; }

    void toJson(JsonDocument &doc);

private:
    AppSettings *settings;
    uint8_t bitmap[RAW_SNAKE_BITMAP_SIZE];
    uint8_t renderBitmap[RAW_SNAKE_BITMAP_SIZE];

    uint8_t food_x = 0;
    uint8_t food_y = 0;

    Node *head = nullptr;
    Node *tail = nullptr;

    bool occupied[RAW_SNAKE_BITMAP_SIZE][8] = {{false}};
    bool grow = false;

    // Interactive game state
    bool interactiveMode = false;
    bool gameOver = false;
    bool paused = false;
    bool wrapWalls = false;
    uint16_t score = 0;
    uint16_t lastScore = 0;
    uint16_t highScore = 0;
    uint16_t stepIntervalMs = 200;
    uint32_t stateSeq = 0;
    unsigned long lastStepMs = 0;
    unsigned long lastInteractionMs = 0;
    unsigned long gameOverAtMs = 0;

    Direction currentDir = RIGHT;
    Direction inputQueue[2] = {RIGHT, RIGHT};
    uint8_t queueCount = 0;

    void initAutoGame();
    void initInteractiveGame();
    void cleanupSnake();
    bool spawnFood();
    bool moveSnake(Direction direction, bool allowWrap);
    bool isOpposite(Direction a, Direction b) const;
    void stepAuto();
    void stepInteractive();
    void updateRenderBitmap();
    void loadHighScore();
    void saveHighScore();
};

#endif // __SNAKE_H__
