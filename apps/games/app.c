/*
 * Games — chess puzzles and sudoku for Mos (ABI 2).
 *
 * One package with a small menu: every game draws itself on a single
 * full-screen 1-bit canvas, so they share the touch router, the storage helpers
 * and the refresh policy. Nothing here talks to the network or scores against
 * anyone but the puzzle. The only background work is the arcade game clock
 * (see "game clock" below).
 *
 * Chess: the bundled Lichess mate-in-1/2 set (CC0). The app validates the
 * tapped move against full legal move generation for the side to move, compares
 * it with the one scripted solution move, and plays the opponent's scripted
 * reply. There is no engine and no search.
 *
 * Sudoku: generated on the device (backtracking fill, then clue removal while
 * the solution stays unique). The whole screen is one canvas; hit boxes come
 * from layout.c, which the host test exercises directly.
 */
#include "mos_api.h"

#include "chase.h"
#include "chess.h"
#include "layout.h"
#include "mines.h"
#include "pong.h"
#include "puzzles.h"
#include "snake.h"
#include "solitaire.h"
#include "sudoku.h"
#include "swarm.h"

#include <string.h>

#if defined(__GNUC__)
#define MOS_APP_HOOK __attribute__((visibility("default")))
#else
#define MOS_APP_HOOK
#endif

#define CHESS_SAVE_PATH "chess.progress"
#define SUDOKU_SAVE_PATH "sudoku.save"
#define SNAKE_BEST_PATH "snake.best"
#define CHASE_BEST_PATH "chase.best"
#define SWARM_BEST_PATH "swarm.best"
#define SOLITAIRE_STATS_PATH "solitaire.stats"
#define MINES_STATS_PATH "mines.stats"
#define UNDO_MAX 32

#define FONT_TITLE_SIZE 32
#define FONT_BODY_SIZE 26
#define FONT_SMALL_SIZE 20
#define FONT_TINY_SIZE 16
#define FONT_DIGIT_SIZE 34

static const struct mos_api* api;
/* g_canvas is what drawing uses; mos_app_pause() clears it (canvas calls on
 * NULL are no-ops) so a clock frame cannot touch a canvas the shell tears down
 * on close. g_canvas_handle keeps the real one for mos_app_resume(). */
static void* volatile g_canvas;
static void* g_canvas_handle;
static int32_t g_width;
static int32_t g_height;

static const void* g_font_title;
static const void* g_font_body;
static const void* g_font_small;
static const void* g_font_tiny;
static const void* g_font_piece;
static const void* g_font_digit;

typedef enum {
    VIEW_MENU = 0,
    VIEW_ARCADE,
    VIEW_SOLITAIRE,
    VIEW_MINES,
    VIEW_CHESS,
    VIEW_SUDOKU,
    VIEW_SUDOKU_NEW,
    VIEW_SNAKE,
    VIEW_PONG,
    VIEW_CHASE,
    VIEW_SWARM,
} view_t;

static view_t g_view = VIEW_MENU;

/* Game clock: Snake, Pong, Dot Chase and Star Swarm run on a background task
 * (see "game clock" below). Without MOS_CAP_TASKS they fall back to one step
 * per input. */
static void* g_clock_task;
static volatile bool g_clock_stop = true;
/* Waiting for the first input of a game, or paused by a board tap. */
static bool g_arcade_paused = true;
static bool g_arcade_started;

static void Present(bool full);

static bool ClockOn(void) {
    return g_clock_task != NULL && !g_clock_stop;
}

/* A new game waits for its first input. */
static void ArcadeReady(void) {
    g_arcade_paused = true;
    g_arcade_started = false;
}

/* Start or resume the clock for the current game; true when that changed. */
static bool ArcadeGo(void) {
    g_arcade_started = true;
    if (!g_arcade_paused) return false;
    g_arcade_paused = false;
    return true;
}

/* Header line for a clock-driven game. */
static const char* ClockHint(bool playing, const char* running, const char* start) {
    if (!playing) return "Tap New game to play again.";
    if (!g_arcade_paused) return running;
    return g_arcade_started ? "Paused. Tap the board to resume." : start;
}

/* ------------------------------------------------------------------ text */

static int32_t TextLen(const char* text) {
    return text != NULL ? (int32_t)strlen(text) : 0;
}

