#include "layout.h"

#include <string.h>

#include "chase.h"
#include "mines.h"
#include "pong.h"
#include "snake.h"
#include "sudoku.h"
#include "swarm.h"

#define MARGIN 24
#define GAP 12
#define BUTTON_H 72
#define COMPACT_LIMIT 700

bool RectContains(mos_rect_t rect, int32_t x, int32_t y) {
    return x >= rect.x && x < rect.x + rect.w && y >= rect.y && y < rect.y + rect.h;
}

void MenuLayout(int32_t width, int32_t height, menu_layout_t* out) {
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 16;
        const int32_t gap_x = 12;
        const int32_t gap_y = 8;
        const int32_t top = 72;
        const int32_t row_h = 96;
        const int32_t row_w = (width - 2 * margin - gap_x) / 2;
        for (int32_t i = 0; i < 6; ++i) {
            const int32_t col = i / 3;
            const int32_t row = i % 3;
            out->rows[i] = (mos_rect_t){margin + col * (row_w + gap_x),
                                        top + row * (row_h + gap_y), row_w, row_h};
        }
        out->setting =
            (mos_rect_t){margin, top + 3 * row_h + 2 * gap_y + 8, width - 2 * margin, 44};
        out->footer = (mos_rect_t){margin, height - 30, width - 2 * margin, 24};
        return;
    }
    int32_t margin = MARGIN;
    int32_t row_w = width - 2 * margin;
    int32_t row_h = 104;
    int32_t gap = 10;
    int32_t top = 120;
    for (int32_t i = 0; i < 6; ++i) {
        out->rows[i] = (mos_rect_t){margin, top + i * (row_h + gap), row_w, row_h};
    }
    out->setting = (mos_rect_t){margin, top + 6 * (row_h + gap) + 12, row_w, 64};
    out->footer = (mos_rect_t){margin, height - 72, row_w, 48};
}

int32_t MenuRowAt(const menu_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < 6; ++i) {
        if (RectContains(layout->rows[i], x, y)) return i;
    }
    return -1;
}

bool MenuSettingAt(const menu_layout_t* layout, int32_t x, int32_t y) {
    return RectContains(layout->setting, x, y);
}

void ArcadeLayout(int32_t width, int32_t height, arcade_layout_t* out) {
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 16;
        const int32_t top = 72;
        const int32_t row_h = 78;
        const int32_t gap = 10;
        const int32_t row_w = width - 2 * margin;
        for (int32_t i = 0; i < ARCADE_ROWS; ++i) {
            out->rows[i] = (mos_rect_t){margin, top + i * (row_h + gap), row_w, row_h};
        }
        out->back = (mos_rect_t){margin, height - 12 - 64, row_w, 64};
        return;
    }
    const int32_t margin = MARGIN;
    const int32_t top = 140;
    const int32_t row_h = 104;
    const int32_t gap = 14;
    const int32_t row_w = width - 2 * margin;
    for (int32_t i = 0; i < ARCADE_ROWS; ++i) {
        out->rows[i] = (mos_rect_t){margin, top + i * (row_h + gap), row_w, row_h};
    }
    out->back = (mos_rect_t){margin, height - margin - BUTTON_H, row_w, BUTTON_H};
}

int32_t ArcadeRowAt(const arcade_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < ARCADE_ROWS; ++i) {
        if (RectContains(layout->rows[i], x, y)) return i;
    }
    return -1;
}

bool ArcadeBackAt(const arcade_layout_t* layout, int32_t x, int32_t y) {
    return RectContains(layout->back, x, y);
}

