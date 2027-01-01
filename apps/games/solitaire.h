/*
 * Deterministic Klondike Solitaire engine for the Mos games app.
 *
 * Standard 7-column Klondike, draw one card at a time, unlimited stock
 * recycling. All rules live here with no host calls: the UI asks what can be
 * selected, where a run may go, and applies one move per tap.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SOLITAIRE_SUITS 4
#define SOLITAIRE_RANKS 13
#define SOLITAIRE_COLS 7
#define SOLITAIRE_MAX_PILE 52

typedef struct {
    uint8_t suit; /* 0 spades, 1 hearts, 2 clubs, 3 diamonds */
    uint8_t rank; /* 1 ace .. 13 king */
    bool face_up;
} solitaire_card;

typedef struct {
    solitaire_card tableau[SOLITAIRE_COLS][SOLITAIRE_MAX_PILE];
    uint8_t tableau_len[SOLITAIRE_COLS];
    solitaire_card stock[52];
    uint8_t stock_len;
    solitaire_card waste[52];
    uint8_t waste_len;
    uint8_t foundation[SOLITAIRE_SUITS]; /* top rank on each suit, 0..13 */
    int32_t moves;
} solitaire_game;

/* Deterministic deal: same seed always produces the same layout. */
void SolitaireInit(solitaire_game* game, uint32_t seed);

/* Draw from stock to waste, or recycle waste into stock when stock is empty. */
bool SolitaireDraw(solitaire_game* game);

/* True for red suits (hearts and diamonds). */
bool SolitaireIsRed(const solitaire_card* card);

/* First card of the movable descending/alternating run containing card_index;
 * -1 when that card is face down or does not start a valid run. */
int32_t SolitaireRunStart(const solitaire_game* game, int32_t pile, int32_t card_index);

bool SolitaireCanDropTableau(const solitaire_game* game, const solitaire_card* card,
                             int32_t dst_pile);
bool SolitaireCanDropFoundation(const solitaire_game* game, const solitaire_card* card);

bool SolitaireMoveTableauToTableau(solitaire_game* game, int32_t src_pile, int32_t card_index,
                                   int32_t dst_pile);
bool SolitaireMoveTableauToFoundation(solitaire_game* game, int32_t src_pile);
bool SolitaireMoveWasteToTableau(solitaire_game* game, int32_t dst_pile);
bool SolitaireMoveWasteToFoundation(solitaire_game* game);
bool SolitaireMoveFoundationToTableau(solitaire_game* game, int32_t suit, int32_t dst_pile);

/* All 52 cards are on the foundations. */
bool SolitaireWon(const solitaire_game* game);
