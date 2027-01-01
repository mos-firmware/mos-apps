/*
 * Host test for the games app: rules, puzzle data, sudoku generator, hit boxes,
 * and the tap flow through the mock host.
 *
 *   cc -std=c99 -Wall -Wextra -I mos/sdk/include -I apps/games \
 *      apps/games/tests/test_games.c -o test_games && ./test_games
 *
 * The app source is included so the test can read its state; the mock host is
 * the shared W8 harness (`mos/sdk/host/mock_host.h`).
 */
#include "../../../mos/sdk/host/mock_host.h"

#include "../chase.h"
#include "../chess.h"
#include "../layout.h"
#include "../pong.h"
#include "../puzzles.h"
#include "../snake.h"
#include "../sudoku.h"
#include "../swarm.h"

#include "../app.c"

static void TapAt(int32_t x, int32_t y) {
    MockTouch(g_canvas, x, y, MOS_TOUCH_DOWN);
    MockTouch(g_canvas, x, y, MOS_TOUCH_UP);
}

static void TapRect(mos_rect_t rect) {
    TapAt(rect.x + rect.w / 2, rect.y + rect.h / 2);
}

static void SwipeOnCanvas(int32_t start_x, int32_t start_y, int32_t x, int32_t y) {
    MockWidget* w = (MockWidget*)g_canvas;
    mos_touch_event_t event;
    memset(&event, 0, sizeof(event));
    event.start_x = start_x;
    event.start_y = start_y;
    event.x = x;
    event.y = y;
    event.fingers = 1;
    event.phase = MOS_TOUCH_UP;
    event.time_ms = 10;
    w->cb(w, MOS_EVENT_TOUCH, &event, w->context);
}

static void KeyOnCanvas(mos_key_t key) {
    MockWidget* w = (MockWidget*)g_canvas;
    mos_key_event_t event;
    memset(&event, 0, sizeof(event));
    event.key = key;
    w->cb(w, MOS_EVENT_KEY, &event, w->context);
}

static void SnakeChecks(void) {
    snake_game game;
    SnakeInit(&game, 42);
    MockCheck(game.length == 3, "snake starts at length 3");
    MockCheck(game.alive && !game.full && game.score == 0, "snake starts alive with score 0");
    MockCheck(game.dir == SNAKE_DIR_RIGHT, "snake starts heading right");
    MockCheck(game.body_x[0] == 10 && game.body_y[0] == 10, "snake head starts in the center");
    MockCheck(game.body_x[1] == 9 && game.body_x[2] == 8 && game.body_y[1] == 10 &&
                  game.body_y[2] == 10,
              "snake body trails to the left");
    MockCheck(game.food_x >= 0 && game.food_x < SNAKE_COLS && game.food_y >= 0 &&
                  game.food_y < SNAKE_ROWS && !SnakeOccupied(&game, game.food_x, game.food_y),
              "food starts on a free cell");

    MockCheck(!SnakeSetDir(&game, SNAKE_DIR_LEFT), "reversing the heading is rejected");
    MockCheck(game.dir == SNAKE_DIR_RIGHT, "the heading stays right after a rejected reverse");
    MockCheck(SnakeSetDir(&game, SNAKE_DIR_UP), "a perpendicular turn is accepted");
    MockCheck(game.dir == SNAKE_DIR_UP, "the heading changed up");
    MockCheck(!SnakeSetDir(&game, SNAKE_DIR_DOWN), "the new heading cannot be reversed either");
    MockCheck(!SnakeSetDir(&game, 99), "an invalid direction is rejected");

    SnakeInit(&game, 1);
    game.food_x = -1;
    game.food_y = -1;
    MockCheck(SnakeStep(&game) == SNAKE_STEP_MOVED, "a step on the open grid moves");
    MockCheck(game.body_x[0] == 11 && game.body_y[0] == 10 && game.length == 3,
              "a step advances the head and keeps the length");
    MockCheck(game.body_x[1] == 10 && game.body_x[2] == 9, "the body follows the head");
    for (int32_t i = 0; i < 8; ++i) SnakeStep(&game);
    MockCheck(game.body_x[0] == 19 && game.body_y[0] == 10, "the head reaches the right edge");
    MockCheck(SnakeStep(&game) == SNAKE_STEP_DIED, "stepping into the wall kills the snake");
    MockCheck(!game.alive, "a wall collision ends the game");
    MockCheck(SnakeStep(&game) == SNAKE_STEP_IDLE, "a dead snake does not move");
    MockCheck(!SnakeSetDir(&game, SNAKE_DIR_UP), "a dead snake ignores turns");

    snake_game up;
    SnakeInit(&up, 3);
    up.food_x = -1;
    up.food_y = -1;
    up.dir = SNAKE_DIR_UP;
    SnakeStep(&up); /* head starts at (10,10) */
    MockCheck(up.body_y[0] == 9, "moving up decreases y");
    for (int32_t i = 0; i < 9; ++i) SnakeStep(&up);
    MockCheck(SnakeStep(&up) == SNAKE_STEP_DIED, "stepping into the top wall kills the snake");

    snake_game eat;
    memset(&eat, 0, sizeof(eat));
    eat.alive = true;
    eat.length = 3;
    eat.dir = SNAKE_DIR_RIGHT;
    eat.body_x[0] = 5;
    eat.body_y[0] = 5;
    eat.body_x[1] = 4;
    eat.body_y[1] = 5;
    eat.body_x[2] = 3;
    eat.body_y[2] = 5;
    eat.food_x = 6;
    eat.food_y = 5;
    eat.score = 0;
    eat.rng = 123;
    MockCheck(SnakeStep(&eat) == SNAKE_STEP_ATE, "eating food reports ATE");
    MockCheck(eat.length == 4 && eat.score == 1, "eating grows the snake and scores");
    MockCheck(eat.body_x[0] == 6 && eat.body_y[0] == 5, "the head lands on the food cell");
    MockCheck(eat.body_x[3] == 3 && eat.body_y[3] == 5, "the tail stays put when eating");
    MockCheck(eat.food_x >= 0 && eat.food_y >= 0 && !SnakeOccupied(&eat, eat.food_x, eat.food_y),
              "a new food is placed on a free cell");

    snake_game loop;
    memset(&loop, 0, sizeof(loop));
    loop.alive = true;
    loop.length = 5;
    loop.dir = SNAKE_DIR_DOWN;
    loop.food_x = -1;
    loop.food_y = -1;
    int32_t lox[5] = {5, 4, 4, 5, 5};
    int32_t loy[5] = {5, 5, 6, 6, 7};
    for (int32_t i = 0; i < 5; ++i) {
        loop.body_x[i] = (uint8_t)lox[i];
        loop.body_y[i] = (uint8_t)loy[i];
    }
    MockCheck(SnakeStep(&loop) == SNAKE_STEP_DIED, "running into the body kills the snake");

    snake_game follow;
    memset(&follow, 0, sizeof(follow));
    follow.alive = true;
    follow.length = 4;
    follow.dir = SNAKE_DIR_DOWN;
    follow.food_x = -1;
    follow.food_y = -1;
    follow.body_x[0] = 5;
    follow.body_y[0] = 5;
    follow.body_x[1] = 4;
    follow.body_y[1] = 5;
    follow.body_x[2] = 4;
    follow.body_y[2] = 6;
    follow.body_x[3] = 5;
    follow.body_y[3] = 6;
    MockCheck(SnakeStep(&follow) == SNAKE_STEP_MOVED, "moving into the vacated tail cell is legal");
    MockCheck(follow.body_x[0] == 5 && follow.body_y[0] == 6, "the head takes the tail's cell");

    snake_game full;
    memset(&full, 0, sizeof(full));
    full.alive = true;
    full.length = SNAKE_CELLS - 1;
    full.dir = SNAKE_DIR_RIGHT;
    full.food_x = SNAKE_COLS - 1;
    full.food_y = SNAKE_ROWS - 1;
    int32_t n = 0;
    full.body_x[n] = (uint8_t)(SNAKE_COLS - 2);
    full.body_y[n++] = (uint8_t)(SNAKE_ROWS - 1);
    for (int32_t y = 0; y < SNAKE_ROWS; ++y) {
        for (int32_t x = 0; x < SNAKE_COLS; ++x) {
            if (x == SNAKE_COLS - 1 && y == SNAKE_ROWS - 1) continue;
            if (x == SNAKE_COLS - 2 && y == SNAKE_ROWS - 1) continue;
            full.body_x[n] = (uint8_t)x;
            full.body_y[n] = (uint8_t)y;
            ++n;
        }
    }
    MockCheck(n == SNAKE_MAX_LEN - 1, "the near-full board is populated");
    MockCheck(SnakeStep(&full) == SNAKE_STEP_FULL, "eating the last free cell wins the board");
    MockCheck(full.full && !full.alive && full.length == SNAKE_CELLS,
              "a full board marks the game complete");
    MockCheck(full.food_x == -1 && full.food_y == -1, "a full board has no food left");
}

static solitaire_card SolCard(int32_t suit, int32_t rank, bool up) {
    solitaire_card card;
    card.suit = (uint8_t)suit;
    card.rank = (uint8_t)rank;
    card.face_up = up;
    return card;
}

static bool SolitaireDeckValid(const solitaire_game* game) {
    int32_t seen[52];
    memset(seen, 0, sizeof(seen));
    for (int32_t pile = 0; pile < SOLITAIRE_COLS; ++pile) {
        for (int32_t i = 0; i < (int32_t)game->tableau_len[pile]; ++i) {
            const solitaire_card c = game->tableau[pile][i];
            if (c.suit >= 4 || c.rank < 1 || c.rank > 13) return false;
            ++seen[c.suit * 13 + c.rank - 1];
        }
    }
    for (int32_t i = 0; i < (int32_t)game->stock_len; ++i) {
        const solitaire_card c = game->stock[i];
        if (c.suit >= 4 || c.rank < 1 || c.rank > 13) return false;
        ++seen[c.suit * 13 + c.rank - 1];
    }
    for (int32_t i = 0; i < (int32_t)game->waste_len; ++i) {
        const solitaire_card c = game->waste[i];
        if (c.suit >= 4 || c.rank < 1 || c.rank > 13) return false;
        ++seen[c.suit * 13 + c.rank - 1];
    }
    for (int32_t suit = 0; suit < 4; ++suit) {
        for (int32_t rank = 1; rank <= (int32_t)game->foundation[suit]; ++rank) {
            ++seen[suit * 13 + rank - 1];
        }
    }
    for (int32_t i = 0; i < 52; ++i) {
        if (seen[i] != 1) return false;
    }
    return true;
}

static void SolitaireChecks(void) {
    solitaire_game a;
    solitaire_game b;
    SolitaireInit(&a, 12345);
    SolitaireInit(&b, 12345);
    MockCheck(memcmp(&a, &b, sizeof(a)) == 0, "solitaire deal is deterministic for a seed");
    SolitaireInit(&b, 54321);
    MockCheck(memcmp(&a, &b, sizeof(a)) != 0, "a different seed deals a different layout");
    MockCheck(SolitaireDeckValid(&a), "the deal holds all 52 unique cards");
    bool lengths_ok = true;
    for (int32_t pile = 0; pile < SOLITAIRE_COLS; ++pile) {
        if (a.tableau_len[pile] != pile + 1) lengths_ok = false;
        if (a.tableau[pile][pile].face_up != true) lengths_ok = false;
        for (int32_t i = 0; i < pile; ++i) {
            if (a.tableau[pile][i].face_up) lengths_ok = false;
        }
    }
    MockCheck(lengths_ok, "tableau piles have 1..7 cards with only the top face up");
    MockCheck(a.stock_len == 24 && a.waste_len == 0, "stock has 24 cards and waste starts empty");
    bool foundations_empty = true;
    for (int32_t suit = 0; suit < SOLITAIRE_SUITS; ++suit) {
        if (a.foundation[suit] != 0) foundations_empty = false;
    }
    MockCheck(foundations_empty && !SolitaireWon(&a), "foundations start empty and the game is not won");
    MockCheck(SolitaireIsRed(&(solitaire_card){1, 1, true}) &&
                  SolitaireIsRed(&(solitaire_card){3, 13, true}) &&
                  !SolitaireIsRed(&(solitaire_card){0, 1, true}) &&
                  !SolitaireIsRed(&(solitaire_card){2, 1, true}),
              "hearts and diamonds are the red suits");

    const solitaire_card first = a.stock[a.stock_len - 1];
    MockCheck(SolitaireDraw(&a), "draw moves one card from stock to waste");
    MockCheck(a.stock_len == 23 && a.waste_len == 1, "stock shrinks and waste grows by one");
    MockCheck(a.waste[0].suit == first.suit && a.waste[0].rank == first.rank && a.waste[0].face_up,
              "the drawn card is the stock top and faces up");
    for (int32_t i = 0; i < 23; ++i) SolitaireDraw(&a);
    MockCheck(a.stock_len == 0 && a.waste_len == 24, "drawing the stock empties it into waste");
    MockCheck(SolitaireDraw(&a) && a.stock_len == 24 && a.waste_len == 0,
              "an empty stock recycles the waste without drawing");
    MockCheck(SolitaireDraw(&a), "drawing resumes after recycling");
    MockCheck(a.waste_len == 1 && a.waste[0].suit == first.suit && a.waste[0].rank == first.rank,
              "the recycled pass draws cards in the same order");
    MockCheck(SolitaireDeckValid(&a), "cards are conserved across draws and recycling");
    solitaire_game empty;
    memset(&empty, 0, sizeof(empty));
    MockCheck(!SolitaireDraw(&empty), "an empty stock and waste cannot draw");

    solitaire_game g;
    memset(&g, 0, sizeof(g));
    g.tableau_len[0] = 3;
    g.tableau[0][0] = SolCard(0, 10, false);
    g.tableau[0][1] = SolCard(0, 7, true);
    g.tableau[0][2] = SolCard(1, 6, true);
    g.tableau_len[1] = 1;
    g.tableau[1][0] = SolCard(1, 8, true);
    MockCheck(SolitaireRunStart(&g, 0, 0) == -1, "a face-down card cannot start a run");
    MockCheck(SolitaireRunStart(&g, 0, 1) == 1, "alternating descending cards form a movable run");
    MockCheck(SolitaireRunStart(&g, 0, 2) == 2, "the top card is a single-card run");
    g.tableau[0][2] = SolCard(2, 6, true);
    MockCheck(SolitaireRunStart(&g, 0, 1) == -1, "same-colour neighbours break a run");
    g.tableau[0][2] = SolCard(1, 5, true);
    MockCheck(SolitaireRunStart(&g, 0, 1) == -1, "a rank gap breaks a run");
    g.tableau[0][2] = SolCard(1, 6, true);

    MockCheck(!SolitaireCanDropTableau(&g, &(solitaire_card){0, 7, true}, 2),
              "only a king can start an empty tableau pile");
    MockCheck(SolitaireCanDropTableau(&g, &(solitaire_card){0, 13, true}, 2),
              "a king can start an empty tableau pile");
    MockCheck(SolitaireCanDropTableau(&g, &g.tableau[0][1], 1),
              "a black 7 may land on a red 8");
    g.tableau[1][0] = SolCard(0, 8, true);
    MockCheck(!SolitaireCanDropTableau(&g, &g.tableau[0][1], 1),
              "a black 7 may not land on a black 8");
    g.tableau[1][0] = SolCard(1, 8, true);
    MockCheck(SolitaireMoveTableauToTableau(&g, 0, 1, 1),
              "a multi-card run moves to another tableau pile");
    MockCheck(g.tableau_len[0] == 1 && g.tableau[0][0].face_up,
              "moving a run flips the exposed tableau card");
    MockCheck(g.tableau_len[1] == 3 && g.tableau[1][0].rank == 8 &&
                  g.tableau[1][1].rank == 7 && g.tableau[1][2].rank == 6,
              "the run lands in order on the destination");
    MockCheck(!SolitaireMoveTableauToTableau(&g, 0, 0, 1),
              "a non-king single card cannot start an empty pile");
    MockCheck(!SolitaireMoveTableauToTableau(&g, 1, 2, 1),
              "a pile cannot move onto itself");

    memset(&g, 0, sizeof(g));
    g.tableau_len[2] = 2;
    g.tableau[2][0] = SolCard(2, 5, false);
    g.tableau[2][1] = SolCard(2, 1, true);
    MockCheck(SolitaireCanDropFoundation(&g, &g.tableau[2][1]),
              "an ace can start its foundation");
    MockCheck(!SolitaireCanDropFoundation(&g, &g.tableau[2][0]),
              "a five cannot start a foundation");
    MockCheck(SolitaireMoveTableauToFoundation(&g, 2), "tableau card moves to its foundation");
    MockCheck(g.foundation[2] == 1 && g.tableau_len[2] == 1 && g.tableau[2][0].face_up,
              "the ace is on the foundation and the next tableau card flips");
    g.waste_len = 1;
    g.waste[0] = SolCard(2, 2, true);
    MockCheck(SolitaireMoveWasteToFoundation(&g), "the waste top moves to a foundation");
    MockCheck(g.foundation[2] == 2 && g.waste_len == 0, "waste and foundation update together");
    g.waste_len = 1;
    g.waste[0] = SolCard(0, 6, true);
    g.tableau_len[3] = 1;
    g.tableau[3][0] = SolCard(1, 7, true);
    MockCheck(SolitaireMoveWasteToTableau(&g, 3), "the waste top moves onto a tableau card");
    MockCheck(g.waste_len == 0 && g.tableau_len[3] == 2 && g.tableau[3][1].rank == 6,
              "the waste card lands on the tableau pile");
    g.foundation[0] = 13;
    g.tableau_len[4] = 0;
    MockCheck(SolitaireMoveFoundationToTableau(&g, 0, 4),
              "a foundation king can move to an empty tableau pile");
    MockCheck(g.foundation[0] == 12 && g.tableau_len[4] == 1 &&
                  g.tableau[4][0].rank == 13,
              "moving from the foundation lowers it and fills the pile");
    MockCheck(!SolitaireMoveFoundationToTableau(&g, 5, 4), "an invalid suit is rejected");
    for (int32_t suit = 0; suit < SOLITAIRE_SUITS; ++suit) g.foundation[suit] = 13;
    MockCheck(SolitaireWon(&g), "all four foundations at king is a win");
    g.foundation[3] = 12;
    MockCheck(!SolitaireWon(&g), "one missing foundation card is not a win");
}