void ChessLayout(int32_t width, int32_t height, chess_layout_t* out) {
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 16;
        const int32_t top = 68;
        int32_t side = height - top - 8;
        const int32_t max_panel = width - 2 * margin - 16 - 280;
        if (side > max_panel) side = max_panel;
        if (side < 240) side = 240;
        int32_t cell = side / 8;
        if (cell < 30) cell = 30;
        side = cell * 8;
        out->board = (mos_rect_t){margin, top, side, side};
        out->cell = cell;
        const int32_t panel_x = margin + side + 16;
        const int32_t panel_w = width - panel_x - margin;
        out->status = (mos_rect_t){panel_x, top, panel_w, 96};
        const int32_t button_gap = 10;
        const int32_t button_w = (panel_w - button_gap) / 2;
        const int32_t button_h = 76;
        const int32_t button_top = top + 96 + 8;
        for (int32_t i = 0; i < CHESS_BTN_COUNT; ++i) {
            const int32_t col = i % 2;
            const int32_t row = i / 2;
            out->buttons[i] =
                (mos_rect_t){panel_x + col * (button_w + button_gap),
                             button_top + row * (button_h + button_gap), button_w, button_h};
        }
        return;
    }
    int32_t margin = MARGIN;
    int32_t side = width - 2 * margin;
    int32_t max_side = height - 520;
    if (side > max_side) side = max_side;
    if (side < 240) side = 240;
    int32_t cell = side / 8;
    side = cell * 8;
    int32_t board_x = (width - side) / 2;
    int32_t board_y = 100;

    out->board = (mos_rect_t){board_x, board_y, side, side};
    out->cell = cell;
    out->status = (mos_rect_t){margin, board_y + side + 18, width - 2 * margin, 96};

    int32_t button_w = (width - 2 * margin - 2 * GAP) / 3;
    int32_t top = height - margin - 2 * BUTTON_H - GAP;
    for (int32_t i = 0; i < 3; ++i) {
        out->buttons[i] = (mos_rect_t){margin + i * (button_w + GAP), top, button_w, BUTTON_H};
        out->buttons[i + 3] =
            (mos_rect_t){margin + i * (button_w + GAP), top + BUTTON_H + GAP, button_w, BUTTON_H};
    }
}

int32_t ChessSquareAt(const chess_layout_t* layout, int32_t x, int32_t y) {
    if (!RectContains(layout->board, x, y)) return -1;
    int32_t col = (x - layout->board.x) / layout->cell;
    int32_t row = (y - layout->board.y) / layout->cell;
    if (col < 0 || col > 7 || row < 0 || row > 7) return -1;
    return (7 - row) * 8 + col;
}

int32_t ChessButtonAt(const chess_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < CHESS_BTN_COUNT; ++i) {
        if (RectContains(layout->buttons[i], x, y)) return i;
    }
    return -1;
}

void SudokuLayout(int32_t width, int32_t height, sudoku_layout_t* out) {
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 16;
        const int32_t top = 68;
        int32_t cell = (height - top - 8) / 9;
        const int32_t max_side = width - 2 * margin - 16 - 300;
        int32_t by_width = max_side / 9;
        if (cell > by_width) cell = by_width;
        if (cell < 24) cell = 24;
        const int32_t side = cell * 9;
        out->grid = (mos_rect_t){margin, top, side, side};
        out->cell = cell;
        const int32_t panel_x = margin + side + 16;
        const int32_t panel_w = width - panel_x - margin;
        out->status = (mos_rect_t){panel_x, top, panel_w, 50};
        const int32_t key_gap = 4;
        const int32_t key_w = (panel_w - 4 * key_gap) / 5;
        const int32_t key_h = 52;
        const int32_t key_y = top + 56;
        for (int32_t i = 0; i < SUDOKU_KEY_COUNT; ++i) {
            const int32_t col = i % 5;
            const int32_t row = i / 5;
            out->keys[i] = (mos_rect_t){panel_x + col * (key_w + key_gap),
                                        key_y + row * (key_h + 6), key_w, key_h};
        }
        const int32_t act_gap = 8;
        const int32_t act_w = (panel_w - act_gap) / 2;
        const int32_t act_h = 52;
        const int32_t act_y = key_y + 2 * key_h + 6 + 10;
        for (int32_t i = 0; i < SUDOKU_ACT_COUNT; ++i) {
            const int32_t col = i % 2;
            const int32_t row = i / 2;
            out->actions[i] = (mos_rect_t){panel_x + col * (act_w + act_gap),
                                           act_y + row * (act_h + 6), act_w, act_h};
        }
        return;
    }
    int32_t margin = MARGIN;
    int32_t side = width - 2 * margin;
    int32_t max_side = height - 580;
    if (side > max_side) side = max_side;
    if (side < 270) side = 270;
    int32_t cell = side / 9;
    side = cell * 9;
    int32_t grid_x = (width - side) / 2;
    int32_t grid_y = 100;

    out->grid = (mos_rect_t){grid_x, grid_y, side, side};
    out->cell = cell;

    int32_t key_w = (width - 2 * margin - 9 * 4) / 10;
    int32_t key_y = grid_y + side + 24;
    for (int32_t i = 0; i < SUDOKU_KEY_COUNT; ++i) {
        out->keys[i] = (mos_rect_t){margin + i * (key_w + 4), key_y, key_w, 76};
    }

    int32_t act_w = (width - 2 * margin - 2 * GAP) / 3;
    int32_t act_top = height - margin - 2 * BUTTON_H - GAP;
    for (int32_t i = 0; i < 3; ++i) {
        out->actions[i] = (mos_rect_t){margin + i * (act_w + GAP), act_top, act_w, BUTTON_H};
    }
    for (int32_t i = 3; i < SUDOKU_ACT_COUNT; ++i) {
        out->actions[i] = (mos_rect_t){margin + (i - 3) * (act_w + GAP), act_top + BUTTON_H + GAP,
                                       act_w, BUTTON_H};
    }
    out->status = (mos_rect_t){margin, key_y + 76 + 18, width - 2 * margin, 60};
}

