/*
 * Chess rules — see chess.h. Freestanding C: no libc beyond memcpy/memset.
 *
 * Scope, on purpose:
 *   - full legal move generation for the side to move (castling, en passant,
 *     promotion included), because a puzzle solution must be validated;
 *   - no search, no evaluation, no SAN. The app compares one tapped move with
 *     one scripted solution move.
 */
#include "chess.h"

#include <string.h>

static int32_t FileOf(int32_t sq) { return sq & 7; }
static int32_t RankOf(int32_t sq) { return sq >> 3; }
static int32_t Sq(int32_t file, int32_t rank) { return rank * 8 + file; }
static bool OnBoard(int32_t file, int32_t rank) {
    return file >= 0 && file < 8 && rank >= 0 && rank < 8;
}
static bool IsWhitePiece(uint8_t p) { return p >= 'A' && p <= 'Z'; }
static bool IsBlackPiece(uint8_t p) { return p >= 'a' && p <= 'z'; }
static bool OwnPiece(uint8_t p, uint8_t side) {
    return side == CHESS_WHITE ? IsWhitePiece(p) : IsBlackPiece(p);
}
static bool EnemyPiece(uint8_t p, uint8_t side) {
    return side == CHESS_WHITE ? IsBlackPiece(p) : IsWhitePiece(p);
}

int32_t chess_parse_square(const char* text) {
    if (text == NULL || text[0] < 'a' || text[0] > 'h' || text[1] < '1' || text[1] > '8') {
        return -1;
    }
    return Sq(text[0] - 'a', text[1] - '1');
}

void chess_square_name(int32_t square, char out[3]) {
    if (square < 0 || square > 63) {
        out[0] = '-';
        out[1] = '\0';
        return;
    }
    out[0] = (char)('a' + FileOf(square));
    out[1] = (char)('1' + RankOf(square));
    out[2] = '\0';
}

/* ------------------------------------------------------------- attacked */