static int32_t MinesCountMines(const mines_game* game) {
    int32_t n = 0;
    for (int32_t i = 0; i < MINES_CELLS; ++i) {
        if (game->mine[i]) ++n;
    }
    return n;
}

static void MinesRulesChecks(void) {
    mines_game game;
    MinesInit(&game, 7);
    bool all_hidden = true;
    for (int32_t i = 0; i < MINES_CELLS; ++i) {
        if (game.state[i] != MINES_STATE_HIDDEN || game.mine[i] != 0) all_hidden = false;
    }
    MockCheck(all_hidden, "mines start hidden with no field placed");
    MockCheck(!game.mines_placed && !game.over && !game.won && game.flagged == 0,
              "mines begin inactive and unflagged");
    MockCheck(MinesRemaining(&game) == MINES_MINES, "ten mines remain to flag");

    bool all_first_safe = true;
    bool all_place_ok = true;
    bool adjacency_ok = true;
    for (uint32_t seed = 1; seed <= 4 && all_first_safe; ++seed) {
        for (int32_t cell = 0; cell < MINES_CELLS; ++cell) {
            MinesInit(&game, seed * 771u);
            const mines_open_t result = MinesOpen(&game, cell);
            if (result == MINES_OPEN_MINE || (game.over && !game.won)) all_first_safe = false;
            if (game.mine[cell] || game.adjacent[cell] != 0) all_first_safe = false;
            if (game.state[cell] != MINES_STATE_REVEALED) all_first_safe = false;
            if (game.revealed_count < 9) all_first_safe = false;
            if (!game.mines_placed || MinesCountMines(&game) != MINES_MINES) all_place_ok = false;
            const int32_t cx = cell % MINES_COLS;
            const int32_t cy = cell / MINES_COLS;
            for (int32_t y = 0; y < MINES_ROWS; ++y) {
                for (int32_t x = 0; x < MINES_COLS; ++x) {
                    if (x >= cx - 1 && x <= cx + 1 && y >= cy - 1 && y <= cy + 1 &&
                        game.mine[y * MINES_COLS + x]) {
                        all_first_safe = false;
                    }
                    if (game.mine[y * MINES_COLS + x]) continue;
                    int32_t expected = 0;
                    for (int32_t ny = y - 1; ny <= y + 1; ++ny) {
                        for (int32_t nx = x - 1; nx <= x + 1; ++nx) {
                            if (nx < 0 || nx >= MINES_COLS || ny < 0 || ny >= MINES_ROWS) continue;
                            if (nx == x && ny == y) continue;
                            if (game.mine[ny * MINES_COLS + nx]) ++expected;
                        }
                    }
                    if (game.adjacent[y * MINES_COLS + x] != expected) adjacency_ok = false;
                }
            }
            if (!all_first_safe) break;
        }
    }
    MockCheck(all_first_safe, "every first tap is safe, mine-free and opens a zero area");
    MockCheck(all_place_ok, "the first tap places exactly ten mines");
    MockCheck(adjacency_ok, "adjacent counts match the placed field");

    mines_game a;
    mines_game b;
    MinesInit(&a, 99);
    MinesInit(&b, 99);
    MinesOpen(&a, 40);
    MinesOpen(&b, 40);
    MockCheck(memcmp(&a, &b, sizeof(a)) == 0, "mines placement is deterministic for a seed");
    MinesInit(&b, 100);
    MinesOpen(&b, 40);
    MockCheck(memcmp(&a.mine, &b.mine, sizeof(a.mine)) != 0,
              "different seeds place a different field");

    MinesInit(&game, 11);
    MockCheck(MinesToggleFlag(&game, 12), "a hidden cell can be flagged");
    MockCheck(game.state[12] == MINES_STATE_FLAGGED && game.flagged == 1 &&
                  MinesRemaining(&game) == MINES_MINES - 1,
              "flagging consumes one mine counter");
    MockCheck(MinesToggleFlag(&game, 12) && game.state[12] == MINES_STATE_HIDDEN &&
                  game.flagged == 0,
              "flagging again removes the flag");
    for (int32_t i = 0; i < MINES_MINES; ++i) MinesToggleFlag(&game, i);
    MockCheck(game.flagged == MINES_MINES && !MinesToggleFlag(&game, 10),
              "flags are capped at the mine count");
    MockCheck(!MinesToggleFlag(&game, -1) && !MinesToggleFlag(&game, MINES_CELLS),
              "out-of-range flag cells are rejected");
    MinesOpen(&game, 50);
    bool some_revealed = false;
    for (int32_t i = 0; i < MINES_CELLS; ++i) {
        if (game.state[i] == MINES_STATE_REVEALED) {
            some_revealed = true;
            MockCheck(!MinesToggleFlag(&game, i), "a revealed cell cannot be flagged");
            break;
        }
    }
    MockCheck(some_revealed, "a first open reveals cells");

    MinesInit(&game, 5);
    game.mines_placed = true;
    game.mine[0] = 1;
    MockCheck(MinesOpen(&game, 0) == MINES_OPEN_MINE, "opening a mine reports a mine");
    MockCheck(game.over && !game.won && game.state[0] == MINES_STATE_REVEALED,
              "a mine ends the game as a loss");
    MockCheck(MinesOpen(&game, 1) == MINES_OPEN_NONE &&
                  !MinesToggleFlag(&game, 2),
              "a finished mines game ignores further input");

    MinesInit(&game, 13);
    game.mines_placed = true;
    game.mine[0] = 1;
    game.adjacent[80] = 1;
    for (int32_t i = 0; i < MINES_CELLS; ++i) {
        if (i == 0 || i == 80) continue;
        if (i < MINES_MINES) continue;
        game.state[i] = MINES_STATE_REVEALED;
        ++game.revealed_count;
    }
    MockCheck(game.revealed_count == MINES_CELLS - MINES_MINES - 1,
              "a nearly complete field leaves one safe cell hidden");
    MockCheck(MinesOpen(&game, 80) == MINES_OPEN_WON, "opening the last safe cell wins");
    MockCheck(game.over && game.won && !MinesToggleFlag(&game, 70),
              "a won mines game ignores further flags");
}

