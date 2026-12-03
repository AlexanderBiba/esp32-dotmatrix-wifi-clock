#include "snake.h"
#include "renderer.h"
#include <Preferences.h>
#include <string.h>

extern Renderer *renderer;

static const char *SNAKE_NVS_NAMESPACE = "snake_game";

Snake::Snake(AppSettings *settings) : settings(settings)
{
    memset(bitmap, 0, sizeof(bitmap));
    memset(renderBitmap, 0, sizeof(renderBitmap));
    loadHighScore();
    initAutoGame();
}

Snake::~Snake()
{
    cleanupSnake();
}

void Snake::loadHighScore()
{
    Preferences prefs;
    if (prefs.begin(SNAKE_NVS_NAMESPACE, true))
    {
        highScore = prefs.getUShort("highscore", 0);
        prefs.end();
    }
}

void Snake::saveHighScore()
{
    Preferences prefs;
    if (prefs.begin(SNAKE_NVS_NAMESPACE, false))
    {
        prefs.putUShort("highscore", highScore);
        prefs.end();
    }
}

void Snake::cleanupSnake()
{
    Node *current = head;
    while (current != nullptr)
    {
        Node *next = current->next;
        delete current;
        current = next;
    }
    head = nullptr;
    tail = nullptr;
}

bool Snake::spawnFood()
{
    // Count free cells to guarantee we never hang on a full board
    uint16_t freeCount = 0;
    for (uint8_t x = 0; x < RAW_SNAKE_BITMAP_SIZE; x++)
    {
        for (uint8_t y = 0; y < 8; y++)
        {
            if (!occupied[x][y])
            {
                freeCount++;
            }
        }
    }
    if (freeCount == 0)
    {
        return false;
    }

    uint16_t pick = random(0, freeCount);
    for (uint8_t x = 0; x < RAW_SNAKE_BITMAP_SIZE; x++)
    {
        for (uint8_t y = 0; y < 8; y++)
        {
            if (!occupied[x][y])
            {
                if (pick == 0)
                {
                    food_x = x;
                    food_y = y;
                    return true;
                }
                pick--;
            }
        }
    }
    return false;
}

void Snake::initAutoGame()
{
    cleanupSnake();
    memset(occupied, false, sizeof(occupied));
    memset(bitmap, 0, sizeof(bitmap));
    grow = false;

    uint8_t head_x = random(0, RAW_SNAKE_BITMAP_SIZE);
    uint8_t head_y = random(0, 8);

    head = new Node(head_x, head_y);
    tail = head;
    occupied[head->x][head->y] = true;
    bitmap[head->x] |= (1 << head->y);

    spawnFood();
    bitmap[food_x] |= (1 << food_y);
    memcpy(renderBitmap, bitmap, sizeof(renderBitmap));
}

void Snake::initInteractiveGame()
{
    cleanupSnake();
    memset(occupied, false, sizeof(occupied));
    memset(bitmap, 0, sizeof(bitmap));

    grow = false;
    gameOver = false;
    paused = false;
    score = 0;
    currentDir = RIGHT;
    queueCount = 0;
    lastStepMs = millis();
    lastInteractionMs = millis();

    // Start with a 3-segment snake near the left-center moving right
    const uint8_t startY = 4;
    const uint8_t startX = 6;
    Node *n0 = new Node(startX, startY);     // head
    Node *n1 = new Node(startX - 1, startY); // body
    Node *n2 = new Node(startX - 2, startY); // tail

    n0->next = n1;
    n1->prev = n0;
    n1->next = n2;
    n2->prev = n1;

    head = n0;
    tail = n2;

    Node *cur = head;
    while (cur != nullptr)
    {
        occupied[cur->x][cur->y] = true;
        bitmap[cur->x] |= (1 << cur->y);
        cur = cur->next;
    }

    spawnFood();
    updateRenderBitmap();
    stateSeq++;
}

void Snake::startInteractive(uint16_t speedMs, bool wrap)
{
    stepIntervalMs = constrain(speedMs, (uint16_t)70, (uint16_t)500);
    wrapWalls = wrap;
    interactiveMode = true;
    initInteractiveGame();
}

void Snake::stopInteractive()
{
    if (interactiveMode)
    {
        interactiveMode = false;
        gameOver = false;
        paused = false;
        stateSeq++;
        initAutoGame();
    }
}

