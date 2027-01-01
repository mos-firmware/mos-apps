/*
 * Sudoku engine: a generator with a unique-solution check, a solver, and the
 * small amount of state the UI needs. No libc, no allocation, deterministic for
 * a given seed (tests rely on that).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SUDOKU_CELLS 81
#define SUDOKU_LEVELS 3

typedef enum {
    SUDOKU_EASY = 0,
    SUDOKU_MEDIUM = 1,
    SUDOKU_HARD = 2,
} sudoku_level_t;

typedef struct {
    uint8_t givens[SUDOKU_CELLS];    /* the puzzle: 0 or 1..9, never edited */
    uint8_t values[SUDOKU_CELLS];    /* what is on the board now */
    uint8_t solution[SUDOKU_CELLS];  /* the one solution */
    uint8_t difficulty;              /* sudoku_level_t */
    uint8_t clues;                   /* givens count */
} sudoku_game;

/* Clue counts: ~38 / ~30 / ~26. */
int32_t SudokuClueTarget(int32_t level);
const char* SudokuLevelName(int32_t level);

/* Generate a puzzle with a unique solution. seed 0 is replaced by 1. */
bool SudokuGenerate(sudoku_game* game, int32_t level, uint32_t seed);

/* Rebuild a game from stored givens/values (solution recomputed). */
bool SudokuLoad(sudoku_game* game, const uint8_t givens[SUDOKU_CELLS],
                const uint8_t values[SUDOKU_CELLS], int32_t level);

/* Count solutions, stopping at `limit`. Returns 0, 1 .. limit. */
int32_t SudokuCountSolutions(const uint8_t cells[SUDOKU_CELLS], int32_t limit);

/* Solve any position with a unique solution; false when there is none. */
bool SudokuSolve(const uint8_t cells[SUDOKU_CELLS], uint8_t out[SUDOKU_CELLS]);

/* Every row, column and box holds 1..9 exactly once. */
bool SudokuValidSolution(const uint8_t cells[SUDOKU_CELLS]);

/* 1 where a filled cell repeats a digit in its row, column or box. */
void SudokuConflicts(const sudoku_game* game, uint8_t marks[SUDOKU_CELLS]);

/* 1 where a value disagrees with the solution; returns the count. */
int32_t SudokuWrong(const sudoku_game* game, uint8_t marks[SUDOKU_CELLS]);

bool SudokuComplete(const sudoku_game* game);
bool SudokuGiven(const sudoku_game* game, int32_t cell);

/* Place a digit (0 erases). Givens cannot be changed. */
bool SudokuSet(sudoku_game* game, int32_t cell, int32_t digit);
