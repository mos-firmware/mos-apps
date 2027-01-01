/*
 * Sudoku engine — see sudoku.h.
 *
 * Generation is randomized backtracking: fill a full grid, then remove clues one
 * at a time while exactly one solution remains. The solution counter is a
 * bitmask backtracker with a most-constrained-cell heuristic, which is plenty
 * fast for a 9x9 (single-digit milliseconds on the ESP32-S31, microseconds on a
 * PC) and keeps the UI thread free of a task.
 */
#include "sudoku.h"

#include <string.h>

#define ALL_DIGITS 0x3FEu /* bits 1..9 */

static uint32_t NextRandom(uint32_t* state) {
    uint32_t x = *state;
    if (x == 0) x = 1;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static uint32_t RandomBelow(uint32_t* state, uint32_t bound) {
    return bound == 0 ? 0 : NextRandom(state) % bound;
}

int32_t SudokuClueTarget(int32_t level) {
    if (level == SUDOKU_EASY) return 38;
    if (level == SUDOKU_MEDIUM) return 30;
    return 26;
}

const char* SudokuLevelName(int32_t level) {
    if (level == SUDOKU_EASY) return "Easy";
    if (level == SUDOKU_MEDIUM) return "Medium";
    return "Hard";
}

static void BuildMasks(const uint8_t* cells, uint16_t* rows, uint16_t* cols, uint16_t* boxes) {
    for (int32_t i = 0; i < 9; ++i) {
        rows[i] = 0;
        cols[i] = 0;
        boxes[i] = 0;
    }
    for (int32_t cell = 0; cell < 81; ++cell) {
        uint8_t d = cells[cell];
        if (d == 0) continue;
        uint16_t bit = (uint16_t)(1u << d);
        rows[cell / 9] |= bit;
        cols[cell % 9] |= bit;
        boxes[(cell / 27) * 3 + (cell % 9) / 3] |= bit;
    }
}

/* Most-constrained empty cell; returns -1 when the grid is full and 81 when the
 * position is already contradictory. */
static int32_t PickCell(const uint8_t* cells, const uint16_t* rows, const uint16_t* cols,
                        const uint16_t* boxes, uint16_t* allowed_out) {
    int32_t best = -1;
    int32_t best_count = 10;
    uint16_t best_allowed = 0;
    for (int32_t cell = 0; cell < 81; ++cell) {
        if (cells[cell] != 0) continue;
        uint16_t used = (uint16_t)(rows[cell / 9] | cols[cell % 9] |
                                   boxes[(cell / 27) * 3 + (cell % 9) / 3]);
        uint16_t allowed = (uint16_t)(ALL_DIGITS & ~used);
        int32_t count = 0;
        for (int32_t d = 1; d <= 9; ++d) {
            if (allowed & (1u << d)) ++count;
        }
        if (count == 0) return 81;
        if (count < best_count) {
            best = cell;
            best_count = count;
            best_allowed = allowed;
            if (count == 1) break;
        }
    }
    if (allowed_out != NULL) *allowed_out = best_allowed;
    return best;
}

static int32_t CountRecursive(uint8_t* cells, uint16_t* rows, uint16_t* cols, uint16_t* boxes,
                              int32_t limit) {
    uint16_t allowed = 0;
    int32_t cell = PickCell(cells, rows, cols, boxes, &allowed);
    if (cell == 81) return 0;
    if (cell < 0) return 1;

    int32_t row = cell / 9;
    int32_t col = cell % 9;
    int32_t box = (cell / 27) * 3 + (cell % 9) / 3;
    int32_t found = 0;
    for (int32_t d = 1; d <= 9 && found < limit; ++d) {
        uint16_t bit = (uint16_t)(1u << d);
        if ((allowed & bit) == 0) continue;
        cells[cell] = (uint8_t)d;
        rows[row] |= bit;
        cols[col] |= bit;
        boxes[box] |= bit;
        found += CountRecursive(cells, rows, cols, boxes, limit - found);
        cells[cell] = 0;
        rows[row] &= (uint16_t)~bit;
        cols[col] &= (uint16_t)~bit;
        boxes[box] &= (uint16_t)~bit;
    }
    return found;
}

int32_t SudokuCountSolutions(const uint8_t cells[SUDOKU_CELLS], int32_t limit) {
    if (limit < 1) return 0;
    uint8_t work[SUDOKU_CELLS];
    memcpy(work, cells, sizeof(work));
    uint16_t rows[9], cols[9], boxes[9];
    BuildMasks(work, rows, cols, boxes);
    return CountRecursive(work, rows, cols, boxes, limit);
}

static bool SolveRecursive(uint8_t* cells, uint16_t* rows, uint16_t* cols, uint16_t* boxes) {
    uint16_t allowed = 0;
    int32_t cell = PickCell(cells, rows, cols, boxes, &allowed);
    if (cell == 81) return false;
    if (cell < 0) return true;

    int32_t row = cell / 9;
    int32_t col = cell % 9;
    int32_t box = (cell / 27) * 3 + (cell % 9) / 3;
    for (int32_t d = 1; d <= 9; ++d) {
        uint16_t bit = (uint16_t)(1u << d);
        if ((allowed & bit) == 0) continue;
        cells[cell] = (uint8_t)d;
        rows[row] |= bit;
        cols[col] |= bit;
        boxes[box] |= bit;
        if (SolveRecursive(cells, rows, cols, boxes)) return true;
        cells[cell] = 0;
        rows[row] &= (uint16_t)~bit;
        cols[col] &= (uint16_t)~bit;
        boxes[box] &= (uint16_t)~bit;
    }
    return false;
}

bool SudokuSolve(const uint8_t cells[SUDOKU_CELLS], uint8_t out[SUDOKU_CELLS]) {
    uint8_t work[SUDOKU_CELLS];
    memcpy(work, cells, sizeof(work));
    uint16_t rows[9], cols[9], boxes[9];
    BuildMasks(work, rows, cols, boxes);
    for (int32_t cell = 0; cell < 81; ++cell) {
        if (cells[cell] > 9) return false;
    }
    if (!SolveRecursive(work, rows, cols, boxes)) return false;
    if (out != NULL) memcpy(out, work, sizeof(work));
    return true;
}

bool SudokuValidSolution(const uint8_t cells[SUDOKU_CELLS]) {
    for (int32_t i = 0; i < 9; ++i) {
        uint16_t row = 0;
        uint16_t col = 0;
        uint16_t box = 0;
        for (int32_t j = 0; j < 9; ++j) {
            uint8_t r = cells[i * 9 + j];
            uint8_t c = cells[j * 9 + i];
            uint8_t b = cells[(i / 3) * 27 + (i % 3) * 3 + (j / 3) * 9 + (j % 3)];
            if (r < 1 || r > 9 || c < 1 || c > 9 || b < 1 || b > 9) return false;
            row |= (uint16_t)(1u << r);
            col |= (uint16_t)(1u << c);
            box |= (uint16_t)(1u << b);
        }
        if (row != ALL_DIGITS || col != ALL_DIGITS || box != ALL_DIGITS) return false;
    }
    return true;
}

/* Sequential fill with shuffled candidates; used to make the full solution. */
static bool FillRecursive(uint8_t* cells, uint16_t* rows, uint16_t* cols, uint16_t* boxes,
                          int32_t start, uint32_t* rng) {
    int32_t cell = -1;
    for (int32_t i = start; i < 81; ++i) {
        if (cells[i] == 0) {
            cell = i;
            break;
        }
    }
    if (cell < 0) return true;

    uint16_t used = (uint16_t)(rows[cell / 9] | cols[cell % 9] |
                               boxes[(cell / 27) * 3 + (cell % 9) / 3]);
    uint16_t allowed = (uint16_t)(ALL_DIGITS & ~used);
    uint8_t order[9];
    int32_t n = 0;
    for (int32_t d = 1; d <= 9; ++d) {
        if (allowed & (1u << d)) order[n++] = (uint8_t)d;
    }
    for (int32_t i = n - 1; i > 0; --i) {
        int32_t j = (int32_t)RandomBelow(rng, (uint32_t)(i + 1));
        uint8_t tmp = order[i];
        order[i] = order[j];
        order[j] = tmp;
    }

    int32_t row = cell / 9;
    int32_t col = cell % 9;
    int32_t box = (cell / 27) * 3 + (cell % 9) / 3;
    for (int32_t i = 0; i < n; ++i) {
        uint16_t bit = (uint16_t)(1u << order[i]);
        cells[cell] = order[i];
        rows[row] |= bit;
        cols[col] |= bit;
        boxes[box] |= bit;
        if (FillRecursive(cells, rows, cols, boxes, cell + 1, rng)) return true;
        cells[cell] = 0;
        rows[row] &= (uint16_t)~bit;
        cols[col] &= (uint16_t)~bit;
        boxes[box] &= (uint16_t)~bit;
    }
    return false;
}

bool SudokuGenerate(sudoku_game* game, int32_t level, uint32_t seed) {
    if (game == NULL) return false;
    if (level < SUDOKU_EASY || level > SUDOKU_HARD) level = SUDOKU_EASY;
    if (seed == 0) seed = 1;
    uint32_t rng = seed;

    memset(game, 0, sizeof(*game));
    uint16_t rows[9], cols[9], boxes[9];
    bool filled = false;
    for (int32_t attempt = 0; attempt < 4 && !filled; ++attempt) {
        memset(rows, 0, sizeof(rows));
        memset(cols, 0, sizeof(cols));
        memset(boxes, 0, sizeof(boxes));
        memset(game->solution, 0, sizeof(game->solution));
        filled = FillRecursive(game->solution, rows, cols, boxes, 0, &rng);
    }
    if (!filled) return false;

    /* Start from the full grid and remove clues while the solution stays unique. */
    memcpy(game->givens, game->solution, sizeof(game->givens));
    int32_t target = SudokuClueTarget(level);
    int32_t clues = 81;

    uint8_t order[81];
    for (int32_t i = 0; i < 81; ++i) order[i] = (uint8_t)i;
    for (int32_t pass = 0; pass < 3 && clues > target; ++pass) {
        for (int32_t i = 80; i > 0; --i) {
            int32_t j = (int32_t)RandomBelow(&rng, (uint32_t)(i + 1));
            uint8_t tmp = order[i];
            order[i] = order[j];
            order[j] = tmp;
        }
        int32_t removed = 0;
        for (int32_t i = 0; i < 81 && clues > target; ++i) {
            int32_t cell = order[i];
            if (game->givens[cell] == 0) continue;
            uint8_t keep = game->givens[cell];
            game->givens[cell] = 0;
            if (SudokuCountSolutions(game->givens, 2) != 1) {
                game->givens[cell] = keep;
                continue;
            }
            --clues;
            ++removed;
        }
        if (removed == 0) break;
    }

    game->clues = (uint8_t)clues;
    game->difficulty = (uint8_t)level;
    memcpy(game->values, game->givens, sizeof(game->values));
    return SudokuCountSolutions(game->givens, 2) == 1;
}

bool SudokuLoad(sudoku_game* game, const uint8_t givens[SUDOKU_CELLS],
                const uint8_t values[SUDOKU_CELLS], int32_t level) {
    if (game == NULL || givens == NULL || values == NULL) return false;
    if (level < SUDOKU_EASY || level > SUDOKU_HARD) level = SUDOKU_EASY;
    memset(game, 0, sizeof(*game));
    memcpy(game->givens, givens, SUDOKU_CELLS);
    memcpy(game->values, values, SUDOKU_CELLS);
    game->difficulty = (uint8_t)level;
    for (int32_t i = 0; i < 81; ++i) {
        if (game->givens[i] != 0) {
            ++game->clues;
            game->values[i] = game->givens[i]; /* a save cannot alter a given */
        }
        if (game->values[i] != 0 && game->givens[i] == 0) {
            /* user value must stay a legal digit */
            if (game->values[i] > 9) return false;
        }
    }
    if (!SudokuSolve(game->givens, game->solution)) return false;
    return true;
}

void SudokuConflicts(const sudoku_game* game, uint8_t marks[SUDOKU_CELLS]) {
    memset(marks, 0, SUDOKU_CELLS);
    for (int32_t cell = 0; cell < 81; ++cell) {
        uint8_t d = game->values[cell];
        if (d == 0) continue;
        int32_t row = cell / 9;
        int32_t col = cell % 9;
        int32_t box = (cell / 27) * 3 + (cell % 9) / 3;
        for (int32_t other = 0; other < 81; ++other) {
            if (other == cell || game->values[other] != d) continue;
            bool same_row = other / 9 == row;
            bool same_col = other % 9 == col;
            bool same_box = (other / 27) * 3 + (other % 9) / 3 == box;
            if (same_row || same_col || same_box) {
                marks[cell] = 1;
                marks[other] = 1;
            }
        }
    }
}

int32_t SudokuWrong(const sudoku_game* game, uint8_t marks[SUDOKU_CELLS]) {
    memset(marks, 0, SUDOKU_CELLS);
    int32_t wrong = 0;
    for (int32_t cell = 0; cell < 81; ++cell) {
        uint8_t d = game->values[cell];
        if (d != 0 && d != game->solution[cell]) {
            marks[cell] = 1;
            ++wrong;
        }
    }
    return wrong;
}

bool SudokuComplete(const sudoku_game* game) {
    return memcmp(game->values, game->solution, SUDOKU_CELLS) == 0;
}

bool SudokuGiven(const sudoku_game* game, int32_t cell) {
    return cell >= 0 && cell < 81 && game->givens[cell] != 0;
}

bool SudokuSet(sudoku_game* game, int32_t cell, int32_t digit) {
    if (game == NULL || cell < 0 || cell >= 81) return false;
    if (digit < 0 || digit > 9) return false;
    if (game->givens[cell] != 0) return false;
    game->values[cell] = (uint8_t)digit;
    return true;
}
