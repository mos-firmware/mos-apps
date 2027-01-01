/*
 * Screen geometry and hit-testing for the games app.
 *
 * Pure arithmetic: the host tests drive taps through these functions, and the
 * drawing code uses the same rects, so a hit box cannot drift from what is
 * painted. Portrait targets the 684x1216 panel; landscape targets 800x524
 * (800x480 drawable). Layouts pick portrait or landscape from the height.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "mos_api.h"
#include "solitaire.h"

enum {
    CHESS_BTN_HINT = 0,
    CHESS_BTN_RETRY,
    CHESS_BTN_REVEAL,
    CHESS_BTN_FLIP,
    CHESS_BTN_NEXT,
    CHESS_BTN_MENU,
    CHESS_BTN_COUNT,
};

enum {
    SUDOKU_KEY_1 = 0,
    SUDOKU_KEY_9 = 8,
    SUDOKU_KEY_ERASE = 9,
    SUDOKU_KEY_COUNT = 10,
};

enum {
    SUDOKU_ACT_UNDO = 0,
    SUDOKU_ACT_CHECK,
    SUDOKU_ACT_SOLVE,
    SUDOKU_ACT_NEW,
    SUDOKU_ACT_MENU,
    SUDOKU_ACT_COUNT,
};

enum {
    SNAKE_BTN_UP = 0,
    SNAKE_BTN_DOWN,
    SNAKE_BTN_LEFT,
    SNAKE_BTN_RIGHT,
    SNAKE_BTN_NEW,
    SNAKE_BTN_MENU,
    SNAKE_BTN_COUNT,
};

enum {
    PONG_BTN_UP = 0,
    PONG_BTN_DOWN,
    PONG_BTN_STEP,
    PONG_BTN_NEW,
    PONG_BTN_MENU,
    PONG_BTN_COUNT,
};

enum {
    CHASE_BTN_UP = 0,
    CHASE_BTN_DOWN,
    CHASE_BTN_LEFT,
    CHASE_BTN_RIGHT,
    CHASE_BTN_NEW,
    CHASE_BTN_MENU,
    CHASE_BTN_COUNT,
};

enum {
    SWARM_BTN_LEFT = 0,
    SWARM_BTN_FIRE,
    SWARM_BTN_RIGHT,
    SWARM_BTN_NEW,
    SWARM_BTN_MENU,
    SWARM_BTN_COUNT,
};

enum {
    SOL_BTN_NEW = 0,
    SOL_BTN_MENU,
    SOL_BTN_COUNT,
};

enum {
    MINES_BTN_FLAG = 0,
    MINES_BTN_NEW,
    MINES_BTN_MENU,
    MINES_BTN_COUNT,
};

#define ARCADE_ROWS 3

typedef struct {
    mos_rect_t rows[6];
    mos_rect_t setting;
    mos_rect_t footer;
} menu_layout_t;

typedef struct {
    mos_rect_t rows[ARCADE_ROWS];
    mos_rect_t back;
} arcade_layout_t;

typedef struct {
    mos_rect_t board;
    int32_t cell;
    mos_rect_t status;
    mos_rect_t buttons[CHESS_BTN_COUNT];
} chess_layout_t;

typedef struct {
    mos_rect_t grid;
    int32_t cell;
    mos_rect_t status;
    mos_rect_t keys[SUDOKU_KEY_COUNT];
    mos_rect_t actions[SUDOKU_ACT_COUNT];
} sudoku_layout_t;

typedef struct {
    mos_rect_t rows[3];
    mos_rect_t cancel;
} sudoku_new_layout_t;

typedef struct {
    mos_rect_t board;
    int32_t cell;
    mos_rect_t score;
    mos_rect_t buttons[SNAKE_BTN_COUNT];
} snake_layout_t;

typedef struct {
    mos_rect_t board;
    int32_t cell;
    mos_rect_t score;
    mos_rect_t buttons[PONG_BTN_COUNT];
} pong_layout_t;

typedef struct {
    mos_rect_t board;
    int32_t cell;
    mos_rect_t buttons[CHASE_BTN_COUNT];
} chase_layout_t;

typedef struct {
    mos_rect_t board;
    int32_t cell;
    mos_rect_t buttons[SWARM_BTN_COUNT];
} swarm_layout_t;

typedef struct {
    mos_rect_t stock;
    mos_rect_t waste;
    mos_rect_t foundation[SOLITAIRE_SUITS];
    mos_rect_t column[SOLITAIRE_COLS];
    int32_t card_w;
    int32_t card_h;
    int32_t tableau_top;
    int32_t card_limit_y;
    int32_t cascade;
    int32_t cover;
    mos_rect_t buttons[SOL_BTN_COUNT];
} solitaire_layout_t;

typedef struct {
    mos_rect_t grid;
    int32_t cell;
    mos_rect_t status;
    mos_rect_t buttons[MINES_BTN_COUNT];
} mines_layout_t;

void MenuLayout(int32_t width, int32_t height, menu_layout_t* out);
int32_t MenuRowAt(const menu_layout_t* layout, int32_t x, int32_t y);
bool MenuSettingAt(const menu_layout_t* layout, int32_t x, int32_t y);

void ArcadeLayout(int32_t width, int32_t height, arcade_layout_t* out);
int32_t ArcadeRowAt(const arcade_layout_t* layout, int32_t x, int32_t y);
bool ArcadeBackAt(const arcade_layout_t* layout, int32_t x, int32_t y);

void ChessLayout(int32_t width, int32_t height, chess_layout_t* out);
int32_t ChessSquareAt(const chess_layout_t* layout, int32_t x, int32_t y);
int32_t ChessButtonAt(const chess_layout_t* layout, int32_t x, int32_t y);

void SudokuLayout(int32_t width, int32_t height, sudoku_layout_t* out);
int32_t SudokuCellAt(const sudoku_layout_t* layout, int32_t x, int32_t y);
int32_t SudokuKeyAt(const sudoku_layout_t* layout, int32_t x, int32_t y);
int32_t SudokuActionAt(const sudoku_layout_t* layout, int32_t x, int32_t y);

void SudokuNewLayout(int32_t width, int32_t height, sudoku_new_layout_t* out);
int32_t SudokuNewRowAt(const sudoku_new_layout_t* layout, int32_t x, int32_t y);
bool SudokuNewCancelAt(const sudoku_new_layout_t* layout, int32_t x, int32_t y);

void SnakeLayout(int32_t width, int32_t height, snake_layout_t* out);
int32_t SnakeButtonAt(const snake_layout_t* layout, int32_t x, int32_t y);
int32_t SnakeCellAt(const snake_layout_t* layout, int32_t x, int32_t y);

void PongLayout(int32_t width, int32_t height, pong_layout_t* out);
int32_t PongButtonAt(const pong_layout_t* layout, int32_t x, int32_t y);

void ChaseLayout(int32_t width, int32_t height, chase_layout_t* out);
int32_t ChaseButtonAt(const chase_layout_t* layout, int32_t x, int32_t y);

void SwarmLayout(int32_t width, int32_t height, swarm_layout_t* out);
int32_t SwarmButtonAt(const swarm_layout_t* layout, int32_t x, int32_t y);

void SolitaireLayout(int32_t width, int32_t height, solitaire_layout_t* out);
void SolitairePileCardRect(const solitaire_game* game, const solitaire_layout_t* layout,
                           int32_t pile, int32_t index, mos_rect_t* out);
int32_t SolitairePileHit(const solitaire_game* game, const solitaire_layout_t* layout,
                         int32_t x, int32_t y, int32_t* pile_out);
int32_t SolitaireButtonAt(const solitaire_layout_t* layout, int32_t x, int32_t y);

void MinesLayout(int32_t width, int32_t height, mines_layout_t* out);
int32_t MinesCellAt(const mines_layout_t* layout, int32_t x, int32_t y);
int32_t MinesButtonAt(const mines_layout_t* layout, int32_t x, int32_t y);

bool RectContains(mos_rect_t rect, int32_t x, int32_t y);
