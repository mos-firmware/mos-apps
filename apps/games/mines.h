/*
 * Deterministic 9x9 / 10-mine Minesweeper engine for the Mos games app.
 *
 * The mine field is placed on the first reveal, never in the tapped cell or
 * its surrounding neighbourhood, so the first tap always opens a safe zero
 * area even on edges and corners.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define MINES_COLS 9
#define MINES_ROWS 9
#define MINES_CELLS (MINES_COLS * MINES_ROWS)
#define MINES_MINES 10

typedef enum {
    MINES_STATE_HIDDEN = 0,
    MINES_STATE_REVEALED = 1,
    MINES_STATE_FLAGGED = 2,
} mines_state_t;

typedef enum {
    MINES_OPEN_NONE = 0,
    MINES_OPEN_SAFE,
    MINES_OPEN_MINE,
    MINES_OPEN_WON,
} mines_open_t;

typedef struct {
    uint8_t mine[MINES_CELLS];
    uint8_t adjacent[MINES_CELLS];
    uint8_t state[MINES_CELLS];
    uint8_t flagged;
    int32_t revealed_count;
    bool mines_placed;
    bool over;
    bool won;
    uint32_t seed;
} mines_game;

void MinesInit(mines_game* game, uint32_t seed);

/* Open a hidden, unflagged cell. First open places the mines safely. */
mines_open_t MinesOpen(mines_game* game, int32_t cell);

/* Toggle a flag on a hidden cell (at most MINES_MINES flags at once). */
bool MinesToggleFlag(mines_game* game, int32_t cell);

int32_t MinesRemaining(const mines_game* game);