static void CopyText(char* dst, int32_t cap, const char* src) {
    int32_t i = 0;
    if (dst == NULL || cap <= 0) return;
    while (src != NULL && src[i] != '\0' && i < cap - 1) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

static int32_t Append(char* buf, int32_t at, int32_t cap, const char* text) {
    while (text != NULL && *text != '\0' && at < cap - 1) {
        buf[at++] = *text++;
    }
    buf[at] = '\0';
    return at;
}

static int32_t AppendInt(char* buf, int32_t at, int32_t cap, int32_t value) {
    char digits[12];
    int32_t n = 0;
    bool negative = value < 0;
    uint32_t v = negative ? (uint32_t)(-value) : (uint32_t)value;
    do {
        digits[n++] = (char)('0' + (v % 10));
        v /= 10;
    } while (v > 0 && n < 11);
    if (negative) at = Append(buf, at, cap, "-");
    while (n > 0 && at < cap - 1) {
        buf[at++] = digits[--n];
    }
    buf[at] = '\0';
    return at;
}

static int32_t ParseInt(const char* text) {
    int32_t value = 0;
    bool negative = false;
    if (text == NULL) return 0;
    if (*text == '-') {
        negative = true;
        ++text;
    }
    while (*text >= '0' && *text <= '9') {
        if (value < 100000) value = value * 10 + (*text - '0');
        ++text;
    }
    return negative ? -value : value;
}

static const char* FindValue(const char* text, const char* key) {
    if (text == NULL || key == NULL) return NULL;
    int32_t key_len = TextLen(key);
    const char* line = text;
    while (line != NULL && *line != '\0') {
        if (strncmp(line, key, (size_t)key_len) == 0 && line[key_len] == ' ') {
            return line + key_len + 1;
        }
        const char* next = strchr(line, '\n');
        line = next != NULL ? next + 1 : NULL;
    }
    return NULL;
}

/* ------------------------------------------------------------- storage */

static bool WriteTextFile(const char* path, const char* text) {
    void* host = api->host_context;
    char temp[64];
    CopyText(temp, sizeof(temp), path);
    int32_t at = TextLen(temp);
    at = Append(temp, at, (int32_t)sizeof(temp), ".tmp");

    api->file_remove(host, temp);
    void* file = api->file_open(host, temp,
                                MOS_FILE_CREATE | MOS_FILE_WRITE | MOS_FILE_TRUNCATE);
    if (file == NULL) return false;
    int32_t len = TextLen(text);
    int32_t written = api->file_write(host, file, text, (uint32_t)len);
    api->file_close(host, file);
    if (written != len) {
        api->file_remove(host, temp);
        return false;
    }
    if (api->file_rename(host, temp, path) != MOS_OK) {
        /* A failed replace must never erase the previous complete save. */
        api->file_remove(host, temp);
        return false;
    }
    return true;
}

static int32_t ReadTextFile(const char* path, char* buffer, int32_t cap) {
    if (buffer == NULL || cap < 1) return -1;
    buffer[0] = '\0';
    void* host = api->host_context;
    void* file = api->file_open(host, path, MOS_FILE_READ);
    if (file == NULL) return -1;
    int64_t size = api->file_size(host, file);
    if (size < 0) size = cap - 1;
    if (size > cap - 1) size = cap - 1;
    int32_t read = api->file_read(host, file, buffer, (uint32_t)size);
    api->file_close(host, file);
    if (read < 0) return -1;
    buffer[read] = '\0';
    return read;
}

/* -------------------------------------------------------------- colours */

static void Fill(mos_rect_t rect, uint8_t level) {
    api->canvas_rect(api->host_context, g_canvas, rect, level, 1, true);
}

static void Frame(mos_rect_t rect, uint8_t level, int32_t thickness) {
    api->canvas_rect(api->host_context, g_canvas, rect, level, thickness, false);
}

static void DashedFrame(mos_rect_t rect, uint8_t level) {
    void* host = api->host_context;
    int32_t x = rect.x;
    int32_t y = rect.y;
    int32_t w = rect.w;
    int32_t h = rect.h;
    int32_t seg = w / 8;
    if (seg < 8) seg = 8;
    /* four corners plus the middle of each edge: reads as "not available" */
    for (int32_t i = 0; i < 2; ++i) {
        int32_t ox = i == 0 ? x : x + w - seg;
        api->canvas_line(host, g_canvas, ox, y, ox + seg, y, level);
        api->canvas_line(host, g_canvas, ox, y + h, ox + seg, y + h, level);
    }
    for (int32_t i = 0; i < 2; ++i) {
        int32_t oy = i == 0 ? y : y + h - seg;
        api->canvas_line(host, g_canvas, x, oy, x, oy + seg, level);
        api->canvas_line(host, g_canvas, x + w, oy, x + w, oy + seg, level);
    }
    api->canvas_line(host, g_canvas, x + w / 2 - seg / 2, y, x + w / 2 + seg / 2, y, level);
    api->canvas_line(host, g_canvas, x + w / 2 - seg / 2, y + h, x + w / 2 + seg / 2, y + h, level);
    api->canvas_line(host, g_canvas, x, y + h / 2 - seg / 2, x, y + h / 2 + seg / 2, level);
    api->canvas_line(host, g_canvas, x + w, y + h / 2 - seg / 2, x + w, y + h / 2 + seg / 2, level);
}

static int32_t MeasureWidth(const void* font, const char* text) {
    int32_t w = 0;
    int32_t h = 0;
    api->text_measure(api->host_context, font, text, g_width, &w, &h);
    return w;
}

static void TextAt(const void* font, int32_t x, int32_t y, const char* text, uint8_t level) {
    api->canvas_text(api->host_context, g_canvas, font, x, y, text, level);
}

static void TextCentered(const void* font, mos_rect_t rect, const char* text, uint8_t level) {
    int32_t w = 0;
    int32_t h = 0;
    api->text_measure(api->host_context, font, text, rect.w, &w, &h);
    TextAt(font, rect.x + (rect.w - w) / 2, rect.y + (rect.h - h) / 2, text, level);
}

static void TextRight(const void* font, mos_rect_t rect, const char* text, uint8_t level) {
    int32_t w = MeasureWidth(font, text);
    TextAt(font, rect.x + rect.w - w, rect.y, text, level);
}

static void TextBold(const void* font, int32_t x, int32_t y, const char* text, uint8_t level) {
    TextAt(font, x, y, text, level);
    TextAt(font, x + 1, y, text, level);
}

/* Diagonal shading for the dark squares: cheap, legible, no grey. */
static void Hatch(mos_rect_t rect, int32_t spacing) {
    void* host = api->host_context;
    int32_t w = rect.w;
    int32_t h = rect.h;
    for (int32_t d = -h + spacing; d < w; d += spacing) {
        int32_t ax = d < 0 ? 0 : d;
        int32_t ay = d < 0 ? -d : 0;
        int32_t bx = (d + h < w) ? d + h : w;
        int32_t by = (d + h < w) ? h : w - d;
        if (bx <= ax || by <= ay) continue;
        api->canvas_line(host, g_canvas, rect.x + ax, rect.y + ay, rect.x + bx, rect.y + by, 0);
    }
}

static void DrawButton(mos_rect_t rect, const char* label, bool primary, bool enabled) {
    if (primary) {
        Fill(rect, 0);
        TextCentered(g_font_body, rect, label, 255);
        return;
    }
    if (enabled) {
        Frame(rect, 0, 2);
    } else {
        DashedFrame(rect, 0);
    }
    TextCentered(g_font_body, rect, label, 0);
}

static void DrawButtonSmall(mos_rect_t rect, const char* label, bool enabled) {
    if (enabled) {
        Frame(rect, 0, 2);
    } else {
        DashedFrame(rect, 0);
    }
    TextCentered(g_font_small, rect, label, 0);
}

static void DrawHeader(const char* title, const char* right, const char* subtitle) {
    if (g_height < 700) {
        TextAt(g_font_title, 16, 0, title, 0);
        if (right != NULL) {
            mos_rect_t box = {g_width - 236, 4, 220, 36};
            TextRight(g_font_body, box, right, 0);
        }
        if (subtitle != NULL) {
            TextAt(g_font_small, 16, 38, subtitle, 0);
        }
        api->canvas_line(api->host_context, g_canvas, 16, 64, g_width - 16, 64, 0);
        return;
    }
    TextAt(g_font_title, 24, 10, title, 0);
    if (right != NULL) {
        mos_rect_t box = {g_width - 224, 14, 200, 40};
        TextRight(g_font_body, box, right, 0);
    }
    if (subtitle != NULL) {
        TextAt(g_font_small, 24, 54, subtitle, 0);
    }
    api->canvas_line(api->host_context, g_canvas, 24, 88, g_width - 24, 88, 0);
}

/* ------------------------------------------------------------- chess data */

typedef struct {
    chess_pos pos;
    const puzzle_def_t* puzzle;
    int32_t index;
    int32_t player_side;
    int32_t ply;
    int32_t selected;
    int32_t last_from;
    int32_t last_to;
    int32_t hint_from;
    int32_t hint_to;
    int32_t wrong_to;
    bool flipped;
    bool solved;
    bool revealed;
    char status[80];
    char detail[80];
} chess_state;

static chess_state g_chess;
static uint8_t g_chess_done[32];
static int32_t g_chess_best;
static int32_t g_chess_font_side;

static char g_sudoku_status[64];

static void ChessStatus(const char* text) {
    CopyText(g_chess.status, (int32_t)sizeof(g_chess.status), text);
}

static void ChessDetail(const char* text) {
    CopyText(g_chess.detail, (int32_t)sizeof(g_chess.detail), text);
}

static bool ChessBit(int32_t index) {
    if (index < 0 || index >= 256) return false;
    return (g_chess_done[index >> 3] & (uint8_t)(1u << (index & 7))) != 0;
}

static void ChessSetBit(int32_t index) {
    if (index < 0 || index >= 256) return;
    g_chess_done[index >> 3] |= (uint8_t)(1u << (index & 7));
}

static int32_t ChessSolvedCount(void) {
    int32_t n = 0;
    for (int32_t i = 0; i < PuzzleCount(); ++i) {
        if (ChessBit(i)) ++n;
    }
    return n;
}

static int32_t SolutionMoveCount(void) {
    const char* p = g_chess.puzzle != NULL ? g_chess.puzzle->moves : NULL;
    int32_t count = 0;
    while (p != NULL && *p != '\0') {
        while (*p == ' ') ++p;
        if (*p == '\0') break;
        ++count;
        while (*p != '\0' && *p != ' ') ++p;
    }
    return count;
}

static bool SolutionMoveAt(int32_t index, char out[6]) {
    const char* p = g_chess.puzzle != NULL ? g_chess.puzzle->moves : NULL;
    int32_t current = 0;
    out[0] = '\0';
    while (p != NULL && *p != '\0') {
        while (*p == ' ') ++p;
        if (*p == '\0') break;
        if (current == index) {
            int32_t n = 0;
            while (*p != '\0' && *p != ' ' && n < 5) out[n++] = *p++;
            out[n] = '\0';
            return true;
        }
        while (*p != '\0' && *p != ' ') ++p;
        ++current;
    }
    return false;
}

static void ChessTurnStatus(void) {
    char buf[80];
    int32_t at = 0;
    at = Append(buf, at, (int32_t)sizeof(buf), "You play ");
    at = Append(buf, at, (int32_t)sizeof(buf),
                g_chess.player_side == CHESS_WHITE ? "White" : "Black");
    at = Append(buf, at, (int32_t)sizeof(buf), ". Mate in ");
    at = AppendInt(buf, at, (int32_t)sizeof(buf), g_chess.puzzle != NULL ? g_chess.puzzle->mate : 1);
    at = Append(buf, at, (int32_t)sizeof(buf), ".");
    ChessStatus(buf);
    ChessDetail("Tap a piece, then a square.");
}

static bool ChessLoad(int32_t index) {
    const puzzle_def_t* puzzle = PuzzleAt(index);
    if (puzzle == NULL) return false;
    chess_pos pos;
    if (!chess_from_fen(&pos, puzzle->fen)) return false;
    if (!chess_play_uci(&pos, puzzle->setup)) return false;

    g_chess.pos = pos;
    g_chess.puzzle = puzzle;
    g_chess.index = index;
    g_chess.player_side = pos.side;
    g_chess.ply = 0;
    g_chess.selected = -1;
    g_chess.last_from = chess_parse_square(puzzle->setup);
    g_chess.last_to = chess_parse_square(puzzle->setup + 2);
    g_chess.hint_from = -1;
    g_chess.hint_to = -1;
    g_chess.wrong_to = -1;
    g_chess.flipped = g_chess.player_side == CHESS_BLACK;
    g_chess.solved = false;
    g_chess.revealed = false;
    ChessTurnStatus();
    return true;
}

static void ChessSaveProgress(void) {
    char text[256];
    char hex[65];
    int32_t at = 0;
    at = Append(text, at, (int32_t)sizeof(text), "mos-games-chess 1\nindex ");
    at = AppendInt(text, at, (int32_t)sizeof(text), g_chess.index);
    at = Append(text, at, (int32_t)sizeof(text), "\nbest ");
    at = AppendInt(text, at, (int32_t)sizeof(text), g_chess_best);
    at = Append(text, at, (int32_t)sizeof(text), "\nbits ");
    static const char k_hex[] = "0123456789abcdef";
    for (int32_t i = 0; i < 32; ++i) {
        hex[i * 2] = k_hex[g_chess_done[i] >> 4];
        hex[i * 2 + 1] = k_hex[g_chess_done[i] & 15];
    }
    hex[64] = '\0';
    at = Append(text, at, (int32_t)sizeof(text), hex);
    at = Append(text, at, (int32_t)sizeof(text), "\n");
    WriteTextFile(CHESS_SAVE_PATH, text);
}

static int32_t HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void ChessLoadProgress(void) {
    char text[320];
    memset(g_chess_done, 0, sizeof(g_chess_done));
    g_chess_best = 0;
    g_chess.index = 0;
    if (ReadTextFile(CHESS_SAVE_PATH, text, (int32_t)sizeof(text)) < 0) {
        return;
    }
    const char* value = FindValue(text, "index");
    if (value != NULL) g_chess.index = ParseInt(value);
    value = FindValue(text, "best");
    if (value != NULL) g_chess_best = ParseInt(value);
    value = FindValue(text, "bits");
    if (value != NULL) {
        for (int32_t i = 0; i < 32; ++i) {
            if (value[i * 2] == '\0' || value[i * 2 + 1] == '\0') break;
            int32_t hi = HexDigit(value[i * 2]);
            int32_t lo = HexDigit(value[i * 2 + 1]);
            if (hi < 0 || lo < 0) break;
            g_chess_done[i] = (uint8_t)((hi << 4) | lo);
        }
    }
    if (PuzzleCount() > 0) {
        if (g_chess.index < 0 || g_chess.index >= PuzzleCount()) g_chess.index = 0;
    } else {
        g_chess.index = 0;
    }
}

static void ChessMarkSolved(void) {
    g_chess.solved = true;
    g_chess.selected = -1;
    g_chess.hint_from = -1;
    g_chess.hint_to = -1;
    g_chess.wrong_to = -1;
    ChessSetBit(g_chess.index);
    if (g_chess.puzzle != NULL && g_chess.puzzle->rating > g_chess_best) {
        g_chess_best = g_chess.puzzle->rating;
    }
    char buf[80];
    int32_t at = 0;
    at = Append(buf, at, (int32_t)sizeof(buf), "Solved in ");
    at = AppendInt(buf, at, (int32_t)sizeof(buf), g_chess.puzzle != NULL ? g_chess.puzzle->mate : 1);
    at = Append(buf, at, (int32_t)sizeof(buf), ".");
    ChessStatus(buf);
    ChessDetail("Tap Next for another puzzle.");
    ChessSaveProgress();
}

static void ChessApplyReply(void) {
    char move[6];
    if (!SolutionMoveAt(g_chess.ply, move)) {
        ChessStatus("Puzzle data error.");
        return;
    }
    if (!chess_play_uci(&g_chess.pos, move)) {
        ChessStatus("Puzzle data error.");
        return;
    }
    g_chess.last_from = chess_parse_square(move);
    g_chess.last_to = chess_parse_square(move + 2);
    ++g_chess.ply;
}

static bool ChessAlternateMate(int32_t from, int32_t to) {
    if (g_chess.puzzle == NULL || g_chess.puzzle->mate != 1) return false;
    char uci[6];
    chess_square_name(from, uci);
    chess_square_name(to, uci + 2);
    uint8_t piece = g_chess.pos.board[from];
    if ((piece == 'P' && to >= 56) || (piece == 'p' && to < 8)) {
        uci[4] = 'q';
        uci[5] = '\0';
    } else {
        uci[4] = '\0';
    }
    chess_pos copy = g_chess.pos;
    if (!chess_play_uci(&copy, uci)) return false;
    if (!chess_is_mate(&copy)) return false;
    g_chess.pos = copy;
    g_chess.ply = SolutionMoveCount();
    g_chess.last_from = from;
    g_chess.last_to = to;
    return true;
}

static void ChessAfterPlayerMove(void) {
    if (g_chess.ply >= SolutionMoveCount()) {
        ChessMarkSolved();
        return;
    }
    ChessApplyReply();
    if (g_chess.ply >= SolutionMoveCount()) {
        ChessMarkSolved();
        return;
    }
    ChessStatus("Good.");
    ChessDetail("Now the final move.");
}

static void ChessAttemptMove(int32_t from, int32_t to) {
    if (g_chess.puzzle == NULL) return;
    char expected[6];
    if (SolutionMoveAt(g_chess.ply, expected)) {
        int32_t ef = chess_parse_square(expected);
        int32_t et = chess_parse_square(expected + 2);
        if (from == ef && to == et) {
            if (!chess_play_uci(&g_chess.pos, expected)) {
                ChessStatus("Puzzle data error.");
                return;
            }
            g_chess.last_from = from;
            g_chess.last_to = to;
            ++g_chess.ply;
            g_chess.selected = -1;
            g_chess.hint_from = -1;
            g_chess.hint_to = -1;
            g_chess.wrong_to = -1;
            ChessAfterPlayerMove();
            return;
        }
    }

    if (!chess_legal(&g_chess.pos, (uint8_t)from, (uint8_t)to)) {
        ChessStatus("Illegal move.");
        ChessDetail("That piece cannot go there.");
        g_chess.selected = -1;
        g_chess.wrong_to = -1;
        return;
    }

    if (ChessAlternateMate(from, to)) {
        g_chess.selected = -1;
        g_chess.hint_from = -1;
        g_chess.hint_to = -1;
        g_chess.wrong_to = -1;
        ChessMarkSolved();
        return;
    }

    g_chess.selected = -1;
    g_chess.wrong_to = to;
    ChessStatus("Not the solution.");
    ChessDetail("Try another move, or use Reveal.");
}

static void ChessHint(void) {
    if (g_chess.solved || g_chess.revealed) return;
    char move[6];
    if (!SolutionMoveAt(g_chess.ply, move)) return;
    g_chess.hint_from = chess_parse_square(move);
    g_chess.hint_to = chess_parse_square(move + 2);
    g_chess.wrong_to = -1;
    char from[3];
    char to[3];
    chess_square_name(g_chess.hint_from, from);
    chess_square_name(g_chess.hint_to, to);
    char buf[80];
    int32_t at = 0;
    at = Append(buf, at, (int32_t)sizeof(buf), "Hint: ");
    at = Append(buf, at, (int32_t)sizeof(buf), from);
    at = Append(buf, at, (int32_t)sizeof(buf), " to ");
    at = Append(buf, at, (int32_t)sizeof(buf), to);
    ChessStatus(buf);
    ChessDetail("The first move of the solution.");
}

static void ChessReveal(void) {
    if (g_chess.solved || g_chess.revealed) return;
    char move[6];
    while (g_chess.ply < SolutionMoveCount() && SolutionMoveAt(g_chess.ply, move)) {
        if (!chess_play_uci(&g_chess.pos, move)) break;
        g_chess.last_from = chess_parse_square(move);
        g_chess.last_to = chess_parse_square(move + 2);
        ++g_chess.ply;
    }
    g_chess.selected = -1;
    g_chess.hint_from = -1;
    g_chess.hint_to = -1;
    g_chess.wrong_to = -1;
    g_chess.revealed = true;
    ChessStatus("Revealed. Not counted.");
    ChessDetail("Tap Next when you are ready.");
}

static int32_t ChessNextIndex(void) {
    int32_t count = PuzzleCount();
    if (count <= 0) return 0;
    for (int32_t step = 1; step <= count; ++step) {
        int32_t candidate = (g_chess.index + step) % count;
        if (!ChessBit(candidate)) return candidate;
    }
    return (g_chess.index + 1) % count;
}

static void ChessEnter(void) {
    g_view = VIEW_CHESS;
    if (!ChessLoad(g_chess.index)) {
        ChessLoad(0);
    }
}

/* -------------------------------------------------------------- chess view */

static bool ChessButtonEnabled(int32_t button) {
    if (button == CHESS_BTN_HINT) return !g_chess.solved && !g_chess.revealed;
    if (button == CHESS_BTN_REVEAL) return !g_chess.solved && !g_chess.revealed;
    return true;
}

static void DrawChessBrackets(mos_rect_t cell, uint8_t level, int32_t thickness) {
    void* host = api->host_context;
    int32_t len = cell.w / 3;
    int32_t x = cell.x;
    int32_t y = cell.y;
    int32_t w = cell.w;
    int32_t h = cell.h;
    for (int32_t i = 0; i < 2; ++i) {
        int32_t px = i == 0 ? x : x + w - len;
        int32_t py = i == 0 ? y : y + h - len;
        api->canvas_rect(host, g_canvas, (mos_rect_t){px, y, len, thickness}, level, 1, true);
        api->canvas_rect(host, g_canvas, (mos_rect_t){px, y + h - thickness, len, thickness}, level, 1,
                         true);
        api->canvas_rect(host, g_canvas, (mos_rect_t){x, py, thickness, len}, level, 1, true);
        api->canvas_rect(host, g_canvas, (mos_rect_t){x + w - thickness, py, thickness, len}, level, 1,
                         true);
    }
}

static mos_rect_t ChessCellRect(const chess_layout_t* layout, int32_t square) {
    int32_t visual = square;
    if (g_chess.flipped) visual ^= 63;
    int32_t col = visual & 7;
    int32_t row = 7 - (visual >> 3);
    return (mos_rect_t){layout->board.x + col * layout->cell, layout->board.y + row * layout->cell,
                        layout->cell, layout->cell};
}

static void DrawChess(void) {
    void* host = api->host_context;
    chess_layout_t layout;
    ChessLayout(g_width, g_height, &layout);

    char right[32];
    int32_t at = 0;
    at = AppendInt(right, at, (int32_t)sizeof(right), g_chess.index + 1);
    at = Append(right, at, (int32_t)sizeof(right), " / ");
    at = AppendInt(right, at, (int32_t)sizeof(right), PuzzleCount());
    char subtitle[64];
    at = 0;
    at = Append(subtitle, at, (int32_t)sizeof(subtitle), "Mate in ");
    at = AppendInt(subtitle, at, (int32_t)sizeof(subtitle),
                   g_chess.puzzle != NULL ? g_chess.puzzle->mate : 1);
    at = Append(subtitle, at, (int32_t)sizeof(subtitle), "  /  rating ");
    at = AppendInt(subtitle, at, (int32_t)sizeof(subtitle),
                   g_chess.puzzle != NULL ? g_chess.puzzle->rating : 0);
    DrawHeader("Chess puzzle", right, subtitle);

    for (int32_t square = 0; square < 64; ++square) {
        mos_rect_t cell = ChessCellRect(&layout, square);
        int32_t visual = g_chess.flipped ? square ^ 63 : square;
        bool dark = (((visual >> 3) + (visual & 7)) & 1) == 0;
        if (dark) Hatch(cell, 14);

        uint8_t piece = g_chess.pos.board[square];
        if (piece != 0) {
            mos_rect_t letter_box = {cell.x + 7, cell.y + 7, cell.w - 14, cell.h - 14};
            Fill(letter_box, 255);
            char text[2];
            text[0] = (char)piece;
            text[1] = '\0';
            if (g_chess_font_side != layout.cell) {
                int32_t size = layout.cell - 30;
                if (size > 48) size = 48;
                if (size < 18) size = 18;
                const void* loaded = api->font_load(host, NULL, size);
                if (loaded != NULL) {
                    if (g_font_piece != NULL) api->font_free(host, g_font_piece);
                    g_font_piece = loaded;
                    g_chess_font_side = layout.cell;
                }
            }
            TextCentered(g_font_piece, letter_box, text, 0);
            if (piece >= 'a' && piece <= 'z') {
                Fill((mos_rect_t){letter_box.x + letter_box.w - 10, letter_box.y + letter_box.h - 10,
                                  6, 6},
                     0);
            }
        }
    }

    if (g_chess.last_from >= 0) {
        DrawChessBrackets(ChessCellRect(&layout, g_chess.last_from), 0, 2);
        DrawChessBrackets(ChessCellRect(&layout, g_chess.last_to), 0, 2);
    }
    if (g_chess.hint_from >= 0) {
        Frame(ChessCellRect(&layout, g_chess.hint_from), 0, 3);
        Frame(ChessCellRect(&layout, g_chess.hint_to), 0, 3);
    }
    if (g_chess.selected >= 0) {
        Frame(ChessCellRect(&layout, g_chess.selected), 0, 4);
    }
    if (g_chess.wrong_to >= 0) {
        mos_rect_t cell = ChessCellRect(&layout, g_chess.wrong_to);
        int32_t inset = cell.w / 4;
        api->canvas_line(host, g_canvas, cell.x + inset, cell.y + inset, cell.x + cell.w - inset,
                         cell.y + cell.h - inset, 0);
        api->canvas_line(host, g_canvas, cell.x + cell.w - inset, cell.y + inset, cell.x + inset,
                         cell.y + cell.h - inset, 0);
    }

    if (g_chess.solved) {
        Fill(layout.status, 0);
        TextAt(g_font_body, layout.status.x + 8, layout.status.y + 6, g_chess.status, 255);
        TextAt(g_font_small, layout.status.x + 8, layout.status.y + 44, g_chess.detail, 255);
    } else {
        TextAt(g_font_body, layout.status.x, layout.status.y, g_chess.status, 0);
        TextAt(g_font_small, layout.status.x, layout.status.y + 42, g_chess.detail, 0);
    }

    static const char* const k_labels[CHESS_BTN_COUNT] = {"Hint", "Retry", "Reveal",
                                                          "Flip", "Next",  "Menu"};
    for (int32_t i = 0; i < CHESS_BTN_COUNT; ++i) {
        DrawButton(layout.buttons[i], k_labels[i], i == CHESS_BTN_NEXT, ChessButtonEnabled(i));
    }
}

static void ChessTapBoard(int32_t square) {
    if (square < 0) return;
    if (g_chess.solved) {
        g_chess.index = ChessNextIndex();
        ChessLoad(g_chess.index);
        ChessSaveProgress();
        return;
    }
    if (g_chess.revealed) return;
    if (g_chess.pos.side != g_chess.player_side) return;

    uint8_t piece = g_chess.pos.board[square];
    bool own = g_chess.player_side == CHESS_WHITE ? (piece >= 'A' && piece <= 'Z')
                                                  : (piece >= 'a' && piece <= 'z');
    if (g_chess.selected < 0) {
        if (own) {
            g_chess.selected = square;
        } else {
            ChessStatus("Select one of your pieces.");
            ChessDetail("Then tap the square it should move to.");
        }
        return;
    }
    if (square == g_chess.selected) {
        g_chess.selected = -1;
        return;
    }
    if (own) {
        g_chess.selected = square;
        return;
    }
    ChessAttemptMove(g_chess.selected, square);
}

/* ------------------------------------------------------------- sudoku data */

typedef struct {
    sudoku_game game;
    int32_t selected;
    struct {
        uint8_t cell;
        uint8_t old;
    } undo[UNDO_MAX];
    int32_t undo_count;
    uint8_t wrong[SUDOKU_CELLS];
    bool wrong_active;
    bool solved;
    bool saved;
    bool timer_on;
    int64_t started;
    int64_t base_seconds;
    uint32_t seed_counter;
} sudoku_state;

static sudoku_state g_sudoku;

static const char* SudokuSuffix(int32_t level) {
    if (level == SUDOKU_EASY) return "Easy";
    if (level == SUDOKU_MEDIUM) return "Medium";
    return "Hard";
}

static void SudokuStatus(const char* text) {
    CopyText(g_sudoku_status, (int32_t)sizeof(g_sudoku_status), text);
}

static int32_t SudokuFilled(void) {
    int32_t n = 0;
    for (int32_t i = 0; i < SUDOKU_CELLS; ++i) {
        if (g_sudoku.game.values[i] != 0) ++n;
    }
    return n;
}

static int32_t SudokuConflictCount(void) {
    uint8_t marks[SUDOKU_CELLS];
    SudokuConflicts(&g_sudoku.game, marks);
    int32_t n = 0;
    for (int32_t i = 0; i < SUDOKU_CELLS; ++i) {
        if (marks[i]) ++n;
    }
    return n;
}

static int64_t SudokuElapsed(void) {
    if (!g_sudoku.timer_on) return 0;
    int64_t now = api->time_epoch(api->host_context);
    if (now > g_sudoku.started) {
        return g_sudoku.base_seconds + (now - g_sudoku.started);
    }
    return g_sudoku.base_seconds;
}

static void FormatDuration(int64_t seconds, char* out, int32_t cap) {
    if (seconds < 0) seconds = 0;
    int32_t hours = (int32_t)(seconds / 3600);
    int32_t minutes = (int32_t)((seconds / 60) % 60);
    int32_t secs = (int32_t)(seconds % 60);
    int32_t at = 0;
    if (hours > 0) {
        at = AppendInt(out, at, cap, hours);
        at = Append(out, at, cap, ":");
        if (minutes < 10) at = Append(out, at, cap, "0");
    }
    at = AppendInt(out, at, cap, minutes);
    at = Append(out, at, cap, ":");
    if (secs < 10) at = Append(out, at, cap, "0");
    AppendInt(out, at, cap, secs);
}

static void SudokuClearCheck(void) {
    g_sudoku.wrong_active = false;
    memset(g_sudoku.wrong, 0, sizeof(g_sudoku.wrong));
}

static void SudokuSave(void) {
    char text[320];
    int32_t at = 0;
    at = Append(text, at, (int32_t)sizeof(text), "mos-games-sudoku 1\nlevel ");
    at = AppendInt(text, at, (int32_t)sizeof(text), g_sudoku.game.difficulty);
    at = Append(text, at, (int32_t)sizeof(text), "\nelapsed ");
    at = AppendInt(text, at, (int32_t)sizeof(text), (int32_t)SudokuElapsed());
    at = Append(text, at, (int32_t)sizeof(text), "\ngivens ");
    for (int32_t i = 0; i < SUDOKU_CELLS; ++i) {
        uint8_t d = g_sudoku.game.givens[i];
        text[at++] = d != 0 ? (char)('0' + d) : '.';
    }
    text[at] = '\0';
    at = Append(text, at, (int32_t)sizeof(text), "\nvalues ");
    for (int32_t i = 0; i < SUDOKU_CELLS; ++i) {
        uint8_t d = g_sudoku.game.values[i];
        text[at++] = d != 0 ? (char)('0' + d) : '.';
    }
    text[at] = '\0';
    at = Append(text, at, (int32_t)sizeof(text), "\n");
    WriteTextFile(SUDOKU_SAVE_PATH, text);
}

static bool ParseCells(const char* text, uint8_t out[SUDOKU_CELLS]) {
    if (text == NULL) return false;
    int32_t n = 0;
    while (n < SUDOKU_CELLS && text[n] != '\0' && text[n] != '\n' && text[n] != '\r') {
        char c = text[n];
        if (c >= '1' && c <= '9') {
            out[n] = (uint8_t)(c - '0');
        } else if (c == '.' || c == '0') {
            out[n] = 0;
        } else {
            return false;
        }
        ++n;
    }
    return n == SUDOKU_CELLS;
}

static bool SudokuLoadSaved(void) {
    char text[400];
    if (ReadTextFile(SUDOKU_SAVE_PATH, text, (int32_t)sizeof(text)) < 0) return false;
    const char* level_text = FindValue(text, "level");
    const char* elapsed_text = FindValue(text, "elapsed");
    const char* givens_text = FindValue(text, "givens");
    const char* values_text = FindValue(text, "values");
    if (level_text == NULL || givens_text == NULL || values_text == NULL) return false;

    uint8_t givens[SUDOKU_CELLS];
    uint8_t values[SUDOKU_CELLS];
    if (!ParseCells(givens_text, givens) || !ParseCells(values_text, values)) return false;

    int32_t level = ParseInt(level_text);
    if (!SudokuLoad(&g_sudoku.game, givens, values, level)) return false;
    g_sudoku.selected = -1;
    g_sudoku.undo_count = 0;
    g_sudoku.wrong_active = false;
    memset(g_sudoku.wrong, 0, sizeof(g_sudoku.wrong));
    g_sudoku.solved = SudokuComplete(&g_sudoku.game);
    g_sudoku.saved = true;
    g_sudoku.started = api->time_epoch(api->host_context);
    g_sudoku.base_seconds = elapsed_text != NULL ? ParseInt(elapsed_text) : 0;
    SudokuStatus(g_sudoku.solved ? "Solved." : "Tap a cell, then a digit.");
    return true;
}

static void SudokuNew(int32_t level) {
    uint32_t seed = (uint32_t)api->time_epoch(api->host_context);
    ++g_sudoku.seed_counter;
    seed = seed * 2654435761u + g_sudoku.seed_counter * 2246822519u +
           (uint32_t)(level + 1) * 40503u;
    if (!SudokuGenerate(&g_sudoku.game, level, seed)) {
        SudokuStatus("Could not generate a puzzle.");
        g_view = VIEW_SUDOKU_NEW;
        return;
    }
    g_sudoku.selected = -1;
    g_sudoku.undo_count = 0;
    SudokuClearCheck();
    g_sudoku.solved = false;
    g_sudoku.saved = true;
    g_sudoku.started = api->time_epoch(api->host_context);
    g_sudoku.base_seconds = 0;
    SudokuStatus("Tap a cell, then a digit.");
    SudokuSave();
    g_view = VIEW_SUDOKU;
}

static void SudokuDeleteSave(void) {
    api->file_remove(api->host_context, SUDOKU_SAVE_PATH);
    g_sudoku.saved = false;
}

static void SudokuSolvedNow(void) {
    g_sudoku.solved = true;
    SudokuClearCheck();
    SudokuStatus("Solved.");
    SudokuDeleteSave();
    if (api->caps & MOS_CAP_NOTIFY) {
        api->toast(api->host_context, "Sudoku solved");
    }
}

static void SudokuPushUndo(int32_t cell, uint8_t old) {
    if (g_sudoku.undo_count >= UNDO_MAX) {
        memmove(&g_sudoku.undo[0], &g_sudoku.undo[1],
                sizeof(g_sudoku.undo[0]) * (size_t)(UNDO_MAX - 1));
        --g_sudoku.undo_count;
    }
    g_sudoku.undo[g_sudoku.undo_count].cell = (uint8_t)cell;
    g_sudoku.undo[g_sudoku.undo_count].old = old;
    ++g_sudoku.undo_count;
}

static void SudokuPlace(int32_t cell, int32_t digit) {
    if (cell < 0 || g_sudoku.solved) return;
    if (SudokuGiven(&g_sudoku.game, cell)) {
        SudokuStatus("That digit is given.");
        return;
    }
    uint8_t old = g_sudoku.game.values[cell];
    if (digit == 0) {
        if (old == 0) return;
        SudokuPushUndo(cell, old);
        SudokuSet(&g_sudoku.game, cell, 0);
    } else {
        if (old == (uint8_t)digit) return;
        SudokuPushUndo(cell, old);
        SudokuSet(&g_sudoku.game, cell, digit);
    }
    SudokuClearCheck();

    if (SudokuComplete(&g_sudoku.game)) {
        SudokuSolvedNow();
    } else {
        int32_t conflicts = SudokuConflictCount();
        if (conflicts > 0) {
            char buf[64];
            int32_t at = 0;
            at = AppendInt(buf, at, (int32_t)sizeof(buf), conflicts);
            Append(buf, at, (int32_t)sizeof(buf), " conflicts.");
            SudokuStatus(buf);
        } else {
            SudokuStatus("Tap a cell, then a digit.");
        }
        SudokuSave();
    }
}

static void SudokuUndo(void) {
    if (g_sudoku.undo_count <= 0 || g_sudoku.solved) return;
    --g_sudoku.undo_count;
    int32_t cell = g_sudoku.undo[g_sudoku.undo_count].cell;
    g_sudoku.game.values[cell] = g_sudoku.undo[g_sudoku.undo_count].old;
    g_sudoku.selected = cell;
    SudokuClearCheck();
    SudokuStatus("Undone.");
    SudokuSave();
}

static void SudokuCheck(void) {
    if (g_sudoku.solved) return;
    int32_t wrong = SudokuWrong(&g_sudoku.game, g_sudoku.wrong);
    g_sudoku.wrong_active = wrong > 0;
    if (wrong > 0) {
        char buf[64];
        int32_t at = 0;
        at = AppendInt(buf, at, (int32_t)sizeof(buf), wrong);
        Append(buf, at, (int32_t)sizeof(buf), " digits are wrong.");
        SudokuStatus(buf);
    } else {
        SudokuStatus("Everything so far matches.");
    }
}

static void SudokuSolveAnswer(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if (data == NULL) return;
    if (event != MOS_EVENT_SUBMIT && event != MOS_EVENT_CLICK) return;
    if (*(const int32_t*)data == 0) return;
    memcpy(g_sudoku.game.values, g_sudoku.game.solution, SUDOKU_CELLS);
    g_sudoku.selected = -1;
    g_sudoku.undo_count = 0;
    SudokuClearCheck();
    g_sudoku.solved = true;
    SudokuStatus("Solved. Not counted.");
    SudokuDeleteSave();
    g_view = VIEW_SUDOKU;
    /* the answer arrives after HandleTap returned; repaint from here */
    Present(false);
}

static void SudokuAskSolve(void) {
    if (g_sudoku.solved) return;
    api->dialog_confirm(api->host_context, "Solve puzzle?",
                        "Reveal every digit? The puzzle will not count as solved.",
                        SudokuSolveAnswer, NULL);
}

/* ------------------------------------------------------------- sudoku view */

static void DrawSudokuGrid(const sudoku_layout_t* layout) {
    void* host = api->host_context;
    mos_rect_t grid = layout->grid;
    uint8_t conflicts[SUDOKU_CELLS];
    SudokuConflicts(&g_sudoku.game, conflicts);

    int32_t selected_row = g_sudoku.selected >= 0 ? g_sudoku.selected / 9 : -1;
    int32_t selected_col = g_sudoku.selected >= 0 ? g_sudoku.selected % 9 : -1;

    for (int32_t cell = 0; cell < SUDOKU_CELLS; ++cell) {
        int32_t row = cell / 9;
        int32_t col = cell % 9;
        mos_rect_t rect = {grid.x + col * layout->cell, grid.y + row * layout->cell, layout->cell,
                           layout->cell};

        if (g_sudoku.selected >= 0 && cell != g_sudoku.selected &&
            (row == selected_row || col == selected_col ||
             (row / 3 == selected_row / 3 && col / 3 == selected_col / 3))) {
            Fill((mos_rect_t){rect.x + rect.w - 11, rect.y + rect.h - 11, 6, 6}, 0);
        }

        uint8_t value = g_sudoku.game.values[cell];
        if (value != 0) {
            char text[2];
            text[0] = (char)('0' + value);
            text[1] = '\0';
            bool given = SudokuGiven(&g_sudoku.game, cell);
            int32_t w = 0;
            int32_t h = 0;
            api->text_measure(host, g_font_digit, text, rect.w, &w, &h);
            int32_t x = rect.x + (rect.w - w) / 2;
            int32_t y = rect.y + (rect.h - h) / 2;
            if (given) {
                TextBold(g_font_digit, x, y, text, 0);
            } else {
                TextAt(g_font_digit, x, y, text, 0);
            }
            if (g_sudoku.wrong_active && g_sudoku.wrong[cell]) {
                Fill((mos_rect_t){rect.x + 16, rect.y + rect.h - 13, rect.w - 32, 3}, 0);
            } else if (conflicts[cell]) {
                Fill((mos_rect_t){rect.x + 16, rect.y + rect.h - 13, rect.w - 32, 3}, 0);
            }
        }

        if (cell == g_sudoku.selected) {
            Frame(rect, 0, 3);
        }
    }

    for (int32_t i = 1; i < 9; ++i) {
        int32_t x = grid.x + i * layout->cell;
        if (i % 3 == 0) {
            Fill((mos_rect_t){x - 1, grid.y, 2, grid.h}, 0);
        } else {
            api->canvas_line(host, g_canvas, x, grid.y, x, grid.y + grid.h, 0);
        }
        int32_t y = grid.y + i * layout->cell;
        if (i % 3 == 0) {
            Fill((mos_rect_t){grid.x, y - 1, grid.w, 2}, 0);
        } else {
            api->canvas_line(host, g_canvas, grid.x, y, grid.x + grid.w, y, 0);
        }
    }
    Frame(grid, 0, 3);
}

static void DrawSudoku(void) {
    sudoku_layout_t layout;
    SudokuLayout(g_width, g_height, &layout);

    char subtitle[80];
    int32_t at = 0;
    at = AppendInt(subtitle, at, (int32_t)sizeof(subtitle), g_sudoku.game.clues);
    at = Append(subtitle, at, (int32_t)sizeof(subtitle), " clues  /  ");
    at = AppendInt(subtitle, at, (int32_t)sizeof(subtitle), SudokuFilled());
    Append(subtitle, at, (int32_t)sizeof(subtitle), " filled");
    DrawHeader("Sudoku", SudokuSuffix(g_sudoku.game.difficulty), subtitle);

    DrawSudokuGrid(&layout);

    for (int32_t i = 0; i < SUDOKU_KEY_COUNT; ++i) {
        mos_rect_t rect = layout.keys[i];
        if (i == SUDOKU_KEY_ERASE) {
            DrawButtonSmall(rect, "Erase", true);
        } else {
            char label[2];
            label[0] = (char)('1' + i);
            label[1] = '\0';
            int32_t used = 0;
            for (int32_t c = 0; c < SUDOKU_CELLS; ++c) {
                if (g_sudoku.game.values[c] == (uint8_t)(i + 1)) ++used;
            }
            DrawButton(rect, label, false, used < 9);
        }
    }

    static const char* const k_actions[SUDOKU_ACT_COUNT] = {"Undo", "Check", "Solve",
                                                            "New",  "Menu"};
    for (int32_t i = 0; i < SUDOKU_ACT_COUNT - 1; ++i) {
        bool enabled = true;
        if (i == SUDOKU_ACT_UNDO) enabled = g_sudoku.undo_count > 0 && !g_sudoku.solved;
        if (i == SUDOKU_ACT_CHECK || i == SUDOKU_ACT_SOLVE) enabled = !g_sudoku.solved;
        DrawButton(layout.actions[i], k_actions[i], false, enabled);
    }
    DrawButton(layout.actions[4], "Menu", false, true);

    if (g_sudoku.solved) {
        Fill(layout.status, 0);
        TextAt(g_font_small, layout.status.x + 6, layout.status.y + 6, g_sudoku_status, 255);
    } else {
        TextAt(g_font_small, layout.status.x, layout.status.y, g_sudoku_status, 0);
        if (g_sudoku.timer_on) {
            char elapsed[20];
            FormatDuration(SudokuElapsed(), elapsed, (int32_t)sizeof(elapsed));
            mos_rect_t box = {layout.status.x, layout.status.y + 26, layout.status.w, 28};
            TextRight(g_font_small, box, elapsed, 0);
        }
    }
}

static void SudokuTap(int32_t x, int32_t y) {
    sudoku_layout_t layout;
    SudokuLayout(g_width, g_height, &layout);

    int32_t action = SudokuActionAt(&layout, x, y);
    if (action >= 0) {
        if (action == SUDOKU_ACT_UNDO) {
            SudokuUndo();
        } else if (action == SUDOKU_ACT_CHECK) {
            SudokuCheck();
        } else if (action == SUDOKU_ACT_SOLVE) {
            SudokuAskSolve();
        } else if (action == SUDOKU_ACT_NEW) {
            g_view = VIEW_SUDOKU_NEW;
        } else if (action == SUDOKU_ACT_MENU) {
            if (!g_sudoku.solved) SudokuSave();
            g_view = VIEW_MENU;
        }
        return;
    }

    int32_t key = SudokuKeyAt(&layout, x, y);
    if (key >= 0) {
        if (g_sudoku.selected < 0) {
            SudokuStatus("Tap a cell first.");
        } else if (key == SUDOKU_KEY_ERASE) {
            SudokuPlace(g_sudoku.selected, 0);
        } else {
            SudokuPlace(g_sudoku.selected, key + 1);
        }
        return;
    }

    int32_t cell = SudokuCellAt(&layout, x, y);
    if (cell >= 0) {
        g_sudoku.selected = cell;
        SudokuStatus("Pick a digit below.");
    }
}

/* --------------------------------------------------------- new sudoku view */

static void DrawSudokuNew(void) {
    sudoku_new_layout_t layout;
    SudokuNewLayout(g_width, g_height, &layout);

    const bool compact = g_height < 700;
    TextAt(g_font_title, compact ? 16 : 24, compact ? 0 : 24, "New sudoku", 0);
    TextAt(g_font_small, compact ? 16 : 24, compact ? 38 : 70,
           "Each puzzle is generated here and has exactly one solution.", 0);
    api->canvas_line(api->host_context, g_canvas, compact ? 16 : 24, compact ? 64 : 108,
                     g_width - (compact ? 16 : 24), compact ? 64 : 108, 0);

    for (int32_t i = 0; i < SUDOKU_LEVELS; ++i) {
        mos_rect_t row = layout.rows[i];
        Frame(row, 0, 2);
        TextAt(g_font_title, row.x + 22, row.y + 16, SudokuSuffix(i), 0);
        char detail[48];
        int32_t at = 0;
        at = AppendInt(detail, at, (int32_t)sizeof(detail), SudokuClueTarget(i));
        at = Append(detail, at, (int32_t)sizeof(detail), " clues");
        TextAt(g_font_small, row.x + 22, row.y + 62, detail, 0);
        TextRight(g_font_small, (mos_rect_t){row.x, row.y + 40, row.w - 22, 30},
                  i == SUDOKU_EASY ? "a gentle warm-up" : (i == SUDOKU_MEDIUM ? "a real sit-down" : "no mercy"),
                  0);
    }

    if (g_sudoku.saved && !g_sudoku.solved) {
        TextAt(g_font_small, 24,
               layout.rows[2].y + layout.rows[2].h + (compact ? 12 : 24),
               "Starting a new puzzle discards the current one.", 0);
    }

    DrawButton(layout.cancel, "Cancel", false, true);
}

/* ------------------------------------------------------------------ snake */

static snake_game g_snake;
static int32_t g_snake_best;
static uint32_t g_snake_seed_counter;

/* Board cells painted (snake or food) in the last drawn frame, and the cells
 * painted in this one. A partial frame clears only cells that became empty
 * and then draws the whole scene over the canvas, never blanking the page. */
static uint8_t g_snake_painted[SNAKE_CELLS];
static uint8_t g_snake_scan[SNAKE_CELLS];

static void SnakeLoadBest(void) {
    char text[128];
    g_snake_best = 0;
    if (ReadTextFile(SNAKE_BEST_PATH, text, (int32_t)sizeof(text)) < 0) return;
    const char* value = FindValue(text, "best");
    if (value != NULL) {
        int32_t best = ParseInt(value);
        if (best > 0) g_snake_best = best;
    }
}

static void SnakeSaveBest(void) {
    char text[64];
    int32_t at = 0;
    at = Append(text, at, (int32_t)sizeof(text), "mos-games-snake 1\nbest ");
    at = AppendInt(text, at, (int32_t)sizeof(text), g_snake_best);
    Append(text, at, (int32_t)sizeof(text), "\n");
    WriteTextFile(SNAKE_BEST_PATH, text);
}

/* Turn requested since the last clock step; -1 keeps the heading. */
static int32_t g_snake_next_dir = -1;

static void SnakeNewGame(void) {
    ++g_snake_seed_counter;
    uint32_t seed = (uint32_t)api->time_epoch(api->host_context);
    seed = seed * 2654435761u + g_snake_seed_counter * 97u + 0x51ED270Bu;
    SnakeInit(&g_snake, seed);
    g_snake_next_dir = -1;
    memset(g_snake_painted, 0, sizeof(g_snake_painted));
    memset(g_snake_scan, 0, sizeof(g_snake_scan));
    ArcadeReady();
}

static bool SnakeAdvance(void) {
    snake_step_t result = SnakeStep(&g_snake);
    if ((result == SNAKE_STEP_ATE || result == SNAKE_STEP_FULL) &&
        g_snake.score > g_snake_best) {
        g_snake_best = g_snake.score;
        SnakeSaveBest();
    }
    return result != SNAKE_STEP_IDLE;
}

/* Clock beat: take the queued turn, then move one cell. */
static bool SnakeClockStep(void) {
    if (!g_snake.alive) return false;
    if (g_snake_next_dir >= 0) {
        SnakeSetDir(&g_snake, g_snake_next_dir);
        g_snake_next_dir = -1;
    }
    return SnakeAdvance();
}

static uint32_t g_clock_waited; /* ms since the last beat (game clock below) */

/* Returns true when the screen needs a redraw. A turn happens at once: the
 * snake turns and moves one cell now, and the clock's next beat is a full beat
 * later, so a press is never left waiting for the beat. A press along the
 * current heading of a running snake does nothing; one that starts or resumes
 * the game also moves at once. Without the clock every input is one step. */
static bool SnakeSteer(int32_t dir) {
    if (!g_snake.alive) return false;
    if (!ClockOn()) {
        if (!SnakeSetDir(&g_snake, dir)) return false;
        return SnakeAdvance();
    }
    if (g_snake.length > 1 && ((dir + 2) % 4) == g_snake.dir) return false;
    const bool started = ArcadeGo();
    if (!started && dir == g_snake.dir) return false;
    SnakeSetDir(&g_snake, dir);
    g_snake_next_dir = -1;
    g_clock_waited = 0;
    SnakeAdvance();
    return true;
}

static void SnakeEnter(void) {
    SnakeNewGame();
    g_view = VIEW_SNAKE;
}

static void DrawArrow(mos_rect_t rect, int32_t button) {
    void* host = api->host_context;
    const int32_t cx = rect.x + rect.w / 2;
    const int32_t cy = rect.y + rect.h / 2;
    const int32_t half = 14;
    const int32_t reach = 20;
    if (button == SNAKE_BTN_UP || button == SNAKE_BTN_DOWN) {
        const int32_t start = button == SNAKE_BTN_UP ? cy - reach / 2 : cy + reach / 2;
        const int32_t step = button == SNAKE_BTN_UP ? 1 : -1;
        for (int32_t i = 0; i <= reach; ++i) {
            const int32_t half_w = (half * i) / reach;
            const int32_t y = start + step * i;
            api->canvas_line(host, g_canvas, cx - half_w, y, cx + half_w, y, 0);
        }
    } else {
        const int32_t start = button == SNAKE_BTN_LEFT ? cx - reach / 2 : cx + reach / 2;
        const int32_t step = button == SNAKE_BTN_LEFT ? 1 : -1;
        for (int32_t i = 0; i <= reach; ++i) {
            const int32_t half_h = (half * i) / reach;
            const int32_t x = start + step * i;
            api->canvas_line(host, g_canvas, x, cy - half_h, x, cy + half_h, 0);
        }
    }
}

static void DrawDiamond(int32_t cx, int32_t cy, int32_t radius) {
    void* host = api->host_context;
    for (int32_t dy = -radius; dy <= radius; ++dy) {
        const int32_t ady = dy < 0 ? -dy : dy;
        const int32_t half = radius - ady;
        if (half <= 0) {
            api->canvas_pixel(host, g_canvas, cx, cy + dy, 0);
        } else {
            api->canvas_line(host, g_canvas, cx - half, cy + dy, cx + half, cy + dy, 0);
        }
    }
}

static void SnakeCellRect(const snake_layout_t* layout, int32_t gx, int32_t gy,
                          mos_rect_t* out) {
    out->x = layout->board.x + gx * layout->cell;
    out->y = layout->board.y + gy * layout->cell;
    out->w = layout->cell;
    out->h = layout->cell;
}

static void DrawSnakeHead(mos_rect_t cell, int32_t dir) {
    const int32_t inset = 2;
    Fill((mos_rect_t){cell.x + inset, cell.y + inset, cell.w - 2 * inset, cell.h - 2 * inset}, 0);
    const int32_t eye = cell.w >= 24 ? 3 : 2;
    const int32_t pad = inset + 5;
    mos_rect_t a = {0, 0, eye, eye};
    mos_rect_t b = {0, 0, eye, eye};
    if (dir == SNAKE_DIR_RIGHT) {
        a.x = cell.x + cell.w - pad - eye;
        b.x = a.x;
        a.y = cell.y + pad + 1;
        b.y = cell.y + cell.h - pad - eye - 1;
    } else if (dir == SNAKE_DIR_LEFT) {
        a.x = cell.x + pad;
        b.x = a.x;
        a.y = cell.y + pad + 1;
        b.y = cell.y + cell.h - pad - eye - 1;
    } else if (dir == SNAKE_DIR_UP) {
        a.y = cell.y + pad;
        b.y = a.y;
        a.x = cell.x + pad + 1;
        b.x = cell.x + cell.w - pad - eye - 1;
    } else {
        a.y = cell.y + cell.h - pad - eye;
        b.y = a.y;
        a.x = cell.x + pad + 1;
        b.x = cell.x + cell.w - pad - eye - 1;
    }
    Fill(a, 255);
    Fill(b, 255);
}

static void EraseSnakeCell(const snake_layout_t* layout, int32_t gx, int32_t gy) {
    if (gx < 0 || gy < 0 || gx >= SNAKE_COLS || gy >= SNAKE_ROWS) return;
    mos_rect_t cell;
    SnakeCellRect(layout, gx, gy, &cell);
    const int32_t inset = 2;
    /* Inset like the body fill so the board frame on the outer cells stays. */
    Fill((mos_rect_t){cell.x + inset, cell.y + inset, cell.w - 2 * inset, cell.h - 2 * inset},
         255);
}

/* full=true clears the page: only used when the canvas was just emptied.
 * A partial frame repaints the changing parts over the previous frame. */
static void DrawSnake(bool full) {
    snake_layout_t layout;
    SnakeLayout(g_width, g_height, &layout);

    const char* hint = "Tap or swipe to move one step.";
    if (ClockOn()) {
        hint = ClockHint(g_snake.alive, "Swipe or arrows turn. Tap board: pause.",
                         "Swipe or press an arrow to start.");
    }
    memset(g_snake_scan, 0, sizeof(g_snake_scan));
    for (int32_t i = 0; i < g_snake.length; ++i) {
        const int32_t idx = (int32_t)g_snake.body_y[i] * SNAKE_COLS + (int32_t)g_snake.body_x[i];
        if (idx >= 0 && idx < SNAKE_CELLS) g_snake_scan[idx] = 1;
    }
    if (g_snake.food_x >= 0 && g_snake.food_y >= 0 && g_snake.food_x < SNAKE_COLS &&
        g_snake.food_y < SNAKE_ROWS) {
        g_snake_scan[(int32_t)g_snake.food_y * SNAKE_COLS + (int32_t)g_snake.food_x] = 1;
    }
    if (!full) {
        const int32_t header_h = g_height < 700 ? 66 : 90;
        Fill((mos_rect_t){0, 0, g_width, header_h}, 255);
        for (int32_t idx = 0; idx < SNAKE_CELLS; ++idx) {
            if (g_snake_painted[idx] && !g_snake_scan[idx]) {
                EraseSnakeCell(&layout, idx % SNAKE_COLS, idx / SNAKE_COLS);
            }
        }
    }
    DrawHeader("Snake", NULL, hint);
    Frame(layout.board, 0, 2);

    if (g_snake.food_x >= 0 && g_snake.food_y >= 0) {
        mos_rect_t food;
        SnakeCellRect(&layout, g_snake.food_x, g_snake.food_y, &food);
        int32_t radius = layout.cell / 3;
        if (radius < 3) radius = 3;
        DrawDiamond(food.x + layout.cell / 2, food.y + layout.cell / 2, radius);
    }

    for (int32_t i = g_snake.length - 1; i >= 0; --i) {
        mos_rect_t cell;
        SnakeCellRect(&layout, g_snake.body_x[i], g_snake.body_y[i], &cell);
        if (i == 0) {
            DrawSnakeHead(cell, g_snake.dir);
        } else {
            const int32_t inset = 2;
            Fill((mos_rect_t){cell.x + inset, cell.y + inset, cell.w - 2 * inset,
                              cell.h - 2 * inset},
                 0);
        }
    }

    Fill(layout.score, 255);
    char text[48];
    int32_t at = 0;
    at = Append(text, at, (int32_t)sizeof(text), "Score ");
    at = AppendInt(text, at, (int32_t)sizeof(text), g_snake.score);
    TextAt(g_font_body, layout.score.x, layout.score.y, text, 0);
    at = 0;
    at = Append(text, at, (int32_t)sizeof(text), "Best ");
    AppendInt(text, at, (int32_t)sizeof(text), g_snake_best);
    TextRight(g_font_body, layout.score, text, 0);

    for (int32_t i = SNAKE_BTN_UP; i <= SNAKE_BTN_RIGHT; ++i) {
        Frame(layout.buttons[i], 0, 2);
        DrawArrow(layout.buttons[i], i);
    }
    DrawButton(layout.buttons[SNAKE_BTN_NEW], "New game", true, true);
    DrawButton(layout.buttons[SNAKE_BTN_MENU], "Menu", false, true);

    if (!g_snake.alive) {
        const char* title = g_snake.full ? "Perfect!" : "Game over";
        char detail[64];
        int32_t d = 0;
        d = Append(detail, d, (int32_t)sizeof(detail), "Score ");
        d = AppendInt(detail, d, (int32_t)sizeof(detail), g_snake.score);
        d = Append(detail, d, (int32_t)sizeof(detail), "  /  Best ");
        AppendInt(detail, d, (int32_t)sizeof(detail), g_snake_best);
        int32_t banner_w = layout.board.w - 80;
        if (banner_w < 200) banner_w = layout.board.w;
        mos_rect_t banner = {layout.board.x + (layout.board.w - banner_w) / 2,
                             layout.board.y + layout.board.h / 2 - 68, banner_w, 136};
        Fill(banner, 0);
        TextCentered(g_font_title, (mos_rect_t){banner.x, banner.y + 18, banner.w, 44}, title,
                     255);
        TextCentered(g_font_small, (mos_rect_t){banner.x, banner.y + 70, banner.w, 36}, detail,
                     255);
    }

    memcpy(g_snake_painted, g_snake_scan, sizeof(g_snake_painted));
}

static bool g_snake_press_used; /* the finger-down already steered; skip its lift */

static int32_t SnakeArrowDir(int32_t button) {
    if (button == SNAKE_BTN_UP) return SNAKE_DIR_UP;
    if (button == SNAKE_BTN_DOWN) return SNAKE_DIR_DOWN;
    if (button == SNAKE_BTN_LEFT) return SNAKE_DIR_LEFT;
    if (button == SNAKE_BTN_RIGHT) return SNAKE_DIR_RIGHT;
    return -1;
}

/* With the clock running, an arrow acts when the finger lands rather than
 * when it lifts, so the turn is drawn as early as the panel allows. */
static void SnakeHandlePress(int32_t x, int32_t y) {
    g_snake_press_used = false;
    if (!ClockOn()) return;
    snake_layout_t layout;
    SnakeLayout(g_width, g_height, &layout);
    const int32_t dir = SnakeArrowDir(SnakeButtonAt(&layout, x, y));
    if (dir < 0) return;
    g_snake_press_used = true;
    if (SnakeSteer(dir)) Present(false);
}

static void SnakeHandleTouch(int32_t start_x, int32_t start_y, int32_t x, int32_t y) {
    if (g_snake_press_used) {
        g_snake_press_used = false;
        return;
    }
    snake_layout_t layout;
    SnakeLayout(g_width, g_height, &layout);

    int32_t button = SnakeButtonAt(&layout, x, y);
    if (button == SNAKE_BTN_NEW) {
        SnakeNewGame();
        Present(true);
        return;
    }
    if (button == SNAKE_BTN_MENU) {
        g_view = VIEW_MENU;
        Present(true);
        return;
    }
    int32_t dir = -1;
    if (button == SNAKE_BTN_UP) {
        dir = SNAKE_DIR_UP;
    } else if (button == SNAKE_BTN_DOWN) {
        dir = SNAKE_DIR_DOWN;
    } else if (button == SNAKE_BTN_LEFT) {
        dir = SNAKE_DIR_LEFT;
    } else if (button == SNAKE_BTN_RIGHT) {
        dir = SNAKE_DIR_RIGHT;
    } else if (button < 0) {
        const int32_t dx = x - start_x;
        const int32_t dy = y - start_y;
        const int32_t adx = dx < 0 ? -dx : dx;
        const int32_t ady = dy < 0 ? -dy : dy;
        if (adx < 24 && ady < 24) {
            /* A plain tap on the board pauses or resumes a running game. */
            if (ClockOn() && g_snake.alive && RectContains(layout.board, x, y)) {
                if (!ArcadeGo()) g_arcade_paused = true;
                Present(false);
            }
            return;
        }
        if (adx >= ady) {
            dir = dx > 0 ? SNAKE_DIR_RIGHT : SNAKE_DIR_LEFT;
        } else {
            dir = dy > 0 ? SNAKE_DIR_DOWN : SNAKE_DIR_UP;
        }
    }
    if (dir >= 0 && SnakeSteer(dir)) Present(false);
}

/* ------------------------------------------------------------------- pong */

static pong_game g_pong;
static uint32_t g_pong_seed_counter;

static mos_rect_t CellRectAt(mos_rect_t board, int32_t cell, int32_t gx, int32_t gy) {
    mos_rect_t r = {board.x + gx * cell, board.y + gy * cell, cell, cell};
    return r;
}

static void DrawDisc(int32_t cx, int32_t cy, int32_t radius) {
    void* host = api->host_context;
    for (int32_t dy = -radius; dy <= radius; ++dy) {
        int32_t half = 0;
        while ((half + 1) * (half + 1) + dy * dy <= radius * radius) ++half;
        api->canvas_line(host, g_canvas, cx - half, cy + dy, cx + half, cy + dy, 0);
    }
}

static void DrawBoardBanner(mos_rect_t board, const char* title, const char* detail) {
    int32_t w = board.w - 60;
    if (w < 200) w = board.w;
    mos_rect_t banner = {board.x + (board.w - w) / 2, board.y + board.h / 2 - 68, w, 136};
    Fill(banner, 0);
    TextCentered(g_font_title, (mos_rect_t){banner.x, banner.y + 18, banner.w, 44}, title, 255);
    TextCentered(g_font_small, (mos_rect_t){banner.x, banner.y + 70, banner.w, 36}, detail, 255);
}

static void PongNewGame(void) {
    ++g_pong_seed_counter;
    uint32_t seed = (uint32_t)api->time_epoch(api->host_context);
    seed = seed * 2654435761u + g_pong_seed_counter * 97u + 0x504F4E47u;
    PongInit(&g_pong, seed);
    ArcadeReady();
}

static void PongEnter(void) {
    PongNewGame();
    g_view = VIEW_PONG;
}

/* With the clock running the paddle moves on its own and the ball keeps its
 * pace; without it each paddle move is also one beat. */
static void PongActPaddle(int32_t delta) {
    if (g_pong.over) return;
    PongMovePaddle(&g_pong, delta);
    if (ClockOn()) {
        ArcadeGo();
    } else {
        PongTick(&g_pong);
    }
}

/* Step button / board tap / Enter: start or pause with the clock, else one beat. */
static void PongToggle(void) {
    if (g_pong.over) return;
    if (!ClockOn()) {
        PongTick(&g_pong);
    } else if (!ArcadeGo()) {
        g_arcade_paused = true;
    }
}

static void DrawPong(void) {
    pong_layout_t layout;
    PongLayout(g_width, g_height, &layout);
    void* host = api->host_context;

    DrawHeader("Pong", NULL,
               ClockOn() ? ClockHint(!g_pong.over, "Up/Down or swipe the paddle. First to 5.",
                                     "Tap Start or move the paddle. First to 5.")
                         : "Each tap is one beat. First to 5.");
    Frame(layout.board, 0, 2);

    const int32_t mid_x = layout.board.x + layout.board.w / 2;
    for (int32_t y = layout.board.y + 8; y < layout.board.y + layout.board.h - 8; y += 28) {
        api->canvas_line(host, g_canvas, mid_x, y, mid_x, y + 12, 0);
    }

    const int32_t inset = 3;
    for (int32_t i = 0; i < PONG_PADDLE_LEN; ++i) {
        mos_rect_t p = CellRectAt(layout.board, layout.cell, 0, g_pong.player_y + i);
        Fill((mos_rect_t){p.x + inset, p.y + inset, p.w - 2 * inset, p.h - 2 * inset}, 0);
        mos_rect_t c = CellRectAt(layout.board, layout.cell, PONG_COLS - 1, g_pong.cpu_y + i);
        Fill((mos_rect_t){c.x + inset, c.y + inset, c.w - 2 * inset, c.h - 2 * inset}, 0);
    }
    mos_rect_t ball = CellRectAt(layout.board, layout.cell, g_pong.ball_x, g_pong.ball_y);
    int32_t radius = layout.cell / 2 - 7;
    if (radius < 4) radius = 4;
    DrawDiamond(ball.x + layout.cell / 2, ball.y + layout.cell / 2, radius);

    char text[48];
    int32_t at = 0;
    at = Append(text, at, (int32_t)sizeof(text), "You ");
    at = AppendInt(text, at, (int32_t)sizeof(text), g_pong.player_score);
    TextAt(g_font_body, layout.score.x, layout.score.y, text, 0);
    at = 0;
    at = Append(text, at, (int32_t)sizeof(text), "CPU ");
    AppendInt(text, at, (int32_t)sizeof(text), g_pong.cpu_score);
    TextRight(g_font_body, layout.score, text, 0);

    DrawButton(layout.buttons[PONG_BTN_UP], "Up", false, true);
    DrawButton(layout.buttons[PONG_BTN_DOWN], "Down", false, true);
    const char* step = "Step";
    if (ClockOn()) step = !g_arcade_paused ? "Pause" : (g_arcade_started ? "Resume" : "Start");
    DrawButton(layout.buttons[PONG_BTN_STEP], step, true, true);
    DrawButton(layout.buttons[PONG_BTN_NEW], "New game", false, true);
    DrawButton(layout.buttons[PONG_BTN_MENU], "Menu", false, true);

    if (g_pong.over) {
        char detail[64];
        int32_t d = 0;
        d = Append(detail, d, (int32_t)sizeof(detail), "Final ");
        d = AppendInt(detail, d, (int32_t)sizeof(detail), g_pong.player_score);
        d = Append(detail, d, (int32_t)sizeof(detail), " - ");
        AppendInt(detail, d, (int32_t)sizeof(detail), g_pong.cpu_score);
        DrawBoardBanner(layout.board, g_pong.winner == 1 ? "You win!" : "CPU wins", detail);
    }
}

static void PongHandleButton(int32_t button) {
    if (button == PONG_BTN_UP) {
        PongActPaddle(-1);
    } else if (button == PONG_BTN_DOWN) {
        PongActPaddle(1);
    } else if (button == PONG_BTN_STEP) {
        PongToggle();
    } else if (button == PONG_BTN_NEW) {
        PongNewGame();
    } else if (button == PONG_BTN_MENU) {
        g_view = VIEW_ARCADE;
    }
}

static void PongHandleTouch(int32_t start_x, int32_t start_y, int32_t x, int32_t y) {
    pong_layout_t layout;
    PongLayout(g_width, g_height, &layout);
    int32_t button = PongButtonAt(&layout, x, y);
    if (button >= 0) {
        const bool full = button == PONG_BTN_MENU || button == PONG_BTN_NEW;
        PongHandleButton(button);
        Present(full);
        return;
    }
    const int32_t dx = x - start_x;
    const int32_t dy = y - start_y;
    const int32_t adx = dx < 0 ? -dx : dx;
    const int32_t ady = dy < 0 ? -dy : dy;
    if (ady >= 24 && ady >= adx) {
        PongActPaddle(dy > 0 ? 1 : -1);
        Present(false);
        return;
    }
    if (adx < 24 && ady < 24 && RectContains(layout.board, x, y)) {
        PongToggle();
        Present(false);
    }
}

/* -------------------------------------------------------------- dot chase */

static chase_game g_chase;
static int32_t g_chase_best;
static uint32_t g_chase_seed_counter;
/* Direction the player last asked for; the clock turns there when it can. */
static int32_t g_chase_want_x;
static int32_t g_chase_want_y;

static int32_t LoadBestFile(const char* path) {
    char text[128];
    if (ReadTextFile(path, text, (int32_t)sizeof(text)) < 0) return 0;
    const char* value = FindValue(text, "best");
    if (value == NULL) return 0;
    int32_t best = ParseInt(value);
    return best > 0 ? best : 0;
}

static void SaveBestFile(const char* path, const char* magic, int32_t best) {
    char text[96];
    int32_t at = 0;
    at = Append(text, at, (int32_t)sizeof(text), magic);
    at = Append(text, at, (int32_t)sizeof(text), "\nbest ");
    at = AppendInt(text, at, (int32_t)sizeof(text), best);
    Append(text, at, (int32_t)sizeof(text), "\n");
    WriteTextFile(path, text);
}

static void ChaseNewGame(void) {
    ++g_chase_seed_counter;
    uint32_t seed = (uint32_t)api->time_epoch(api->host_context);
    seed = seed * 2654435761u + g_chase_seed_counter * 97u + 0x43484153u;
    ChaseInit(&g_chase, seed);
    g_chase_want_x = 0;
    g_chase_want_y = 0;
    ArcadeReady();
}

static void ChaseEnter(void) {
    ChaseNewGame();
    g_view = VIEW_CHASE;
}

static void ChaseNoteScore(void) {
    if (g_chase.score > g_chase_best) {
        g_chase_best = g_chase.score;
        SaveBestFile(CHASE_BEST_PATH, "mos-games-chase 1", g_chase_best);
    }
}

static bool ChaseAct(int32_t dx, int32_t dy) {
    if (g_chase.cleared) {
        ChaseNextLevel(&g_chase);
        ChaseNoteScore();
        g_chase_want_x = 0;
        g_chase_want_y = 0;
        ArcadeReady();
        return true;
    }
    if (!g_chase.alive) return false;
    if (ClockOn()) {
        g_chase_want_x = dx;
        g_chase_want_y = dy;
        return ArcadeGo();
    }
    int32_t evt = ChaseMove(&g_chase, dx, dy);
    if (evt == 0) return false;
    ChaseNoteScore();
    return true;
}

/* Clock beat. A lost life puts the player back at the start, standing still
 * until the next swipe. */
static bool ChaseClockStep(void) {
    if (!g_chase.alive || g_chase.cleared) return false;
    if (g_chase_want_x == 0 && g_chase_want_y == 0 && g_chase.dir_x == 0 &&
        g_chase.dir_y == 0) {
        return false;
    }
    const int32_t evt = ChaseStep(&g_chase, g_chase_want_x, g_chase_want_y);
    if ((evt & CHASE_EVT_HIT) != 0) {
        g_chase_want_x = 0;
        g_chase_want_y = 0;
        if (g_chase.alive) g_arcade_paused = true;
    }
    ChaseNoteScore();
    return true;
}

static void DrawPlayerCell(mos_rect_t cell, int32_t dx, int32_t dy) {
    const int32_t cx = cell.x + cell.w / 2;
    const int32_t cy = cell.y + cell.h / 2;
    int32_t r = cell.w / 2 - 5;
    if (r < 6) r = 6;
    DrawDisc(cx, cy, r);
    if (dx == 0 && dy == 0) {
        dx = 0;
        dy = 1;
    }
    const int32_t px = -dy;
    const int32_t py = dx;
    const int32_t bx = cx + dx * (r / 2);
    const int32_t by = cy + dy * (r / 2);
    const int32_t eye = cell.w >= 32 ? 4 : 3;
    Fill((mos_rect_t){bx + px * 4 - eye / 2, by + py * 4 - eye / 2, eye, eye}, 255);
    Fill((mos_rect_t){bx - px * 4 - eye / 2, by - py * 4 - eye / 2, eye, eye}, 255);
}

static void DrawGhostCell(mos_rect_t cell, int32_t mode) {
    /* mode 0 normal, 1 frightened (outline), 2 eaten (eyes only) */
    const int32_t cx = cell.x + cell.w / 2;
    const int32_t cy = cell.y + cell.h / 2;
    const int32_t r = cell.w / 2 - 5;
    if (mode == 2) {
        Fill((mos_rect_t){cx - 6, cy - 3, 4, 4}, 0);
        Fill((mos_rect_t){cx + 2, cy - 3, 4, 4}, 0);
        return;
    }
    if (mode == 1) {
        Frame((mos_rect_t){cx - r, cy - r, 2 * r, 2 * r}, 0, 2);
        Fill((mos_rect_t){cx - 5, cy - 2, 4, 4}, 0);
        Fill((mos_rect_t){cx + 1, cy - 2, 4, 4}, 0);
        return;
    }
    DrawDisc(cx, cy - 1, r);
    Fill((mos_rect_t){cx - r, cy - 1, 2 * r, r + 2}, 0);
    Fill((mos_rect_t){cx - 5, cy - 2, 4, 4}, 255);
    Fill((mos_rect_t){cx + 1, cy - 2, 4, 4}, 255);
}

static void DrawChase(void) {
    chase_layout_t layout;
    ChaseLayout(g_width, g_height, &layout);

    char score[32];
    int32_t at = 0;
    at = Append(score, at, (int32_t)sizeof(score), "Score ");
    AppendInt(score, at, (int32_t)sizeof(score), g_chase.score);
    char sub[72];
    at = 0;
    at = Append(sub, at, (int32_t)sizeof(sub), "Lives ");
    at = AppendInt(sub, at, (int32_t)sizeof(sub), g_chase.lives);
    at = Append(sub, at, (int32_t)sizeof(sub), "  /  Level ");
    at = AppendInt(sub, at, (int32_t)sizeof(sub), g_chase.level);
    if (g_chase.fright > 0) {
        Append(sub, at, (int32_t)sizeof(sub), "  /  Powered!");
    } else if (ClockOn() && g_chase.alive && !g_chase.cleared && g_arcade_paused) {
        Append(sub, at, (int32_t)sizeof(sub),
               g_arcade_started ? "  /  Swipe to go" : "  /  Swipe to start");
    }
    DrawHeader("Dot Chase", score, sub);
    Frame(layout.board, 0, 2);

    for (int32_t y = 0; y < CHASE_ROWS; ++y) {
        for (int32_t x = 0; x < CHASE_COLS; ++x) {
            mos_rect_t cell = CellRectAt(layout.board, layout.cell, x, y);
            if (g_chase.walls[y][x]) {
                Fill(cell, 0);
                continue;
            }
            const uint8_t dot = g_chase.dots[y][x];
            const int32_t cx = cell.x + layout.cell / 2;
            const int32_t cy = cell.y + layout.cell / 2;
            if (dot == 1) {
                int32_t d = layout.cell / 6;
                if (d < 3) d = 3;
                Fill((mos_rect_t){cx - d / 2, cy - d / 2, d, d}, 0);
            } else if (dot == 2) {
                int32_t r = layout.cell / 4;
                if (r < 4) r = 4;
                DrawDiamond(cx, cy, r);
            }
        }
    }

    for (int32_t i = 0; i < CHASE_GHOSTS; ++i) {
        const chase_ghost* gh = &g_chase.ghosts[i];
        mos_rect_t cell = CellRectAt(layout.board, layout.cell, gh->x, gh->y);
        int32_t mode = gh->eaten ? 2 : (g_chase.fright > 0 ? 1 : 0);
        DrawGhostCell(cell, mode);
    }
    mos_rect_t player = CellRectAt(layout.board, layout.cell, g_chase.player_x, g_chase.player_y);
    DrawPlayerCell(player, g_chase.dir_x, g_chase.dir_y);

    for (int32_t i = CHASE_BTN_UP; i <= CHASE_BTN_RIGHT; ++i) {
        Frame(layout.buttons[i], 0, 2);
        DrawArrow(layout.buttons[i], i);
    }
    DrawButton(layout.buttons[CHASE_BTN_NEW], "New game", true, true);
    DrawButton(layout.buttons[CHASE_BTN_MENU], "Menu", false, true);

    if (g_chase.cleared) {
        char detail[48];
        int32_t d = 0;
        d = Append(detail, d, (int32_t)sizeof(detail), "Swipe for level ");
        AppendInt(detail, d, (int32_t)sizeof(detail), g_chase.level + 1);
        DrawBoardBanner(layout.board, "Level clear!", detail);
    } else if (!g_chase.alive) {
        char detail[64];
        int32_t d = 0;
        d = Append(detail, d, (int32_t)sizeof(detail), "Score ");
        d = AppendInt(detail, d, (int32_t)sizeof(detail), g_chase.score);
        d = Append(detail, d, (int32_t)sizeof(detail), "  /  Best ");
        AppendInt(detail, d, (int32_t)sizeof(detail), g_chase_best);
        DrawBoardBanner(layout.board, "Game over", detail);
    }
}

/* Returns true when the screen needs a redraw. */
static bool ChaseHandleButton(int32_t button) {
    if (button == CHASE_BTN_UP) return ChaseAct(0, -1);
    if (button == CHASE_BTN_DOWN) return ChaseAct(0, 1);
    if (button == CHASE_BTN_LEFT) return ChaseAct(-1, 0);
    if (button == CHASE_BTN_RIGHT) return ChaseAct(1, 0);
    if (button == CHASE_BTN_NEW) {
        ChaseNewGame();
    } else if (button == CHASE_BTN_MENU) {
        g_view = VIEW_ARCADE;
    }
    return true;
}

static void ChaseHandleTouch(int32_t start_x, int32_t start_y, int32_t x, int32_t y) {
    chase_layout_t layout;
    ChaseLayout(g_width, g_height, &layout);
    int32_t button = ChaseButtonAt(&layout, x, y);
    if (button >= 0) {
        const bool full = button == CHASE_BTN_MENU || button == CHASE_BTN_NEW;
        if (ChaseHandleButton(button)) Present(full);
        return;
    }
    const int32_t dx = x - start_x;
    const int32_t dy = y - start_y;
    const int32_t adx = dx < 0 ? -dx : dx;
    const int32_t ady = dy < 0 ? -dy : dy;
    if (adx < 24 && ady < 24) {
        if (ClockOn() && g_chase.alive && !g_chase.cleared &&
            RectContains(layout.board, x, y) && g_arcade_started) {
            if (!ArcadeGo()) g_arcade_paused = true;
            Present(false);
        }
        return;
    }
    bool moved;
    if (adx >= ady) {
        moved = ChaseAct(dx > 0 ? 1 : -1, 0);
    } else {
        moved = ChaseAct(0, dy > 0 ? 1 : -1);
    }
    if (moved) Present(false);
}

/* ------------------------------------------------------------- star swarm */

static swarm_game g_swarm;
static int32_t g_swarm_best;
static uint32_t g_swarm_seed_counter;

enum {
    SWARM_ACT_LEFT = 0,
    SWARM_ACT_FIRE,
    SWARM_ACT_RIGHT,
    SWARM_ACT_WAIT,
};

static void SwarmNewGame(void) {
    ++g_swarm_seed_counter;
    uint32_t seed = (uint32_t)api->time_epoch(api->host_context);
    seed = seed * 2654435761u + g_swarm_seed_counter * 97u + 0x53574152u;
    SwarmInit(&g_swarm, seed);
    ArcadeReady();
}

static void SwarmEnter(void) {
    SwarmNewGame();
    g_view = VIEW_SWARM;
}

static void SwarmNoteScore(void) {
    if (g_swarm.score > g_swarm_best) {
        g_swarm_best = g_swarm.score;
        SaveBestFile(SWARM_BEST_PATH, "mos-games-swarm 1", g_swarm_best);
    }
}

static bool SwarmAct(int32_t action) {
    if (g_swarm.cleared) {
        SwarmNextWave(&g_swarm);
        SwarmNoteScore();
        ArcadeReady();
        return true;
    }
    if (!g_swarm.alive) return false;
    if (ClockOn()) {
        /* Steering and shots land at once; the swarm moves on the clock. A
         * board tap (WAIT) pauses or resumes. */
        if (action == SWARM_ACT_WAIT) {
            if (!ArcadeGo()) g_arcade_paused = true;
            return true;
        }
        if (action == SWARM_ACT_LEFT) {
            SwarmShift(&g_swarm, -1);
        } else if (action == SWARM_ACT_RIGHT) {
            SwarmShift(&g_swarm, 1);
        } else {
            SwarmShoot(&g_swarm);
        }
        ArcadeGo();
        return true;
    }
    if (action == SWARM_ACT_LEFT) {
        SwarmMove(&g_swarm, -1);
    } else if (action == SWARM_ACT_RIGHT) {
        SwarmMove(&g_swarm, 1);
    } else if (action == SWARM_ACT_FIRE) {
        SwarmFire(&g_swarm);
    } else {
        SwarmWait(&g_swarm);
    }
    SwarmNoteScore();
    return true;
}

static void DrawShipCell(mos_rect_t cell) {
    void* host = api->host_context;
    const int32_t cx = cell.x + cell.w / 2;
    const int32_t cy = cell.y + cell.h / 2;
    int32_t r = cell.w / 2 - 5;
    if (r < 5) r = 5;
    const int32_t h = 2 * r;
    for (int32_t i = 0; i <= h; ++i) {
        const int32_t half = (r * i) / h;
        api->canvas_line(host, g_canvas, cx - half, cy - r + i, cx + half, cy - r + i, 0);
    }
    Fill((mos_rect_t){cx - r, cy + r - 3, 2 * r, 4}, 0);
}

static void DrawEnemyCell(mos_rect_t cell, int32_t row) {
    void* host = api->host_context;
    const int32_t cx = cell.x + cell.w / 2;
    const int32_t cy = cell.y + cell.h / 2;
    int32_t r = cell.w / 2 - 6;
    if (r < 5) r = 5;
    if (row == 0) {
        DrawDiamond(cx, cy, r);
    } else if (row == 1) {
        Fill((mos_rect_t){cx - r, cy - r, 2 * r, 2 * r}, 0);
    } else {
        const int32_t h = 2 * r;
        for (int32_t i = 0; i <= h; ++i) {
            const int32_t half = (r * (h - i)) / h;
            api->canvas_line(host, g_canvas, cx - half, cy - r + i, cx + half, cy - r + i, 0);
        }
    }
    Fill((mos_rect_t){cx - 5, cy - 2, 3, 3}, 255);
    Fill((mos_rect_t){cx + 2, cy - 2, 3, 3}, 255);
}

static void DrawSwarm(void) {
    swarm_layout_t layout;
    SwarmLayout(g_width, g_height, &layout);

    char score[32];
    int32_t at = 0;
    at = Append(score, at, (int32_t)sizeof(score), "Score ");
    AppendInt(score, at, (int32_t)sizeof(score), g_swarm.score);
    char sub[64];
    at = 0;
    at = Append(sub, at, (int32_t)sizeof(sub), "Wave ");
    at = AppendInt(sub, at, (int32_t)sizeof(sub), g_swarm.wave);
    at = Append(sub, at, (int32_t)sizeof(sub), "  /  Lives ");
    at = AppendInt(sub, at, (int32_t)sizeof(sub), g_swarm.lives);
    if (ClockOn() && g_swarm.alive && !g_swarm.cleared && g_arcade_paused) {
        Append(sub, at, (int32_t)sizeof(sub),
               g_arcade_started ? "  /  Paused" : "  /  Move or fire to start");
    }
    DrawHeader("Star Swarm", score, sub);
    Frame(layout.board, 0, 2);

    static const uint8_t stars[8][2] = {
        {1, 1}, {13, 2}, {3, 5}, {11, 6}, {1, 9}, {13, 10}, {4, 12}, {10, 13},
    };
    for (int32_t i = 0; i < 8; ++i) {
        mos_rect_t cell = CellRectAt(layout.board, layout.cell, stars[i][0], stars[i][1]);
        Fill((mos_rect_t){cell.x + layout.cell / 2 - 1, cell.y + layout.cell / 2 - 1, 2, 2}, 0);
    }

    for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
        const swarm_enemy* enemy = &g_swarm.enemies[i];
        if (!enemy->alive) continue;
        mos_rect_t cell = CellRectAt(layout.board, layout.cell, enemy->x, enemy->y);
        DrawEnemyCell(cell, enemy->slot / SWARM_ENEMY_COLS);
    }

    if (g_swarm.player_bullet) {
        mos_rect_t cell =
            CellRectAt(layout.board, layout.cell, g_swarm.player_bullet_x, g_swarm.player_bullet_y);
        Fill((mos_rect_t){cell.x + cell.w / 2 - 2, cell.y + 3, 4, cell.h - 6}, 0);
    }
    for (int32_t i = 0; i < SWARM_MAX_BULLETS; ++i) {
        const swarm_bullet* bullet = &g_swarm.enemy_bullets[i];
        if (!bullet->alive) continue;
        mos_rect_t cell = CellRectAt(layout.board, layout.cell, bullet->x, bullet->y);
        DrawDiamond(cell.x + cell.w / 2, cell.y + cell.h / 2, 6);
    }

    mos_rect_t ship = CellRectAt(layout.board, layout.cell, g_swarm.player_x, g_swarm.player_y);
    DrawShipCell(ship);

    DrawButton(layout.buttons[SWARM_BTN_LEFT], "Left", false, true);
    DrawButton(layout.buttons[SWARM_BTN_FIRE], "Fire", true, true);
    DrawButton(layout.buttons[SWARM_BTN_RIGHT], "Right", false, true);
    DrawButton(layout.buttons[SWARM_BTN_NEW], "New game", false, true);
    DrawButton(layout.buttons[SWARM_BTN_MENU], "Menu", false, true);

    if (g_swarm.cleared) {
        char detail[48];
        int32_t d = 0;
        d = Append(detail, d, (int32_t)sizeof(detail), "Tap to start wave ");
        AppendInt(detail, d, (int32_t)sizeof(detail), g_swarm.wave + 1);
        DrawBoardBanner(layout.board, "Wave clear!", detail);
    } else if (!g_swarm.alive) {
        char detail[64];
        int32_t d = 0;
        d = Append(detail, d, (int32_t)sizeof(detail), "Score ");
        d = AppendInt(detail, d, (int32_t)sizeof(detail), g_swarm.score);
        d = Append(detail, d, (int32_t)sizeof(detail), "  /  Best ");
        AppendInt(detail, d, (int32_t)sizeof(detail), g_swarm_best);
        DrawBoardBanner(layout.board, "Game over", detail);
    }
}

