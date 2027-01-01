/*
 * Dot Chase engine — a clean-room maze chase for the Mos games app.
 *
 * 15x17 maze, turn-based: each input moves the player one cell and every ghost
 * one (or half) step. Eat all dots to clear the level; power pellets turn the
 * ghosts frightened for a few moves; three lives.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CHASE_COLS 15
#define CHASE_ROWS 17
#define CHASE_GHOSTS 4
#define CHASE_START_LIVES 3

enum {
    CHASE_EVT_MOVED = 1 << 0,
    CHASE_EVT_ATE = 1 << 1,
    CHASE_EVT_POWER = 1 << 2,
    CHASE_EVT_GHOST = 1 << 3,
    CHASE_EVT_HIT = 1 << 4,
    CHASE_EVT_OVER = 1 << 5,
    CHASE_EVT_CLEAR = 1 << 6,
};

typedef struct {
    int32_t x, y;
    int32_t dx, dy;
    int32_t home_x, home_y;
    int32_t slot;
    bool eaten;
} chase_ghost;

typedef struct {
    uint8_t walls[CHASE_ROWS][CHASE_COLS];
    uint8_t dots[CHASE_ROWS][CHASE_COLS]; /* 0 none, 1 dot, 2 power */
    int32_t dots_left;
    int32_t score;
    int32_t level;
    int32_t lives;
    int32_t player_x, player_y;
    int32_t start_x, start_y;
    int32_t dir_x, dir_y; /* facing, for drawing */
    chase_ghost ghosts[CHASE_GHOSTS];
    int32_t fright; /* remaining frightened moves */
    int32_t ticks;
    bool alive;
    bool cleared;
    uint32_t rng;
} chase_game;

void ChaseInit(chase_game* game, uint32_t seed);

/* After CHASE_EVT_CLEAR: rebuild the dots, advance level, reset actors. */
void ChaseNextLevel(chase_game* game);

/* Try to step the player one cell (dx,dy cardinal). Returns CHASE_EVT_* bits;
 * 0 when the step is blocked by a wall (nothing moves). */
int32_t ChaseMove(chase_game* game, int32_t dx, int32_t dy);
/* One clock beat for the auto-running game: turn toward (want_dx,want_dy) when
 * that cell is open, otherwise keep the current heading; if both are blocked
 * the player waits and the ghosts still move. Returns CHASE_EVT_* bits. */
int32_t ChaseStep(chase_game* game, int32_t want_dx, int32_t want_dy);