int32_t SudokuCellAt(const sudoku_layout_t* layout, int32_t x, int32_t y) {
    if (!RectContains(layout->grid, x, y)) return -1;
    int32_t col = (x - layout->grid.x) / layout->cell;
    int32_t row = (y - layout->grid.y) / layout->cell;
    if (col < 0 || col > 8 || row < 0 || row > 8) return -1;
    return row * 9 + col;
}

int32_t SudokuKeyAt(const sudoku_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < SUDOKU_KEY_COUNT; ++i) {
        if (RectContains(layout->keys[i], x, y)) return i;
    }
    return -1;
}

int32_t SudokuActionAt(const sudoku_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < SUDOKU_ACT_COUNT; ++i) {
        if (RectContains(layout->actions[i], x, y)) return i;
    }
    return -1;
}

void SudokuNewLayout(int32_t width, int32_t height, sudoku_new_layout_t* out) {
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 16;
        const int32_t row_w = width - 2 * margin;
        const int32_t row_h = 88;
        const int32_t gap = 8;
        const int32_t top = 76;
        for (int32_t i = 0; i < SUDOKU_LEVELS; ++i) {
            out->rows[i] = (mos_rect_t){margin, top + i * (row_h + gap), row_w, row_h};
        }
        out->cancel = (mos_rect_t){margin, height - 12 - 64, row_w, 64};
        return;
    }
    int32_t margin = MARGIN;
    int32_t row_w = width - 2 * margin;
    int32_t row_h = 104;
    int32_t top = 220;
    for (int32_t i = 0; i < SUDOKU_LEVELS; ++i) {
        out->rows[i] = (mos_rect_t){margin, top + i * (row_h + 18), row_w, row_h};
    }
    out->cancel = (mos_rect_t){margin, height - margin - BUTTON_H, row_w, BUTTON_H};
}

int32_t SudokuNewRowAt(const sudoku_new_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < SUDOKU_LEVELS; ++i) {
        if (RectContains(layout->rows[i], x, y)) return i;
    }
    return -1;
}

bool SudokuNewCancelAt(const sudoku_new_layout_t* layout, int32_t x, int32_t y) {
    return RectContains(layout->cancel, x, y);
}