static void SwarmHandleButton(int32_t button) {
    if (button == SWARM_BTN_LEFT) {
        SwarmAct(SWARM_ACT_LEFT);
    } else if (button == SWARM_BTN_RIGHT) {
        SwarmAct(SWARM_ACT_RIGHT);
    } else if (button == SWARM_BTN_FIRE) {
        SwarmAct(SWARM_ACT_FIRE);
    } else if (button == SWARM_BTN_NEW) {
        SwarmNewGame();
    } else if (button == SWARM_BTN_MENU) {
        g_view = VIEW_ARCADE;
    }
}

static void SwarmHandleTouch(int32_t start_x, int32_t start_y, int32_t x, int32_t y) {
    swarm_layout_t layout;
    SwarmLayout(g_width, g_height, &layout);
    int32_t button = SwarmButtonAt(&layout, x, y);
    if (button >= 0) {
        const bool full = button == SWARM_BTN_MENU || button == SWARM_BTN_NEW;
        SwarmHandleButton(button);
        Present(full);
        return;
    }
    const int32_t dx = x - start_x;
    const int32_t dy = y - start_y;
    const int32_t adx = dx < 0 ? -dx : dx;
    const int32_t ady = dy < 0 ? -dy : dy;
    if (adx >= 24 && adx >= ady) {
        SwarmAct(dx > 0 ? SWARM_ACT_RIGHT : SWARM_ACT_LEFT);
        Present(false);
        return;
    }
    if (adx < 24 && ady < 24 && RectContains(layout.board, x, y)) {
        SwarmAct(SWARM_ACT_WAIT);
        Present(false);
    }
}