static void RulesChecks(void) {
    chess_pos pos;
    MockCheck(chess_from_fen(&pos, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"),
              "start position parses");
    MockCheck(pos.side == CHESS_WHITE, "white to move at the start");
    MockCheck(chess_legal(&pos, chess_parse_square("e2"), chess_parse_square("e4")),
              "e2e4 is legal");
    MockCheck(!chess_legal(&pos, chess_parse_square("e2"), chess_parse_square("e5")),
              "e2e5 is illegal");
    MockCheck(!chess_legal(&pos, chess_parse_square("e2"), chess_parse_square("e4")) == false,
              "e2e4 still legal (repeat)");

    char fen[96];
    MockCheck(chess_to_fen(&pos, fen, (int32_t)sizeof(fen)), "start position serializes");
    MockCheck(strcmp(fen, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1") == 0,
              "FEN round-trip");

    MockCheck(chess_from_fen(&pos, "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1"), "castling FEN parses");
    MockCheck(chess_legal(&pos, 4, 6), "white may castle short");
    MockCheck(chess_legal(&pos, 4, 2), "white may castle long");

    MockCheck(chess_from_fen(&pos, "rnbqkbnr/ppp1pppp/8/3pP3/8/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 3"),
              "en-passant FEN parses");
    MockCheck(chess_legal(&pos, chess_parse_square("e5"), chess_parse_square("d6")),
              "en passant capture is legal");
    MockCheck(chess_play_uci(&pos, "e5d6"), "en passant applies");
    MockCheck(pos.board[chess_parse_square("d5")] == 0, "captured pawn removed from d5");

    MockCheck(chess_from_fen(&pos, "8/P7/8/8/8/8/7k/4K3 w - - 0 1"), "promotion FEN parses");
    MockCheck(chess_legal(&pos, chess_parse_square("a7"), chess_parse_square("a8")),
              "promotion is legal");
    MockCheck(chess_play_uci(&pos, "a7a8q"), "promotion applies");
    MockCheck(pos.board[chess_parse_square("a8")] == 'Q', "pawn becomes a queen");

    MockCheck(chess_from_fen(&pos, "k3r3/8/8/8/8/8/4R3/4K3 w - - 0 1"), "pin FEN parses");
    MockCheck(!chess_legal(&pos, chess_parse_square("e2"), chess_parse_square("d2")),
              "pinned rook cannot leave the file");
    MockCheck(!chess_in_check(&pos, CHESS_WHITE), "the screening rook blocks the check");

    MockCheck(chess_from_fen(&pos, "6k1/5ppp/8/8/8/8/8/R5K1 w - - 0 1"), "mate FEN parses");
    MockCheck(chess_play_uci(&pos, "a1a8"), "back-rank mate applies");
    MockCheck(chess_is_mate(&pos), "back-rank position is mate");

    MockCheck(chess_from_fen(&pos, "7k/5Q2/6K1/8/8/8/8/8 b - - 0 1"), "stalemate FEN parses");
    MockCheck(chess_is_stalemate(&pos), "stalemate is detected");
    MockCheck(!chess_in_check(&pos, CHESS_BLACK), "stalemate king is not in check");

    MockCheck(!chess_from_fen(&pos, "8/8/8/8/8/8/8/8 w - - 0 1"), "kingless FEN rejected");
    MockCheck(!chess_from_fen(&pos, "8/8/8/8/8/8/8 w - - 0 1"), "short rank rejected");
}

/* Replays every bundled puzzle: FEN, setup move, then the whole solution. */
static void PuzzleDataChecks(void) {
    int32_t failures = 0;
    int32_t mates = 0;
    int32_t mate1 = 0;
    int32_t mate2 = 0;
    for (int32_t i = 0; i < PuzzleCount(); ++i) {
        const puzzle_def_t* puzzle = PuzzleAt(i);
        chess_pos pos;
        bool ok = puzzle != NULL && chess_from_fen(&pos, puzzle->fen);
        ok = ok && chess_play_uci(&pos, puzzle->setup);
        char move[6];
        int32_t ply = 0;
        if (ok) {
            if (puzzle->mate == 1) ++mate1;
            if (puzzle->mate == 2) ++mate2;
            const char* p = puzzle->moves;
            while (*p != '\0') {
                while (*p == ' ') ++p;
                if (*p == '\0') break;
                int32_t n = 0;
                while (*p != '\0' && *p != ' ' && n < 5) move[n++] = *p++;
                move[n] = '\0';
                if (!chess_play_uci(&pos, move)) {
                    ok = false;
                    break;
                }
                ++ply;
            }
        }
        if (!ok) {
            printf("  puzzle %d (%s) does not replay\n", i,
                   puzzle != NULL ? puzzle->id : "?");
            ++failures;
            continue;
        }
        int32_t expected_plies = puzzle->mate == 1 ? 1 : 3;
        if (ply != expected_plies) {
            printf("  puzzle %d (%s): %d plies, expected %d\n", i, puzzle->id, ply, expected_plies);
            ++failures;
        }
        if (!chess_is_mate(&pos)) {
            printf("  puzzle %d (%s) does not end in mate\n", i, puzzle->id);
            ++failures;
        } else {
            ++mates;
        }
    }
    MockCheck(failures == 0, "all bundled puzzles replay legally and end in mate");
    MockCheck(mates == PuzzleCount(), "every bundled puzzle ends in checkmate");
    printf("    puzzles: %d (mate in 1: %d, mate in 2: %d)\n", PuzzleCount(), mate1, mate2);
}

static void SudokuChecks(void) {
    sudoku_game game;
    int32_t targets[SUDOKU_LEVELS] = {38, 30, 26};
    for (int32_t level = 0; level < SUDOKU_LEVELS; ++level) {
        MockCheck(SudokuGenerate(&game, level, (uint32_t)(level * 7919 + 12345)),
                  "sudoku generates");
        MockCheck(SudokuCountSolutions(game.givens, 2) == 1, "generated puzzle is unique");
        MockCheck(SudokuValidSolution(game.solution), "solution is a valid grid");
        int32_t clues = 0;
        bool matches = true;
        for (int32_t cell = 0; cell < SUDOKU_CELLS; ++cell) {
            if (game.givens[cell] != 0) {
                ++clues;
                if (game.givens[cell] != game.solution[cell]) matches = false;
                if (game.values[cell] != game.givens[cell]) matches = false;
            }
        }
        MockCheck(matches, "givens agree with the solution and the board starts as given");
        MockCheck(clues <= targets[level] && clues >= targets[level] - 2,
                  "clue count matches the difficulty target");
        printf("    %s: %d clues (target %d)\n", SudokuLevelName(level), clues, targets[level]);

        uint8_t solved[SUDOKU_CELLS];
        MockCheck(SudokuSolve(game.givens, solved), "solver solves the puzzle");
        MockCheck(memcmp(solved, game.solution, SUDOKU_CELLS) == 0, "solver finds the same grid");
    }

    uint8_t empty[SUDOKU_CELLS];
    memset(empty, 0, sizeof(empty));
    MockCheck(SudokuCountSolutions(empty, 2) == 2, "empty grid has at least two solutions");

    MockCheck(SudokuGenerate(&game, SUDOKU_MEDIUM, 999), "medium puzzle generates for editing");
    int32_t cell = -1;
    for (int32_t i = 0; i < SUDOKU_CELLS; ++i) {
        if (game.givens[i] == 0) {
            cell = i;
            break;
        }
    }
    MockCheck(cell >= 0, "a non-given cell exists");
    MockCheck(SudokuSet(&game, cell, 5), "a digit can be placed");
    MockCheck(game.values[cell] == 5, "the placed digit is on the board");
    int32_t given_cell = -1;
    for (int32_t i = 0; i < SUDOKU_CELLS; ++i) {
        if (game.givens[i] != 0) {
            given_cell = i;
            break;
        }
    }
    MockCheck(given_cell >= 0 && !SudokuSet(&game, given_cell, 0), "givens cannot be edited");
    MockCheck(SudokuSet(&game, cell, 0), "a digit can be erased");
    MockCheck(game.values[cell] == 0, "erased cell is empty");

    uint8_t marks[SUDOKU_CELLS];
    game.values[cell] = (uint8_t)game.solution[cell];
    int32_t other = -1;
    for (int32_t i = 0; i < SUDOKU_CELLS; ++i) {
        if (i != cell && game.givens[i] == 0 && game.values[i] == 0 &&
            game.solution[i] == game.solution[cell]) {
            other = i;
            break;
        }
    }
    if (other >= 0) {
        game.values[other] = game.solution[cell]; /* duplicate -> conflict unless same house */
        SudokuConflicts(&game, marks);
        bool same_house = (other / 9 == cell / 9) || (other % 9 == cell % 9) ||
                          ((other / 27) == (cell / 27) && ((other % 9) / 3) == ((cell % 9) / 3));
        MockCheck(!same_house || marks[cell], "duplicate digits in a house are marked");
    }

    /* full board from the solution reads complete */
    memcpy(game.values, game.solution, SUDOKU_CELLS);
    MockCheck(SudokuComplete(&game), "a filled solution counts as complete");
}

static void PongChecks(void) {
    pong_game g;
    PongInit(&g, 7);
    MockCheck(g.player_y == (PONG_ROWS - PONG_PADDLE_LEN) / 2, "pong paddles start centered");
    MockCheck(g.cpu_y == g.player_y, "pong CPU starts centered");
    MockCheck(g.ball_x == PONG_COLS / 2 && g.ball_y == PONG_ROWS / 2,
              "pong ball starts in the center");
    MockCheck(g.dx == -1, "pong first serve comes to the player");
    MockCheck(g.dy == 1 || g.dy == -1, "pong serve has a vertical angle");
    MockCheck(g.player_score == 0 && g.cpu_score == 0 && !g.over, "pong starts 0-0");

    MockCheck(PongMovePaddle(&g, -1), "pong paddle moves up");
    for (int32_t i = 0; i < 10; ++i) PongMovePaddle(&g, -1);
    MockCheck(g.player_y == 0, "pong paddle clamps at the top");
    for (int32_t i = 0; i < 10; ++i) PongMovePaddle(&g, 1);
    MockCheck(g.player_y == PONG_ROWS - PONG_PADDLE_LEN, "pong paddle clamps at the bottom");

    PongInit(&g, 7);
    bool hit = false;
    for (int32_t i = 0; i < PONG_COLS && !hit; ++i) {
        if (PongTick(&g) == PONG_EVENT_PLAYER_HIT) hit = true;
    }
    MockCheck(hit, "a serve at the centered paddle is returned");
    MockCheck(g.dx == 1 && g.ball_x == 1, "pong bounces off the player paddle");

    pong_game miss;
    memset(&miss, 0, sizeof(miss));
    PongInit(&miss, 3);
    miss.player_y = 0;
    miss.ball_x = 1;
    miss.ball_y = 9;
    miss.dx = -1;
    miss.dy = 0;
    MockCheck(PongTick(&miss) == PONG_EVENT_CPU_POINT, "a missed ball gives CPU a point");
    MockCheck(miss.cpu_score == 1 && miss.player_score == 0, "CPU score increments");
    MockCheck(miss.ball_x == PONG_COLS / 2 && miss.ball_y == PONG_ROWS / 2,
              "ball resets to center after a point");

    pong_game bounce;
    memset(&bounce, 0, sizeof(bounce));
    PongInit(&bounce, 5);
    bounce.ball_x = 5;
    bounce.ball_y = 0;
    bounce.dx = 1;
    bounce.dy = -1;
    MockCheck(PongTick(&bounce) == PONG_EVENT_MOVED, "ball stays in play at the top");
    MockCheck(bounce.ball_x == 6 && bounce.ball_y == 1 && bounce.dy == 1,
              "ball bounces off the top wall");

    pong_game win;
    memset(&win, 0, sizeof(win));
    PongInit(&win, 9);
    win.player_score = PONG_WIN_SCORE - 1;
    win.cpu_y = 0;
    win.ball_x = PONG_COLS - 2;
    win.ball_y = 9;
    win.dx = 1;
    win.dy = 0;
    MockCheck(PongTick(&win) == PONG_EVENT_PLAYER_WON, "reaching the win score ends the game");
    MockCheck(win.over && win.winner == 1 && win.player_score == PONG_WIN_SCORE,
              "player wins at the win score");
    MockCheck(PongTick(&win) == PONG_EVENT_MOVED && win.player_score == PONG_WIN_SCORE,
              "a finished game ignores ticks");
}

static void ChaseChecks(void) {
    chase_game g;
    ChaseInit(&g, 11);
    MockCheck(g.alive && !g.cleared && g.lives == CHASE_START_LIVES,
              "chase starts alive with 3 lives");
    MockCheck(g.level == 1 && g.score == 0 && g.dots_left > 100,
              "chase starts at level 1 with dots");
    MockCheck(g.walls[0][0] && g.walls[CHASE_ROWS - 1][CHASE_COLS - 1],
              "chase maze border is walled");
    MockCheck(!g.walls[g.player_y][g.player_x], "chase player starts on a corridor");
    bool ghosts_ok = true;
    for (int32_t i = 0; i < CHASE_GHOSTS; ++i) {
        if (g.walls[g.ghosts[i].home_y][g.ghosts[i].home_x]) ghosts_ok = false;
    }
    MockCheck(ghosts_ok, "chase ghosts start on corridors");

    uint8_t seen[CHASE_ROWS][CHASE_COLS];
    memset(seen, 0, sizeof(seen));
    int32_t qx[CHASE_ROWS * CHASE_COLS];
    int32_t qy[CHASE_ROWS * CHASE_COLS];
    int32_t head = 0;
    int32_t tail = 0;
    qx[tail] = g.player_x;
    qy[tail] = g.player_y;
    ++tail;
    seen[g.player_y][g.player_x] = 1;
    static const int32_t bx[4] = {1, -1, 0, 0};
    static const int32_t by[4] = {0, 0, 1, -1};
    while (head < tail) {
        const int32_t x = qx[head];
        const int32_t y = qy[head];
        ++head;
        for (int32_t d = 0; d < 4; ++d) {
            const int32_t nx = x + bx[d];
            const int32_t ny = y + by[d];
            if (nx < 0 || nx >= CHASE_COLS || ny < 0 || ny >= CHASE_ROWS) continue;
            if (g.walls[ny][nx] || seen[ny][nx]) continue;
            seen[ny][nx] = 1;
            qx[tail] = nx;
            qy[tail] = ny;
            ++tail;
        }
    }
    int32_t dots = 0;
    bool all_reachable = true;
    for (int32_t y = 0; y < CHASE_ROWS; ++y) {
        for (int32_t x = 0; x < CHASE_COLS; ++x) {
            if (g.dots[y][x] == 0) continue;
            ++dots;
            if (!seen[y][x]) all_reachable = false;
        }
    }
    MockCheck(dots == g.dots_left, "chase dot counter matches the map");
    MockCheck(all_reachable, "every dot is reachable from the player start");

    ChaseInit(&g, 11);
    const int32_t x0 = g.player_x;
    const int32_t y0 = g.player_y;
    int32_t evt = ChaseMove(&g, 0, -1);
    MockCheck((evt & CHASE_EVT_MOVED) && (evt & CHASE_EVT_ATE), "chase step eats a dot");
    MockCheck(g.player_y == y0 - 1 && g.score == 10, "chase scores 10 for a dot");
    MockCheck(g.dots[g.player_y][g.player_x] == 0, "chase removes the eaten dot");
    MockCheck(ChaseMove(&g, 1, 0) == 0, "chase wall blocks the step");
    MockCheck(g.player_y == y0 - 1 && g.player_x == x0, "blocked step leaves the player put");

    ChaseInit(&g, 11);
    g.dots[g.player_y - 1][g.player_x] = 2;
    g.dots_left++;
    evt = ChaseMove(&g, 0, -1);
    MockCheck((evt & CHASE_EVT_POWER) && g.fright > 0,
              "a power pellet makes the ghosts frightened");
    MockCheck(g.score == 50, "a power pellet scores 50");

    ChaseInit(&g, 11);
    g.ghosts[0].x = g.player_x;
    g.ghosts[0].y = g.player_y - 1;
    for (int32_t i = 1; i < CHASE_GHOSTS; ++i) {
        g.ghosts[i].x = 1;
        g.ghosts[i].y = 1;
    }
    evt = ChaseMove(&g, 0, -1);
    MockCheck((evt & CHASE_EVT_HIT) != 0 && g.lives == CHASE_START_LIVES - 1,
              "touching a ghost costs a life");
    MockCheck(g.player_x == g.start_x && g.player_y == g.start_y,
              "after a hit the actors reset");
    MockCheck(g.alive, "lives remain after the first hit");
    g.lives = 1;
    g.ghosts[0].x = g.player_x;
    g.ghosts[0].y = g.player_y - 1;
    evt = ChaseMove(&g, 0, -1);
    MockCheck((evt & CHASE_EVT_OVER) && !g.alive && g.lives == 0,
              "the last life ends the game");

    ChaseInit(&g, 11);
    g.fright = 5;
    g.ghosts[0].x = g.player_x;
    g.ghosts[0].y = g.player_y - 1;
    evt = ChaseMove(&g, 0, -1);
    MockCheck((evt & CHASE_EVT_GHOST) && g.ghosts[0].eaten && g.score >= 210,
              "eating a frightened ghost scores 200");
    MockCheck(g.lives == CHASE_START_LIVES && g.alive,
              "eating a frightened ghost keeps the player alive");

    ChaseInit(&g, 13);
    g.dots[g.player_y - 1][g.player_x] = 1;
    g.dots_left = 1;
    g.score = 123;
    evt = ChaseMove(&g, 0, -1);
    MockCheck((evt & CHASE_EVT_CLEAR) && g.cleared, "eating the last dot clears the level");
    ChaseNextLevel(&g);
    MockCheck(g.level == 2 && !g.cleared && g.score == 133 && g.lives == CHASE_START_LIVES,
              "the next level restores dots and keeps score");
    MockCheck(g.dots_left > 100 && g.dots[g.player_y - 1][g.player_x] != 0,
              "the next level rebuilds the dot field");
}

static void SwarmChecks(void) {
    swarm_game g;
    SwarmInit(&g, 21);
    MockCheck(g.alive && !g.over && g.lives == SWARM_LIVES,
              "swarm starts with 3 lives");
    MockCheck(g.wave == 1 && g.score == 0 && g.enemy_alive == SWARM_ENEMIES,
              "swarm starts wave 1 with 15 enemies");
    MockCheck(g.player_x == SWARM_COLS / 2 && g.player_y == SWARM_PLAYER_Y,
              "player ship starts at the bottom center");
    bool bounds_ok = true;
    for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
        if (!g.enemies[i].alive || g.enemies[i].x < 0 || g.enemies[i].x >= SWARM_COLS ||
            g.enemies[i].y < 0 || g.enemies[i].y >= SWARM_ROWS) {
            bounds_ok = false;
        }
    }
    MockCheck(bounds_ok, "swarm formation starts inside the board");

    g.player_x = 0;
    SwarmMove(&g, -1);
    MockCheck(g.player_x == 0, "swarm ship clamps at the left wall");
    g.player_x = SWARM_COLS - 1;
    SwarmMove(&g, 1);
    MockCheck(g.player_x == SWARM_COLS - 1, "swarm ship clamps at the right wall");

    swarm_game f;
    SwarmInit(&f, 5);
    f.enemies[0].x = f.player_x;
    f.enemies[0].y = f.player_y - 2;
    f.enemies[0].alive = true;
    f.enemies[0].diving = false;
    f.enemy_alive = SWARM_ENEMIES;
    SwarmFire(&f);
    MockCheck(!f.enemies[0].alive, "a fired shot kills the enemy in its path");
    MockCheck(f.enemy_alive == SWARM_ENEMIES - 1, "the kill reduces the enemy count");
    MockCheck(f.score == 30, "the top-row enemy is worth 30 points");
    MockCheck(!f.player_bullet, "the shot is consumed on a hit");

    swarm_game hit;
    SwarmInit(&hit, 6);
    hit.enemy_bullets[0].x = hit.player_x;
    hit.enemy_bullets[0].y = hit.player_y - 1;
    hit.enemy_bullets[0].alive = true;
    SwarmWait(&hit);
    MockCheck(hit.lives == SWARM_LIVES - 1, "an enemy bullet costs a life");
    MockCheck(hit.alive, "lives remain after the first hit");
    bool bullets_clear = true;
    for (int32_t i = 0; i < SWARM_MAX_BULLETS; ++i) {
        if (hit.enemy_bullets[i].alive) bullets_clear = false;
    }
    MockCheck(bullets_clear, "the enemy volley is cleared after a hit");

    swarm_game over;
    SwarmInit(&over, 6);
    over.lives = 1;
    over.enemy_bullets[0].x = over.player_x;
    over.enemy_bullets[0].y = over.player_y - 1;
    over.enemy_bullets[0].alive = true;
    SwarmWait(&over);
    MockCheck(over.over && !over.alive && over.lives == 0,
              "the last life ends the swarm game");

    swarm_game clear;
    SwarmInit(&clear, 8);
    for (int32_t i = 1; i < SWARM_ENEMIES; ++i) clear.enemies[i].alive = false;
    clear.enemies[0].x = clear.player_x;
    clear.enemies[0].y = clear.player_y - 2;
    clear.enemies[0].alive = true;
    clear.enemies[0].diving = false;
    clear.enemy_alive = 1;
    SwarmFire(&clear);
    MockCheck(clear.cleared && clear.enemy_alive == 0, "killing the last enemy clears the wave");
    MockCheck(clear.score == 130, "clearing a wave adds a 100 point bonus");
    const int32_t lives_before = clear.lives;
    SwarmNextWave(&clear);
    MockCheck(clear.wave == 2 && !clear.cleared && clear.enemy_alive == SWARM_ENEMIES,
              "next wave rebuilds the formation");
    MockCheck(clear.score == 130 && clear.lives == lives_before,
              "next wave keeps score and lives");

    swarm_game sway;
    SwarmInit(&sway, 4);
    sway.fire_countdown = 99;
    sway.dive_countdown = 99;
    for (int32_t i = 0; i < 4; ++i) SwarmWait(&sway);
    MockCheck(sway.form_x == 1, "the formation sways one cell after its period");
    MockCheck(sway.enemies[0].x == 4, "all formation enemies move with the sway");

    swarm_game dive;
    SwarmInit(&dive, 4);
    dive.fire_countdown = 99;
    dive.dive_countdown = 1;
    SwarmWait(&dive);
    bool diving = false;
    for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
        if (dive.enemies[i].diving) diving = true;
    }
    MockCheck(diving, "a formation enemy dives on its countdown");

    swarm_game fire;
    SwarmInit(&fire, 4);
    fire.fire_countdown = 1;
    fire.dive_countdown = 99;
    SwarmWait(&fire);
    bool bullet = false;
    for (int32_t i = 0; i < SWARM_MAX_BULLETS; ++i) {
        if (fire.enemy_bullets[i].alive) bullet = true;
    }
    MockCheck(bullet, "formation enemies fire on their countdown");
}