static bool Attacked(const chess_pos* pos, int32_t sq, uint8_t by) {
    const uint8_t* b = pos->board;
    int32_t f = FileOf(sq);
    int32_t r = RankOf(sq);

    /* Pawns attack diagonally toward their own advance direction. */
    if (by == CHESS_WHITE) {
        if (OnBoard(f - 1, r - 1) && b[Sq(f - 1, r - 1)] == 'P') return true;
        if (OnBoard(f + 1, r - 1) && b[Sq(f + 1, r - 1)] == 'P') return true;
    } else {
        if (OnBoard(f - 1, r + 1) && b[Sq(f - 1, r + 1)] == 'p') return true;
        if (OnBoard(f + 1, r + 1) && b[Sq(f + 1, r + 1)] == 'p') return true;
    }

    /* Knights. */
    static const int8_t knight[8][2] = {
        {1, 2}, {2, 1}, {2, -1}, {1, -2}, {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2},
    };
    uint8_t knight_piece = by == CHESS_WHITE ? 'N' : 'n';
    for (int32_t i = 0; i < 8; ++i) {
        int32_t nf = f + knight[i][0];
        int32_t nr = r + knight[i][1];
        if (OnBoard(nf, nr) && b[Sq(nf, nr)] == knight_piece) return true;
    }

    /* King. */
    uint8_t king_piece = by == CHESS_WHITE ? 'K' : 'k';
    for (int32_t df = -1; df <= 1; ++df) {
        for (int32_t dr = -1; dr <= 1; ++dr) {
            if (df == 0 && dr == 0) continue;
            int32_t nf = f + df;
            int32_t nr = r + dr;
            if (OnBoard(nf, nr) && b[Sq(nf, nr)] == king_piece) return true;
        }
    }

    /* Rook / queen rays. */
    static const int8_t straight[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    uint8_t rook_piece = by == CHESS_WHITE ? 'R' : 'r';
    uint8_t queen_piece = by == CHESS_WHITE ? 'Q' : 'q';
    for (int32_t i = 0; i < 4; ++i) {
        int32_t nf = f + straight[i][0];
        int32_t nr = r + straight[i][1];
        while (OnBoard(nf, nr)) {
            uint8_t p = b[Sq(nf, nr)];
            if (p != 0) {
                if (p == rook_piece || p == queen_piece) return true;
                break;
            }
            nf += straight[i][0];
            nr += straight[i][1];
        }
    }

    /* Bishop / queen rays. */
    static const int8_t diagonal[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    uint8_t bishop_piece = by == CHESS_WHITE ? 'B' : 'b';
    for (int32_t i = 0; i < 4; ++i) {
        int32_t nf = f + diagonal[i][0];
        int32_t nr = r + diagonal[i][1];
        while (OnBoard(nf, nr)) {
            uint8_t p = b[Sq(nf, nr)];
            if (p != 0) {
                if (p == bishop_piece || p == queen_piece) return true;
                break;
            }
            nf += diagonal[i][0];
            nr += diagonal[i][1];
        }
    }
    return false;
}

static int32_t FindKing(const chess_pos* pos, uint8_t side) {
    uint8_t king = side == CHESS_WHITE ? 'K' : 'k';
    for (int32_t i = 0; i < 64; ++i) {
        if (pos->board[i] == king) return i;
    }
    return -1;
}

bool chess_in_check(const chess_pos* pos, uint8_t side) {
    int32_t king = FindKing(pos, side);
    if (king < 0) return false;
    return Attacked(pos, king, side ^ 1);
}

/* ---------------------------------------------------------- generation */

static int32_t PushMove(chess_move* out, int32_t count, int32_t max, int32_t from, int32_t to,
                        uint8_t promo) {
    if (count >= max) return count;
    out[count].from = (uint8_t)from;
    out[count].to = (uint8_t)to;
    out[count].promo = promo;
    return count + 1;
}

static int32_t PushPawnMove(chess_move* out, int32_t count, int32_t max, int32_t from, int32_t to,
                            bool promote) {
    if (!promote) return PushMove(out, count, max, from, to, 0);
    count = PushMove(out, count, max, from, to, 'q');
    count = PushMove(out, count, max, from, to, 'r');
    count = PushMove(out, count, max, from, to, 'b');
    return PushMove(out, count, max, from, to, 'n');
}

static void ApplyUnchecked(chess_pos* pos, const chess_move* move) {
    uint8_t* b = pos->board;
    int32_t from = move->from;
    int32_t to = move->to;
    uint8_t piece = b[from];
    uint8_t captured = b[to];
    bool is_pawn = piece == 'P' || piece == 'p';
    bool capture = captured != 0;

    if (is_pawn && to == pos->ep && captured == 0 && FileOf(from) != FileOf(to)) {
        int32_t ep_pawn = Sq(FileOf(to), RankOf(from));
        b[ep_pawn] = 0;
        capture = true;
    }

    b[to] = piece;
    b[from] = 0;

    if (is_pawn && ((piece == 'P' && RankOf(to) == 7) || (piece == 'p' && RankOf(to) == 0))) {
        uint8_t promo = move->promo != 0 ? move->promo : 'q';
        b[to] = piece == 'P' ? (uint8_t)(promo - 32) : promo;
    }

    if ((piece == 'K' || piece == 'k') && (to - from == 2 || from - to == 2)) {
        if (to == 6) {
            b[5] = b[7];
            b[7] = 0;
        } else if (to == 2) {
            b[3] = b[0];
            b[0] = 0;
        } else if (to == 62) {
            b[61] = b[63];
            b[63] = 0;
        } else if (to == 58) {
            b[59] = b[56];
            b[56] = 0;
        }
    }

    if (piece == 'K') pos->castling &= (uint8_t)~(CASTLE_WK | CASTLE_WQ);
    if (piece == 'k') pos->castling &= (uint8_t)~(CASTLE_BK | CASTLE_BQ);
    if (from == 0 || to == 0) pos->castling &= (uint8_t)~CASTLE_WQ;
    if (from == 7 || to == 7) pos->castling &= (uint8_t)~CASTLE_WK;
    if (from == 56 || to == 56) pos->castling &= (uint8_t)~CASTLE_BQ;
    if (from == 63 || to == 63) pos->castling &= (uint8_t)~CASTLE_BK;

    if (is_pawn && (to - from == 16 || from - to == 16)) {
        pos->ep = (int8_t)((from + to) / 2);
    } else {
        pos->ep = -1;
    }

    if (is_pawn || capture) {
        pos->halfmove = 0;
    } else if (pos->halfmove < 1000) {
        ++pos->halfmove;
    }
    if (pos->side == CHESS_BLACK && pos->fullmove < 999) {
        ++pos->fullmove;
    }
    pos->side ^= 1;
}

static int32_t GeneratePseudo(const chess_pos* pos, chess_move* out, int32_t max) {
    const uint8_t* b = pos->board;
    uint8_t side = pos->side;
    int32_t count = 0;

    for (int32_t from = 0; from < 64 && count < max; ++from) {
        uint8_t piece = b[from];
        if (!OwnPiece(piece, side)) continue;
        int32_t f = FileOf(from);
        int32_t r = RankOf(from);
        uint8_t lower = (uint8_t)(piece | 0x20);

        if (lower == 'p') {
            int32_t dir = side == CHESS_WHITE ? 1 : -1;
            int32_t start_rank = side == CHESS_WHITE ? 1 : 6;
            int32_t last_rank = side == CHESS_WHITE ? 7 : 0;
            int32_t nr = r + dir;
            if (OnBoard(f, nr) && b[Sq(f, nr)] == 0) {
                count = PushPawnMove(out, count, max, from, Sq(f, nr), nr == last_rank);
                int32_t nr2 = r + 2 * dir;
                if (r == start_rank && OnBoard(f, nr2) && b[Sq(f, nr2)] == 0) {
                    count = PushMove(out, count, max, from, Sq(f, nr2), 0);
                }
            }
            for (int32_t df = -1; df <= 1; df += 2) {
                int32_t nf = f + df;
                if (!OnBoard(nf, nr)) continue;
                int32_t to = Sq(nf, nr);
                if (EnemyPiece(b[to], side) || (b[to] == 0 && to == pos->ep)) {
                    count = PushPawnMove(out, count, max, from, to, nr == last_rank);
                }
            }
        } else if (lower == 'n') {
            static const int8_t steps[8][2] = {
                {1, 2}, {2, 1}, {2, -1}, {1, -2}, {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2},
            };
            for (int32_t i = 0; i < 8 && count < max; ++i) {
                int32_t nf = f + steps[i][0];
                int32_t nr = r + steps[i][1];
                if (!OnBoard(nf, nr)) continue;
                uint8_t target = b[Sq(nf, nr)];
                if (!OwnPiece(target, side)) {
                    count = PushMove(out, count, max, from, Sq(nf, nr), 0);
                }
            }
        } else if (lower == 'b' || lower == 'r' || lower == 'q') {
            static const int8_t dirs[8][2] = {
                {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1},
            };
            int32_t first = lower == 'b' ? 4 : 0;
            int32_t last = lower == 'r' ? 3 : 7;
            for (int32_t d = first; d <= last && count < max; ++d) {
                int32_t nf = f + dirs[d][0];
                int32_t nr = r + dirs[d][1];
                while (OnBoard(nf, nr)) {
                    uint8_t target = b[Sq(nf, nr)];
                    if (OwnPiece(target, side)) break;
                    count = PushMove(out, count, max, from, Sq(nf, nr), 0);
                    if (target != 0) break;
                    nf += dirs[d][0];
                    nr += dirs[d][1];
                }
            }
        } else if (lower == 'k') {
            for (int32_t df = -1; df <= 1 && count < max; ++df) {
                for (int32_t dr = -1; dr <= 1 && count < max; ++dr) {
                    if (df == 0 && dr == 0) continue;
                    int32_t nf = f + df;
                    int32_t nr = r + dr;
                    if (!OnBoard(nf, nr)) continue;
                    uint8_t target = b[Sq(nf, nr)];
                    if (!OwnPiece(target, side)) {
                        count = PushMove(out, count, max, from, Sq(nf, nr), 0);
                    }
                }
            }

            if (side == CHESS_WHITE && from == 4) {
                if ((pos->castling & CASTLE_WK) && b[5] == 0 && b[6] == 0 && b[7] == 'R' &&
                    b[4] == 'K' && !Attacked(pos, 4, CHESS_BLACK) && !Attacked(pos, 5, CHESS_BLACK) &&
                    !Attacked(pos, 6, CHESS_BLACK)) {
                    count = PushMove(out, count, max, 4, 6, 0);
                }
                if ((pos->castling & CASTLE_WQ) && b[3] == 0 && b[2] == 0 && b[1] == 0 &&
                    b[0] == 'R' && b[4] == 'K' && !Attacked(pos, 4, CHESS_BLACK) &&
                    !Attacked(pos, 3, CHESS_BLACK) && !Attacked(pos, 2, CHESS_BLACK)) {
                    count = PushMove(out, count, max, 4, 2, 0);
                }
            } else if (side == CHESS_BLACK && from == 60) {
                if ((pos->castling & CASTLE_BK) && b[61] == 0 && b[62] == 0 && b[63] == 'r' &&
                    b[60] == 'k' && !Attacked(pos, 60, CHESS_WHITE) && !Attacked(pos, 61, CHESS_WHITE) &&
                    !Attacked(pos, 62, CHESS_WHITE)) {
                    count = PushMove(out, count, max, 60, 62, 0);
                }
                if ((pos->castling & CASTLE_BQ) && b[59] == 0 && b[58] == 0 && b[57] == 0 &&
                    b[56] == 'r' && b[60] == 'k' && !Attacked(pos, 60, CHESS_WHITE) &&
                    !Attacked(pos, 59, CHESS_WHITE) && !Attacked(pos, 58, CHESS_WHITE)) {
                    count = PushMove(out, count, max, 60, 58, 0);
                }
            }
        }
    }
    return count;
}

static bool LeavesKingSafe(const chess_pos* pos, const chess_move* move) {
    chess_pos copy = *pos;
    ApplyUnchecked(&copy, move);
    int32_t king = FindKing(&copy, pos->side);
    if (king < 0) return false;
    return !Attacked(&copy, king, copy.side);
}

int32_t chess_legal_moves(const chess_pos* pos, chess_move* out, int32_t max) {
    chess_move pseudo[CHESS_MAX_MOVES];
    int32_t count = GeneratePseudo(pos, pseudo, CHESS_MAX_MOVES);
    int32_t kept = 0;
    for (int32_t i = 0; i < count && kept < max; ++i) {
        if (LeavesKingSafe(pos, &pseudo[i])) {
            out[kept++] = pseudo[i];
        }
    }
    return kept;
}

bool chess_legal(const chess_pos* pos, uint8_t from, uint8_t to) {
    chess_move moves[CHESS_MAX_MOVES];
    int32_t count = chess_legal_moves(pos, moves, CHESS_MAX_MOVES);
    for (int32_t i = 0; i < count; ++i) {
        if (moves[i].from == from && moves[i].to == to) return true;
    }
    return false;
}

bool chess_play_uci(chess_pos* pos, const char* uci) {
    if (uci == NULL) return false;
    int32_t from = chess_parse_square(uci);
    int32_t to = chess_parse_square(uci + 2);
    if (from < 0 || to < 0) return false;
    char promo = 0;
    if (uci[4] != '\0') {
        promo = uci[4];
        if (promo >= 'A' && promo <= 'Z') promo = (char)(promo + 32);
        if (promo != 'q' && promo != 'r' && promo != 'b' && promo != 'n') return false;
    }

    chess_move moves[CHESS_MAX_MOVES];
    int32_t count = chess_legal_moves(pos, moves, CHESS_MAX_MOVES);
    int32_t pick = -1;
    for (int32_t i = 0; i < count; ++i) {
        if (moves[i].from != from || moves[i].to != to) continue;
        if (promo != 0) {
            if (moves[i].promo == (uint8_t)promo) {
                pick = i;
                break;
            }
        } else if (moves[i].promo == 0 || moves[i].promo == 'q') {
            pick = i;
            if (moves[i].promo == 0) break;
        }
    }
    if (pick < 0) return false;
    ApplyUnchecked(pos, &moves[pick]);
    return true;
}

bool chess_has_legal_move(chess_pos* pos) {
    chess_move moves[CHESS_MAX_MOVES];
    return chess_legal_moves(pos, moves, CHESS_MAX_MOVES) > 0;
}

bool chess_is_mate(chess_pos* pos) {
    return !chess_has_legal_move(pos) && chess_in_check(pos, pos->side);
}

bool chess_is_stalemate(chess_pos* pos) {
    return !chess_has_legal_move(pos) && !chess_in_check(pos, pos->side);
}

/* ------------------------------------------------------------------ FEN */

static bool NextField(const char** cursor, char* out, int32_t cap) {
    const char* s = *cursor;
    while (*s == ' ') ++s;
    if (*s == '\0') return false;
    int32_t n = 0;
    while (*s != '\0' && *s != ' ') {
        if (n < cap - 1) out[n++] = *s;
        ++s;
    }
    out[n] = '\0';
    *cursor = s;
    return true;
}

static int32_t ParseInt(const char* text, int32_t fallback) {
    if (text == NULL || *text == '\0') return fallback;
    int32_t value = 0;
    for (const char* p = text; *p >= '0' && *p <= '9'; ++p) {
        if (value < 100000) value = value * 10 + (*p - '0');
    }
    return value;
}

bool chess_from_fen(chess_pos* pos, const char* fen) {
    if (pos == NULL || fen == NULL) return false;
    memset(pos, 0, sizeof(*pos));
    pos->ep = -1;
    pos->fullmove = 1;

    const char* cursor = fen;
    char field[96];

    if (!NextField(&cursor, field, sizeof(field))) return false;
    int32_t rank = 7;
    int32_t file = 0;
    for (const char* p = field; *p != '\0'; ++p) {
        char c = *p;
        if (c == '/') {
            if (file != 8 || rank <= 0) return false;
            --rank;
            file = 0;
        } else if (c >= '1' && c <= '8') {
            file += c - '0';
            if (file > 8) return false;
        } else if (strchr("PNBRQKpnbrqk", c) != NULL) {
            if (file > 7 || rank < 0) return false;
            pos->board[Sq(file, rank)] = (uint8_t)c;
            ++file;
        } else {
            return false;
        }
    }
    if (rank != 0 || file != 8) return false;

    if (!NextField(&cursor, field, sizeof(field))) return false;
    if (field[0] == 'w') {
        pos->side = CHESS_WHITE;
    } else if (field[0] == 'b') {
        pos->side = CHESS_BLACK;
    } else {
        return false;
    }

    if (!NextField(&cursor, field, sizeof(field))) return false;
    if (field[0] != '-') {
        for (const char* p = field; *p != '\0'; ++p) {
            if (*p == 'K') pos->castling |= CASTLE_WK;
            if (*p == 'Q') pos->castling |= CASTLE_WQ;
            if (*p == 'k') pos->castling |= CASTLE_BK;
            if (*p == 'q') pos->castling |= CASTLE_BQ;
        }
    }

    if (!NextField(&cursor, field, sizeof(field))) return false;
    if (field[0] != '-') {
        int32_t ep = chess_parse_square(field);
        if (ep < 0) return false;
        pos->ep = (int8_t)ep;
    }

    if (NextField(&cursor, field, sizeof(field))) {
        pos->halfmove = (uint16_t)ParseInt(field, 0);
    }
    if (NextField(&cursor, field, sizeof(field))) {
        int32_t full = ParseInt(field, 1);
        pos->fullmove = (uint16_t)(full > 0 ? full : 1);
    }

    /* A position with a missing or doubled king cannot be played. */
    int32_t white_kings = 0;
    int32_t black_kings = 0;
    for (int32_t i = 0; i < 64; ++i) {
        if (pos->board[i] == 'K') ++white_kings;
        if (pos->board[i] == 'k') ++black_kings;
        if (pos->board[i] == 'P' && RankOf(i) == 0) return false;
        if (pos->board[i] == 'p' && RankOf(i) == 7) return false;
    }
    return white_kings == 1 && black_kings == 1;
}

static bool AppendChar(char* out, int32_t* at, int32_t cap, char c) {
    if (*at >= cap - 1) return false;
    out[(*at)++] = c;
    out[*at] = '\0';
    return true;
}

bool chess_to_fen(const chess_pos* pos, char* out, int32_t cap) {
    if (pos == NULL || out == NULL || cap < 8) return false;
    int32_t at = 0;
    out[0] = '\0';
    for (int32_t rank = 7; rank >= 0; --rank) {
        int32_t empty = 0;
        for (int32_t file = 0; file < 8; ++file) {
            uint8_t piece = pos->board[Sq(file, rank)];
            if (piece == 0) {
                ++empty;
                continue;
            }
            if (empty > 0) {
                if (!AppendChar(out, &at, cap, (char)('0' + empty))) return false;
                empty = 0;
            }
            if (!AppendChar(out, &at, cap, (char)piece)) return false;
        }
        if (empty > 0 && !AppendChar(out, &at, cap, (char)('0' + empty))) return false;
        if (rank > 0 && !AppendChar(out, &at, cap, '/')) return false;
    }
    if (!AppendChar(out, &at, cap, ' ')) return false;
    if (!AppendChar(out, &at, cap, pos->side == CHESS_WHITE ? 'w' : 'b')) return false;
    if (!AppendChar(out, &at, cap, ' ')) return false;
    if (pos->castling == 0) {
        if (!AppendChar(out, &at, cap, '-')) return false;
    } else {
        if (pos->castling & CASTLE_WK) {
            if (!AppendChar(out, &at, cap, 'K')) return false;
        }
        if (pos->castling & CASTLE_WQ) {
            if (!AppendChar(out, &at, cap, 'Q')) return false;
        }
        if (pos->castling & CASTLE_BK) {
            if (!AppendChar(out, &at, cap, 'k')) return false;
        }
        if (pos->castling & CASTLE_BQ) {
            if (!AppendChar(out, &at, cap, 'q')) return false;
        }
    }
    if (!AppendChar(out, &at, cap, ' ')) return false;
    if (pos->ep < 0) {
        if (!AppendChar(out, &at, cap, '-')) return false;
    } else {
        char ep[3];
        chess_square_name(pos->ep, ep);
        if (!AppendChar(out, &at, cap, ep[0])) return false;
        if (!AppendChar(out, &at, cap, ep[1])) return false;
    }
    if (!AppendChar(out, &at, cap, ' ')) return false;

    char digits[6];
    int32_t n = 0;
    uint32_t value = pos->halfmove;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value > 0 && n < 5);
    while (n > 0) {
        if (!AppendChar(out, &at, cap, digits[--n])) return false;
    }
    if (!AppendChar(out, &at, cap, ' ')) return false;

    n = 0;
    value = pos->fullmove;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value > 0 && n < 5);
    while (n > 0) {
        if (!AppendChar(out, &at, cap, digits[--n])) return false;
    }
    return true;
}