/* ------------------------------------------------------------- solitaire */

typedef enum {
    SOL_SEL_NONE = 0,
    SOL_SEL_WASTE,
    SOL_SEL_TABLEAU,
    SOL_SEL_FOUNDATION,
} sol_sel_t;

static solitaire_game g_solitaire;
static int32_t g_solitaire_wins;
static sol_sel_t g_sol_sel_kind = SOL_SEL_NONE;
static int32_t g_sol_sel_pile;
static int32_t g_sol_sel_card;
static char g_solitaire_status[96];
static uint32_t g_solitaire_seed_counter;

static int32_t LoadSettingInt(const char* key) {
    char value[16];
    if (api == NULL || key == NULL) return 0;
    if (!api->setting_get(api->host_context, key, value, (uint32_t)sizeof(value))) return 0;
    const int32_t n = ParseInt(value);
    return n > 0 ? n : 0;
}

static void SaveSettingInt(const char* key, int32_t value) {
    char text[16];
    int32_t at = 0;
    if (api == NULL || key == NULL) return;
    at = AppendInt(text, at, (int32_t)sizeof(text), value);
    (void)at;
    api->setting_set(api->host_context, key, text);
}

static int32_t LoadStatValue(const char* path, const char* key) {
    char text[160];
    if (ReadTextFile(path, text, (int32_t)sizeof(text)) >= 0) {
        const char* value = FindValue(text, key);
        if (value != NULL) {
            const int32_t n = ParseInt(value);
            if (n > 0) return n;
        }
    }
    /* Counters are also mirrored in app settings so a host whose app file
     * write is unavailable still restores them on relaunch. */
    if (path != NULL && key != NULL) {
        if (strcmp(path, SOLITAIRE_STATS_PATH) == 0 && strcmp(key, "wins") == 0) {
            return LoadSettingInt("games.solitaire_wins");
        }
        if (strcmp(path, MINES_STATS_PATH) == 0) {
            if (strcmp(key, "wins") == 0) return LoadSettingInt("games.mines_wins");
            if (strcmp(key, "losses") == 0) return LoadSettingInt("games.mines_losses");
        }
    }
    return 0;
}

