/*
 * Chess rules for the Mos puzzle app — small, complete enough to police a
 * puzzle solution and nothing more.
 *
 * White pieces are uppercase, black lowercase, 0 is an empty square.
 * Squares are 0 = a1 .. 63 = h8. There is no search, no evaluation and no
 * engine: the app only asks "is this exact move legal?" and applies the
 * opponent's scripted reply.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    CHESS_WHITE = 0,
    CHESS_BLACK = 1,
};

enum {
    CASTLE_WK = 1,
    CASTLE_WQ = 2,
    CASTLE_BK = 4,
    CASTLE_BQ = 8,
};

typedef struct {
    uint8_t board[64];
    uint8_t side;      /* CHESS_WHITE / CHESS_BLACK, side to move */
    uint8_t castling;  /* CASTLE_* bits */
    int8_t ep;         /* en-passant target square, -1 when none */
    uint16_t halfmove;
    uint16_t fullmove;
} chess_pos;

typedef struct {
    uint8_t from;
    uint8_t to;
    uint8_t promo;     /* 'q' 'r' 'b' 'n' (lowercase) or 0 */
} chess_move;

#define CHESS_MAX_MOVES 256

/* Parse a FEN. Returns false on a malformed or impossible position. */
bool chess_from_fen(chess_pos* pos, const char* fen);

/* Write a FEN back out (used by tests; useful for debugging). */
bool chess_to_fen(const chess_pos* pos, char* out, int32_t cap);

/* Is there any legal move from -> to for the side to move? */
bool chess_legal(const chess_pos* pos, uint8_t from, uint8_t to);

/* Apply a UCI move ("e2e4", "e7e8q"). False if the move is not legal. */
bool chess_play_uci(chess_pos* pos, const char* uci);

/* All legal moves for the side to move; returns the count written. */
int32_t chess_legal_moves(const chess_pos* pos, chess_move* out, int32_t max);

bool chess_in_check(const chess_pos* pos, uint8_t side);
bool chess_has_legal_move(chess_pos* pos);
bool chess_is_mate(chess_pos* pos);
bool chess_is_stalemate(chess_pos* pos);

/* "e2" -> 12, "h8" -> 63; -1 when the text is not a square. */
int32_t chess_parse_square(const char* text);
void chess_square_name(int32_t square, char out[3]);
