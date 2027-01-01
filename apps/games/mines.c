/*
 * 9x9 / 10-mine Minesweeper engine — see mines.h.
 */
#include "mines.h"

#include <string.h>

static uint32_t NextRandom(uint32_t* state) {
    uint32_t x = *state;
    if (x == 0) x = 0x6D2B79F5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static int32_t CellIndex(int32_t x, int32_t y) {
    return y * MINES_COLS + x;
}

static bool NearCell(int32_t cell, int32_t safe_cell) {
    const int32_t cx = cell % MINES_COLS;
    const int32_t cy = cell / MINES_COLS;
    const int32_t sx = safe_cell % MINES_COLS;
    const int32_t sy = safe_cell / MINES_COLS;
    const int32_t dx = cx - sx;
    const int32_t dy = cy - sy;
    /* Keep the whole 5x5 block around the first tap mine-free so the opening
     * zero flood covers at least a full 3x3 even at corners and edges. */
    return dx >= -2 && dx <= 2 && dy >= -2 && dy <= 2;
}

static void PlaceMines(mines_game* game, int32_t safe_cell) {
    uint8_t candidates[MINES_CELLS];
    int32_t count = 0;
    for (int32_t cell = 0; cell < MINES_CELLS; ++cell) {
        if (NearCell(cell, safe_cell)) continue;
        candidates[count++] = (uint8_t)cell;
    }
    uint32_t rng = game->seed != 0 ? game->seed : 1u;
    for (int32_t i = count - 1; i > 0; --i) {
        const int32_t j = (int32_t)(NextRandom(&rng) % (uint32_t)(i + 1));
        const uint8_t swap = candidates[i];
        candidates[i] = candidates[j];
        candidates[j] = swap;
    }
    const int32_t mines = count < MINES_MINES ? count : MINES_MINES;
    for (int32_t i = 0; i < mines; ++i) {
        game->mine[candidates[i]] = 1;
    }
    for (int32_t y = 0; y < MINES_ROWS; ++y) {
        for (int32_t x = 0; x < MINES_COLS; ++x) {
            const int32_t cell = CellIndex(x, y);
            uint8_t adjacent = 0;
            for (int32_t ny = y - 1; ny <= y + 1; ++ny) {
                for (int32_t nx = x - 1; nx <= x + 1; ++nx) {
                    if (nx < 0 || nx >= MINES_COLS || ny < 0 || ny >= MINES_ROWS) continue;
                    if (nx == x && ny == y) continue;
                    if (game->mine[CellIndex(nx, ny)]) ++adjacent;
                }
            }
            game->adjacent[cell] = adjacent;
        }
    }
    game->mines_placed = true;
}

void MinesInit(mines_game* game, uint32_t seed) {
    memset(game, 0, sizeof(*game));
    game->seed = seed != 0 ? seed : 0x9E3779B9u;
}

int32_t MinesRemaining(const mines_game* game) {
    const int32_t left = MINES_MINES - (int32_t)game->flagged;
    return left > 0 ? left : 0;
}

bool MinesToggleFlag(mines_game* game, int32_t cell) {
    if (cell < 0 || cell >= MINES_CELLS || game->over) return false;
    if (game->state[cell] == MINES_STATE_REVEALED) return false;
    if (game->state[cell] == MINES_STATE_FLAGGED) {
        game->state[cell] = MINES_STATE_HIDDEN;
        --game->flagged;
        return true;
    }
    if (game->flagged >= MINES_MINES) return false;
    game->state[cell] = MINES_STATE_FLAGGED;
    ++game->flagged;
    return true;
}

static void FloodOpen(mines_game* game, int32_t start) {
    int32_t stack[MINES_CELLS];
    bool queued[MINES_CELLS] = {false};
    int32_t top = 0;
    stack[top++] = start;
    queued[start] = true;
    while (top > 0) {
        const int32_t cell = stack[--top];
        if (cell < 0 || cell >= MINES_CELLS) continue;
        if (game->state[cell] != MINES_STATE_HIDDEN) continue;
        if (game->mine[cell]) continue;
        game->state[cell] = MINES_STATE_REVEALED;
        ++game->revealed_count;
        if (game->adjacent[cell] != 0) continue;
        const int32_t x = cell % MINES_COLS;
        const int32_t y = cell / MINES_COLS;
        for (int32_t ny = y - 1; ny <= y + 1; ++ny) {
            for (int32_t nx = x - 1; nx <= x + 1; ++nx) {
                if (nx < 0 || nx >= MINES_COLS || ny < 0 || ny >= MINES_ROWS) continue;
                if (nx == x && ny == y) continue;
                const int32_t next = CellIndex(nx, ny);
                if (game->state[next] != MINES_STATE_HIDDEN) continue;
                if (game->mine[next]) continue;
                /* Each cell enters once, so the bounded stack cannot saturate. */
                if (queued[next]) continue;
                queued[next] = true;
                stack[top++] = next;
            }
        }
    }
}

mines_open_t MinesOpen(mines_game* game, int32_t cell) {
    if (cell < 0 || cell >= MINES_CELLS || game->over) return MINES_OPEN_NONE;
    if (game->state[cell] != MINES_STATE_HIDDEN) return MINES_OPEN_NONE;
    if (!game->mines_placed) PlaceMines(game, cell);
    if (game->mine[cell]) {
        game->state[cell] = MINES_STATE_REVEALED;
        game->over = true;
        game->won = false;
        return MINES_OPEN_MINE;
    }
    FloodOpen(game, cell);
    if (game->revealed_count == MINES_CELLS - MINES_MINES) {
        game->over = true;
        game->won = true;
        return MINES_OPEN_WON;
    }
    return MINES_OPEN_SAFE;
}