static void SolitaireStatus(const char* text) {
    CopyText(g_solitaire_status, (int32_t)sizeof(g_solitaire_status), text);
}

static void SolitaireSaveStats(void) {
    char text[80];
    int32_t at = 0;
    at = Append(text, at, (int32_t)sizeof(text), "mos-games-solitaire 1\nwins ");
    at = AppendInt(text, at, (int32_t)sizeof(text), g_solitaire_wins);
    Append(text, at, (int32_t)sizeof(text), "\n");
    WriteTextFile(SOLITAIRE_STATS_PATH, text);
    SaveSettingInt("games.solitaire_wins", g_solitaire_wins);
}

static void SolitaireLoadStats(void) {
    g_solitaire_wins = LoadStatValue(SOLITAIRE_STATS_PATH, "wins");
}

static void SolitaireClearSelection(void) {
    g_sol_sel_kind = SOL_SEL_NONE;
    g_sol_sel_pile = -1;
    g_sol_sel_card = -1;
}

static void SolitaireNewGame(void) {
    ++g_solitaire_seed_counter;
    uint32_t seed = (uint32_t)api->time_epoch(api->host_context);
    seed = seed * 2654435761u + g_solitaire_seed_counter * 97u + 0x534F4C31u;
    SolitaireInit(&g_solitaire, seed);
    SolitaireClearSelection();
    SolitaireStatus("Tap stock to draw.");
}

