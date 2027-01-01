/*
 * Classic Snake engine — see snake.h.
 *
 * The snake body is a plain list with the head at body[0]. A step shifts the
 * list by one (falling off the tail unless the head landed on food). The grid
 * is 20x20 (400 cells), so the shift is at most 400 byte pairs — far cheaper
 * than the e-ink refresh that follows it.
 */
#include "snake.h"

#include <string.h>

static const int8_t kDx[4] = {0, 1, 0, -1};
static const int8_t kDy[4] = {-1, 0, 1, 0};

static uint32_t NextRandom(snake_game* game) {
    uint32_t x = game->rng;
    if (x == 0) x = 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    game->rng = x;
    return x;
}

bool SnakeOccupied(const snake_game* game, int32_t x, int32_t y) {
    for (int32_t i = 0; i < game->length; ++i) {
        if (game->body_x[i] == x && game->body_y[i] == y) return true;
    }
    return false;
}

/* Pick a free cell: rejection sampling first (cheap while the board is open),
 * then a scan from a random offset so a nearly full board always finds a gap. */
static void PlaceFood(snake_game* game) {
    if (game->length >= SNAKE_CELLS) {
        game->food_x = -1;
        game->food_y = -1;
        return;
    }
    for (int32_t tries = 0; tries < 64; ++tries) {
        const int32_t x = (int32_t)(NextRandom(game) % (uint32_t)SNAKE_COLS);
        const int32_t y = (int32_t)(NextRandom(game) % (uint32_t)SNAKE_ROWS);
        if (!SnakeOccupied(game, x, y)) {
            game->food_x = x;
            game->food_y = y;
            return;
        }
    }
    const int32_t start = (int32_t)(NextRandom(game) % (uint32_t)SNAKE_CELLS);
    for (int32_t k = 0; k < SNAKE_CELLS; ++k) {
        const int32_t idx = (start + k) % SNAKE_CELLS;
        const int32_t x = idx % SNAKE_COLS;
        const int32_t y = idx / SNAKE_COLS;
        if (!SnakeOccupied(game, x, y)) {
            game->food_x = x;
            game->food_y = y;
            return;
        }
    }
    game->food_x = -1;
    game->food_y = -1;
}

void SnakeInit(snake_game* game, uint32_t seed) {
    memset(game, 0, sizeof(*game));
    game->rng = seed != 0 ? seed : 0x9E3779B9u;
    const int32_t cx = SNAKE_COLS / 2;
    const int32_t cy = SNAKE_ROWS / 2;
    game->length = 3;
    game->body_x[0] = (uint8_t)cx;
    game->body_y[0] = (uint8_t)cy;
    game->body_x[1] = (uint8_t)(cx - 1);
    game->body_y[1] = (uint8_t)cy;
    game->body_x[2] = (uint8_t)(cx - 2);
    game->body_y[2] = (uint8_t)cy;
    game->dir = SNAKE_DIR_RIGHT;
    game->alive = true;
    game->full = false;
    game->score = 0;
    PlaceFood(game);
}

bool SnakeSetDir(snake_game* game, int32_t dir) {
    if (game == NULL || !game->alive) return false;
    if (dir < SNAKE_DIR_UP || dir > SNAKE_DIR_LEFT) return false;
    if (game->length > 1 &&
        ((dir + 2) % 4) == game->dir) {
        return false; /* no U-turn into the neck */
    }
    game->dir = dir;
    return true;
}

snake_step_t SnakeStep(snake_game* game) {
    if (game == NULL || !game->alive) return SNAKE_STEP_IDLE;
    const int32_t nx = (int32_t)game->body_x[0] + kDx[game->dir];
    const int32_t ny = (int32_t)game->body_y[0] + kDy[game->dir];

    if (nx < 0 || nx >= SNAKE_COLS || ny < 0 || ny >= SNAKE_ROWS) {
        game->alive = false;
        return SNAKE_STEP_DIED;
    }

    const bool eating = game->food_x >= 0 && nx == game->food_x && ny == game->food_y;
    /* Moving into the cell the tail is about to leave is legal unless the
     * snake is growing this step. */
    const int32_t check_len = eating ? game->length : game->length - 1;
    for (int32_t i = 0; i < check_len; ++i) {
        if (game->body_x[i] == nx && game->body_y[i] == ny) {
            game->alive = false;
            return SNAKE_STEP_DIED;
        }
    }

    if (!eating) {
        for (int32_t i = game->length - 1; i > 0; --i) {
            game->body_x[i] = game->body_x[i - 1];
            game->body_y[i] = game->body_y[i - 1];
        }
        game->body_x[0] = (uint8_t)nx;
        game->body_y[0] = (uint8_t)ny;
        return SNAKE_STEP_MOVED;
    }

    if (game->length >= SNAKE_MAX_LEN) {
        game->alive = false;
        game->full = true;
        game->food_x = -1;
        game->food_y = -1;
        return SNAKE_STEP_FULL;
    }
    for (int32_t i = game->length; i > 0; --i) {
        game->body_x[i] = game->body_x[i - 1];
        game->body_y[i] = game->body_y[i - 1];
    }
    game->body_x[0] = (uint8_t)nx;
    game->body_y[0] = (uint8_t)ny;
    game->length++;
    game->score++;
    if (game->length >= SNAKE_CELLS) {
        game->alive = false;
        game->full = true;
        game->food_x = -1;
        game->food_y = -1;
        return SNAKE_STEP_FULL;
    }
    PlaceFood(game);
    return SNAKE_STEP_ATE;
}