void SnakeLayout(int32_t width, int32_t height, snake_layout_t* out) {
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 16;
        const int32_t top = 68;
        int32_t cell = (height - top - 8) / SNAKE_ROWS;
        const int32_t panel_min = 300;
        const int32_t max_cell_w = (width - 2 * margin - 16 - panel_min) / SNAKE_COLS;
        if (cell > max_cell_w) cell = max_cell_w;
        if (cell < 12) cell = 12;
        const int32_t side = cell * SNAKE_COLS;
        out->board = (mos_rect_t){margin, top, side, side};
        out->cell = cell;
        const int32_t panel_x = margin + side + 16;
        const int32_t panel_w = width - panel_x - margin;
        out->score = (mos_rect_t){panel_x, top, panel_w, 40};
        const int32_t pad = 76;
        const int32_t gap = 6;
        const int32_t total = 3 * pad + 2 * gap;
        const int32_t pad_left = panel_x + (panel_w - total) / 2;
        const int32_t pad_top = top + 52;
        out->buttons[SNAKE_BTN_UP] =
            (mos_rect_t){pad_left + pad + gap, pad_top, pad, pad};
        out->buttons[SNAKE_BTN_LEFT] =
            (mos_rect_t){pad_left, pad_top + pad + gap, pad, pad};
        out->buttons[SNAKE_BTN_RIGHT] =
            (mos_rect_t){pad_left + 2 * (pad + gap), pad_top + pad + gap, pad, pad};
        out->buttons[SNAKE_BTN_DOWN] =
            (mos_rect_t){pad_left + pad + gap, pad_top + 2 * (pad + gap), pad, pad};
        const int32_t button_h = 64;
        const int32_t button_w = (panel_w - GAP) / 2;
        const int32_t button_y = height - 12 - button_h;
        out->buttons[SNAKE_BTN_NEW] = (mos_rect_t){panel_x, button_y, button_w, button_h};
        out->buttons[SNAKE_BTN_MENU] =
            (mos_rect_t){panel_x + button_w + GAP, button_y, button_w, button_h};
        return;
    }
    int32_t margin = MARGIN;
    int32_t max_side = height - 560;
    if (max_side < 240) max_side = 240;
    int32_t side = width - 2 * margin;
    if (side > max_side) side = max_side;
    int32_t cell = side / SNAKE_COLS;
    if (cell < 12) cell = 12;
    side = cell * SNAKE_COLS;
    int32_t board_x = (width - side) / 2;
    int32_t board_y = 112;

    out->board = (mos_rect_t){board_x, board_y, side, side};
    out->cell = cell;
    int32_t board_bottom = board_y + side;
    out->score = (mos_rect_t){margin, board_bottom + 14, width - 2 * margin, 36};

    int32_t pad = 88;
    int32_t gap = 6;
    int32_t total = 3 * pad + 2 * gap;
    int32_t pad_left = (width - total) / 2;
    int32_t pad_top = board_bottom + 62;
    out->buttons[SNAKE_BTN_UP] =
        (mos_rect_t){pad_left + pad + gap, pad_top, pad, pad};
    out->buttons[SNAKE_BTN_LEFT] =
        (mos_rect_t){pad_left, pad_top + pad + gap, pad, pad};
    out->buttons[SNAKE_BTN_RIGHT] =
        (mos_rect_t){pad_left + 2 * (pad + gap), pad_top + pad + gap, pad, pad};
    out->buttons[SNAKE_BTN_DOWN] =
        (mos_rect_t){pad_left + pad + gap, pad_top + 2 * (pad + gap), pad, pad};

    int32_t button_h = 72;
    int32_t button_w = (width - 2 * margin - GAP) / 2;
    int32_t button_y = height - margin - button_h;
    out->buttons[SNAKE_BTN_NEW] = (mos_rect_t){margin, button_y, button_w, button_h};
    out->buttons[SNAKE_BTN_MENU] =
        (mos_rect_t){margin + button_w + GAP, button_y, button_w, button_h};
}

int32_t SnakeButtonAt(const snake_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < SNAKE_BTN_COUNT; ++i) {
        if (RectContains(layout->buttons[i], x, y)) return i;
    }
    return -1;
}

int32_t SnakeCellAt(const snake_layout_t* layout, int32_t x, int32_t y) {
    if (layout->cell <= 0 || !RectContains(layout->board, x, y)) return -1;
    int32_t col = (x - layout->board.x) / layout->cell;
    int32_t row = (y - layout->board.y) / layout->cell;
    if (col < 0 || col >= SNAKE_COLS || row < 0 || row >= SNAKE_ROWS) return -1;
    return row * SNAKE_COLS + col;
}

