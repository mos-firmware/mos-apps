/*
 * Classic Snake engine for the Mos games app.
 *
 * A 20x20 grid, wall and self collisions, one food pellet at a time, growth
 * and score. The engine is pure logic: the app decides when a step happens
 * (its game clock, or one step per input when the host has no tasks).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SNAKE_COLS 20
#define SNAKE_ROWS 20
#define SNAKE_CELLS (SNAKE_COLS * SNAKE_ROWS)
#define SNAKE_MAX_LEN SNAKE_CELLS

typedef enum {
    SNAKE_DIR_UP = 0,
    SNAKE_DIR_RIGHT = 1,
    SNAKE_DIR_DOWN = 2,
    SNAKE_DIR_LEFT = 3,
} snake_dir_t;

typedef enum {
    SNAKE_STEP_IDLE = 0, /* game is not alive: nothing happened */
    SNAKE_STEP_MOVED,    /* head advanced one cell */
    SNAKE_STEP_ATE,      /* head ate the food: grew and scored */
    SNAKE_STEP_DIED,     /* wall or self collision */
    SNAKE_STEP_FULL,     /* ate the last free cell: board complete */
} snake_step_t;

typedef struct {
    uint8_t body_x[SNAKE_MAX_LEN]; /* body[0] is the head */
    uint8_t body_y[SNAKE_MAX_LEN];
    int32_t length;
    int32_t dir;                   /* snake_dir_t */
    int32_t food_x;                /* -1 when the board is full */
    int32_t food_y;
    int32_t score;
    bool alive;
    bool full;                     /* won by filling the grid */
    uint32_t rng;
} snake_game;

/* Start a new game: length 3 in the middle moving right, food placed free. */
void SnakeInit(snake_game* game, uint32_t seed);

/* Change direction unless it reverses the current heading or the game is over. */
bool SnakeSetDir(snake_game* game, int32_t dir);

/* Advance the head one cell using the current direction. */
snake_step_t SnakeStep(snake_game* game);

bool SnakeOccupied(const snake_game* game, int32_t x, int32_t y);