static void SolitaireEnter(void) {
    SolitaireNewGame();
    g_view = VIEW_SOLITAIRE;
}

static const char* SuitLetter(int32_t suit) {
    if (suit == 1) return "H";
    if (suit == 2) return "C";
    if (suit == 3) return "D";
    return "S";
}

static void RankText(int32_t rank, char* out) {
    if (rank == 1) {
        out[0] = 'A';
        out[1] = '\0';
    } else if (rank == 11) {
        out[0] = 'J';
        out[1] = '\0';
    } else if (rank == 12) {
        out[0] = 'Q';
        out[1] = '\0';
    } else if (rank == 13) {
        out[0] = 'K';
        out[1] = '\0';
    } else if (rank == 10) {
        out[0] = '1';
        out[1] = '0';
        out[2] = '\0';
    } else if (rank >= 2 && rank <= 9) {
        out[0] = (char)('0' + rank);
        out[1] = '\0';
    } else {
        out[0] = '?';
        out[1] = '\0';
    }
}

static void DrawSuitMark(int32_t suit, int32_t cx, int32_t cy, int32_t r) {
    void* host = api->host_context;
    if (suit == 1 || suit == 3) {
        api->canvas_line(host, g_canvas, cx - r, cy, cx, cy - r, 0);
        api->canvas_line(host, g_canvas, cx, cy - r, cx + r, cy, 0);
        api->canvas_line(host, g_canvas, cx + r, cy, cx, cy + r, 0);
        api->canvas_line(host, g_canvas, cx, cy + r, cx - r, cy, 0);
    } else {
        DrawDiamond(cx, cy, r);
    }
}

static void DrawFaceUpCard(mos_rect_t rect, solitaire_card card, bool selected) {
    void* host = api->host_context;
    Fill(rect, 255);
    Frame(rect, 0, 2);
    if (selected) Frame(rect, 0, 4);
    const void* font = rect.w >= 70 ? g_font_small : g_font_tiny;
    char rank[4];
    RankText(card.rank, rank);
    TextAt(font, rect.x + 4, rect.y + 2, rank, 0);
    const char* suit = SuitLetter(card.suit);
    int32_t sw = 0;
    int32_t sh = 0;
    api->text_measure(host, font, suit, rect.w, &sw, &sh);
    TextAt(font, rect.x + rect.w - sw - 4, rect.y + rect.h - sh - 2, suit, 0);
    int32_t r = rect.w / 5;
    if (r < 5) r = 5;
    if (r > 14) r = 14;
    DrawSuitMark(card.suit, rect.x + rect.w / 2, rect.y + rect.h / 2 + 2, r);
}

static void DrawFaceDownCard(mos_rect_t rect) {
    Fill(rect, 255);
    Frame(rect, 0, 2);
    mos_rect_t inner = {rect.x + 5, rect.y + 5, rect.w - 10, rect.h - 10};
    Frame(inner, 0, 1);
    Hatch(inner, 12);
}

static void SolitaireFinishMove(bool was_won) {
    SolitaireClearSelection();
    if (SolitaireWon(&g_solitaire)) {
        if (!was_won) {
            ++g_solitaire_wins;
            SolitaireSaveStats();
        }
        SolitaireStatus("You win! All 52 cards are home.");
    } else {
        SolitaireStatus("Moved.");
    }
}

static void DrawSolitaire(void) {
    solitaire_layout_t layout;
    SolitaireLayout(g_width, g_height, &layout);

    char right[32];
    int32_t at = 0;
    at = Append(right, at, (int32_t)sizeof(right), "Wins ");
    AppendInt(right, at, (int32_t)sizeof(right), g_solitaire_wins);
    DrawHeader("Solitaire", right, g_solitaire_status);

    if (g_solitaire.stock_len > 0) {
        DrawFaceDownCard(layout.stock);
    } else {
        DashedFrame(layout.stock, 0);
        TextCentered(g_font_tiny, layout.stock, g_solitaire.waste_len > 0 ? "Recycle" : "Empty",
                     0);
    }

    if (g_solitaire.waste_len > 0) {
        const solitaire_card card = g_solitaire.waste[g_solitaire.waste_len - 1];
        DrawFaceUpCard(layout.waste, card, g_sol_sel_kind == SOL_SEL_WASTE);
    } else {
        DashedFrame(layout.waste, 0);
    }

    for (int32_t suit = 0; suit < SOLITAIRE_SUITS; ++suit) {
        mos_rect_t rect = layout.foundation[suit];
        if (g_solitaire.foundation[suit] == 0) {
            Frame(rect, 0, 2);
            TextCentered(g_font_small, rect, SuitLetter(suit), 0);
        } else {
            solitaire_card card;
            card.suit = (uint8_t)suit;
            card.rank = g_solitaire.foundation[suit];
            card.face_up = true;
            const bool selected =
                g_sol_sel_kind == SOL_SEL_FOUNDATION && g_sol_sel_pile == suit;
            DrawFaceUpCard(rect, card, selected);
        }
    }

    for (int32_t pile = 0; pile < SOLITAIRE_COLS; ++pile) {
        const int32_t len = (int32_t)g_solitaire.tableau_len[pile];
        if (len == 0) {
            mos_rect_t slot = {layout.column[pile].x, layout.tableau_top, layout.card_w,
                               layout.card_h};
            DashedFrame(slot, 0);
            continue;
        }
        for (int32_t i = 0; i < len; ++i) {
            mos_rect_t rect;
            SolitairePileCardRect(&g_solitaire, &layout, pile, i, &rect);
            const solitaire_card card = g_solitaire.tableau[pile][i];
            if (card.face_up) {
                const bool selected = g_sol_sel_kind == SOL_SEL_TABLEAU &&
                                      g_sol_sel_pile == pile && i >= g_sol_sel_card;
                DrawFaceUpCard(rect, card, selected);
            } else {
                DrawFaceDownCard(rect);
            }
        }
    }

    DrawButton(layout.buttons[SOL_BTN_NEW], "New game", true, true);
    DrawButton(layout.buttons[SOL_BTN_MENU], "Menu", false, true);

    if (SolitaireWon(&g_solitaire)) {
        mos_rect_t area = {layout.column[0].x, layout.tableau_top,
                           layout.column[SOLITAIRE_COLS - 1].x + layout.card_w -
                               layout.column[0].x,
                           layout.card_limit_y - layout.tableau_top};
        DrawBoardBanner(area, "You win!", "All 52 cards are home.");
    }
}

static bool SolitaireTap(int32_t x, int32_t y) {
    solitaire_layout_t layout;
    SolitaireLayout(g_width, g_height, &layout);

    const int32_t button = SolitaireButtonAt(&layout, x, y);
    if (button >= 0) {
        if (button == SOL_BTN_NEW) {
            SolitaireNewGame();
            return true;
        }
        if (button == SOL_BTN_MENU) {
            g_view = VIEW_MENU;
            return true;
        }
        return false;
    }

    const bool was_won = SolitaireWon(&g_solitaire);
    if (was_won) {
        SolitaireStatus("You win! Tap New game.");
        return false;
    }

    if (RectContains(layout.stock, x, y)) {
        SolitaireClearSelection();
        if (g_solitaire.stock_len > 0) {
            SolitaireDraw(&g_solitaire);
            SolitaireStatus("Drew a card.");
        } else if (g_solitaire.waste_len > 0) {
            SolitaireDraw(&g_solitaire);
            SolitaireStatus("Waste recycled to stock.");
        } else {
            SolitaireStatus("Stock is empty.");
        }
        return false;
    }

    if (RectContains(layout.waste, x, y)) {
        if (g_solitaire.waste_len == 0) {
            SolitaireClearSelection();
            SolitaireStatus("Waste is empty.");
            return false;
        }
        if (g_sol_sel_kind == SOL_SEL_WASTE) {
            SolitaireClearSelection();
            SolitaireStatus("Selection cleared.");
            return false;
        }
        SolitaireClearSelection();
        g_sol_sel_kind = SOL_SEL_WASTE;
        SolitaireStatus("Waste card selected.");
        return false;
    }

    for (int32_t suit = 0; suit < SOLITAIRE_SUITS; ++suit) {
        if (!RectContains(layout.foundation[suit], x, y)) continue;
        if (g_sol_sel_kind == SOL_SEL_WASTE) {
            if (g_solitaire.waste_len == 0) return false;
            const solitaire_card card = g_solitaire.waste[g_solitaire.waste_len - 1];
            const bool ok = card.suit == (uint8_t)suit &&
                            SolitaireMoveWasteToFoundation(&g_solitaire);
            if (ok) {
                SolitaireFinishMove(was_won);
            } else {
                SolitaireClearSelection();
                SolitaireStatus("That card belongs on another foundation.");
            }
            return false;
        }
        if (g_sol_sel_kind == SOL_SEL_TABLEAU) {
            const int32_t len = (int32_t)g_solitaire.tableau_len[g_sol_sel_pile];
            if (len <= 0 || g_sol_sel_card != len - 1) {
                SolitaireClearSelection();
                SolitaireStatus("Only one card goes to a foundation.");
                return false;
            }
            const solitaire_card card = g_solitaire.tableau[g_sol_sel_pile][len - 1];
            const bool ok = card.suit == (uint8_t)suit &&
                            SolitaireMoveTableauToFoundation(&g_solitaire, g_sol_sel_pile);
            if (ok) {
                SolitaireFinishMove(was_won);
            } else {
                SolitaireClearSelection();
                SolitaireStatus("That card cannot go to a foundation.");
            }
            return false;
        }
        if (g_sol_sel_kind == SOL_SEL_FOUNDATION) {
            if (g_sol_sel_pile == suit) {
                SolitaireClearSelection();
                SolitaireStatus("Selection cleared.");
            } else {
                SolitaireClearSelection();
                SolitaireStatus("Foundations build up only.");
            }
            return false;
        }
        if (g_solitaire.foundation[suit] > 0) {
            g_sol_sel_kind = SOL_SEL_FOUNDATION;
            g_sol_sel_pile = suit;
            g_sol_sel_card = 0;
            SolitaireStatus("Foundation card selected.");
        } else {
            SolitaireStatus("That foundation is empty.");
        }
        return false;
    }

    int32_t pile = -1;
    const int32_t card_index = SolitairePileHit(&g_solitaire, &layout, x, y, &pile);
    if (pile >= 0) {
        if (g_sol_sel_kind == SOL_SEL_TABLEAU && g_sol_sel_pile == pile) {
            if (card_index >= 0) {
                const int32_t run = SolitaireRunStart(&g_solitaire, pile, card_index);
                if (run == g_sol_sel_card) {
                    SolitaireClearSelection();
                    SolitaireStatus("Selection cleared.");
                } else if (run >= 0) {
                    g_sol_sel_card = run;
                    SolitaireStatus("Run selected.");
                } else {
                    SolitaireClearSelection();
                    SolitaireStatus("Tap a face-up card.");
                }
            } else {
                SolitaireClearSelection();
                SolitaireStatus("Selection cleared.");
            }
            return false;
        }
        if (g_sol_sel_kind != SOL_SEL_NONE) {
            bool ok = false;
            if (g_sol_sel_kind == SOL_SEL_WASTE) {
                ok = SolitaireMoveWasteToTableau(&g_solitaire, pile);
            } else if (g_sol_sel_kind == SOL_SEL_TABLEAU) {
                ok = SolitaireMoveTableauToTableau(&g_solitaire, g_sol_sel_pile,
                                                   g_sol_sel_card, pile);
            } else if (g_sol_sel_kind == SOL_SEL_FOUNDATION) {
                ok = SolitaireMoveFoundationToTableau(&g_solitaire, g_sol_sel_pile, pile);
            }
            if (ok) {
                SolitaireFinishMove(was_won);
            } else {
                SolitaireClearSelection();
                SolitaireStatus("That card cannot go there.");
            }
            return false;
        }
        if (card_index < 0) {
            SolitaireClearSelection();
            SolitaireStatus("Tap a face-up card.");
            return false;
        }
        if (!g_solitaire.tableau[pile][card_index].face_up) {
            SolitaireClearSelection();
            SolitaireStatus("That card is face down.");
            return false;
        }
        const int32_t run = SolitaireRunStart(&g_solitaire, pile, card_index);
        if (run < 0) {
            SolitaireStatus("That is not a movable run.");
            return false;
        }
        g_sol_sel_kind = SOL_SEL_TABLEAU;
        g_sol_sel_pile = pile;
        g_sol_sel_card = run;
        SolitaireStatus("Card selected.");
        return false;
    }

    SolitaireClearSelection();
    SolitaireStatus("Tap stock to draw.");
    return false;
}