void PongLayout(int32_t width, int32_t height, pong_layout_t* out) {
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 16;
        const int32_t top = 68;
        const int32_t right_w = 224;
        const int32_t gap = 16;
        int32_t cell = (width - 2 * margin - right_w - gap) / PONG_COLS;
        const int32_t max_h = (height - top - 8) / PONG_ROWS;
        if (cell > max_h) cell = max_h;
        if (cell < 12) cell = 12;
        const int32_t board_w = cell * PONG_COLS;
        const int32_t board_h = cell * PONG_ROWS;
        out->board = (mos_rect_t){margin, top, board_w, board_h};
        out->cell = cell;
        const int32_t panel_x = width - margin - right_w;
        out->score = (mos_rect_t){panel_x, top, right_w, 40};
        const int32_t bh = 60;
        out->buttons[PONG_BTN_UP] = (mos_rect_t){panel_x, top + 48, right_w, bh};
        out->buttons[PONG_BTN_DOWN] =
            (mos_rect_t){panel_x, top + 48 + bh + 8, right_w, bh};
        out->buttons[PONG_BTN_STEP] =
            (mos_rect_t){panel_x, top + 48 + 2 * (bh + 8), right_w, 68};
        const int32_t half = (right_w - GAP) / 2;
        const int32_t footer_y = height - 12 - bh;
        out->buttons[PONG_BTN_NEW] = (mos_rect_t){panel_x, footer_y, half, bh};
        out->buttons[PONG_BTN_MENU] =
            (mos_rect_t){panel_x + half + GAP, footer_y, right_w - half - GAP, bh};
        return;
    }
    int32_t margin = MARGIN;
    int32_t cell = (width - 2 * margin) / PONG_COLS;
    if (cell < 12) cell = 12;
    int32_t board_w = cell * PONG_COLS;
    int32_t board_h = cell * PONG_ROWS;
    out->board = (mos_rect_t){(width - board_w) / 2, 112, board_w, board_h};
    out->cell = cell;
    int32_t bottom = out->board.y + board_h;
    out->score = (mos_rect_t){margin, bottom + 12, width - 2 * margin, 36};

    int32_t button_w = (width - 2 * margin - 2 * GAP) / 3;
    int32_t button_h = 96;
    int32_t action_top = bottom + 62;
    for (int32_t i = 0; i < 3; ++i) {
        out->buttons[i] =
            (mos_rect_t){margin + i * (button_w + GAP), action_top, button_w, button_h};
    }
    int32_t footer_h = 72;
    int32_t footer_w = (width - 2 * margin - GAP) / 2;
    int32_t footer_y = height - margin - footer_h;
    out->buttons[PONG_BTN_NEW] = (mos_rect_t){margin, footer_y, footer_w, footer_h};
    out->buttons[PONG_BTN_MENU] =
        (mos_rect_t){margin + footer_w + GAP, footer_y, footer_w, footer_h};
}

int32_t PongButtonAt(const pong_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < PONG_BTN_COUNT; ++i) {
        if (RectContains(layout->buttons[i], x, y)) return i;
    }
    return -1;
}

void ChaseLayout(int32_t width, int32_t height, chase_layout_t* out) {
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 16;
        const int32_t top = 68;
        int32_t cell = (height - top - 8) / CHASE_ROWS;
        if (cell < 12) cell = 12;
        const int32_t board_w = cell * CHASE_COLS;
        const int32_t board_h = cell * CHASE_ROWS;
        out->board = (mos_rect_t){margin, top, board_w, board_h};
        out->cell = cell;
        const int32_t panel_x = margin + board_w + 16;
        const int32_t panel_w = width - panel_x - margin;
        const int32_t pad = 76;
        const int32_t gap = 6;
        const int32_t total = 3 * pad + 2 * gap;
        const int32_t pad_left = panel_x + (panel_w - total) / 2;
        const int32_t pad_top = top + 44;
        out->buttons[CHASE_BTN_UP] = (mos_rect_t){pad_left + pad + gap, pad_top, pad, pad};
        out->buttons[CHASE_BTN_LEFT] =
            (mos_rect_t){pad_left, pad_top + pad + gap, pad, pad};
        out->buttons[CHASE_BTN_RIGHT] =
            (mos_rect_t){pad_left + 2 * (pad + gap), pad_top + pad + gap, pad, pad};
        out->buttons[CHASE_BTN_DOWN] =
            (mos_rect_t){pad_left + pad + gap, pad_top + 2 * (pad + gap), pad, pad};
        const int32_t button_h = 64;
        const int32_t footer_y = height - 12 - button_h;
        const int32_t footer_w = (panel_w - GAP) / 2;
        out->buttons[CHASE_BTN_NEW] = (mos_rect_t){panel_x, footer_y, footer_w, button_h};
        out->buttons[CHASE_BTN_MENU] = (mos_rect_t){panel_x + footer_w + GAP, footer_y,
                                                    panel_w - footer_w - GAP, button_h};
        return;
    }
    int32_t margin = MARGIN;
    const int32_t pad = 80;
    const int32_t gap = 6;
    const int32_t total = 3 * pad + 2 * gap;
    const int32_t button_h = 72;
    const int32_t avail_bottom = height - margin - button_h - 12;
    int32_t cell = (width - 2 * margin) / CHASE_COLS;
    int32_t cell_h = (avail_bottom - total - 16 - 108) / CHASE_ROWS;
    if (cell > cell_h) cell = cell_h;
    if (cell < 12) cell = 12;
    int32_t board_w = cell * CHASE_COLS;
    int32_t board_h = cell * CHASE_ROWS;
    out->board = (mos_rect_t){(width - board_w) / 2, 108, board_w, board_h};
    out->cell = cell;

    int32_t pad_left = (width - total) / 2;
    int32_t pad_top = out->board.y + board_h + 16;
    out->buttons[CHASE_BTN_UP] = (mos_rect_t){pad_left + pad + gap, pad_top, pad, pad};
    out->buttons[CHASE_BTN_LEFT] =
        (mos_rect_t){pad_left, pad_top + pad + gap, pad, pad};
    out->buttons[CHASE_BTN_RIGHT] =
        (mos_rect_t){pad_left + 2 * (pad + gap), pad_top + pad + gap, pad, pad};
    out->buttons[CHASE_BTN_DOWN] =
        (mos_rect_t){pad_left + pad + gap, pad_top + 2 * (pad + gap), pad, pad};

    int32_t footer_w = (width - 2 * margin - GAP) / 2;
    int32_t footer_y = height - margin - button_h;
    out->buttons[CHASE_BTN_NEW] = (mos_rect_t){margin, footer_y, footer_w, button_h};
    out->buttons[CHASE_BTN_MENU] =
        (mos_rect_t){margin + footer_w + GAP, footer_y, footer_w, button_h};
}

