/*
 * Deterministic Klondike Solitaire engine — see solitaire.h.
 *
 * The stock top is the last used element, the waste top is the last element.
 * Tableau piles run bottom (index 0) to top (len - 1). A face-down card left
 * exposed by a move flips face up automatically.
 */
#include "solitaire.h"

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

static void FlipExposed(solitaire_game* game, int32_t pile) {
    const int32_t len = (int32_t)game->tableau_len[pile];
    if (len <= 0) return;
    solitaire_card* top = &game->tableau[pile][len - 1];
    if (!top->face_up) top->face_up = true;
}

bool SolitaireIsRed(const solitaire_card* card) {
    if (card == NULL) return false;
    return card->suit == 1 || card->suit == 3;
}

void SolitaireInit(solitaire_game* game, uint32_t seed) {
    memset(game, 0, sizeof(*game));
    if (seed == 0) seed = 0x9E3779B9u;
    uint32_t rng = seed;
    solitaire_card deck[52];
    int32_t n = 0;
    for (int32_t suit = 0; suit < SOLITAIRE_SUITS; ++suit) {
        for (int32_t rank = 1; rank <= SOLITAIRE_RANKS; ++rank) {
            deck[n].suit = (uint8_t)suit;
            deck[n].rank = (uint8_t)rank;
            deck[n].face_up = false;
            ++n;
        }
    }
    for (int32_t i = n - 1; i > 0; --i) {
        const int32_t j = (int32_t)(NextRandom(&rng) % (uint32_t)(i + 1));
        const solitaire_card swap = deck[i];
        deck[i] = deck[j];
        deck[j] = swap;
    }

    int32_t at = 0;
    for (int32_t row = 0; row < SOLITAIRE_COLS; ++row) {
        for (int32_t pile = row; pile < SOLITAIRE_COLS; ++pile) {
            const int32_t len = (int32_t)game->tableau_len[pile];
            game->tableau[pile][len] = deck[at++];
            game->tableau[pile][len].face_up = false;
            game->tableau_len[pile] = (uint8_t)(len + 1);
        }
    }
    for (int32_t pile = 0; pile < SOLITAIRE_COLS; ++pile) {
        FlipExposed(game, pile);
    }
    while (at < 52) {
        game->stock[game->stock_len++] = deck[at++];
    }
}

bool SolitaireDraw(solitaire_game* game) {
    if (game->stock_len > 0) {
        solitaire_card card = game->stock[--game->stock_len];
        card.face_up = true;
        game->waste[game->waste_len++] = card;
        ++game->moves;
        return true;
    }
    if (game->waste_len == 0) return false;
    const int32_t count = (int32_t)game->waste_len;
    for (int32_t i = 0; i < count; ++i) {
        solitaire_card card = game->waste[count - 1 - i];
        card.face_up = false;
        game->stock[i] = card;
    }
    game->stock_len = (uint8_t)count;
    game->waste_len = 0;
    ++game->moves;
    return true;
}

int32_t SolitaireRunStart(const solitaire_game* game, int32_t pile, int32_t card_index) {
    if (pile < 0 || pile >= SOLITAIRE_COLS) return -1;
    const int32_t len = (int32_t)game->tableau_len[pile];
    if (card_index < 0 || card_index >= len) return -1;
    const solitaire_card* first = &game->tableau[pile][card_index];
    if (!first->face_up) return -1;
    for (int32_t i = card_index; i + 1 < len; ++i) {
        const solitaire_card* a = &game->tableau[pile][i];
        const solitaire_card* b = &game->tableau[pile][i + 1];
        if (!b->face_up) return -1;
        if (a->rank != b->rank + 1) return -1;
        if (SolitaireIsRed(a) == SolitaireIsRed(b)) return -1;
    }
    return card_index;
}

bool SolitaireCanDropTableau(const solitaire_game* game, const solitaire_card* card,
                             int32_t dst_pile) {
    if (card == NULL || dst_pile < 0 || dst_pile >= SOLITAIRE_COLS) return false;
    if (card->rank < 1 || card->rank > SOLITAIRE_RANKS) return false;
    const int32_t len = (int32_t)game->tableau_len[dst_pile];
    if (len == 0) return card->rank == SOLITAIRE_RANKS;
    const solitaire_card* top = &game->tableau[dst_pile][len - 1];
    if (!top->face_up) return false;
    if (top->rank != card->rank + 1) return false;
    return SolitaireIsRed(top) != SolitaireIsRed(card);
}