static void LayoutChecks(void) {
    menu_layout_t menu;
    MenuLayout(684, 1216, &menu);
    MockCheck(MenuRowAt(&menu, menu.rows[0].x + 10, menu.rows[0].y + 10) == 0, "menu row 0 hit");
    MockCheck(MenuRowAt(&menu, menu.rows[1].x + 10, menu.rows[1].y + 10) == 1, "menu row 1 hit");
    MockCheck(MenuRowAt(&menu, menu.rows[2].x + 10, menu.rows[2].y + 10) == 2, "menu row 2 hit");
    MockCheck(MenuRowAt(&menu, menu.rows[3].x + 10, menu.rows[3].y + 10) == 3, "menu row 3 hit");
    MockCheck(MenuRowAt(&menu, menu.rows[4].x + 10, menu.rows[4].y + 10) == 4, "menu row 4 hit");
    MockCheck(MenuRowAt(&menu, menu.rows[5].x + 10, menu.rows[5].y + 10) == 5, "menu row 5 hit");
    MockCheck(MenuRowAt(&menu, 684 - 2, 1216 - 2) == -1, "empty menu area misses");
    MockCheck(MenuSettingAt(&menu, menu.setting.x + 10, menu.setting.y + 10),
              "timer setting row hit");
    MockCheck(!MenuSettingAt(&menu, menu.rows[0].x + 10, menu.rows[0].y + 10),
              "setting row does not overlap the chess card");
    MockCheck(menu.rows[5].y + menu.rows[5].h <= menu.setting.y,
              "the last game row stays above the timer setting");
    for (int32_t i = 0; i < 6; ++i) {
        MockCheck(menu.rows[i].y + menu.rows[i].h <= 1216 - 72,
                  "menu rows stay above the footer");
    }
    MockCheck(menu.setting.y + menu.setting.h <= 1216 - 72,
              "the timer setting stays above the footer");

    snake_layout_t snake;
    SnakeLayout(684, 1216, &snake);
    MockCheck(snake.cell >= 20 && snake.board.w == snake.cell * SNAKE_COLS &&
                  snake.board.h == snake.cell * SNAKE_ROWS,
              "snake board is a 20x20 grid of touch-sized cells");
    MockCheck(snake.board.x >= 0 && snake.board.x + snake.board.w <= 684 &&
                  snake.board.y >= 0 && snake.board.y + snake.board.h <= 1216,
              "snake board fits on the screen");
    MockCheck(SnakeCellAt(&snake, snake.board.x + 2, snake.board.y + 2) == 0,
              "snake cell (0,0) hit");
    MockCheck(SnakeCellAt(&snake, snake.board.x + snake.board.w - 2,
                          snake.board.y + snake.board.h - 2) == SNAKE_CELLS - 1,
              "snake cell (19,19) hit");
    MockCheck(SnakeCellAt(&snake, snake.board.x - 2, snake.board.y) == -1,
              "outside the snake board misses");
    for (int32_t i = 0; i < SNAKE_BTN_COUNT; ++i) {
        MockCheck(SnakeButtonAt(&snake, snake.buttons[i].x + 2, snake.buttons[i].y + 2) == i,
                  "snake button hit");
        MockCheck(snake.buttons[i].x >= 0 &&
                      snake.buttons[i].x + snake.buttons[i].w <= 684 &&
                      snake.buttons[i].y >= 0 &&
                      snake.buttons[i].y + snake.buttons[i].h <= 1216,
                  "snake button on screen");
        MockCheck(!RectContains(snake.board, snake.buttons[i].x + 2,
                                snake.buttons[i].y + 2),
                  "snake button does not overlap the board");
    }
    for (int32_t i = 0; i < SNAKE_BTN_COUNT; ++i) {
        for (int32_t j = i + 1; j < SNAKE_BTN_COUNT; ++j) {
            if (RectContains(snake.buttons[i], snake.buttons[j].x + 2,
                             snake.buttons[j].y + 2)) {
                MockCheck(false, "snake buttons do not overlap each other");
            }
        }
    }

    /* The device drawable area is 684x1172 (1216 minus the 44 px shell bar). */
    snake_layout_t device;
    SnakeLayout(684, 1172, &device);
    MockCheck(device.cell >= 20 && device.board.x >= 0 &&
                  device.board.x + device.board.w <= 684 &&
                  device.board.y + device.board.h <= 1172,
              "snake board fits the device app area");
    bool buttons_ok = true;
    for (int32_t i = 0; i < SNAKE_BTN_COUNT; ++i) {
        if (device.buttons[i].x < 0 || device.buttons[i].x + device.buttons[i].w > 684 ||
            device.buttons[i].y < 0 || device.buttons[i].y + device.buttons[i].h > 1172 ||
            RectContains(device.board, device.buttons[i].x + 2, device.buttons[i].y + 2) ||
            RectContains(device.score, device.buttons[i].x + 2, device.buttons[i].y + 2)) {
            buttons_ok = false;
        }
    }
    MockCheck(buttons_ok, "snake buttons fit the device app area without overlap");

    pong_layout_t pong;
    PongLayout(684, 1216, &pong);
    MockCheck(pong.board.w == pong.cell * PONG_COLS &&
                  pong.board.h == pong.cell * PONG_ROWS &&
                  pong.board.x >= 0 && pong.board.x + pong.board.w <= 684 &&
                  pong.board.y + pong.board.h <= 1216,
              "pong court fits an exact cell grid on screen");
    bool pong_ok = true;
    for (int32_t i = 0; i < PONG_BTN_COUNT; ++i) {
        if (PongButtonAt(&pong, pong.buttons[i].x + 2, pong.buttons[i].y + 2) != i) pong_ok = false;
        if (pong.buttons[i].x < 0 || pong.buttons[i].x + pong.buttons[i].w > 684 ||
            pong.buttons[i].y < 0 || pong.buttons[i].y + pong.buttons[i].h > 1216 ||
            RectContains(pong.board, pong.buttons[i].x + 2, pong.buttons[i].y + 2) ||
            RectContains(pong.score, pong.buttons[i].x + 2, pong.buttons[i].y + 2)) {
            pong_ok = false;
        }
    }
    MockCheck(pong_ok, "pong buttons are on screen, hit-testable and clear of the court");
    pong_layout_t pong_dev;
    PongLayout(684, 1172, &pong_dev);
    MockCheck(pong_dev.board.x >= 0 && pong_dev.board.x + pong_dev.board.w <= 684 &&
                  pong_dev.board.y + pong_dev.board.h <= 1172 &&
                  pong_dev.buttons[PONG_BTN_NEW].y + pong_dev.buttons[PONG_BTN_NEW].h <= 1172,
              "pong layout fits the device app area");

    chase_layout_t chase;
    ChaseLayout(684, 1216, &chase);
    MockCheck(chase.board.w == chase.cell * CHASE_COLS &&
                  chase.board.h == chase.cell * CHASE_ROWS &&
                  chase.board.x >= 0 && chase.board.x + chase.board.w <= 684 &&
                  chase.board.y + chase.board.h <= 1216,
              "dot chase maze fits an exact cell grid on screen");
    bool chase_ok = true;
    for (int32_t i = 0; i < CHASE_BTN_COUNT; ++i) {
        if (ChaseButtonAt(&chase, chase.buttons[i].x + 2, chase.buttons[i].y + 2) != i) chase_ok = false;
        if (chase.buttons[i].x < 0 || chase.buttons[i].x + chase.buttons[i].w > 684 ||
            chase.buttons[i].y < 0 || chase.buttons[i].y + chase.buttons[i].h > 1216 ||
            RectContains(chase.board, chase.buttons[i].x + 2, chase.buttons[i].y + 2)) {
            chase_ok = false;
        }
    }
    MockCheck(chase_ok, "dot chase buttons are on screen, hit-testable and clear of the maze");
    chase_layout_t chase_dev;
    ChaseLayout(684, 1172, &chase_dev);
    MockCheck(chase_dev.cell >= 20 && chase_dev.board.x >= 0 &&
                  chase_dev.board.x + chase_dev.board.w <= 684 &&
                  chase_dev.board.y + chase_dev.board.h <= 1172 &&
                  chase_dev.buttons[CHASE_BTN_NEW].y + chase_dev.buttons[CHASE_BTN_NEW].h <= 1172 &&
                  chase_dev.buttons[CHASE_BTN_DOWN].y + chase_dev.buttons[CHASE_BTN_DOWN].h <=
                      chase_dev.buttons[CHASE_BTN_NEW].y,
              "dot chase layout fits the device app area");

    swarm_layout_t swarm;
    SwarmLayout(684, 1216, &swarm);
    MockCheck(swarm.board.w == swarm.cell * SWARM_COLS &&
                  swarm.board.h == swarm.cell * SWARM_ROWS &&
                  swarm.board.x >= 0 && swarm.board.x + swarm.board.w <= 684 &&
                  swarm.board.y + swarm.board.h <= 1216,
              "star swarm board fits an exact cell grid on screen");
    bool swarm_ok = true;
    for (int32_t i = 0; i < SWARM_BTN_COUNT; ++i) {
        if (SwarmButtonAt(&swarm, swarm.buttons[i].x + 2, swarm.buttons[i].y + 2) != i) swarm_ok = false;
        if (swarm.buttons[i].x < 0 || swarm.buttons[i].x + swarm.buttons[i].w > 684 ||
            swarm.buttons[i].y < 0 || swarm.buttons[i].y + swarm.buttons[i].h > 1216 ||
            RectContains(swarm.board, swarm.buttons[i].x + 2, swarm.buttons[i].y + 2)) {
            swarm_ok = false;
        }
    }
    MockCheck(swarm_ok, "star swarm buttons are on screen, hit-testable and clear of the board");
    swarm_layout_t swarm_dev;
    SwarmLayout(684, 1172, &swarm_dev);
    MockCheck(swarm_dev.cell >= 20 && swarm_dev.board.x >= 0 &&
                  swarm_dev.board.x + swarm_dev.board.w <= 684 &&
                  swarm_dev.board.y + swarm_dev.board.h <= 1172 &&
                  swarm_dev.buttons[SWARM_BTN_NEW].y + swarm_dev.buttons[SWARM_BTN_NEW].h <= 1172,
              "star swarm layout fits the device app area");

    chess_layout_t chess;
    ChessLayout(684, 1216, &chess);
    MockCheck(chess.cell > 40, "chess squares are touch sized");
    MockCheck(ChessSquareAt(&chess, chess.board.x + 2, chess.board.y + 2) == 56,
              "top-left visual square is a8");
    MockCheck(ChessSquareAt(&chess, chess.board.x + chess.cell * 7 + 2,
                            chess.board.y + chess.cell * 7 + 2) == 7,
              "bottom-right visual square is h1");
    MockCheck(ChessSquareAt(&chess, chess.board.x - 2, chess.board.y) == -1,
              "outside the board misses");
    for (int32_t i = 0; i < CHESS_BTN_COUNT; ++i) {
        MockCheck(ChessButtonAt(&chess, chess.buttons[i].x + 2, chess.buttons[i].y + 2) == i,
                  "chess button hit");
    }

    sudoku_layout_t sudoku;
    SudokuLayout(684, 1216, &sudoku);
    MockCheck(SudokuCellAt(&sudoku, sudoku.grid.x + 2, sudoku.grid.y + 2) == 0,
              "top-left sudoku cell is 0");
    MockCheck(SudokuCellAt(&sudoku, sudoku.grid.x + sudoku.cell * 8 + 2,
                           sudoku.grid.y + sudoku.cell * 8 + 2) == 80,
              "bottom-right sudoku cell is 80");
    MockCheck(SudokuCellAt(&sudoku, sudoku.grid.x - 2, sudoku.grid.y) == -1,
              "outside the sudoku grid misses");
    for (int32_t i = 0; i < SUDOKU_KEY_COUNT; ++i) {
        MockCheck(SudokuKeyAt(&sudoku, sudoku.keys[i].x + 2, sudoku.keys[i].y + 2) == i,
                  "digit pad hit");
    }
    for (int32_t i = 0; i < SUDOKU_ACT_COUNT; ++i) {
        MockCheck(SudokuActionAt(&sudoku, sudoku.actions[i].x + 2, sudoku.actions[i].y + 2) == i,
                  "sudoku action hit");
    }
    for (int32_t i = 0; i < CHESS_BTN_COUNT; ++i) {
        MockCheck(!RectContains(chess.buttons[i], chess.board.x + chess.cell / 2,
                                chess.board.y + chess.cell / 2),
                  "board does not overlap a chess button");
    }

    sudoku_new_layout_t fresh;
    SudokuNewLayout(684, 1216, &fresh);
    for (int32_t i = 0; i < SUDOKU_LEVELS; ++i) {
        MockCheck(SudokuNewRowAt(&fresh, fresh.rows[i].x + 2, fresh.rows[i].y + 2) == i,
                  "difficulty row hit");
    }
    MockCheck(SudokuNewCancelAt(&fresh, fresh.cancel.x + 2, fresh.cancel.y + 2),
              "cancel button hit");
}