int32_t ChaseButtonAt(const chase_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < CHASE_BTN_COUNT; ++i) {
        if (RectContains(layout->buttons[i], x, y)) return i;
    }
    return -1;
}

void SwarmLayout(int32_t width, int32_t height, swarm_layout_t* out) {
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 16;
        const int32_t top = 68;
        int32_t cell = (height - top - 8) / SWARM_ROWS;
        if (cell < 12) cell = 12;
        const int32_t board_w = cell * SWARM_COLS;
        const int32_t board_h = cell * SWARM_ROWS;
        out->board = (mos_rect_t){margin, top, board_w, board_h};
        out->cell = cell;
        const int32_t panel_x = margin + board_w + 16;
        const int32_t panel_w = width - panel_x - margin;
        const int32_t action_h = 76;
        const int32_t action_top = top + 52;
        const int32_t action_w = (panel_w - 2 * GAP) / 3;
        for (int32_t i = 0; i < 3; ++i) {
            out->buttons[i] =
                (mos_rect_t){panel_x + i * (action_w + GAP), action_top, action_w, action_h};
        }
        const int32_t footer_h = 64;
        const int32_t footer_y = height - 12 - footer_h;
        const int32_t footer_w = (panel_w - GAP) / 2;
        out->buttons[SWARM_BTN_NEW] =
            (mos_rect_t){panel_x, footer_y, footer_w, footer_h};
        out->buttons[SWARM_BTN_MENU] =
            (mos_rect_t){panel_x + footer_w + GAP, footer_y, panel_w - footer_w - GAP,
                         footer_h};
        return;
    }
    int32_t margin = MARGIN;
    const int32_t action_h = 104;
    const int32_t button_h = 72;
    const int32_t avail_bottom = height - margin - button_h - 12;
    int32_t cell = (width - 2 * margin) / SWARM_COLS;
    int32_t cell_h = (avail_bottom - 24 - action_h - 108) / SWARM_ROWS;
    if (cell > cell_h) cell = cell_h;
    if (cell < 12) cell = 12;
    int32_t board_w = cell * SWARM_COLS;
    int32_t board_h = cell * SWARM_ROWS;
    out->board = (mos_rect_t){(width - board_w) / 2, 108, board_w, board_h};
    out->cell = cell;

    int32_t action_top = out->board.y + board_h + 24;
    int32_t action_w = (width - 2 * margin - 2 * GAP) / 3;
    for (int32_t i = 0; i < 3; ++i) {
        out->buttons[i] =
            (mos_rect_t){margin + i * (action_w + GAP), action_top, action_w, action_h};
    }
    int32_t footer_w = (width - 2 * margin - GAP) / 2;
    int32_t footer_y = height - margin - button_h;
    out->buttons[SWARM_BTN_NEW] = (mos_rect_t){margin, footer_y, footer_w, button_h};
    out->buttons[SWARM_BTN_MENU] =
        (mos_rect_t){margin + footer_w + GAP, footer_y, footer_w, button_h};
}

