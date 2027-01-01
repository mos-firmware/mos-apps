/* Turn-based Pong engine — see pong.h. */
#include "pong.h"

#include <string.h>

static uint32_t NextRandom(pong_game* game) {
    uint32_t x = game->rng;
    if (x == 0) x = 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    game->rng = x;
    return x;
}

static void Serve(pong_game* game) {
    game->ball_x = PONG_COLS / 2;
    game->ball_y = PONG_ROWS / 2;
    game->dx = game->serve_dir;
    game->dy = (NextRandom(game) & 1u) ? 1 : -1;
}

void PongInit(pong_game* game, uint32_t seed) {
    memset(game, 0, sizeof(*game));
    game->rng = seed != 0 ? seed : 0x9E3779B9u;
    game->player_y = (PONG_ROWS - PONG_PADDLE_LEN) / 2;
    game->cpu_y = (PONG_ROWS - PONG_PADDLE_LEN) / 2;
    game->win_score = PONG_WIN_SCORE;
    game->serve_dir = -1; /* first serve comes to the player */
    game->over = false;
    game->winner = 0;
    Serve(game);
}

bool PongMovePaddle(pong_game* game, int32_t delta) {
    if (game == NULL || game->over || delta == 0) return false;
    int32_t y = game->player_y + delta;
    if (y < 0) y = 0;
    if (y > PONG_ROWS - PONG_PADDLE_LEN) y = PONG_ROWS - PONG_PADDLE_LEN;
    if (y == game->player_y) return false;
    game->player_y = y;
    return true;
}

static int32_t ClampSpin(int32_t offset) {
    if (offset < -1) return -1;
    if (offset > 1) return 1;
    return offset;
}

static pong_event_t ScorePoint(pong_game* game, bool player_scored) {
    if (player_scored) {
        game->player_score++;
        if (game->player_score >= game->win_score) {
            game->over = true;
            game->winner = 1;
            return PONG_EVENT_PLAYER_WON;
        }
    } else {
        game->cpu_score++;
        if (game->cpu_score >= game->win_score) {
            game->over = true;
            game->winner = 2;
            return PONG_EVENT_CPU_WON;
        }
    }
    game->serve_dir = -game->serve_dir;
    Serve(game);
    return player_scored ? PONG_EVENT_PLAYER_POINT : PONG_EVENT_CPU_POINT;
}

pong_event_t PongTick(pong_game* game) {
    if (game == NULL || game->over) return PONG_EVENT_MOVED;
    game->ticks++;

    /* The CPU paddle catches up one row every other tick. */
    if ((game->ticks % 2) == 0) {
        const int32_t center = game->cpu_y + PONG_PADDLE_LEN / 2;
        if (center < game->ball_y) {
            if (game->cpu_y < PONG_ROWS - PONG_PADDLE_LEN) game->cpu_y++;
        } else if (center > game->ball_y) {
            if (game->cpu_y > 0) game->cpu_y--;
        }
    }

    int32_t nx = game->ball_x + game->dx;
    int32_t ny = game->ball_y + game->dy;

    if (ny < 0) {
        game->dy = -game->dy;
        ny = -ny;
    } else if (ny >= PONG_ROWS) {
        game->dy = -game->dy;
        ny = PONG_ROWS - 1 - (ny - (PONG_ROWS - 1));
        if (ny < 0) ny = 0;
    }

    if (game->dx < 0) {
        if (nx <= 0) {
            if (ny >= game->player_y && ny < game->player_y + PONG_PADDLE_LEN) {
                game->dx = 1;
                nx = 1;
                game->dy = ClampSpin(ny - (game->player_y + PONG_PADDLE_LEN / 2));
                game->ball_x = nx;
                game->ball_y = ny;
                return PONG_EVENT_PLAYER_HIT;
            }
            return ScorePoint(game, false);
        }
    } else if (game->dx > 0) {
        if (nx >= PONG_COLS - 1) {
            if (ny >= game->cpu_y && ny < game->cpu_y + PONG_PADDLE_LEN) {
                game->dx = -1;
                nx = PONG_COLS - 2;
                game->dy = ClampSpin(ny - (game->cpu_y + PONG_PADDLE_LEN / 2));
                game->ball_x = nx;
                game->ball_y = ny;
                return PONG_EVENT_CPU_HIT;
            }
            return ScorePoint(game, true);
        }
    }

    game->ball_x = nx;
    game->ball_y = ny;
    if (game->ball_x < 1) game->ball_x = 1;
    if (game->ball_x > PONG_COLS - 2) game->ball_x = PONG_COLS - 2;
    return PONG_EVENT_MOVED;
}