/* ------------------------------------------------------------ minesweeper */

static mines_game g_mines;
static bool g_mines_flag_mode;
static int32_t g_mines_wins;
static int32_t g_mines_losses;
static char g_mines_status[96];
static uint32_t g_mines_seed_counter;

static void MinesStatus(const char* text) {
    CopyText(g_mines_status, (int32_t)sizeof(g_mines_status), text);
}

static void MinesSaveStats(void) {
    char text[96];
    int32_t at = 0;
    at = Append(text, at, (int32_t)sizeof(text), "mos-games-mines 1\nwins ");
    at = AppendInt(text, at, (int32_t)sizeof(text), g_mines_wins);
    at = Append(text, at, (int32_t)sizeof(text), "\nlosses ");
    at = AppendInt(text, at, (int32_t)sizeof(text), g_mines_losses);
    Append(text, at, (int32_t)sizeof(text), "\n");
    WriteTextFile(MINES_STATS_PATH, text);
    SaveSettingInt("games.mines_wins", g_mines_wins);
    SaveSettingInt("games.mines_losses", g_mines_losses);
}

static void MinesLoadStats(void) {
    g_mines_wins = LoadStatValue(MINES_STATS_PATH, "wins");
    g_mines_losses = LoadStatValue(MINES_STATS_PATH, "losses");
}

static void MinesNewGame(void) {
    ++g_mines_seed_counter;
    uint32_t seed = (uint32_t)api->time_epoch(api->host_context);
    seed = seed * 2654435761u + g_mines_seed_counter * 97u + 0x4D494E45u;
    MinesInit(&g_mines, seed);
    g_mines_flag_mode = false;
    MinesStatus("Tap a cell to start.");
}

static void MinesEnter(void) {
    MinesNewGame();
    g_view = VIEW_MINES;
}

static void DrawMines(void) {
    mines_layout_t layout;
    MinesLayout(g_width, g_height, &layout);
    void* host = api->host_context;

    char right[32];
    int32_t at = 0;
    at = Append(right, at, (int32_t)sizeof(right), "Mines ");
    AppendInt(right, at, (int32_t)sizeof(right), MinesRemaining(&g_mines));
    DrawHeader("Minesweeper", right, "9 x 9  /  10 mines  /  first tap safe.");

    for (int32_t cell = 0; cell < MINES_CELLS; ++cell) {
        const int32_t row = cell / MINES_COLS;
        const int32_t col = cell % MINES_COLS;
        const mos_rect_t rect = {layout.grid.x + col * layout.cell,
                                 layout.grid.y + row * layout.cell, layout.cell, layout.cell};
        Frame(rect, 0, 1);
        const uint8_t state = g_mines.state[cell];
        const bool mine = g_mines.mine[cell] != 0;
        const int32_t cx = rect.x + rect.w / 2;
        const int32_t cy = rect.y + rect.h / 2;
        if (state == MINES_STATE_REVEALED) {
            if (mine) {
                DrawDiamond(cx, cy, layout.cell / 4);
            } else if (g_mines.adjacent[cell] > 0) {
                char digit[2];
                digit[0] = (char)('0' + g_mines.adjacent[cell]);
                digit[1] = '\0';
                TextCentered(g_font_digit, rect, digit, 0);
            }
            continue;
        }
        if (g_mines.over && mine) {
            DrawDiamond(cx, cy, layout.cell / 4);
            continue;
        }
        if (g_mines.over && state == MINES_STATE_FLAGGED && !mine) {
            const int32_t inset = layout.cell / 4;
            api->canvas_line(host, g_canvas, rect.x + inset, rect.y + inset,
                             rect.x + rect.w - inset, rect.y + rect.h - inset, 0);
            api->canvas_line(host, g_canvas, rect.x + rect.w - inset, rect.y + inset,
                             rect.x + inset, rect.y + rect.h - inset, 0);
            continue;
        }
        const mos_rect_t inner = {rect.x + 5, rect.y + 5, rect.w - 10, rect.h - 10};
        Frame(inner, 0, 1);
        if (state == MINES_STATE_FLAGGED) {
            TextCentered(g_font_small, rect, "F", 0);
        }
    }
    Frame(layout.grid, 0, 2);

    TextAt(g_font_small, layout.status.x, layout.status.y, g_mines_status, 0);

    DrawButton(layout.buttons[MINES_BTN_FLAG], g_mines_flag_mode ? "Flag: on" : "Flag: off",
               g_mines_flag_mode, true);
    DrawButton(layout.buttons[MINES_BTN_NEW], "New game", !g_mines_flag_mode, true);
    DrawButton(layout.buttons[MINES_BTN_MENU], "Menu", false, true);

    if (g_mines.over) {
        char detail[80];
        int32_t d = 0;
        d = Append(detail, d, (int32_t)sizeof(detail), "Wins ");
        d = AppendInt(detail, d, (int32_t)sizeof(detail), g_mines_wins);
        d = Append(detail, d, (int32_t)sizeof(detail), "  /  Losses ");
        AppendInt(detail, d, (int32_t)sizeof(detail), g_mines_losses);
        DrawBoardBanner(layout.grid, g_mines.won ? "Cleared!" : "Boom!", detail);
    }
}

static bool MinesTap(int32_t x, int32_t y) {
    mines_layout_t layout;
    MinesLayout(g_width, g_height, &layout);

    const int32_t button = MinesButtonAt(&layout, x, y);
    if (button >= 0) {
        if (button == MINES_BTN_FLAG) {
            g_mines_flag_mode = !g_mines_flag_mode;
            MinesStatus(g_mines_flag_mode ? "Flag mode: tap a tile to flag."
                                          : "Open mode: tap a tile to open.");
            return false;
        }
        if (button == MINES_BTN_NEW) {
            MinesNewGame();
            return true;
        }
        if (button == MINES_BTN_MENU) {
            g_view = VIEW_MENU;
            return true;
        }
        return false;
    }

    const int32_t cell = MinesCellAt(&layout, x, y);
    if (cell < 0) return false;
    if (g_mines.over) {
        MinesStatus("Tap New game to play again.");
        return false;
    }
    if (g_mines_flag_mode) {
        const bool was_flagged = g_mines.state[cell] == MINES_STATE_FLAGGED;
        if (MinesToggleFlag(&g_mines, cell)) {
            MinesStatus(was_flagged ? "Flag removed." : "Flag placed.");
        } else {
            MinesStatus("Cannot flag there.");
        }
        return false;
    }
    if (g_mines.state[cell] == MINES_STATE_FLAGGED) {
        MinesStatus("Flagged. Use Flag mode to remove it.");
        return false;
    }
    const mines_open_t result = MinesOpen(&g_mines, cell);
    if (result == MINES_OPEN_MINE) {
        ++g_mines_losses;
        MinesSaveStats();
        MinesStatus("Boom! A mine ended the game.");
        return true;
    }
    if (result == MINES_OPEN_WON) {
        ++g_mines_wins;
        MinesSaveStats();
        MinesStatus("Cleared! Every safe tile is open.");
        return true;
    }
    if (result == MINES_OPEN_SAFE) {
        MinesStatus("Opened a safe tile.");
    } else {
        MinesStatus("That tile is already open.");
    }
    return false;
}

/* ------------------------------------------------------------- arcade menu */

static void DrawMenuRow(mos_rect_t row, const char* title, const char* subtitle,
                        const char* right, const char* small);
static void BestLabel(int32_t best, const char* other, char* out, int32_t cap);

static void DrawArcade(void) {
    arcade_layout_t layout;
    ArcadeLayout(g_width, g_height, &layout);
    DrawHeader("Classic Arcade", NULL, "Turn-based classics. One tap is one beat.");

    char right[40];
    DrawMenuRow(layout.rows[0], "Pong", "First to 5  /  tap or step the ball", "Play", NULL);
    BestLabel(g_chase_best, "Start", right, (int32_t)sizeof(right));
    DrawMenuRow(layout.rows[1], "Dot Chase", "Eat every dot, dodge the ghosts", right, NULL);
    BestLabel(g_swarm_best, "Start", right, (int32_t)sizeof(right));
    DrawMenuRow(layout.rows[2], "Star Swarm", "Fixed shooter  /  one press, one beat", right,
                NULL);
    DrawButton(layout.back, "Back", false, true);
}

/* ------------------------------------------------------------------ menu */

static void DrawMenuRow(mos_rect_t row, const char* title, const char* subtitle,
                        const char* right, const char* small) {
    Frame(row, 0, 2);
    const bool compact = row.h < 96;
    TextAt(g_font_title, row.x + 18, row.y + (compact ? 6 : 8), title, 0);
    TextAt(g_font_small, row.x + 18, row.y + (compact ? 46 : 54), subtitle, 0);
    TextRight(g_font_body, (mos_rect_t){row.x + 18, row.y + (compact ? 8 : 10), row.w - 36, 36},
              right, 0);
    if (small != NULL && small[0] != '\0') {
        TextRight(g_font_tiny, (mos_rect_t){row.x + 18, row.y + 72, row.w - 36, 26}, small, 0);
    }
}

static void BestLabel(int32_t best, const char* other, char* out, int32_t cap) {
    int32_t at = 0;
    if (best > 0) {
        at = Append(out, at, cap, "Best ");
        AppendInt(out, at, cap, best);
    } else {
        Append(out, at, cap, other);
    }
}

static void DrawMenu(void) {
    menu_layout_t layout;
    MenuLayout(g_width, g_height, &layout);
    void* host = api->host_context;

    DrawHeader("Games", NULL, "Offline classics. No feed, no timers by default.");

    char line[80];
    char right[40];
    char small[40];
    int32_t at = 0;

    if (g_solitaire_wins > 0) {
        at = Append(right, at, (int32_t)sizeof(right), "Wins ");
        AppendInt(right, at, (int32_t)sizeof(right), g_solitaire_wins);
    } else {
        CopyText(right, (int32_t)sizeof(right), "Play");
    }
    DrawMenuRow(layout.rows[0], "Solitaire", g_width > g_height ? "Klondike / draw one" : "Klondike  /  draw one  /  build all four suits",
                right, NULL);

    if (g_mines_wins > 0) {
        at = 0;
        at = Append(right, at, (int32_t)sizeof(right), "Wins ");
        AppendInt(right, at, (int32_t)sizeof(right), g_mines_wins);
    } else {
        CopyText(right, (int32_t)sizeof(right), "Play");
    }
    DrawMenuRow(layout.rows[1], "Minesweeper", g_width > g_height ? "9 x 9 / 10 mines / safe start" : "9 x 9 grid  /  10 mines  /  first tap safe",
                right, NULL);

    at = 0;
    at = Append(line, at, (int32_t)sizeof(line), "Mate in 1 and 2  /  ");
    at = AppendInt(line, at, (int32_t)sizeof(line), PuzzleCount());
    Append(line, at, (int32_t)sizeof(line), " puzzles");
    at = 0;
    at = AppendInt(right, at, (int32_t)sizeof(right), ChessSolvedCount());
    at = Append(right, at, (int32_t)sizeof(right), " / ");
    AppendInt(right, at, (int32_t)sizeof(right), PuzzleCount());
    small[0] = '\0';
    if (g_chess_best > 0) {
        int32_t sat = 0;
        sat = Append(small, sat, (int32_t)sizeof(small), "best ");
        AppendInt(small, sat, (int32_t)sizeof(small), g_chess_best);
    }
    DrawMenuRow(layout.rows[2], "Chess puzzles", line, right, small);

    DrawMenuRow(layout.rows[3], "Sudoku", g_width > g_height ? "Easy / Medium / Hard" : "Easy 38 / Medium 30 / Hard 26 clues",
                g_sudoku.saved ? "Resume" : "Start", NULL);

    BestLabel(g_snake_best, "Start", right, (int32_t)sizeof(right));
    DrawMenuRow(layout.rows[4], "Snake", g_width > g_height ? "20 x 20 / tap or swipe" : "20 x 20 grid  /  one step per tap or swipe", right, NULL);

    DrawMenuRow(layout.rows[5], "Classic Arcade", g_width > g_height ? "Pong / Dot Chase / Star Swarm" : "Pong  /  Dot Chase  /  Star Swarm", "Open",
                NULL);

    mos_rect_t row = layout.setting;
    api->canvas_line(host, g_canvas, row.x, row.y, row.x + row.w, row.y, 0);
    TextAt(g_font_small, row.x, row.y + 12, "Show elapsed time", 0);
    TextRight(g_font_small, (mos_rect_t){row.x, row.y + 12, row.w, 32},
              g_sudoku.timer_on ? "on" : "off", 0);
    api->canvas_line(host, g_canvas, row.x, row.y + row.h - 1, row.x + row.w, row.y + row.h - 1, 0);

    if (g_height >= 700) {
        TextAt(g_font_tiny, layout.footer.x, layout.footer.y,
               "Chess: lichess.org (CC0). Solitaire, mines and other games made for Mos.", 0);
    } else {
        TextAt(g_font_tiny, layout.footer.x, layout.footer.y,
               "Chess: lichess.org (CC0). Other games made for Mos.", 0);
    }
}

/* --------------------------------------------------------------- dispatch */

static void SudokuNewTap(int32_t x, int32_t y) {
    sudoku_new_layout_t layout;
    SudokuNewLayout(g_width, g_height, &layout);
    int32_t row = SudokuNewRowAt(&layout, x, y);
    if (row >= 0) {
        SudokuNew(row);
        return;
    }
    if (SudokuNewCancelAt(&layout, x, y)) {
        g_view = g_sudoku.saved ? VIEW_SUDOKU : VIEW_MENU;
    }
}

static void HandleTap(int32_t x, int32_t y) {
    if (g_view == VIEW_MENU) {
        menu_layout_t layout;
        MenuLayout(g_width, g_height, &layout);
        if (MenuSettingAt(&layout, x, y)) {
            g_sudoku.timer_on = !g_sudoku.timer_on;
            api->setting_set(api->host_context, "games.show_timer",
                             g_sudoku.timer_on ? "1" : "0");
            Present(false);
            return;
        }
        int32_t row = MenuRowAt(&layout, x, y);
        if (row == 0) {
            SolitaireEnter();
            Present(true);
        } else if (row == 1) {
            MinesEnter();
            Present(true);
        } else if (row == 2) {
            ChessEnter();
            Present(true);
        } else if (row == 3) {
            g_view = g_sudoku.saved ? VIEW_SUDOKU : VIEW_SUDOKU_NEW;
            Present(true);
        } else if (row == 4) {
            SnakeEnter();
            Present(true);
        } else if (row == 5) {
            g_view = VIEW_ARCADE;
            Present(true);
        }
        return;
    }

    if (g_view == VIEW_ARCADE) {
        arcade_layout_t layout;
        ArcadeLayout(g_width, g_height, &layout);
        int32_t row = ArcadeRowAt(&layout, x, y);
        if (row == 0) {
            PongEnter();
            Present(true);
        } else if (row == 1) {
            ChaseEnter();
            Present(true);
        } else if (row == 2) {
            SwarmEnter();
            Present(true);
        } else if (ArcadeBackAt(&layout, x, y)) {
            g_view = VIEW_MENU;
            Present(true);
        }
        return;
    }

    if (g_view == VIEW_SOLITAIRE) {
        Present(SolitaireTap(x, y));
        return;
    }

    if (g_view == VIEW_MINES) {
        Present(MinesTap(x, y));
        return;
    }

    if (g_view == VIEW_CHESS) {
        chess_layout_t layout;
        ChessLayout(g_width, g_height, &layout);
        int32_t button = ChessButtonAt(&layout, x, y);
        if (button >= 0) {
            if (!ChessButtonEnabled(button)) return;
            if (button == CHESS_BTN_HINT) {
                ChessHint();
            } else if (button == CHESS_BTN_RETRY) {
                ChessLoad(g_chess.index);
            } else if (button == CHESS_BTN_REVEAL) {
                ChessReveal();
            } else if (button == CHESS_BTN_FLIP) {
                g_chess.flipped = !g_chess.flipped;
            } else if (button == CHESS_BTN_NEXT) {
                g_chess.index = ChessNextIndex();
                ChessLoad(g_chess.index);
                ChessSaveProgress();
            } else if (button == CHESS_BTN_MENU) {
                ChessSaveProgress();
                g_view = VIEW_MENU;
            }
            Present(false);
            return;
        }
        int32_t square = ChessSquareAt(&layout, x, y);
        if (square >= 0) {
            int32_t real = g_chess.flipped ? square ^ 63 : square;
            ChessTapBoard(real);
            Present(false);
        }
        return;
    }

    if (g_view == VIEW_SUDOKU) {
        sudoku_layout_t layout;
        SudokuLayout(g_width, g_height, &layout);
        int32_t action = SudokuActionAt(&layout, x, y);
        if (action >= 0 || SudokuKeyAt(&layout, x, y) >= 0 ||
            SudokuCellAt(&layout, x, y) >= 0) {
            SudokuTap(x, y);
            Present(false);
        }
        return;
    }

    if (g_view == VIEW_SUDOKU_NEW) {
        SudokuNewTap(x, y);
        Present(g_view == VIEW_SUDOKU_NEW ? false : true);
    }
}