static bool RectsOverlap(mos_rect_t a, mos_rect_t b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

static void CheckRectInside(mos_rect_t rect, int32_t width, int32_t height, const char* what) {
    MockCheck(rect.x >= 0 && rect.y >= 0 && rect.w > 0 && rect.h > 0 &&
                  rect.x + rect.w <= width && rect.y + rect.h <= height,
              what);
}

static void NewGameLayoutChecks(void) {
    arcade_layout_t arcade;
    ArcadeLayout(684, 1216, &arcade);
    for (int32_t i = 0; i < ARCADE_ROWS; ++i) {
        MockCheck(ArcadeRowAt(&arcade, arcade.rows[i].x + 4, arcade.rows[i].y + 4) == i,
                  "arcade row hit");
        CheckRectInside(arcade.rows[i], 684, 1216, "arcade row inside portrait");
    }
    MockCheck(ArcadeBackAt(&arcade, arcade.back.x + 4, arcade.back.y + 4),
              "arcade back button hit");
    CheckRectInside(arcade.back, 684, 1216, "arcade back inside portrait");

    const int32_t portrait_sizes[2][2] = {{684, 1216}, {684, 1172}};
    for (int32_t s = 0; s < 2; ++s) {
        const int32_t w = portrait_sizes[s][0];
        const int32_t h = portrait_sizes[s][1];
        solitaire_layout_t sol;
        SolitaireLayout(w, h, &sol);
        MockCheck(sol.card_w >= 60 && sol.card_h >= 80, "solitaire cards are touch sized");
        CheckRectInside(sol.stock, w, h, "solitaire stock inside");
        CheckRectInside(sol.waste, w, h, "solitaire waste inside");
        for (int32_t i = 0; i < SOLITAIRE_SUITS; ++i) {
            CheckRectInside(sol.foundation[i], w, h, "solitaire foundation inside");
        }
        for (int32_t i = 0; i < SOLITAIRE_COLS; ++i) {
            CheckRectInside(sol.column[i], w, h, "solitaire column inside");
        }
        for (int32_t i = 0; i < SOL_BTN_COUNT; ++i) {
            CheckRectInside(sol.buttons[i], w, h, "solitaire button inside");
            MockCheck(SolitaireButtonAt(&sol, sol.buttons[i].x + 2, sol.buttons[i].y + 2) == i,
                      "solitaire button hit");
            MockCheck(!RectsOverlap(sol.buttons[i], sol.column[0]) &&
                          !RectsOverlap(sol.buttons[i], sol.column[6]),
                      "solitaire buttons clear of the tableau");
        }
        solitaire_game game;
        SolitaireInit(&game, 42);
        int32_t hit_pile = -1;
        mos_rect_t card;
        SolitairePileCardRect(&game, &sol, 3, game.tableau_len[3] - 1, &card);
        CheckRectInside(card, w, h, "solitaire tableau card on screen");
        MockCheck(SolitairePileHit(&game, &sol, card.x + 4, card.y + 4, &hit_pile) ==
                          (int32_t)game.tableau_len[3] - 1 && hit_pile == 3,
                  "solitaire top card hit returns its pile and card");
        MockCheck(SolitairePileHit(&game, &sol, sol.stock.x - 4, sol.stock.y - 4, &hit_pile) ==
                          -1 && hit_pile == -1,
                  "outside solitaire cards misses");
        MockCheck(SolitairePileHit(&game, &sol, sol.column[5].x + 3,
                                   sol.tableau_top + 40, &hit_pile) >= 0 && hit_pile == 5,
                  "solitaire pile hit reports the column");
        MockCheck(SolitairePileHit(&game, &sol, sol.column[5].x + 3,
                                   sol.card_limit_y + 2, &hit_pile) == -1,
                  "below the tableau misses");

        mines_layout_t mines;
        MinesLayout(w, h, &mines);
        MockCheck(mines.cell >= 40, "mines tiles are touch sized in portrait");
        CheckRectInside(mines.grid, w, h, "mines grid inside portrait");
        CheckRectInside(mines.status, w, h, "mines status inside portrait");
        MockCheck(MinesCellAt(&mines, mines.grid.x + 2, mines.grid.y + 2) == 0,
                  "mines top-left cell hit");
        MockCheck(MinesCellAt(&mines, mines.grid.x + 8 * mines.cell + 2,
                              mines.grid.y + 8 * mines.cell + 2) == 80,
                  "mines bottom-right cell hit");
        MockCheck(MinesCellAt(&mines, mines.grid.x - 2, mines.grid.y) == -1,
                  "outside the mines grid misses");
        for (int32_t i = 0; i < MINES_BTN_COUNT; ++i) {
            CheckRectInside(mines.buttons[i], w, h, "mines button inside portrait");
            MockCheck(MinesButtonAt(&mines, mines.buttons[i].x + 2, mines.buttons[i].y + 2) == i,
                      "mines button hit");
            MockCheck(!RectsOverlap(mines.buttons[i], mines.grid),
                      "mines button clear of the grid");
        }
    }

    const int32_t landscape_sizes[2][2] = {{800, 480}, {800, 524}};
    for (int32_t s = 0; s < 2; ++s) {
        const int32_t w = landscape_sizes[s][0];
        const int32_t h = landscape_sizes[s][1];

        menu_layout_t menu;
        MenuLayout(w, h, &menu);
        bool menu_ok = true;
        for (int32_t i = 0; i < 6; ++i) {
            if (menu.rows[i].x < 0 || menu.rows[i].y < 0 || menu.rows[i].w <= 0 ||
                menu.rows[i].h <= 0 || menu.rows[i].x + menu.rows[i].w > w ||
                menu.rows[i].y + menu.rows[i].h > h) {
                menu_ok = false;
            }
            if (MenuRowAt(&menu, menu.rows[i].x + 4, menu.rows[i].y + 4) != i) menu_ok = false;
            for (int32_t j = i + 1; j < 6; ++j) {
                if (RectsOverlap(menu.rows[i], menu.rows[j])) menu_ok = false;
            }
        }
        if (menu.setting.x < 0 || menu.setting.x + menu.setting.w > w ||
            menu.setting.y < 0 || menu.setting.y + menu.setting.h > h ||
            !MenuSettingAt(&menu, menu.setting.x + 4, menu.setting.y + 4) ||
            menu.footer.y + menu.footer.h > h) {
            menu_ok = false;
        }
        for (int32_t i = 0; i < 6; ++i) {
            if (RectsOverlap(menu.setting, menu.rows[i])) menu_ok = false;
        }
        MockCheck(menu_ok, "landscape menu fits, hits and does not overlap");

        ArcadeLayout(w, h, &arcade);
        bool arcade_ok = true;
        for (int32_t i = 0; i < ARCADE_ROWS; ++i) {
            if (arcade.rows[i].x < 0 || arcade.rows[i].x + arcade.rows[i].w > w ||
                arcade.rows[i].y < 0 || arcade.rows[i].y + arcade.rows[i].h > h ||
                ArcadeRowAt(&arcade, arcade.rows[i].x + 4, arcade.rows[i].y + 4) != i) {
                arcade_ok = false;
            }
        }
        if (arcade.back.x < 0 || arcade.back.x + arcade.back.w > w ||
            arcade.back.y < 0 || arcade.back.y + arcade.back.h > h ||
            !ArcadeBackAt(&arcade, arcade.back.x + 4, arcade.back.y + 4)) {
            arcade_ok = false;
        }
        for (int32_t i = 0; i < ARCADE_ROWS; ++i) {
            if (RectsOverlap(arcade.rows[i], arcade.back)) arcade_ok = false;
        }
        MockCheck(arcade_ok, "landscape arcade menu fits and hits");

        solitaire_layout_t sol;
        SolitaireLayout(w, h, &sol);
        CheckRectInside(sol.stock, w, h, "landscape solitaire stock inside");
        CheckRectInside(sol.waste, w, h, "landscape solitaire waste inside");
        for (int32_t i = 0; i < SOLITAIRE_SUITS; ++i) {
            CheckRectInside(sol.foundation[i], w, h, "landscape solitaire foundation inside");
            MockCheck(!RectsOverlap(sol.foundation[i], sol.stock) &&
                          !RectsOverlap(sol.foundation[i], sol.waste),
                      "landscape solitaire top row does not overlap");
        }
        for (int32_t i = 0; i < SOLITAIRE_COLS; ++i) {
            CheckRectInside(sol.column[i], w, h, "landscape solitaire column inside");
            if (i > 0) {
                MockCheck(!RectsOverlap(sol.column[i], sol.column[i - 1]),
                          "landscape solitaire columns do not overlap");
            }
        }
        for (int32_t i = 0; i < SOL_BTN_COUNT; ++i) {
            CheckRectInside(sol.buttons[i], w, h, "landscape solitaire button inside");
            MockCheck(SolitaireButtonAt(&sol, sol.buttons[i].x + 2, sol.buttons[i].y + 2) == i,
                      "landscape solitaire button hit");
        }
        MockCheck(!RectsOverlap(sol.buttons[0], sol.buttons[1]),
                  "landscape solitaire buttons do not overlap");
        solitaire_game game;
        SolitaireInit(&game, 7);
        for (int32_t pile = 0; pile < SOLITAIRE_COLS; ++pile) {
            mos_rect_t card;
            SolitairePileCardRect(&game, &sol, pile, game.tableau_len[pile] - 1, &card);
            if (card.x < 0 || card.x + card.w > w || card.y < 0 || card.y + card.h > h) {
                MockCheck(false, "landscape solitaire dealt cards fit the screen");
                break;
            }
        }
        int32_t hit_pile = -1;
        mos_rect_t card;
        SolitairePileCardRect(&game, &sol, 6, game.tableau_len[6] - 1, &card);
        MockCheck(SolitairePileHit(&game, &sol, card.x + 4, card.y + 4, &hit_pile) ==
                          (int32_t)game.tableau_len[6] - 1 && hit_pile == 6,
                  "landscape solitaire top card hit");
        for (int32_t i = 0; i < SOL_BTN_COUNT; ++i) {
            MockCheck(!RectsOverlap(sol.buttons[i], sol.column[6]),
                      "landscape solitaire buttons clear of the tableau");
        }

        mines_layout_t mines;
        MinesLayout(w, h, &mines);
        CheckRectInside(mines.grid, w, h, "landscape mines grid inside");
        MockCheck(mines.cell >= 40, "landscape mines tiles are touch sized");
        CheckRectInside(mines.status, w, h, "landscape mines status inside");
        for (int32_t i = 0; i < MINES_BTN_COUNT; ++i) {
            CheckRectInside(mines.buttons[i], w, h, "landscape mines button inside");
            MockCheck(MinesButtonAt(&mines, mines.buttons[i].x + 2, mines.buttons[i].y + 2) == i,
                      "landscape mines button hit");
            MockCheck(!RectsOverlap(mines.buttons[i], mines.grid),
                      "landscape mines button clear of the grid");
        }
        MockCheck(MinesCellAt(&mines, mines.grid.x + mines.cell * 8 + 2,
                              mines.grid.y + mines.cell * 8 + 2) == 80,
                  "landscape mines bottom-right cell hit");

        chess_layout_t chess;
        ChessLayout(w, h, &chess);
        CheckRectInside(chess.board, w, h, "landscape chess board inside");
        CheckRectInside(chess.status, w, h, "landscape chess status inside");
        MockCheck(chess.cell >= 40, "landscape chess squares are touch sized");
        for (int32_t i = 0; i < CHESS_BTN_COUNT; ++i) {
            CheckRectInside(chess.buttons[i], w, h, "landscape chess button inside");
            MockCheck(ChessButtonAt(&chess, chess.buttons[i].x + 2, chess.buttons[i].y + 2) == i,
                      "landscape chess button hit");
            MockCheck(!RectsOverlap(chess.buttons[i], chess.board),
                      "landscape chess button clear of the board");
        }
        MockCheck(ChessSquareAt(&chess, chess.board.x + 2, chess.board.y + 2) == 56,
                  "landscape chess top-left square is a8");

        sudoku_layout_t sudoku;
        SudokuLayout(w, h, &sudoku);
        CheckRectInside(sudoku.grid, w, h, "landscape sudoku grid inside");
        CheckRectInside(sudoku.status, w, h, "landscape sudoku status inside");
        MockCheck(sudoku.cell >= 40, "landscape sudoku cells are touch sized");
        for (int32_t i = 0; i < SUDOKU_KEY_COUNT; ++i) {
            CheckRectInside(sudoku.keys[i], w, h, "landscape sudoku key inside");
            MockCheck(SudokuKeyAt(&sudoku, sudoku.keys[i].x + 2, sudoku.keys[i].y + 2) == i,
                      "landscape sudoku key hit");
            MockCheck(!RectsOverlap(sudoku.keys[i], sudoku.grid),
                      "landscape sudoku key clear of the grid");
        }
        for (int32_t i = 0; i < SUDOKU_ACT_COUNT; ++i) {
            CheckRectInside(sudoku.actions[i], w, h, "landscape sudoku action inside");
            MockCheck(SudokuActionAt(&sudoku, sudoku.actions[i].x + 2,
                                     sudoku.actions[i].y + 2) == i,
                      "landscape sudoku action hit");
            MockCheck(!RectsOverlap(sudoku.actions[i], sudoku.grid),
                      "landscape sudoku action clear of the grid");
            if (i > 0) {
                MockCheck(!RectsOverlap(sudoku.actions[i], sudoku.actions[0]),
                          "landscape sudoku actions do not overlap");
            }
        }
        MockCheck(SudokuCellAt(&sudoku, sudoku.grid.x + 2, sudoku.grid.y + 2) == 0,
                  "landscape sudoku top-left cell hit");

        sudoku_new_layout_t fresh;
        SudokuNewLayout(w, h, &fresh);
        bool fresh_ok = true;
        for (int32_t i = 0; i < SUDOKU_LEVELS; ++i) {
            if (fresh.rows[i].x < 0 || fresh.rows[i].x + fresh.rows[i].w > w ||
                fresh.rows[i].y < 0 || fresh.rows[i].y + fresh.rows[i].h > h ||
                SudokuNewRowAt(&fresh, fresh.rows[i].x + 2, fresh.rows[i].y + 2) != i) {
                fresh_ok = false;
            }
        }
        if (fresh.cancel.x < 0 || fresh.cancel.x + fresh.cancel.w > w ||
            fresh.cancel.y < 0 || fresh.cancel.y + fresh.cancel.h > h ||
            !SudokuNewCancelAt(&fresh, fresh.cancel.x + 2, fresh.cancel.y + 2)) {
            fresh_ok = false;
        }
        MockCheck(fresh_ok, "landscape sudoku chooser fits and hits");

        snake_layout_t snake;
        SnakeLayout(w, h, &snake);
        CheckRectInside(snake.board, w, h, "landscape snake board inside");
        CheckRectInside(snake.score, w, h, "landscape snake score inside");
        MockCheck(snake.cell >= 20 && snake.board.w == snake.cell * SNAKE_COLS &&
                      snake.board.h == snake.cell * SNAKE_ROWS,
                  "landscape snake board is an exact grid");
        for (int32_t i = 0; i < SNAKE_BTN_COUNT; ++i) {
            CheckRectInside(snake.buttons[i], w, h, "landscape snake button inside");
            MockCheck(SnakeButtonAt(&snake, snake.buttons[i].x + 2, snake.buttons[i].y + 2) == i,
                      "landscape snake button hit");
            MockCheck(!RectsOverlap(snake.buttons[i], snake.board),
                      "landscape snake button clear of the board");
        }

        pong_layout_t pong;
        PongLayout(w, h, &pong);
        CheckRectInside(pong.board, w, h, "landscape pong board inside");
        CheckRectInside(pong.score, w, h, "landscape pong score inside");
        MockCheck(pong.board.w == pong.cell * PONG_COLS &&
                      pong.board.h == pong.cell * PONG_ROWS,
                  "landscape pong court is an exact grid");
        for (int32_t i = 0; i < PONG_BTN_COUNT; ++i) {
            CheckRectInside(pong.buttons[i], w, h, "landscape pong button inside");
            MockCheck(PongButtonAt(&pong, pong.buttons[i].x + 2, pong.buttons[i].y + 2) == i,
                      "landscape pong button hit");
            MockCheck(!RectsOverlap(pong.buttons[i], pong.board),
                      "landscape pong button clear of the court");
        }

        chase_layout_t chase;
        ChaseLayout(w, h, &chase);
        CheckRectInside(chase.board, w, h, "landscape chase board inside");
        MockCheck(chase.board.w == chase.cell * CHASE_COLS &&
                      chase.board.h == chase.cell * CHASE_ROWS && chase.cell >= 20,
                  "landscape chase maze is an exact touch-sized grid");
        for (int32_t i = 0; i < CHASE_BTN_COUNT; ++i) {
            CheckRectInside(chase.buttons[i], w, h, "landscape chase button inside");
            MockCheck(ChaseButtonAt(&chase, chase.buttons[i].x + 2,
                                    chase.buttons[i].y + 2) == i,
                      "landscape chase button hit");
            MockCheck(!RectsOverlap(chase.buttons[i], chase.board),
                      "landscape chase button clear of the maze");
        }

        swarm_layout_t swarm;
        SwarmLayout(w, h, &swarm);
        CheckRectInside(swarm.board, w, h, "landscape swarm board inside");
        MockCheck(swarm.board.w == swarm.cell * SWARM_COLS &&
                      swarm.board.h == swarm.cell * SWARM_ROWS && swarm.cell >= 20,
                  "landscape swarm board is an exact touch-sized grid");
        for (int32_t i = 0; i < SWARM_BTN_COUNT; ++i) {
            CheckRectInside(swarm.buttons[i], w, h, "landscape swarm button inside");
            MockCheck(SwarmButtonAt(&swarm, swarm.buttons[i].x + 2,
                                    swarm.buttons[i].y + 2) == i,
                      "landscape swarm button hit");
            MockCheck(!RectsOverlap(swarm.buttons[i], swarm.board),
                      "landscape swarm button clear of the board");
        }
    }
}

static void TapPiece(int32_t square) {
    chess_layout_t layout;
    ChessLayout(g_width, g_height, &layout);
    mos_rect_t rect = ChessCellRect(&layout, square);
    TapRect(rect);
}

static int32_t FirstEmptyCell(void) {
    for (int32_t i = 0; i < SUDOKU_CELLS; ++i) {
        if (g_sudoku.game.values[i] == 0) return i;
    }
    return -1;
}

static void AppFlowChecks(void) {
    MockInit(684, 1216, 0, "en-US");
    int rc = mos_app_main(1, (char*[]){MockArgv0()});
    MockCheck(rc == 0, "mos_app_main returns 0");
    MockCheck(g_view == VIEW_MENU, "starts on the menu");
    MockCheck(MockWidgetCount() == 1, "a single full-screen canvas");
    MockCheck(g_mock_refreshes > 0, "the first frame asks for a refresh");

    menu_layout_t menu;
    MenuLayout(g_width, g_height, &menu);

    bool timer_before = g_sudoku.timer_on;
    TapRect(menu.setting);
    MockCheck(g_sudoku.timer_on != timer_before, "the menu timer row toggles elapsed display");
    char setting[8];
    MockCheck(MockSettingGet(NULL, "games.show_timer", setting, (uint32_t)sizeof(setting)) &&
                  ((setting[0] == '1') == g_sudoku.timer_on),
              "the timer setting is written through to the host");
    TapRect(menu.setting);
    MockCheck(g_sudoku.timer_on == timer_before, "the timer row toggles back");

    /* Solitaire: draw/recycle, then a crafted near-win move saves the win */
    TapRect(menu.rows[0]);
    MockCheck(g_view == VIEW_SOLITAIRE, "solitaire row opens the card screen");
    MockCheck(g_solitaire.stock_len == 24 && g_solitaire.waste_len == 0,
              "solitaire starts with a full stock and empty waste");
    solitaire_layout_t sol;
    SolitaireLayout(g_width, g_height, &sol);
    TapRect(sol.stock);
    MockCheck(g_solitaire.stock_len == 23 && g_solitaire.waste_len == 1,
              "tapping the stock draws one card to the waste");
    for (int32_t i = 0; i < 23; ++i) TapRect(sol.stock);
    MockCheck(g_solitaire.stock_len == 0 && g_solitaire.waste_len == 24,
              "drawing the whole stock fills the waste");
    TapRect(sol.stock);
    MockCheck(g_solitaire.stock_len == 24 && g_solitaire.waste_len == 0,
              "tapping the empty stock recycles the waste");
    memset(&g_solitaire, 0, sizeof(g_solitaire));
    g_solitaire.foundation[0] = 13;
    g_solitaire.foundation[1] = 13;
    g_solitaire.foundation[2] = 13;
    g_solitaire.foundation[3] = 12;
    g_solitaire.waste_len = 1;
    g_solitaire.waste[0] = SolCard(3, 13, true);
    SolitaireClearSelection();
    const int32_t sol_wins_before = g_solitaire_wins;
    TapRect(sol.waste);
    MockCheck(g_sol_sel_kind == SOL_SEL_WASTE, "tapping the waste selects its top card");
    TapRect(sol.foundation[3]);
    MockCheck(SolitaireWon(&g_solitaire), "moving the last king to its foundation wins");
    MockCheck(g_solitaire_wins == sol_wins_before + 1, "a win is counted");
    MockCheck(strncmp(g_solitaire_status, "You win", 7) == 0, "the win status is shown");
    MockCheck(LoadStatValue(SOLITAIRE_STATS_PATH, "wins") == g_solitaire_wins,
              "the solitaire win count is saved");
    TapRect(sol.stock);
    MockCheck(SolitaireWon(&g_solitaire) && g_solitaire.stock_len == 0,
              "a finished solitaire ignores the stock");
    TapRect(sol.buttons[SOL_BTN_NEW]);
    MockCheck(!SolitaireWon(&g_solitaire) && g_solitaire.stock_len == 24 &&
                  g_solitaire.waste_len == 0 && g_solitaire_wins == sol_wins_before + 1,
              "Solitaire New game deals fresh cards and keeps the win count");
    TapRect(sol.buttons[SOL_BTN_MENU]);
    MockCheck(g_view == VIEW_MENU, "solitaire Menu returns to the games menu");

    /* Minesweeper: first tap safe, flag mode, loss, new game, win */
    TapRect(menu.rows[1]);
    MockCheck(g_view == VIEW_MINES, "minesweeper row opens the grid");
    MockCheck(!g_mines.mines_placed && !g_mines.over, "minesweeper starts before any reveal");
    mines_layout_t mines;
    MinesLayout(g_width, g_height, &mines);
    TapAt(mines.grid.x + 4 * mines.cell + mines.cell / 2,
          mines.grid.y + 4 * mines.cell + mines.cell / 2);
    MockCheck(g_mines.mines_placed && !g_mines.mine[40] &&
                  g_mines.state[40] == MINES_STATE_REVEALED &&
                  g_mines.revealed_count >= 9,
              "the first mines tap is safe and opens an area");
    memset(&g_mines, 0, sizeof(g_mines));
    g_mines.seed = 7;
    g_mines.mines_placed = true;
    g_mines.mine[0] = 1;
    g_mines.adjacent[1] = 1;
    TapRect(mines.buttons[MINES_BTN_FLAG]);
    MockCheck(g_mines_flag_mode, "the Flag button turns flag mode on");
    int32_t flag_cell = -1;
    for (int32_t i = 0; i < MINES_CELLS; ++i) {
        if (g_mines.state[i] == MINES_STATE_HIDDEN) {
            flag_cell = i;
            break;
        }
    }
    MockCheck(flag_cell >= 0, "a hidden mines tile exists");
    if (flag_cell >= 0) {
        TapAt(mines.grid.x + (flag_cell % 9) * mines.cell + mines.cell / 2,
              mines.grid.y + (flag_cell / 9) * mines.cell + mines.cell / 2);
        MockCheck(g_mines.state[flag_cell] == MINES_STATE_FLAGGED && g_mines.flagged == 1 &&
                      MinesRemaining(&g_mines) == MINES_MINES - 1,
                  "flag mode flags a hidden tile and lowers the counter");
        TapAt(mines.grid.x + (flag_cell % 9) * mines.cell + mines.cell / 2,
              mines.grid.y + (flag_cell / 9) * mines.cell + mines.cell / 2);
        MockCheck(g_mines.state[flag_cell] == MINES_STATE_HIDDEN && g_mines.flagged == 0,
                  "flag mode toggles the flag off again");
    }
    TapRect(mines.buttons[MINES_BTN_FLAG]);
    MockCheck(!g_mines_flag_mode, "the Flag button turns flag mode off");
    int32_t mine_cell = -1;
    for (int32_t i = 0; i < MINES_CELLS; ++i) {
        if (g_mines.mine[i] && g_mines.state[i] == MINES_STATE_HIDDEN) {
            mine_cell = i;
            break;
        }
    }
    const int32_t mines_losses_before = g_mines_losses;
    MockCheck(mine_cell >= 0, "a hidden mine exists for the loss check");
    if (mine_cell >= 0) {
        TapAt(mines.grid.x + (mine_cell % 9) * mines.cell + mines.cell / 2,
              mines.grid.y + (mine_cell / 9) * mines.cell + mines.cell / 2);
        MockCheck(g_mines.over && !g_mines.won, "opening a mine ends the game as a loss");
        MockCheck(g_mines_losses == mines_losses_before + 1, "a loss is counted");
        MockCheck(LoadStatValue(MINES_STATS_PATH, "losses") == g_mines_losses,
                  "the mines loss count is saved");
        MockCheck(strncmp(g_mines_status, "Boom!", 5) == 0, "the loss status is shown");
    }
    TapRect(mines.buttons[MINES_BTN_NEW]);
    MockCheck(!g_mines.over && !g_mines.mines_placed && g_mines.flagged == 0 &&
                  g_mines_losses == mines_losses_before + 1,
              "Mines New game resets the grid and keeps the totals");
    memset(&g_mines, 0, sizeof(g_mines));
    g_mines.seed = 99;
    g_mines.mines_placed = true;
    g_mines.mine[0] = 1;
    g_mines.adjacent[80] = 1;
    for (int32_t i = 10; i < 80; ++i) {
        g_mines.state[i] = MINES_STATE_REVEALED;
        ++g_mines.revealed_count;
    }
    const int32_t mines_wins_before = g_mines_wins;
    TapAt(mines.grid.x + 8 * mines.cell + mines.cell / 2,
          mines.grid.y + 8 * mines.cell + mines.cell / 2);
    MockCheck(g_mines.over && g_mines.won, "opening the last safe tile wins minesweeper");
    MockCheck(g_mines_wins == mines_wins_before + 1, "a mines win is counted");
    MockCheck(LoadStatValue(MINES_STATS_PATH, "wins") == g_mines_wins,
              "the mines win count is saved");
    MockCheck(strncmp(g_mines_status, "Cleared!", 8) == 0, "the win status is shown");
    TapRect(mines.buttons[MINES_BTN_MENU]);
    MockCheck(g_view == VIEW_MENU, "minesweeper Menu returns to the games menu");

    TapRect(menu.rows[2]);
    MockCheck(g_view == VIEW_CHESS, "chess row opens the puzzle screen");
    MockCheck(g_chess.puzzle != NULL, "a puzzle is loaded");
    MockCheck(g_chess.pos.side == g_chess.player_side, "the solver is to move");
    MockCheck(g_chess.ply == 0, "no solution move applied yet");

    /* hint */
    chess_layout_t layout;
    ChessLayout(g_width, g_height, &layout);
    TapRect(layout.buttons[CHESS_BTN_HINT]);
    MockCheck(strncmp(g_chess.status, "Hint:", 5) == 0, "hint names the first move");
    MockCheck(g_chess.hint_from >= 0 && g_chess.hint_to >= 0, "hint squares are set");

    /* illegal move: pick a piece and a square it cannot reach */
    TapPiece(chess_parse_square("a1"));
    TapPiece(chess_parse_square("d4"));
    MockCheck(strcmp(g_chess.status, "Illegal move.") == 0 ||
                  g_chess.selected == chess_parse_square("a1"),
              "an impossible move is rejected");

    /* solve the first puzzle via the expected move */
    char move[6];
    MockCheck(SolutionMoveAt(0, move), "first solution move is readable");
    int32_t from = chess_parse_square(move);
    int32_t to = chess_parse_square(move + 2);
    TapPiece(from);
    MockCheck(g_chess.selected == from, "tapping own piece selects it");
    TapPiece(to);
    MockCheck(g_chess.solved, "the scripted solution solves the puzzle");
    MockCheck(ChessBit(g_chess.index), "the solved bit is persisted in memory");
    MockCheck(strncmp(g_chess.status, "Solved", 6) == 0, "solved status is shown");

    /* next unsolved puzzle, then a wrong-but-legal move */
    TapRect(layout.buttons[CHESS_BTN_NEXT]);
    MockCheck(g_view == VIEW_CHESS && g_chess.puzzle != NULL, "next loads another puzzle");
    int32_t index_before = g_chess.index;
    MockCheck(index_before != 0, "next skips the solved puzzle");

    chess_move legal[CHESS_MAX_MOVES];
    int32_t legal_count = chess_legal_moves(&g_chess.pos, legal, CHESS_MAX_MOVES);
    MockCheck(legal_count > 0, "the new puzzle has legal moves");
    MockCheck(SolutionMoveAt(0, move), "its solution move is readable");
    int32_t expected_from = chess_parse_square(move);
    int32_t expected_to = chess_parse_square(move + 2);
    int32_t wrong_from = -1;
    int32_t wrong_to = -1;
    for (int32_t i = 0; i < legal_count; ++i) {
        if (legal[i].from == expected_from && legal[i].to == expected_to) continue;
        char uci[6];
        chess_square_name(legal[i].from, uci);
        chess_square_name(legal[i].to, uci + 2);
        uci[4] = '\0';
        chess_pos copy = g_chess.pos;
        if (!chess_play_uci(&copy, uci)) continue;
        if (g_chess.puzzle->mate == 1 && chess_is_mate(&copy)) continue;
        wrong_from = legal[i].from;
        wrong_to = legal[i].to;
        break;
    }
    if (wrong_from >= 0) {
        TapPiece(wrong_from);
        TapPiece(wrong_to);
        MockCheck(strcmp(g_chess.status, "Not the solution.") == 0,
                  "a legal non-solution move is rejected");
        MockCheck(g_chess.ply == 0, "a wrong move does not change the position");
    }

    /* retry resets, reveal finishes without counting */
    TapRect(layout.buttons[CHESS_BTN_RETRY]);
    MockCheck(g_chess.ply == 0 && !g_chess.solved && !g_chess.revealed, "retry resets the puzzle");
    TapRect(layout.buttons[CHESS_BTN_REVEAL]);
    MockCheck(g_chess.revealed, "reveal marks the puzzle revealed");
    MockCheck(g_chess.ply == SolutionMoveCount(), "reveal plays the whole solution");
    MockCheck(!ChessBit(g_chess.index), "a revealed puzzle is not counted");

    TapRect(layout.buttons[CHESS_BTN_FLIP]);
    MockCheck(g_chess.flipped, "flip turns the board around");

    TapRect(layout.buttons[CHESS_BTN_MENU]);
    MockCheck(g_view == VIEW_MENU, "chess menu button returns home");

    /* sudoku: pick a difficulty, place/erase/undo a digit */
    TapRect(menu.rows[3]);
    MockCheck(g_view == VIEW_SUDOKU_NEW, "sudoku starts at the difficulty chooser");
    sudoku_new_layout_t fresh;
    SudokuNewLayout(g_width, g_height, &fresh);
    TapRect(fresh.rows[SUDOKU_MEDIUM]);
    MockCheck(g_view == VIEW_SUDOKU, "medium opens the grid");
    MockCheck(g_sudoku.game.clues >= 28 && g_sudoku.game.clues <= 30, "medium clue count");

    sudoku_layout_t sudoku;
    SudokuLayout(g_width, g_height, &sudoku);
    int32_t cell = FirstEmptyCell();
    MockCheck(cell >= 0, "the puzzle has an empty cell");
    int32_t col = cell % 9;
    int32_t row = cell / 9;
    TapAt(sudoku.grid.x + col * sudoku.cell + sudoku.cell / 2,
          sudoku.grid.y + row * sudoku.cell + sudoku.cell / 2);
    MockCheck(g_sudoku.selected == cell, "tapping a cell selects it");

    TapRect(sudoku.keys[4]); /* digit 5 */
    MockCheck(g_sudoku.game.values[cell] == 5, "the digit pad writes into the cell");
    MockCheck(g_sudoku.undo_count == 1, "the move is on the undo stack");

    TapRect(sudoku.keys[SUDOKU_KEY_ERASE]);
    MockCheck(g_sudoku.game.values[cell] == 0, "erase clears the cell");

    TapRect(sudoku.actions[SUDOKU_ACT_UNDO]);
    MockCheck(g_sudoku.game.values[cell] == 5, "undo restores the erased digit");

    TapRect(sudoku.actions[SUDOKU_ACT_CHECK]);
    MockCheck(g_sudoku_status[0] != '\0', "check produces a status line");

    TapRect(sudoku.actions[SUDOKU_ACT_MENU]);
    MockCheck(g_view == VIEW_MENU, "sudoku menu button returns home");

    TapRect(menu.rows[3]);
    MockCheck(g_view == VIEW_SUDOKU, "an in-progress sudoku continues from the menu");

    TapRect(sudoku.actions[SUDOKU_ACT_NEW]);
    MockCheck(g_view == VIEW_SUDOKU_NEW, "new asks for a difficulty");
    SudokuNewLayout(g_width, g_height, &fresh);
    TapRect(fresh.cancel);
    MockCheck(g_view == VIEW_SUDOKU, "cancel keeps the current puzzle");

    /* solve confirmation path (the dialog callback, called directly) */
    int32_t answer = 1;
    SudokuSolveAnswer(NULL, MOS_EVENT_SUBMIT, &answer, NULL);
    MockCheck(g_sudoku.solved, "confirming Solve fills the grid");
    for (int32_t i = 0; i < SUDOKU_CELLS; ++i) {
        if (g_sudoku.game.values[i] != g_sudoku.game.solution[i]) {
            MockCheck(false, "Solve fills every cell");
            break;
        }
    }
    MockCheck(!g_sudoku.saved, "a revealed puzzle drops its save");

    /* leave the solved sudoku screen back to the menu before opening Snake */
    TapRect(sudoku.actions[SUDOKU_ACT_MENU]);
    MockCheck(g_view == VIEW_MENU, "the solved sudoku returns to the menu");

    /* snake: best loads, menu row opens a fresh game, pad/swipe/keyboard step */
    MockFsAddFile("snake.best", "mos-games-snake 1\nbest 7\n");
    SnakeLoadBest();
    MockCheck(g_snake_best == 7, "snake best score loads from storage");
    TapRect(menu.rows[4]);
    MockCheck(g_view == VIEW_SNAKE, "snake row opens the snake screen");
    MockCheck(g_snake.alive && g_snake.length == 3 && g_snake.score == 0,
              "snake starts a fresh game");

    snake_layout_t snake;
    SnakeLayout(g_width, g_height, &snake);
    const int32_t start_x = g_snake.body_x[0];
    const int32_t start_y = g_snake.body_y[0];
    TapRect(snake.buttons[SNAKE_BTN_RIGHT]);
    MockCheck(g_snake.dir == SNAKE_DIR_RIGHT && g_snake.body_x[0] == start_x + 1 &&
                  g_snake.body_y[0] == start_y,
              "right pad steps right");
    TapRect(snake.buttons[SNAKE_BTN_DOWN]);
    MockCheck(g_snake.dir == SNAKE_DIR_DOWN && g_snake.body_x[0] == start_x + 1 &&
                  g_snake.body_y[0] == start_y + 1,
              "down pad turns and steps down");
    int32_t before_x = g_snake.body_x[0];
    int32_t before_y = g_snake.body_y[0];
    TapRect(snake.buttons[SNAKE_BTN_UP]);
    MockCheck(g_snake.body_x[0] == before_x && g_snake.body_y[0] == before_y &&
                  g_snake.dir == SNAKE_DIR_DOWN,
              "the reverse direction is ignored without moving");

    const int32_t bx = snake.board.x + snake.board.w / 2;
    const int32_t by = snake.board.y + snake.board.h / 2;
    SwipeOnCanvas(bx, by, bx + 60, by);
    MockCheck(g_snake.dir == SNAKE_DIR_RIGHT && g_snake.body_x[0] == before_x + 1 &&
                  g_snake.body_y[0] == before_y,
              "a right swipe turns and steps right");
    before_x = g_snake.body_x[0];
    before_y = g_snake.body_y[0];
    TapAt(bx, by);
    MockCheck(g_snake.body_x[0] == before_x && g_snake.body_y[0] == before_y,
              "a plain tap on the board does not step");

    g_snake.food_x = -1;
    g_snake.food_y = -1;
    KeyOnCanvas(MOS_KEY_RIGHT);
    MockCheck(g_snake.body_x[0] == before_x + 1 && g_snake.body_y[0] == before_y,
              "the right arrow key steps right");

    g_snake_best = 0;
    g_snake.food_x = g_snake.body_x[0] + 1;
    g_snake.food_y = g_snake.body_y[0];
    TapRect(snake.buttons[SNAKE_BTN_RIGHT]);
    MockCheck(g_snake.score == 1 && g_snake.length == 4, "food grows the snake and scores");
    MockCheck(g_snake_best == 1, "a new best score is recorded");

    g_snake.food_x = -1;
    g_snake.food_y = -1;
    for (int32_t i = 0; i < 5; ++i) TapRect(snake.buttons[SNAKE_BTN_RIGHT]);
    MockCheck(g_snake.alive && g_snake.body_x[0] == SNAKE_COLS - 1,
              "the snake can reach the right edge");
    TapRect(snake.buttons[SNAKE_BTN_RIGHT]);
    MockCheck(!g_snake.alive, "stepping into the wall ends the game");
    MockCheck(g_snake_best == 1, "the best score survives the game");

    TapRect(snake.buttons[SNAKE_BTN_NEW]);
    MockCheck(g_snake.alive && g_snake.length == 3 && g_snake.score == 0 &&
                  g_snake_best == 1,
              "New game resets the board and keeps the best score");
    TapRect(snake.buttons[SNAKE_BTN_MENU]);
    MockCheck(g_view == VIEW_MENU, "snake Menu button returns to the games menu");

    /* Classic Arcade: Pong, Dot Chase, Star Swarm */
    TapRect(menu.rows[5]);
    MockCheck(g_view == VIEW_ARCADE, "the Classic Arcade row opens its section");
    arcade_layout_t arcade;
    ArcadeLayout(g_width, g_height, &arcade);
    TapRect(arcade.rows[0]);
    MockCheck(g_view == VIEW_PONG, "the Pong row opens the pong screen");
    pong_layout_t pong;
    PongLayout(g_width, g_height, &pong);
    int32_t ball_x = g_pong.ball_x;
    TapRect(pong.buttons[PONG_BTN_STEP]);
    MockCheck(g_pong.ball_x == ball_x - 1, "pong Step advances the ball one cell");
    ball_x = g_pong.ball_x;
    TapAt(pong.board.x + pong.board.w / 2, pong.board.y + pong.board.h / 2);
    MockCheck(g_pong.ball_x == ball_x - 1, "pong board tap advances the ball");
    const int32_t paddle_y = g_pong.player_y;
    TapRect(pong.buttons[PONG_BTN_UP]);
    MockCheck(g_pong.player_y == paddle_y - 1, "pong Up moves the paddle");
    TapRect(pong.buttons[PONG_BTN_DOWN]);
    MockCheck(g_pong.player_y == paddle_y, "pong Down moves the paddle back");
    g_pong.cpu_score = PONG_WIN_SCORE - 1;
    g_pong.player_y = 0;
    g_pong.ball_x = 1;
    g_pong.ball_y = 9;
    g_pong.dx = -1;
    g_pong.dy = 0;
    TapRect(pong.buttons[PONG_BTN_STEP]);
    MockCheck(g_pong.over && g_pong.winner == 2 && g_pong.cpu_score == PONG_WIN_SCORE,
              "pong game ends at the win score");
    TapRect(pong.buttons[PONG_BTN_NEW]);
    MockCheck(!g_pong.over && g_pong.player_score == 0 && g_pong.cpu_score == 0,
              "pong New game resets the score");
    TapRect(pong.buttons[PONG_BTN_MENU]);
    MockCheck(g_view == VIEW_ARCADE, "pong Menu returns to Classic Arcade");

    /* dot chase */
    MockFsAddFile("chase.best", "mos-games-chase 1\nbest 55\n");
    g_chase_best = LoadBestFile(CHASE_BEST_PATH);
    MockCheck(g_chase_best == 55, "chase best score loads from storage");
    TapRect(arcade.rows[1]);
    MockCheck(g_view == VIEW_CHASE, "the Dot Chase row opens the maze");
    MockCheck(g_chase.alive && g_chase.level == 1 && g_chase.lives == CHASE_START_LIVES,
              "dot chase starts a fresh game");
    chase_layout_t chase;
    ChaseLayout(g_width, g_height, &chase);
    TapRect(chase.buttons[CHASE_BTN_LEFT]);
    MockCheck(g_chase.player_x == g_chase.start_x - 1 && g_chase.score == 10,
              "chase Left pad steps and eats a dot");
    const int32_t cbx = chase.board.x + chase.board.w / 2;
    const int32_t cby = chase.board.y + chase.board.h / 2;
    SwipeOnCanvas(cbx, cby, cbx + 60, cby);
    MockCheck(g_chase.player_x == g_chase.start_x, "a swipe right steps the player right");
    g_chase.score = 55;
    TapRect(chase.buttons[CHASE_BTN_DOWN]);
    MockCheck(g_chase.player_y == g_chase.start_y + 1 && g_chase.score == 65,
              "chase Down pad steps and scores");
    MockCheck(g_chase_best == 65, "a new chase best score is recorded");
    g_chase.dots[g_chase.start_y][g_chase.start_x] = 1;
    g_chase.dots_left = 1;
    TapRect(chase.buttons[CHASE_BTN_UP]);
    MockCheck(g_chase.cleared, "eating the last dot clears the level");
    MockCheck(g_chase_best == 75, "the clearing dot updates the best score");
    TapRect(chase.buttons[CHASE_BTN_LEFT]);
    MockCheck(g_chase.level == 2 && !g_chase.cleared && g_chase.dots_left > 100,
              "the next input starts the next level");
    MockCheck(g_chase.player_x == g_chase.start_x &&
                  g_chase.player_y == g_chase.start_y && g_chase.score == 75,
              "the next level keeps the score and resets the player");
    TapRect(chase.buttons[CHASE_BTN_NEW]);
    MockCheck(g_chase.level == 1 && g_chase.alive && g_chase.lives == CHASE_START_LIVES,
              "chase New game resets the level");
    g_chase.lives = 1;
    g_chase.ghosts[0].x = g_chase.player_x;
    g_chase.ghosts[0].y = g_chase.player_y - 1;
    for (int32_t i = 1; i < CHASE_GHOSTS; ++i) g_chase.ghosts[i].eaten = true;
    TapRect(chase.buttons[CHASE_BTN_UP]);
    MockCheck(!g_chase.alive && g_chase.lives == 0, "the last chase life ends the game");
    TapRect(chase.buttons[CHASE_BTN_NEW]);
    MockCheck(g_chase.alive && g_chase.lives == CHASE_START_LIVES,
              "chase New game revives a finished game");
    TapRect(chase.buttons[CHASE_BTN_MENU]);
    MockCheck(g_view == VIEW_ARCADE, "dot chase Menu returns to Classic Arcade");

    /* star swarm */
    MockFsAddFile("swarm.best", "mos-games-swarm 1\nbest 40\n");
    g_swarm_best = LoadBestFile(SWARM_BEST_PATH);
    MockCheck(g_swarm_best == 40, "swarm best score loads from storage");
    TapRect(arcade.rows[2]);
    MockCheck(g_view == VIEW_SWARM, "the Star Swarm row opens the shooter");
    MockCheck(g_swarm.alive && g_swarm.wave == 1 && g_swarm.lives == SWARM_LIVES,
              "star swarm starts a fresh wave");
    swarm_layout_t swarm;
    SwarmLayout(g_width, g_height, &swarm);
    const int32_t ship_x = g_swarm.player_x;
    TapRect(swarm.buttons[SWARM_BTN_LEFT]);
    MockCheck(g_swarm.player_x == ship_x - 1, "swarm Left moves the ship");
    TapRect(swarm.buttons[SWARM_BTN_RIGHT]);
    MockCheck(g_swarm.player_x == ship_x, "swarm Right moves the ship back");
    g_swarm.score = 40;
    g_swarm.enemies[0].alive = true;
    g_swarm.enemies[0].diving = false;
    g_swarm.enemies[0].x = g_swarm.player_x;
    g_swarm.enemies[0].y = g_swarm.player_y - 2;
    TapRect(swarm.buttons[SWARM_BTN_FIRE]);
    MockCheck(!g_swarm.enemies[0].alive && g_swarm.score == 70,
              "swarm Fire kills an enemy in the path");
    MockCheck(g_swarm_best == 70, "a new swarm best score is recorded");
    const int32_t ticks_before = g_swarm.ticks;
    TapAt(swarm.board.x + swarm.board.w / 2, swarm.board.y + swarm.board.h / 2);
    MockCheck(g_swarm.ticks == ticks_before + 1, "a tap on the board waits one beat");
    TapRect(swarm.buttons[SWARM_BTN_NEW]);
    MockCheck(g_swarm.alive && g_swarm.wave == 1 && g_swarm.score == 0 &&
                  g_swarm.lives == SWARM_LIVES,
              "swarm New game resets the wave");
    g_swarm.lives = 1;
    g_swarm.enemy_bullets[0].alive = true;
    g_swarm.enemy_bullets[0].x = g_swarm.player_x;
    g_swarm.enemy_bullets[0].y = g_swarm.player_y - 1;
    TapAt(swarm.board.x + swarm.board.w / 2, swarm.board.y + swarm.board.h / 2);
    MockCheck(!g_swarm.alive && g_swarm.over && g_swarm.lives == 0,
              "an enemy bullet on the last life ends the game");
    TapRect(swarm.buttons[SWARM_BTN_NEW]);
    MockCheck(g_swarm.alive && g_swarm.lives == SWARM_LIVES,
              "swarm New game revives a finished game");
    TapRect(swarm.buttons[SWARM_BTN_MENU]);
    MockCheck(g_view == VIEW_ARCADE, "star swarm Menu returns to Classic Arcade");
    TapRect(arcade.back);
    MockCheck(g_view == VIEW_MENU, "Arcade Back returns to the games menu");
}

static void ClockEngineChecks(void) {
    /* Dot Chase: the clock keeps the player running and turns when it can. */
    chase_game g;
    ChaseInit(&g, 31);
    g.fright = 100; /* collisions eat ghosts, so the player path stays fixed */
    const int32_t sx = g.player_x;
    const int32_t sy = g.player_y;
    MockCheck(ChaseStep(&g, -1, 0) != 0 && g.player_x == sx - 1 && g.player_y == sy,
              "ChaseStep moves toward the wanted direction");
    MockCheck(g.walls[sy - 1][sx - 1], "the cell above the player is a wall");
    ChaseStep(&g, 0, -1);
    MockCheck(g.player_x == sx - 2 && g.player_y == sy,
              "a blocked turn keeps the current heading");
    for (int32_t i = 0; i < 10; ++i) ChaseStep(&g, 0, 0);
    MockCheck(g.player_x == 1 && g.player_y == sy, "the player runs until the wall");
    const int32_t ticks = g.ticks;
    ChaseStep(&g, 0, 0);
    MockCheck(g.player_x == 1 && g.ticks == ticks + 1,
              "blocked both ways, the player waits and the beat still passes");

    /* Star Swarm: steering and shots do not spend a beat. */
    swarm_game w;
    SwarmInit(&w, 9);
    const int32_t ship = w.player_x;
    const int32_t beats = w.ticks;
    SwarmShift(&w, -1);
    MockCheck(w.player_x == ship - 1 && w.ticks == beats, "SwarmShift moves without a beat");
    SwarmShoot(&w);
    MockCheck(w.player_bullet && w.player_bullet_x == w.player_x && w.ticks == beats,
              "SwarmShoot fires without a beat");
    SwarmWait(&w);
    MockCheck(w.ticks == beats + 1, "SwarmWait is the beat");
}

static uint32_t g_refresh_modes;

static uint32_t g_last_refresh_mode;

static void RecordRefresh(void* host, uint32_t mode) {
    (void)host;
    g_last_refresh_mode = mode;
    if (mode < 32) g_refresh_modes |= 1u << mode;
    ++g_mock_refreshes;
}

static int32_t g_canvas_clears;
static mos_rect_t g_white_fills[64];
static int32_t g_white_fill_count;
static mos_rect_t g_watch_rect;
static int32_t g_watch_rect_calls;

static void CountingCanvasClear(void* host, void* canvas, uint8_t level) {
    ++g_canvas_clears;
    MockCanvasClear(host, canvas, level);
}

static void RecordingCanvasRect(void* host, void* canvas, mos_rect_t r, uint8_t level, int32_t t,
                                bool fill) {
    if (fill && level == 255 && g_white_fill_count < 64) g_white_fills[g_white_fill_count++] = r;
    if (r.x == g_watch_rect.x && r.y == g_watch_rect.y && r.w == g_watch_rect.w &&
        r.h == g_watch_rect.h) {
        ++g_watch_rect_calls;
    }
    MockCanvasRect(host, canvas, r, level, t, fill);
}

static void Beats(int32_t n) {
    for (int32_t i = 0; i < n; ++i) ClockPoll(ArcadeBeatMs());
}

static void ClockAppChecks(void) {
    MockInit(684, 1216, 0, "en-US");
    api = MockApi();
    g_mock_api.display_refresh = RecordRefresh;
    g_mock_api.canvas_clear = CountingCanvasClear;
    g_mock_api.canvas_rect = RecordingCanvasRect;
    MockCheck(mos_app_main(1, (char*[]){MockArgv0()}) == 0, "clock test launch returns 0");
    /* The mock never runs tasks: stand in for a running clock and drive
     * ClockPoll() by hand. */
    g_clock_task = (void*)2;
    g_clock_stop = false;
    g_refresh_modes = 0;

    /* Snake runs by itself once started. */
    SnakeEnter();
    Present(true);
    snake_layout_t snake;
    SnakeLayout(g_width, g_height, &snake);
    const int32_t hx = g_snake.body_x[0];
    const int32_t hy = g_snake.body_y[0];
    Beats(3);
    MockCheck(g_snake.body_x[0] == hx, "a new snake waits for the first input");
    g_snake.food_x = -1;
    g_snake.food_y = -1;
    const mos_rect_t right = snake.buttons[SNAKE_BTN_RIGHT];
    MockTouch(g_canvas, right.x + right.w / 2, right.y + right.h / 2, MOS_TOUCH_DOWN);
    MockCheck(g_snake.body_x[0] == hx + 1 && !g_arcade_paused,
              "the first arrow starts the game and moves when the finger lands");
    MockTouch(g_canvas, right.x + right.w / 2, right.y + right.h / 2, MOS_TOUCH_UP);
    MockCheck(g_snake.body_x[0] == hx + 1, "the lift of that press does not move again");
    ClockPoll(ARCADE_POLL_MS);
    MockCheck(g_snake.body_x[0] == hx + 1, "no step before the beat is due");
    Beats(2);
    MockCheck(g_snake.body_x[0] == hx + 3 && g_snake.body_y[0] == hy,
              "the snake moves one cell per beat with no input");
    TapRect(snake.buttons[SNAKE_BTN_UP]);
    MockCheck(g_snake.dir == SNAKE_DIR_UP && g_snake.body_y[0] == hy - 1 &&
                  g_snake.body_x[0] == hx + 3,
              "an arrow turns and moves at once, without waiting for the beat");
    TapRect(snake.buttons[SNAKE_BTN_DOWN]);
    MockCheck(g_snake.dir == SNAKE_DIR_UP && g_snake.body_y[0] == hy - 1,
              "a reverse into the neck is refused");
    TapRect(snake.buttons[SNAKE_BTN_UP]);
    MockCheck(g_snake.body_y[0] == hy - 1, "an arrow along the heading does nothing");
    ClockPoll(ARCADE_POLL_MS);
    MockCheck(g_snake.body_y[0] == hy - 1, "a turn restarts the beat");
    g_last_refresh_mode = MOS_REFRESH_FULL;
    MockTouch(g_canvas, 5, 5, MOS_TOUCH_MOVE);
    MockCheck(g_last_refresh_mode == MOS_REFRESH_PARTIAL,
              "every touch names a partial refresh for the shell's pressed-state frame");
    const int32_t bx = snake.board.x + snake.board.w / 2;
    const int32_t by = snake.board.y + snake.board.h / 2;
    TapAt(bx, by);
    MockCheck(g_arcade_paused, "a board tap pauses");
    Beats(2);
    MockCheck(g_snake.body_y[0] == hy - 1, "a paused snake does not move");
    TapAt(bx, by);
    Beats(1);
    MockCheck(!g_arcade_paused && g_snake.body_y[0] == hy - 2, "a second tap resumes");
    for (int32_t i = 0; i < SNAKE_ROWS; ++i) Beats(1);
    MockCheck(!g_snake.alive, "the running snake hits the wall without input");
    const int32_t refreshes = g_mock_refreshes;
    Beats(3);
    MockCheck(g_mock_refreshes == refreshes, "a finished game stops repainting");

    /* A Snake partial frame paints in place: it must not blank the canvas. */
    SnakeEnter();
    Present(true);
    g_snake.food_x = -1;
    g_snake.food_y = -1;
    TapRect(snake.buttons[SNAKE_BTN_RIGHT]);
    const int32_t partial_tail_x = g_snake.body_x[g_snake.length - 1];
    const int32_t partial_tail_y = g_snake.body_y[g_snake.length - 1];
    g_canvas_clears = 0;
    g_white_fill_count = 0;
    g_watch_rect = snake.buttons[SNAKE_BTN_RIGHT];
    g_watch_rect_calls = 0;
    Beats(1);
    MockCheck(g_canvas_clears == 0,
              "a clock-only snake step repaints without clearing the canvas");
    MockCheck(g_watch_rect_calls > 0,
              "a partial snake frame redraws the static controls every move");
    const int32_t tail_cell_x = snake.board.x + partial_tail_x * snake.cell;
    const int32_t tail_cell_y = snake.board.y + partial_tail_y * snake.cell;
    bool tail_erased = false;
    for (int32_t i = 0; i < g_white_fill_count; ++i) {
        const mos_rect_t r = g_white_fills[i];
        if (r.x >= tail_cell_x && r.y >= tail_cell_y &&
            r.x + r.w <= tail_cell_x + snake.cell && r.y + r.h <= tail_cell_y + snake.cell &&
            r.w >= snake.cell - 8 && r.h >= snake.cell - 8) {
            tail_erased = true;
        }
    }
    MockCheck(tail_erased, "the vacated snake tail cell is cleared white");

    /* Pong: the ball moves itself, the paddle only moves. */
    PongEnter();
    Present(true);
    pong_layout_t pong;
    PongLayout(g_width, g_height, &pong);
    const int32_t ball_x = g_pong.ball_x;
    Beats(2);
    MockCheck(g_pong.ball_x == ball_x, "pong waits for Start");
    const int32_t paddle = g_pong.player_y;
    TapRect(pong.buttons[PONG_BTN_UP]);
    MockCheck(g_pong.player_y == paddle - 1 && g_pong.ball_x == ball_x,
              "pong Up moves the paddle without a beat");
    Beats(2);
    MockCheck(g_pong.ball_x == ball_x - 2, "the pong ball advances on the clock");
    TapRect(pong.buttons[PONG_BTN_STEP]);
    Beats(2);
    MockCheck(g_arcade_paused && g_pong.ball_x == ball_x - 2, "pong Pause stops the ball");
    TapRect(pong.buttons[PONG_BTN_STEP]);
    MockCheck(!g_arcade_paused, "pong Resume restarts the clock");

    /* Dot Chase: one swipe keeps the player running. */
    ChaseEnter();
    Present(true);
    chase_layout_t chase;
    ChaseLayout(g_width, g_height, &chase);
    const int32_t ghost_x = g_chase.ghosts[0].x;
    const int32_t ghost_y = g_chase.ghosts[0].y;
    Beats(3);
    MockCheck(g_chase.ghosts[0].x == ghost_x && g_chase.ghosts[0].y == ghost_y,
              "ghosts wait for the first swipe");
    g_chase.fright = 100;
    TapRect(chase.buttons[CHASE_BTN_LEFT]);
    MockCheck(g_chase.player_x == g_chase.start_x, "the chase pad only sets the direction");
    Beats(3);
    MockCheck(g_chase.player_x == g_chase.start_x - 3 && g_chase.player_y == g_chase.start_y,
              "the player keeps running left on the clock");

    /* Star Swarm: Left/Fire are immediate, the swarm moves on the clock. */
    SwarmEnter();
    Present(true);
    swarm_layout_t swarm;
    SwarmLayout(g_width, g_height, &swarm);
    const int32_t ship = g_swarm.player_x;
    const int32_t ticks = g_swarm.ticks;
    TapRect(swarm.buttons[SWARM_BTN_LEFT]);
    MockCheck(g_swarm.player_x == ship - 1 && g_swarm.ticks == ticks,
              "swarm Left moves at once without a beat");
    Beats(2);
    MockCheck(g_swarm.ticks == ticks + 2, "the swarm advances on the clock");

    /* Input that arrives while the clock holds the lock is replayed. */
    g_swarm.player_x = ship;
    mos_key_event_t key;
    memset(&key, 0, sizeof(key));
    key.key = MOS_KEY_RIGHT;
    Defer(MOS_EVENT_KEY, &key);
    MockCheck(g_swarm.player_x == ship, "a deferred key waits for the clock");
    ClockPoll(ARCADE_POLL_MS);
    MockCheck(g_swarm.player_x == ship + 1 && g_deferred_count == 0,
              "the clock replays a deferred key");

    MockCheck((g_refresh_modes & (1u << MOS_REFRESH_CLEAN)) == 0,
              "running games never ask for a CLEAN refresh");
    MockCheck((g_refresh_modes & (1u << MOS_REFRESH_PARTIAL)) != 0,
              "clock frames are partial refreshes");

    mos_app_pause(NULL);
    MockCheck(g_clock_stop && g_arcade_paused, "pause stops the clock and the game");
    MockCheck(g_canvas == NULL, "pause detaches the clock from the canvas");
    g_canvas = g_canvas_handle;
    g_clock_task = NULL;
    g_clock_stop = true;
    g_view = VIEW_MENU;
}

static void PuzzleRefreshChecks(void) {
    /* Twenty-five moves in a row: every one is a plain partial, never CLEAN. */
    MockInit(684, 1216, 0, "en-US");
    api = MockApi();
    g_mock_api.display_refresh = RecordRefresh;
    MockCheck(mos_app_main(1, (char*[]){MockArgv0()}) == 0, "refresh test launch returns 0");
    g_refresh_modes = 0;
    for (int32_t i = 0; i < 25; ++i) Present(false);
    MockCheck(g_refresh_modes == (1u << MOS_REFRESH_PARTIAL),
              "repeated moves only use partial refreshes");
}

static void PersistenceChecks(void) {
    MockFsAddFile("chess.progress",
                  "mos-games-chess 1\nindex 5\nbest 900\n"
                  "bits 0001000000000000000000000000000000000000000000000000000000000000\n");
    ChessLoadProgress();
    MockCheck(g_chess.index == 5, "progress index is restored");
    MockCheck(g_chess_best == 900, "best rating is restored");
    MockCheck(ChessBit(8), "the solved bitmap is restored (bit 8)");
    MockCheck(!ChessBit(9), "other bits stay clear");
    MockCheck(ChessSolvedCount() == 1, "solved count comes from the bitmap");

    /* a save with no storage must not crash or change the board */
    MockSetStorage(false);
    SudokuGenerate(&g_sudoku.game, SUDOKU_EASY, 42);
    g_sudoku.saved = true;
    g_sudoku.started = api->time_epoch(api->host_context);
    SudokuSave();
    SnakeSaveBest();
    MockSetStorage(true);
    MockCheck(true, "sudoku and snake saves survive a missing filesystem");

    /* missing or corrupt best files fall back to zero */
    MockInit(684, 1216, 0, "en-US");
    api = MockApi();
    SnakeLoadBest();
    MockCheck(g_snake_best == 0, "a missing snake best file reads as zero");
    MockFsAddFile("snake.best", "mos-games-snake 1\nbest nope\n");
    SnakeLoadBest();
    MockCheck(g_snake_best == 0, "a corrupt snake best value reads as zero");
    MockCheck(LoadBestFile(CHASE_BEST_PATH) == 0, "a missing chase best reads as zero");
    MockCheck(LoadBestFile(SWARM_BEST_PATH) == 0, "a missing swarm best reads as zero");
    MockFsAddFile("chase.best", "mos-games-chase 1\nbest 12\n");
    MockFsAddFile("swarm.best", "mos-games-swarm 1\nbest 34\n");
    MockCheck(LoadBestFile(CHASE_BEST_PATH) == 12, "chase best reads back from storage");
    MockCheck(LoadBestFile(SWARM_BEST_PATH) == 34, "swarm best reads back from storage");

    MockInit(684, 1216, 0, "en-US");
    api = MockApi();
    SolitaireLoadStats();
    MinesLoadStats();
    MockCheck(g_solitaire_wins == 0 && g_mines_wins == 0 && g_mines_losses == 0,
              "missing stat files read as zero");
    MockFsAddFile("solitaire.stats", "mos-games-solitaire 1\nwins nope\n");
    MockFsAddFile("mines.stats", "mos-games-mines 1\nwins -3\nlosses 4\n");
    SolitaireLoadStats();
    MinesLoadStats();
    MockCheck(g_solitaire_wins == 0 && g_mines_wins == 0 && g_mines_losses == 4,
              "corrupt stat values fall back safely");
}

static MockFsNode g_saved_fs[MOCK_FS_MAX];
static int32_t g_saved_fs_count;
static MockSetting g_saved_settings[MOCK_SETTINGS_MAX];
static int32_t g_saved_settings_count;

static void SaveMockStorage(void) {
    g_saved_fs_count = g_mock_fs_count;
    memcpy(g_saved_fs, g_mock_fs, sizeof(g_mock_fs));
    g_saved_settings_count = g_mock_setting_count;
    memcpy(g_saved_settings, g_mock_settings, sizeof(g_mock_settings));
}

static void RestoreMockStorage(void) {
    g_mock_fs_count = g_saved_fs_count;
    memcpy(g_mock_fs, g_saved_fs, sizeof(g_mock_fs));
    g_mock_setting_count = g_saved_settings_count;
    memcpy(g_mock_settings, g_saved_settings, sizeof(g_mock_settings));
}

static void LandscapeFlowChecks(void) {
    MockInit(800, 480, 0, "en-US");
    const int32_t rc = mos_app_main(1, (char*[]){MockArgv0()});
    MockCheck(rc == 0, "landscape launch returns 0");
    MockCheck(g_view == VIEW_MENU, "landscape starts on the games menu");
    MockCheck(g_height == 480, "landscape app height is the 800x524 drawable area");

    menu_layout_t menu;
    MenuLayout(g_width, g_height, &menu);
    TapRect(menu.rows[0]);
    MockCheck(g_view == VIEW_SOLITAIRE, "landscape Solitaire row opens");
    solitaire_layout_t sol;
    SolitaireLayout(g_width, g_height, &sol);
    TapRect(sol.stock);
    MockCheck(g_solitaire.stock_len == 23 && g_solitaire.waste_len == 1,
              "landscape stock tap draws a card");
    TapRect(sol.buttons[SOL_BTN_NEW]);
    MockCheck(g_solitaire.stock_len == 24 && g_solitaire.waste_len == 0,
              "landscape Solitaire New game deals fresh cards");
    TapRect(sol.buttons[SOL_BTN_MENU]);
    MockCheck(g_view == VIEW_MENU, "landscape Solitaire Menu returns");

    TapRect(menu.rows[1]);
    MockCheck(g_view == VIEW_MINES, "landscape Minesweeper row opens");
    mines_layout_t mines;
    MinesLayout(g_width, g_height, &mines);
    TapAt(mines.grid.x + 4 * mines.cell + mines.cell / 2,
          mines.grid.y + 4 * mines.cell + mines.cell / 2);
    MockCheck(g_mines.mines_placed && !g_mines.mine[40] && g_mines.revealed_count >= 9,
              "landscape first mines tap is safe");
    memset(&g_mines, 0, sizeof(g_mines));
    g_mines.seed = 7;
    g_mines.mines_placed = true;
    g_mines.mine[0] = 1;
    g_mines.adjacent[1] = 1;
    TapRect(mines.buttons[MINES_BTN_FLAG]);
    MockCheck(g_mines_flag_mode, "landscape Flag button toggles on");
    int32_t flag_cell = -1;
    for (int32_t i = 0; i < MINES_CELLS; ++i) {
        if (g_mines.state[i] == MINES_STATE_HIDDEN) {
            flag_cell = i;
            break;
        }
    }
    if (flag_cell >= 0) {
        TapAt(mines.grid.x + (flag_cell % 9) * mines.cell + mines.cell / 2,
              mines.grid.y + (flag_cell / 9) * mines.cell + mines.cell / 2);
        MockCheck(g_mines.state[flag_cell] == MINES_STATE_FLAGGED,
                  "landscape flag mode flags a tile");
    }
    TapRect(mines.buttons[MINES_BTN_MENU]);
    MockCheck(g_view == VIEW_MENU, "landscape Minesweeper Menu returns");

    TapRect(menu.rows[5]);
    MockCheck(g_view == VIEW_ARCADE, "landscape Classic Arcade section opens");
    arcade_layout_t arcade;
    ArcadeLayout(g_width, g_height, &arcade);
    TapRect(arcade.rows[0]);
    MockCheck(g_view == VIEW_PONG, "landscape Pong row opens");
    pong_layout_t pong;
    PongLayout(g_width, g_height, &pong);
    const int32_t ball_x = g_pong.ball_x;
    TapRect(pong.buttons[PONG_BTN_STEP]);
    MockCheck(g_pong.ball_x == ball_x - 1, "landscape Pong Step advances the ball");
    TapRect(pong.buttons[PONG_BTN_MENU]);
    MockCheck(g_view == VIEW_ARCADE, "landscape Pong Menu returns to the arcade section");

    TapRect(arcade.rows[1]);
    MockCheck(g_view == VIEW_CHASE, "landscape Dot Chase row opens");
    chase_layout_t chase;
    ChaseLayout(g_width, g_height, &chase);
    TapRect(chase.buttons[CHASE_BTN_LEFT]);
    MockCheck(g_chase.score == 10, "landscape chase Left eats a dot");
    TapRect(chase.buttons[CHASE_BTN_MENU]);
    MockCheck(g_view == VIEW_ARCADE, "landscape chase Menu returns to the arcade section");

    TapRect(arcade.rows[2]);
    MockCheck(g_view == VIEW_SWARM, "landscape Star Swarm row opens");
    swarm_layout_t swarm;
    SwarmLayout(g_width, g_height, &swarm);
    const int32_t ship_x = g_swarm.player_x;
    TapRect(swarm.buttons[SWARM_BTN_LEFT]);
    MockCheck(g_swarm.player_x == ship_x - 1, "landscape swarm Left moves the ship");
    TapRect(swarm.buttons[SWARM_BTN_MENU]);
    MockCheck(g_view == VIEW_ARCADE, "landscape swarm Menu returns to the arcade section");
    TapRect(arcade.back);
    MockCheck(g_view == VIEW_MENU, "landscape Arcade Back returns to the menu");

    TapRect(menu.rows[2]);
    MockCheck(g_view == VIEW_CHESS, "landscape Chess row opens");
    chess_layout_t chess;
    ChessLayout(g_width, g_height, &chess);
    TapRect(chess.buttons[CHESS_BTN_HINT]);
    MockCheck(strncmp(g_chess.status, "Hint:", 5) == 0, "landscape chess Hint works");
    TapRect(chess.buttons[CHESS_BTN_MENU]);
    MockCheck(g_view == VIEW_MENU, "landscape chess Menu returns");

    TapRect(menu.rows[3]);
    MockCheck(g_view == VIEW_SUDOKU_NEW, "landscape Sudoku opens the chooser");
    sudoku_new_layout_t fresh;
    SudokuNewLayout(g_width, g_height, &fresh);
    TapRect(fresh.rows[SUDOKU_EASY]);
    MockCheck(g_view == VIEW_SUDOKU, "landscape Sudoku Easy starts");
    sudoku_layout_t sudoku;
    SudokuLayout(g_width, g_height, &sudoku);
    const int32_t empty = FirstEmptyCell();
    if (empty >= 0) {
        TapAt(sudoku.grid.x + (empty % 9) * sudoku.cell + sudoku.cell / 2,
              sudoku.grid.y + (empty / 9) * sudoku.cell + sudoku.cell / 2);
        TapRect(sudoku.keys[0]);
        MockCheck(g_sudoku.game.values[empty] == 1, "landscape sudoku cell and key input work");
    }
    TapRect(sudoku.actions[SUDOKU_ACT_MENU]);
    if (g_view == VIEW_SUDOKU_NEW) TapRect(fresh.cancel);
    if (g_view == VIEW_SUDOKU) TapRect(sudoku.actions[SUDOKU_ACT_MENU]);
    MockCheck(g_view == VIEW_MENU, "landscape Sudoku returns to the menu");

    TapRect(menu.rows[4]);
    MockCheck(g_view == VIEW_SNAKE, "landscape Snake row opens");
    snake_layout_t snake;
    SnakeLayout(g_width, g_height, &snake);
    const int32_t snake_x = g_snake.body_x[0];
    TapRect(snake.buttons[SNAKE_BTN_RIGHT]);
    MockCheck(g_snake.body_x[0] == snake_x + 1, "landscape Snake pad steps right");
    TapRect(snake.buttons[SNAKE_BTN_MENU]);
    MockCheck(g_view == VIEW_MENU, "landscape Snake Menu returns");
}

static void RelaunchChecks(void) {
    MockInit(684, 1216, 0, "en-US");
    api = MockApi();
    g_solitaire_wins = 0;
    g_mines_wins = 0;
    g_mines_losses = 0;
    const int32_t rc = mos_app_main(1, (char*[]){MockArgv0()});
    MockCheck(rc == 0, "relaunch test first launch returns 0");

    menu_layout_t menu;
    MenuLayout(g_width, g_height, &menu);
    TapRect(menu.rows[0]);
    solitaire_layout_t sol;
    SolitaireLayout(g_width, g_height, &sol);
    memset(&g_solitaire, 0, sizeof(g_solitaire));
    g_solitaire.foundation[0] = 13;
    g_solitaire.foundation[1] = 13;
    g_solitaire.foundation[2] = 13;
    g_solitaire.foundation[3] = 12;
    g_solitaire.waste_len = 1;
    g_solitaire.waste[0] = SolCard(3, 13, true);
    SolitaireClearSelection();
    TapRect(sol.waste);
    TapRect(sol.foundation[3]);
    MockCheck(g_solitaire_wins == 1, "first launch records one solitaire win");
    TapRect(sol.buttons[SOL_BTN_MENU]);

    TapRect(menu.rows[1]);
    mines_layout_t mines;
    MinesLayout(g_width, g_height, &mines);
    memset(&g_mines, 0, sizeof(g_mines));
    g_mines.seed = 5;
    g_mines.mines_placed = true;
    g_mines.mine[0] = 1;
    g_mines.state[0] = MINES_STATE_HIDDEN;
    TapAt(mines.grid.x + mines.cell / 2, mines.grid.y + mines.cell / 2);
    MockCheck(g_mines_losses == 1 && g_mines.over, "first launch records one mines loss");
    TapRect(mines.buttons[MINES_BTN_NEW]);
    memset(&g_mines, 0, sizeof(g_mines));
    g_mines.mines_placed = true;
    g_mines.mine[0] = 1;
    g_mines.adjacent[80] = 1;
    for (int32_t i = 10; i < 80; ++i) {
        g_mines.state[i] = MINES_STATE_REVEALED;
        ++g_mines.revealed_count;
    }
    TapAt(mines.grid.x + 8 * mines.cell + mines.cell / 2,
          mines.grid.y + 8 * mines.cell + mines.cell / 2);
    MockCheck(g_mines_wins == 1 && g_mines.won, "first launch records one mines win");
    TapRect(mines.buttons[MINES_BTN_MENU]);

    MockFsAddFile("chess.progress",
                  "mos-games-chess 1\nindex 5\nbest 900\n"
                  "bits 0001000000000000000000000000000000000000000000000000000000000000\n");
    MockFsAddFile("snake.best", "mos-games-snake 1\nbest 7\n");
    MockFsAddFile("chase.best", "mos-games-chase 1\nbest 55\n");
    MockFsAddFile("swarm.best", "mos-games-swarm 1\nbest 40\n");
    SaveMockStorage();

    g_solitaire_wins = 0;
    g_mines_wins = 0;
    g_mines_losses = 0;
    g_chess_best = 0;
    g_chess.index = 0;
    memset(g_chess_done, 0, sizeof(g_chess_done));
    g_snake_best = 0;
    g_chase_best = 0;
    g_swarm_best = 0;
    g_view = VIEW_MENU;
    g_canvas = NULL;

    MockInit(684, 1216, 0, "en-US");
    RestoreMockStorage();
    const int32_t rc2 = mos_app_main(1, (char*[]){MockArgv0()});
    MockCheck(rc2 == 0, "relaunch with saved data returns 0");
    MockCheck(g_solitaire_wins == 1 && g_mines_wins == 1 && g_mines_losses == 1,
              "solitaire and mines statistics survive a relaunch");
    MockCheck(g_chess.index == 5 && g_chess_best == 900 && ChessBit(8),
              "chess progress survives a relaunch");
    MockCheck(g_snake_best == 7 && g_chase_best == 55 && g_swarm_best == 40,
              "arcade best scores survive a relaunch");
    MockCheck(g_view == VIEW_MENU, "relaunch opens the menu with saved data loaded");
    const int32_t refreshes_before = g_mock_refreshes;
    mos_app_pause(NULL);
    MockCheck(g_canvas == NULL && g_canvas_handle != NULL,
              "pause detaches drawing from the canvas the shell may destroy");
    mos_app_resume(NULL);
    MockCheck(g_canvas == g_canvas_handle, "resume reattaches the canvas");
    MockCheck(g_mock_refreshes > refreshes_before, "resume repaints after pause");
    MenuLayout(g_width, g_height, &menu);
    TapRect(menu.rows[0]);
    MockCheck(g_view == VIEW_SOLITAIRE, "relaunched app still opens games");
}

int main(void) {
    printf("games host test\n");
    RulesChecks();
    PuzzleDataChecks();
    SudokuChecks();
    SolitaireChecks();
    MinesRulesChecks();
    SnakeChecks();
    PongChecks();
    ChaseChecks();
    SwarmChecks();
    LayoutChecks();
    NewGameLayoutChecks();
    AppFlowChecks();
    LandscapeFlowChecks();
    PersistenceChecks();
    RelaunchChecks();
    ClockEngineChecks();
    ClockAppChecks();
    PuzzleRefreshChecks();
    printf("\n%s (%d failures)\n", MockFailures() == 0 ? "PASS" : "FAIL", MockFailures());
    return MockFailures() == 0 ? 0 : 1;
}