void Snake::restartInteractive()
{
    interactiveMode = true;
    initInteractiveGame();
}

void Snake::togglePause()
{
    if (!interactiveMode)
    {
        return;
    }
    if (gameOver)
    {
        initInteractiveGame();
        return;
    }
    paused = !paused;
    stateSeq++;
    touchInteraction();
}

bool Snake::isOpposite(Direction a, Direction b) const
{
    return (a == UP && b == DOWN) ||
           (a == DOWN && b == UP) ||
           (a == LEFT && b == RIGHT) ||
           (a == RIGHT && b == LEFT);
}

void Snake::setDirection(Direction dir)
{
    if (!interactiveMode)
    {
        return;
    }
    touchInteraction();

    if (gameOver)
    {
        // Pressing any direction recovers immediately into a fresh game
        initInteractiveGame();
        if (dir != LEFT && dir != RIGHT)
        {
            inputQueue[0] = dir;
            queueCount = 1;
        }
        return;
    }

    if (paused)
    {
        paused = false;
    }

    // Compare against the last queued direction (or currentDir if queue is empty)
    Direction refDir = (queueCount > 0) ? inputQueue[queueCount - 1] : currentDir;
    if (dir == refDir || isOpposite(dir, refDir))
    {
        return;
    }

    if (queueCount < 2)
    {
        inputQueue[queueCount++] = dir;
    }
    else
    {
        inputQueue[1] = dir;
    }
    stateSeq++;
}

void Snake::setSpeed(uint16_t speedMs)
{
    stepIntervalMs = constrain(speedMs, (uint16_t)70, (uint16_t)500);
    touchInteraction();
}

void Snake::setWrapWalls(bool wrap)
{
    wrapWalls = wrap;
    touchInteraction();
}

void Snake::touchInteraction()
{
    lastInteractionMs = millis();
}

bool Snake::isInteractive()
{
    if (interactiveMode && (millis() - lastInteractionMs > SNAKE_INTERACTIVE_TIMEOUT_MS))
    {
        stopInteractive();
    }
    return interactiveMode;
}

bool Snake::moveSnake(Direction direction, bool allowWrap)
{
    int8_t next_x = head->x;
    int8_t next_y = head->y;

    // Note: bit 0 (y=0) is TOP row, bit 7 (y=7) is BOTTOM row on this matrix.
    switch (direction)
    {
    case UP:
        next_y--;
        break;
    case DOWN:
        next_y++;
        break;
    case LEFT:
        next_x--;
        break;
    case RIGHT:
        next_x++;
        break;
    }

    if (allowWrap)
    {
        if (next_x < 0) next_x = RAW_SNAKE_BITMAP_SIZE - 1;
        else if (next_x >= RAW_SNAKE_BITMAP_SIZE) next_x = 0;

        if (next_y < 0) next_y = 7;
        else if (next_y >= 8) next_y = 0;
    }
    else
    {
        if (next_x < 0 || next_x >= RAW_SNAKE_BITMAP_SIZE || next_y < 0 || next_y >= 8)
        {
            return false;
        }
    }

    uint8_t new_x = static_cast<uint8_t>(next_x);
    uint8_t new_y = static_cast<uint8_t>(next_y);

    // Allow moving into the tail's cell if we aren't growing this step
    bool movingIntoFreeingTail = (!grow && tail != nullptr && tail->x == new_x && tail->y == new_y);
    if (occupied[new_x][new_y] && !movingIntoFreeingTail)
    {
        return false;
    }

    // Remove tail first if not growing so bitmap/occupied stay accurate when chasing tail
    if (grow)
    {
        grow = false;
    }
    else if (tail != nullptr)
    {
        bitmap[tail->x] &= ~(1 << tail->y);
        occupied[tail->x][tail->y] = false;

        if (tail->prev != nullptr)
        {
            Node *oldTail = tail;
            tail = tail->prev;
            tail->next = nullptr;
            delete oldTail;
        }
        else
        {
            // Single-node snake
            delete tail;
            head = nullptr;
            tail = nullptr;
        }
    }

    // Add new head
    Node *newHead = new Node(new_x, new_y);
    newHead->next = head;
    if (head != nullptr)
    {
        head->prev = newHead;
    }
    else
    {
        tail = newHead;
    }
    head = newHead;

    bitmap[head->x] |= (1 << head->y);
    occupied[head->x][head->y] = true;

    return true;
}