static void HandleCanvasEvent(mos_event_t event, const void* data) {
    if (event == MOS_EVENT_KEY && data != NULL) {
        const mos_key_event_t* key = (const mos_key_event_t*)data;
        if (g_view == VIEW_SNAKE) {
            int32_t dir = -1;
            if (key->key == MOS_KEY_UP) {
                dir = SNAKE_DIR_UP;
            } else if (key->key == MOS_KEY_DOWN) {
                dir = SNAKE_DIR_DOWN;
            } else if (key->key == MOS_KEY_LEFT) {
                dir = SNAKE_DIR_LEFT;
            } else if (key->key == MOS_KEY_RIGHT) {
                dir = SNAKE_DIR_RIGHT;
            }
            if (dir >= 0) {
                if (SnakeSteer(dir)) Present(false);
            } else if (key->key == MOS_KEY_ENTER) {
                if (!g_snake.alive) {
                    SnakeNewGame();
                    Present(true);
                } else if (ClockOn()) {
                    if (!ArcadeGo()) g_arcade_paused = true;
                    Present(false);
                }
            }
        } else if (g_view == VIEW_PONG) {
            if (key->key == MOS_KEY_UP) {
                PongActPaddle(-1);
                Present(false);
            } else if (key->key == MOS_KEY_DOWN) {
                PongActPaddle(1);
                Present(false);
            } else if (key->key == MOS_KEY_ENTER) {
                if (g_pong.over) {
                    PongNewGame();
                    Present(true);
                } else {
                    PongToggle();
                    Present(false);
                }
            }
        } else if (g_view == VIEW_CHASE) {
            bool moved = false;
            if (key->key == MOS_KEY_UP) {
                moved = ChaseAct(0, -1);
            } else if (key->key == MOS_KEY_DOWN) {
                moved = ChaseAct(0, 1);
            } else if (key->key == MOS_KEY_LEFT) {
                moved = ChaseAct(-1, 0);
            } else if (key->key == MOS_KEY_RIGHT) {
                moved = ChaseAct(1, 0);
            } else if (key->key == MOS_KEY_ENTER && !g_chase.alive) {
                ChaseNewGame();
                Present(true);
            } else if (key->key == MOS_KEY_ENTER && ClockOn() && !g_chase.cleared &&
                       g_arcade_started) {
                if (!ArcadeGo()) g_arcade_paused = true;
                moved = true;
            }
            if (moved) Present(false);
        } else if (g_view == VIEW_SWARM) {
            if (key->key == MOS_KEY_LEFT) {
                SwarmAct(SWARM_ACT_LEFT);
                Present(false);
            } else if (key->key == MOS_KEY_RIGHT) {
                SwarmAct(SWARM_ACT_RIGHT);
                Present(false);
            } else if (key->key == MOS_KEY_ENTER) {
                SwarmAct(SWARM_ACT_FIRE);
                Present(false);
            } else if (key->key == MOS_KEY_DOWN) {
                SwarmAct(SWARM_ACT_WAIT);
                Present(false);
            }
        }
        return;
    }
    if (event != MOS_EVENT_TOUCH || data == NULL) return;
    const mos_touch_event_t* touch = (const mos_touch_event_t*)data;
    if (touch->phase == MOS_TOUCH_DOWN) {
        if (g_view == VIEW_SNAKE) SnakeHandlePress(touch->x, touch->y);
        return;
    }
    if (touch->phase != MOS_TOUCH_UP) return;
    if (g_view == VIEW_SNAKE) {
        SnakeHandleTouch(touch->start_x, touch->start_y, touch->x, touch->y);
    } else if (g_view == VIEW_PONG) {
        PongHandleTouch(touch->start_x, touch->start_y, touch->x, touch->y);
    } else if (g_view == VIEW_CHASE) {
        ChaseHandleTouch(touch->start_x, touch->start_y, touch->x, touch->y);
    } else if (g_view == VIEW_SWARM) {
        SwarmHandleTouch(touch->start_x, touch->start_y, touch->x, touch->y);
    } else {
        HandleTap(touch->x, touch->y);
    }
}

/* ------------------------------------------------------------- game clock */

/*
 * One background task paces Snake, Pong, Dot Chase and Star Swarm: every
 * ARCADE_POLL_MS it checks whether the current game is due a beat, steps the
 * engine and presents a partial frame.
 *
 * Locking. Canvas calls are safe from a task (the shell takes its recursive
 * display lock in every entry point), but game state and the canvas pixels
 * must not be touched by the clock and a touch handler at once, so both run
 * under g_lock. The UI task already holds the display lock when it delivers an
 * event, and the clock takes the display lock inside canvas calls while it
 * holds g_lock, so the UI side must never wait on g_lock: it only tries it,
 * and when the clock is mid-frame the event goes to a small queue that the
 * clock replays within one poll. g_queue_lock guards only that queue and is
 * never held while taking another lock.
 */
#define ARCADE_POLL_MS 40
#define ARCADE_IDLE_POLL_MS 120
#define SNAKE_BEAT_MS 520
#define PONG_BEAT_MS 420
#define CHASE_BEAT_MS 520
#define SWARM_BEAT_MS 560
#define DEFERRED_MAX 8

typedef struct {
    mos_event_t event;
    mos_key_event_t key;
    mos_touch_event_t touch;
} deferred_event_t;

static void* g_lock;
static void* g_queue_lock;
static deferred_event_t g_deferred[DEFERRED_MAX];
static int32_t g_deferred_count;
static volatile uint32_t g_clock_gen;
static volatile bool g_clock_exited;
static volatile bool g_present_full; /* resume frame the clock should draw */

static bool ArcadeView(void) {
    return g_view == VIEW_SNAKE || g_view == VIEW_PONG || g_view == VIEW_CHASE ||
           g_view == VIEW_SWARM;
}

static uint32_t ArcadeBeatMs(void) {
    if (g_view == VIEW_SNAKE) return SNAKE_BEAT_MS;
    if (g_view == VIEW_PONG) return PONG_BEAT_MS;
    if (g_view == VIEW_CHASE) return CHASE_BEAT_MS;
    return SWARM_BEAT_MS;
}

/* One beat of the visible game; true when something moved. */
static bool ArcadeStep(void) {
    if (g_view == VIEW_SNAKE) return SnakeClockStep();
    if (g_view == VIEW_PONG) {
        if (g_pong.over) return false;
        PongTick(&g_pong);
        return true;
    }
    if (g_view == VIEW_CHASE) return ChaseClockStep();
    if (!g_swarm.alive || g_swarm.cleared) return false;
    SwarmWait(&g_swarm);
    SwarmNoteScore();
    return true;
}

static void Defer(mos_event_t event, const void* data) {
    void* host = api->host_context;
    if (!api->mutex_lock(host, g_queue_lock, 1000)) return;
    if (g_deferred_count < DEFERRED_MAX) {
        deferred_event_t* slot = &g_deferred[g_deferred_count++];
        memset(slot, 0, sizeof(*slot));
        slot->event = event;
        if (event == MOS_EVENT_KEY) {
            slot->key = *(const mos_key_event_t*)data;
            slot->key.text = NULL; /* only valid during the callback; unused here */
        } else {
            slot->touch = *(const mos_touch_event_t*)data;
        }
    }
    api->mutex_unlock(host, g_queue_lock);
}

/* Clock side, g_lock held: replay events the UI task could not deliver. */
static void DrainDeferred(void) {
    void* host = api->host_context;
    for (;;) {
        deferred_event_t ev;
        bool have = false;
        if (!api->mutex_lock(host, g_queue_lock, 1000)) return;
        if (g_deferred_count > 0) {
            ev = g_deferred[0];
            memmove(&g_deferred[0], &g_deferred[1],
                    (size_t)(g_deferred_count - 1) * sizeof(g_deferred[0]));
            --g_deferred_count;
            have = true;
        }
        api->mutex_unlock(host, g_queue_lock);
        if (!have) return;
        HandleCanvasEvent(ev.event, ev.event == MOS_EVENT_KEY ? (const void*)&ev.key
                                                              : (const void*)&ev.touch);
    }
}

/* One clock poll after `poll_ms` of sleep, g_lock held. */
static void ClockPoll(uint32_t poll_ms) {
    if (g_present_full) {
        g_present_full = false;
        Present(true);
    }
    DrainDeferred();
    if (!ArcadeView() || g_arcade_paused) {
        g_clock_waited = 0;
        return;
    }
    g_clock_waited += poll_ms;
    if (g_clock_waited < ArcadeBeatMs()) return;
    g_clock_waited = 0;
    if (ArcadeStep()) Present(false);
}

static void ClockFn(void* arg) {
    const uint32_t gen = (uint32_t)(uintptr_t)arg;
    void* host = api->host_context;
    while (!g_clock_stop && gen == g_clock_gen) {
        const uint32_t poll = ArcadeView() ? ARCADE_POLL_MS : ARCADE_IDLE_POLL_MS;
        api->sleep_ms(host, poll);
        if (g_clock_stop || gen != g_clock_gen) break;
        if (!api->mutex_lock(host, g_lock, 1000)) continue;
        /* Pause/close may have landed while this task waited for the lock. */
        if (!g_clock_stop && gen == g_clock_gen) ClockPoll(poll);
        api->mutex_unlock(host, g_lock);
    }
    if (gen == g_clock_gen) g_clock_exited = true;
}

static void ClockStart(void) {
    if ((api->caps & MOS_CAP_TASKS) == 0 || api->task_spawn == NULL ||
        api->sleep_ms == NULL || api->mutex_create == NULL || api->mutex_lock == NULL ||
        api->mutex_unlock == NULL) {
        return;
    }
    void* host = api->host_context;
    if (g_lock == NULL) g_lock = api->mutex_create(host);
    if (g_queue_lock == NULL) g_queue_lock = api->mutex_create(host);
    if (g_lock == NULL || g_queue_lock == NULL) return;
    if (g_clock_task != NULL) {
        /* An exited clock is joined to free its slot. One that has not yet seen
         * its stop flag (pause and resume within one poll) is left to exit on
         * the generation change below; joining it here could wait on the
         * display lock this thread may hold. Its slot is reclaimed at unload. */
        if (g_clock_exited && api->task_join != NULL) api->task_join(host, g_clock_task);
        g_clock_task = NULL;
    }
    ++g_clock_gen;
    g_clock_exited = false;
    g_clock_stop = false;
    g_clock_task = api->task_spawn(host, ClockFn, (void*)(uintptr_t)g_clock_gen, "games_clock",
                                   4096, 1);
    if (g_clock_task == NULL) g_clock_stop = true;
}

static void ClockStop(void) {
    /* The runtime waits for app tasks before it unloads the ELF; the clock
     * sees the flag within one poll. */
    g_clock_stop = true;
    g_arcade_paused = true;
}

/* The shell redraws the canvas on every touch phase (pressed state) and keeps
 * its own "full pass every 20 partials" counter for frames nobody named; such
 * a frame flashes the whole panel. Naming PARTIAL for the next frame on every
 * input keeps play flash-free; a handler that wants FULL overrides it. */
static void PartialHint(void) {
    if (g_canvas != NULL && MOS_HAS_FIELD(api, display_refresh) && api->display_refresh != NULL) {
        api->display_refresh(api->host_context, MOS_REFRESH_PARTIAL);
    }
}

static void OnCanvasTouch(void* widget, mos_event_t event, void* data, void* context) {
    (void)widget;
    (void)context;
    if ((event != MOS_EVENT_TOUCH && event != MOS_EVENT_KEY) || data == NULL) return;
    PartialHint();
    if (event == MOS_EVENT_TOUCH) {
        const int32_t phase = (int32_t)((const mos_touch_event_t*)data)->phase;
        const bool snake_press = phase == MOS_TOUCH_DOWN && g_view == VIEW_SNAKE;
        if (phase != MOS_TOUCH_UP && !snake_press) return;
    }
    if (g_lock == NULL) {
        HandleCanvasEvent(event, data);
        return;
    }
    void* host = api->host_context;
    /* Keep order: a lift must not overtake its own queued press. */
    if (g_deferred_count > 0 || !api->mutex_lock(host, g_lock, 0)) {
        Defer(event, data);
        return;
    }
    HandleCanvasEvent(event, data);
    api->mutex_unlock(host, g_lock);
}

static void Present(bool full) {
    void* host = api->host_context;
    if (g_view == VIEW_SNAKE && !full) {
        DrawSnake(false);
    } else {
        api->canvas_clear(host, g_canvas, 255);
        if (g_view == VIEW_MENU) {
            DrawMenu();
        } else if (g_view == VIEW_ARCADE) {
            DrawArcade();
        } else if (g_view == VIEW_SOLITAIRE) {
            DrawSolitaire();
        } else if (g_view == VIEW_MINES) {
            DrawMines();
        } else if (g_view == VIEW_CHESS) {
            DrawChess();
        } else if (g_view == VIEW_SUDOKU) {
            DrawSudoku();
        } else if (g_view == VIEW_SUDOKU_NEW) {
            DrawSudokuNew();
        } else if (g_view == VIEW_SNAKE) {
            DrawSnake(true);
        } else if (g_view == VIEW_PONG) {
            DrawPong();
        } else if (g_view == VIEW_CHASE) {
            DrawChase();
        } else {
            DrawSwarm();
        }
    }

    /* FULL (one GC16 pass) only when a screen or board starts; every move is a
     * plain partial. Naming PARTIAL also keeps the shell from slipping in its
     * periodic full pass, so a running game never flashes. */
    const uint32_t mode = full ? MOS_REFRESH_FULL : MOS_REFRESH_PARTIAL;
    if (MOS_HAS_FIELD(api, display_refresh) && api->display_refresh != NULL) {
        api->display_refresh(host, mode);
    }
    api->canvas_commit(host, g_canvas);
}

static void LoadSettings(void) {
    char value[8];
    g_sudoku.timer_on = false;
    if (api->setting_get(api->host_context, "games.show_timer", value, (uint32_t)sizeof(value))) {
        g_sudoku.timer_on = value[0] == '1';
    }
}

int mos_app_main(int argc, char** argv) {
    if (argc != 1 || argv == NULL || argv[0] == NULL) return 1;
    api = (const struct mos_api*)argv[0];
    if (api->abi_version != MOS_ABI_VERSION) return 2;
    if (!MOS_HAS_FIELD(api, canvas) || !MOS_HAS_FIELD(api, canvas_text)) return 2;
    if ((api->caps & (MOS_CAP_CANVAS | MOS_CAP_FONTS | MOS_CAP_TOUCH)) !=
        (MOS_CAP_CANVAS | MOS_CAP_FONTS | MOS_CAP_TOUCH)) {
        return 2;
    }
    if (api->width < 320 || api->height < 480) return 2;

    void* host = api->host_context;
    g_width = api->width;
    g_height = api->height;

    g_font_title = api->font_load(host, NULL, FONT_TITLE_SIZE);
    g_font_body = api->font_load(host, NULL, FONT_BODY_SIZE);
    g_font_small = api->font_load(host, NULL, FONT_SMALL_SIZE);
    g_font_tiny = api->font_load(host, NULL, FONT_TINY_SIZE);
    g_font_digit = api->font_load(host, NULL, FONT_DIGIT_SIZE);
    g_font_piece = NULL;
    if (g_font_title == NULL || g_font_body == NULL || g_font_small == NULL) return 2;

    LoadSettings();
    ChessLoadProgress();
    SnakeLoadBest();
    g_chase_best = LoadBestFile(CHASE_BEST_PATH);
    g_swarm_best = LoadBestFile(SWARM_BEST_PATH);
    SolitaireLoadStats();
    MinesLoadStats();
    SnakeNewGame();
    PongNewGame();
    ChaseNewGame();
    SwarmNewGame();
    g_sudoku.saved = SudokuLoadSaved();

    void* root = api->root(host);
    mos_rect_t full = {0, 0, g_width, g_height};
    g_canvas_handle = api->canvas(host, root, full, OnCanvasTouch, NULL);
    g_canvas = g_canvas_handle;
    if (g_canvas == NULL) return 3;

    g_view = VIEW_MENU;
    Present(true);
    ClockStart();
    return 0;
}

/* The SDK compiles with -fvisibility=hidden; the runtime finds these hooks by
 * name in the dynamic symbol table, so they must be exported explicitly or it
 * never calls them (and the game clock would outlive a close). */
MOS_APP_HOOK void mos_app_pause(void* host) {
    (void)host;
    ClockStop();
    /* Called on the UI task, before the shell destroys the canvas on close.
     * The clock may be blocked inside a canvas call; from here on its draws
     * go to NULL and do nothing. */
    g_canvas = NULL;
    if (g_chess.puzzle != NULL) ChessSaveProgress();
    if (g_sudoku.saved && !g_sudoku.solved) SudokuSave();
}

MOS_APP_HOOK void mos_app_resume(void* host) {
    (void)host;
    if (g_canvas_handle == NULL) return;
    g_canvas = g_canvas_handle;
    ClockStart();
    if (g_lock == NULL) {
        Present(true);
    } else if (api->mutex_lock(api->host_context, g_lock, 0)) {
        Present(true);
        api->mutex_unlock(api->host_context, g_lock);
    } else {
        g_present_full = true;
    }
}