bool SolitaireCanDropFoundation(const solitaire_game* game, const solitaire_card* card) {
    if (card == NULL || card->suit >= SOLITAIRE_SUITS) return false;
    if (card->rank < 1 || card->rank > SOLITAIRE_RANKS) return false;
    return card->rank == game->foundation[card->suit] + 1;
}

bool SolitaireMoveTableauToTableau(solitaire_game* game, int32_t src_pile, int32_t card_index,
                                   int32_t dst_pile) {
    if (src_pile < 0 || src_pile >= SOLITAIRE_COLS) return false;
    if (dst_pile < 0 || dst_pile >= SOLITAIRE_COLS || src_pile == dst_pile) return false;
    if (SolitaireRunStart(game, src_pile, card_index) != card_index) return false;
    const int32_t src_len = (int32_t)game->tableau_len[src_pile];
    const int32_t dst_len = (int32_t)game->tableau_len[dst_pile];
    const int32_t run_len = src_len - card_index;
    if (dst_len + run_len > SOLITAIRE_MAX_PILE) return false;
    const solitaire_card* card = &game->tableau[src_pile][card_index];
    if (!SolitaireCanDropTableau(game, card, dst_pile)) return false;
    for (int32_t i = 0; i < run_len; ++i) {
        game->tableau[dst_pile][dst_len + i] = game->tableau[src_pile][card_index + i];
    }
    game->tableau_len[dst_pile] = (uint8_t)(dst_len + run_len);
    game->tableau_len[src_pile] = (uint8_t)card_index;
    FlipExposed(game, src_pile);
    ++game->moves;
    return true;
}

bool SolitaireMoveTableauToFoundation(solitaire_game* game, int32_t src_pile) {
    if (src_pile < 0 || src_pile >= SOLITAIRE_COLS) return false;
    const int32_t len = (int32_t)game->tableau_len[src_pile];
    if (len <= 0) return false;
    const solitaire_card card = game->tableau[src_pile][len - 1];
    if (!card.face_up || !SolitaireCanDropFoundation(game, &card)) return false;
    game->foundation[card.suit] = card.rank;
    game->tableau_len[src_pile] = (uint8_t)(len - 1);
    FlipExposed(game, src_pile);
    ++game->moves;
    return true;
}

bool SolitaireMoveWasteToTableau(solitaire_game* game, int32_t dst_pile) {
    if (game->waste_len == 0) return false;
    const solitaire_card card = game->waste[game->waste_len - 1];
    if (!SolitaireCanDropTableau(game, &card, dst_pile)) return false;
    const int32_t dst_len = (int32_t)game->tableau_len[dst_pile];
    if (dst_len >= SOLITAIRE_MAX_PILE) return false;
    game->tableau[dst_pile][dst_len] = card;
    game->tableau_len[dst_pile] = (uint8_t)(dst_len + 1);
    --game->waste_len;
    ++game->moves;
    return true;
}

bool SolitaireMoveWasteToFoundation(solitaire_game* game) {
    if (game->waste_len == 0) return false;
    const solitaire_card card = game->waste[game->waste_len - 1];
    if (!card.face_up || !SolitaireCanDropFoundation(game, &card)) return false;
    game->foundation[card.suit] = card.rank;
    --game->waste_len;
    ++game->moves;
    return true;
}

bool SolitaireMoveFoundationToTableau(solitaire_game* game, int32_t suit, int32_t dst_pile) {
    if (suit < 0 || suit >= SOLITAIRE_SUITS) return false;
    if (game->foundation[suit] == 0) return false;
    solitaire_card card;
    card.suit = (uint8_t)suit;
    card.rank = game->foundation[suit];
    card.face_up = true;
    if (!SolitaireCanDropTableau(game, &card, dst_pile)) return false;
    const int32_t dst_len = (int32_t)game->tableau_len[dst_pile];
    if (dst_len >= SOLITAIRE_MAX_PILE) return false;
    --game->foundation[suit];
    game->tableau[dst_pile][dst_len] = card;
    game->tableau_len[dst_pile] = (uint8_t)(dst_len + 1);
    ++game->moves;
    return true;
}

bool SolitaireWon(const solitaire_game* game) {
    for (int32_t suit = 0; suit < SOLITAIRE_SUITS; ++suit) {
        if (game->foundation[suit] != SOLITAIRE_RANKS) return false;
    }
    return true;
}
