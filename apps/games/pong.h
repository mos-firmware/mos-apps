/*
 * Turn-based Pong engine for the Mos games app.
 *
 * The court is a 16x10 cell grid. Every tick moves the ball one cell (with
 * top/bottom bounces and paddle bounces) and gives the CPU paddle one move
 * every other tick. The UI above this decides what triggers a tick: the
 * app's game clock, or one tick per input when the host has no tasks.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PONG_COLS 16
#define PONG_ROWS 10
#define PONG_PADDLE_LEN 3
#define PONG_WIN_SCORE 5

typedef enum {
    PONG_EVENT_MOVED = 0,
    PONG_EVENT_PLAYER_HIT,
    PONG_EVENT_CPU_HIT,
    PONG_EVENT_PLAYER_POINT, /* CPU missed: player scores */
    PONG_EVENT_CPU_POINT,    /* player missed: CPU scores */
    PONG_EVENT_PLAYER_WON,
    PONG_EVENT_CPU_WON,
} pong_event_t;

typedef struct {
    int32_t player_y; /* top row of the player paddle (column 0) */
    int32_t cpu_y;    /* top row of the CPU paddle (column PONG_COLS-1) */
    int32_t ball_x;
    int32_t ball_y;
    int32_t dx;
    int32_t dy;
    int32_t player_score;
    int32_t cpu_score;
    int32_t win_score;
    int32_t ticks;
    int32_t serve_dir;
    bool over;
    int32_t winner; /* 0 none, 1 player, 2 cpu */
    uint32_t rng;
} pong_game;

void PongInit(pong_game* game, uint32_t seed);

/* Move the player paddle by delta (-1 up, +1 down); clamped to the court. */
bool PongMovePaddle(pong_game* game, int32_t delta);

/* Advance the ball and CPU one tick. */
pong_event_t PongTick(pong_game* game);