int32_t SwarmButtonAt(const swarm_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < SWARM_BTN_COUNT; ++i) {
        if (RectContains(layout->buttons[i], x, y)) return i;
    }
    return -1;
}

void SolitaireLayout(int32_t width, int32_t height, solitaire_layout_t* out) {
    memset(out, 0, sizeof(*out));
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 12;
        const int32_t gap = 6;
        const int32_t card_w = 56;
        const int32_t card_h = 82;
        const int32_t pitch = card_w + gap;
        const int32_t top = 68;
        out->card_w = card_w;
        out->card_h = card_h;
        out->stock = (mos_rect_t){margin, top, card_w, card_h};
        out->waste = (mos_rect_t){margin + pitch, top, card_w, card_h};
        const int32_t fx = margin + 2 * pitch + 6;
        for (int32_t i = 0; i < SOLITAIRE_SUITS; ++i) {
            out->foundation[i] =
                (mos_rect_t){fx + i * (card_w + gap), top, card_w, card_h};
        }
        const int32_t tableau_top = top + card_h + 8;
        out->tableau_top = tableau_top;
        for (int32_t i = 0; i < SOLITAIRE_COLS; ++i) {
            out->column[i] = (mos_rect_t){margin + i * pitch, tableau_top, card_w,
                                          height - 8 - tableau_top};
        }
        out->card_limit_y = height - 8;
        out->cascade = 18;
        out->cover = 8;
        const int32_t panel_x = margin + SOLITAIRE_COLS * pitch + 12;
        const int32_t panel_w = width - panel_x - margin;
        const int32_t button_h = 64;
        const int32_t menu_y = height - 12 - button_h;
        out->buttons[SOL_BTN_MENU] = (mos_rect_t){panel_x, menu_y, panel_w, button_h};
        out->buttons[SOL_BTN_NEW] =
            (mos_rect_t){panel_x, menu_y - 8 - button_h, panel_w, button_h};
        return;
    }
    const int32_t margin = MARGIN;
    const int32_t gap = 8;
    int32_t card_w = (width - 2 * margin - (SOLITAIRE_COLS - 1) * gap) / SOLITAIRE_COLS;
    if (card_w < 40) card_w = 40;
    const int32_t card_h = card_w * 3 / 2;
    const int32_t top = 104;
    out->card_w = card_w;
    out->card_h = card_h;
    out->stock = (mos_rect_t){margin, top, card_w, card_h};
    out->waste = (mos_rect_t){margin + card_w + gap, top, card_w, card_h};
    const int32_t fx = width - margin - (SOLITAIRE_SUITS * card_w + 3 * gap);
    for (int32_t i = 0; i < SOLITAIRE_SUITS; ++i) {
        out->foundation[i] = (mos_rect_t){fx + i * (card_w + gap), top, card_w, card_h};
    }
    const int32_t tableau_top = top + card_h + 16;
    out->tableau_top = tableau_top;
    const int32_t button_h = 72;
    const int32_t button_y = height - margin - button_h;
    out->card_limit_y = button_y - 12;
    for (int32_t i = 0; i < SOLITAIRE_COLS; ++i) {
        out->column[i] = (mos_rect_t){margin + i * (card_w + gap), tableau_top, card_w,
                                      out->card_limit_y - tableau_top};
    }
    out->cascade = 34;
    out->cover = 16;
    const int32_t button_w = (width - 2 * margin - GAP) / 2;
    out->buttons[SOL_BTN_NEW] = (mos_rect_t){margin, button_y, button_w, button_h};
    out->buttons[SOL_BTN_MENU] =
        (mos_rect_t){margin + button_w + GAP, button_y, button_w, button_h};
}