void Snake::stepAuto()
{
    if (food_x == head->x && food_y == head->y)
    {
        grow = true;
        if (!spawnFood())
        {
            initAutoGame();
            return;
        }
    }

    bool success = false;
    if (food_x < head->x)
    {
        success = moveSnake(LEFT, false);
    }
    if (!success && food_x > head->x)
    {
        success = moveSnake(RIGHT, false);
    }
    if (!success && food_y < head->y)
    {
        success = moveSnake(UP, false);
    }
    if (!success && food_y > head->y)
    {
        success = moveSnake(DOWN, false);
    }

    if (!success)
    {
        if (!moveSnake(LEFT, false) &&
            !moveSnake(RIGHT, false) &&
            !moveSnake(UP, false) &&
            !moveSnake(DOWN, false))
        {
            initAutoGame();
            return;
        }
    }

    memcpy(renderBitmap, bitmap, sizeof(renderBitmap));
    renderBitmap[food_x] |= (1 << food_y);
}

void Snake::stepInteractive()
{
    unsigned long now = millis();

    if (gameOver)
    {
        if (now - gameOverAtMs >= SNAKE_GAMEOVER_RESTART_MS)
        {
            // Automatically restart from scratch after flashing final score
            initInteractiveGame();
            return;
        }
        updateRenderBitmap();
        return;
    }

    if (paused)
    {
        updateRenderBitmap();
        return;
    }

    // Slight progressive speedup as score grows, down to 70ms floor
    uint16_t effectiveInterval = stepIntervalMs;
    uint16_t speedup = score * 3;
    if (effectiveInterval > 70 + speedup)
    {
        effectiveInterval -= speedup;
    }
    else if (effectiveInterval > 70)
    {
        effectiveInterval = 70;
    }

    if (now - lastStepMs >= effectiveInterval)
    {
        lastStepMs = now;

        if (queueCount > 0)
        {
            currentDir = inputQueue[0];
            inputQueue[0] = inputQueue[1];
            queueCount--;
        }

        if (!moveSnake(currentDir, wrapWalls))
        {
            gameOver = true;
            lastScore = score;
            gameOverAtMs = now;
            if (score > highScore)
            {
                highScore = score;
                saveHighScore();
            }
            stateSeq++;
            updateRenderBitmap();
            return;
        }

        if (head->x == food_x && head->y == food_y)
        {
            score++;
            if (score > highScore)
            {
                highScore = score;
                saveHighScore();
            }
            grow = true;
            if (!spawnFood())
            {
                // Player filled the entire 32x8 board!
                gameOver = true;
                lastScore = score;
                gameOverAtMs = now;
            }
        }
        stateSeq++;
    }

    updateRenderBitmap();
}

void Snake::updateRenderBitmap()
{
    if (gameOver && renderer != nullptr)
    {
        // Flash final score cleanly before auto-restarting
        memset(renderBitmap, 0, sizeof(renderBitmap));
        char scoreText[16];
        snprintf(scoreText, sizeof(scoreText), "S %u", score);
        uint8_t *endPtr = renderer->loadStringToBitmap(scoreText, renderBitmap, true);
        renderer->alignBitmapContentToCenter(renderBitmap, endPtr);
        return;
    }

    memcpy(renderBitmap, bitmap, sizeof(renderBitmap));

    // Blink food pixel in interactive mode so it stands out from the snake
    bool blinkOn = ((millis() / 220) % 2) == 0;
    if (blinkOn || !interactiveMode)
    {
        renderBitmap[food_x] |= (1 << food_y);
    }
}

uint8_t *Snake::getSnake()
{
    if (isInteractive())
    {
        stepInteractive();
        return renderBitmap;
    }

    stepAuto();
    return renderBitmap;
}

void Snake::toJson(JsonDocument &doc)
{
    doc["seq"] = stateSeq;
    doc["interactive"] = isInteractive();
    doc["gameOver"] = gameOver;
    doc["paused"] = paused;
    doc["score"] = score;
    doc["lastScore"] = lastScore;
    doc["highScore"] = highScore;
    doc["speed"] = stepIntervalMs;
    doc["wrapWalls"] = wrapWalls;

    JsonArray bmp = doc["bitmap"].to<JsonArray>();
    for (uint8_t i = 0; i < RAW_SNAKE_BITMAP_SIZE; i++)
    {
        bmp.add(renderBitmap[i]);
    }
}
