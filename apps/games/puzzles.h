/*
 * Bundled chess puzzles (generated data lives in puzzles.c).
 */
#pragma once
#include <stdint.h>

typedef struct {
    const char* id;      /* Lichess puzzle id, for provenance */
    const char* fen;     /* position before the opponent's last move */
    const char* setup;   /* the opponent's move that leads into the puzzle */
    const char* moves;   /* solution plies, solver first, UCI, space separated */
    int16_t rating;      /* Lichess puzzle rating */
    uint8_t mate;        /* 1 = mate in 1, 2 = mate in 2 */
} puzzle_def_t;

int32_t PuzzleCount(void);
const puzzle_def_t* PuzzleAt(int32_t index);