void SolitairePileCardRect(const solitaire_game* game, const solitaire_layout_t* layout,
                           int32_t pile, int32_t index, mos_rect_t* out) {
    if (game == NULL || layout == NULL || out == NULL) return;
    if (pile < 0 || pile >= SOLITAIRE_COLS) return;
    if (index < 0 || index >= (int32_t)game->tableau_len[pile]) return;
    int32_t y = layout->tableau_top;
    for (int32_t i = 0; i < index; ++i) {
        y += game->tableau[pile][i].face_up ? layout->cascade : layout->cover;
    }
    const int32_t max_y = layout->card_limit_y - layout->card_h;
    if (max_y >= layout->tableau_top && y > max_y) y = max_y;
    *out = (mos_rect_t){layout->column[pile].x, y, layout->card_w, layout->card_h};
}

int32_t SolitairePileHit(const solitaire_game* game, const solitaire_layout_t* layout,
                         int32_t x, int32_t y, int32_t* pile_out) {
    if (pile_out != NULL) *pile_out = -1;
    if (game == NULL || layout == NULL) return -1;
    for (int32_t pile = 0; pile < SOLITAIRE_COLS; ++pile) {
        if (!RectContains(layout->column[pile], x, y)) continue;
        if (pile_out != NULL) *pile_out = pile;
        for (int32_t i = (int32_t)game->tableau_len[pile] - 1; i >= 0; --i) {
            mos_rect_t card;
            SolitairePileCardRect(game, layout, pile, i, &card);
            if (RectContains(card, x, y)) return i;
        }
        return -1;
    }
    return -1;
}

int32_t SolitaireButtonAt(const solitaire_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < SOL_BTN_COUNT; ++i) {
        if (RectContains(layout->buttons[i], x, y)) return i;
    }
    return -1;
}

void MinesLayout(int32_t width, int32_t height, mines_layout_t* out) {
    memset(out, 0, sizeof(*out));
    if (height < COMPACT_LIMIT) {
        const int32_t margin = 16;
        const int32_t top = 68;
        int32_t cell = (height - top - 8) / MINES_ROWS;
        if (cell > 44) cell = 44;
        if (cell < 20) cell = 20;
        const int32_t side = cell * MINES_COLS;
        out->grid = (mos_rect_t){margin, top, side, side};
        out->cell = cell;
        const int32_t panel_x = margin + side + 20;
        const int32_t panel_w = width - panel_x - margin;
        out->status = (mos_rect_t){panel_x, top, panel_w, 40};
        out->buttons[MINES_BTN_FLAG] = (mos_rect_t){panel_x, top + 52, panel_w, 88};
        out->buttons[MINES_BTN_NEW] =
            (mos_rect_t){panel_x, top + 52 + 88 + 10, panel_w, BUTTON_H};
        out->buttons[MINES_BTN_MENU] =
            (mos_rect_t){panel_x, top + 52 + 88 + 10 + BUTTON_H + 10, panel_w, BUTTON_H};
        return;
    }
    const int32_t margin = MARGIN;
    int32_t side = width - 2 * margin;
    const int32_t max_side = height - 500;
    if (side > max_side) side = max_side;
    if (side < 270) side = 270;
    int32_t cell = side / MINES_COLS;
    if (cell < 30) cell = 30;
    side = cell * MINES_COLS;
    const int32_t grid_x = (width - side) / 2;
    const int32_t grid_y = 110;
    out->grid = (mos_rect_t){grid_x, grid_y, side, side};
    out->cell = cell;
    out->status = (mos_rect_t){margin, grid_y + side + 16, width - 2 * margin, 48};
    const int32_t button_h = BUTTON_H;
    const int32_t button_w = (width - 2 * margin - 2 * GAP) / 3;
    const int32_t button_y = height - margin - button_h;
    for (int32_t i = 0; i < MINES_BTN_COUNT; ++i) {
        out->buttons[i] =
            (mos_rect_t){margin + i * (button_w + GAP), button_y, button_w, button_h};
    }
}

int32_t MinesCellAt(const mines_layout_t* layout, int32_t x, int32_t y) {
    if (layout->cell <= 0 || !RectContains(layout->grid, x, y)) return -1;
    const int32_t col = (x - layout->grid.x) / layout->cell;
    const int32_t row = (y - layout->grid.y) / layout->cell;
    if (col < 0 || col >= MINES_COLS || row < 0 || row >= MINES_ROWS) return -1;
    return row * MINES_COLS + col;
}

int32_t MinesButtonAt(const mines_layout_t* layout, int32_t x, int32_t y) {
    for (int32_t i = 0; i < MINES_BTN_COUNT; ++i) {
        if (RectContains(layout->buttons[i], x, y)) return i;
    }
    return -1;
}
