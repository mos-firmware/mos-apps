/* Dot Chase engine — see chase.h. */
#include "chase.h"

#include <string.h>

/* Symmetric 15x17 maze; 'P' is the player start, 'o' a power pellet. */
static const char* const kMaze[CHASE_ROWS] = {
    "###############",
    "#o....#.#....o#",
    "#.###.#.#.###.#",
    "#.............#",
    "#.#.###.#.###.#",
    "#.....#.#.....#",
    "###.#.....#.###",
    "#..#.......#..#",
    "#.###.. ..###.#",
    "#.#.#.. ..#.#.#",
    "#.....#.#.....#",
    "###.#.#.#.#.###",
    "#..#.......#..#",
    "#.###.#.#.###.#",
    "#......P......#",
    "#o....#.#....o#",
    "###############",
};

static const int32_t kGhostHomeX[CHASE_GHOSTS] = {5, 6, 8, 9};
static const int32_t kGhostHomeY[CHASE_GHOSTS] = {8, 8, 8, 8};

static uint32_t NextRandom(chase_game* game) {
    uint32_t x = game->rng;
    if (x == 0) x = 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    game->rng = x;
    return x;
}

static int32_t PowerMoves(const chase_game* game) {
    int32_t moves = 26 - (game->level - 1) * 4;
    if (moves < 8) moves = 8;
    return moves;
}

static void LoadMap(chase_game* game) {
    game->dots_left = 0;
    game->start_x = CHASE_COLS / 2;
    game->start_y = CHASE_ROWS - 3;
    for (int32_t y = 0; y < CHASE_ROWS; ++y) {
        for (int32_t x = 0; x < CHASE_COLS; ++x) {
            const char ch = kMaze[y][x];
            game->walls[y][x] = ch == '#' ? 1 : 0;
            if (ch == '.') {
                game->dots[y][x] = 1;
                game->dots_left++;
            } else if (ch == 'o') {
                game->dots[y][x] = 2;
                game->dots_left++;
            } else {
                game->dots[y][x] = 0;
            }
            if (ch == 'P') {
                game->start_x = x;
                game->start_y = y;
            }
        }
    }
}

static void ResetActors(chase_game* game) {
    game->player_x = game->start_x;
    game->player_y = game->start_y;
    game->dir_x = 0;
    game->dir_y = 0;
    game->fright = 0;
    for (int32_t i = 0; i < CHASE_GHOSTS; ++i) {
        chase_ghost* gh = &game->ghosts[i];
        gh->slot = i;
        gh->home_x = kGhostHomeX[i];
        gh->home_y = kGhostHomeY[i];
        gh->x = gh->home_x;
        gh->y = gh->home_y;
        gh->dx = 0;
        gh->dy = 0;
        gh->eaten = false;
    }
}

void ChaseInit(chase_game* game, uint32_t seed) {
    memset(game, 0, sizeof(*game));
    game->rng = seed != 0 ? seed : 0x9E3779B9u;
    game->level = 1;
    game->lives = CHASE_START_LIVES;
    game->score = 0;
    game->alive = true;
    game->cleared = false;
    LoadMap(game);
    ResetActors(game);
}

void ChaseNextLevel(chase_game* game) {
    if (game == NULL) return;
    game->level++;
    game->cleared = false;
    game->alive = game->lives > 0;
    LoadMap(game);
    ResetActors(game);
}

static bool Walkable(const chase_game* game, int32_t x, int32_t y) {
    if (x < 0 || x >= CHASE_COLS || y < 0 || y >= CHASE_ROWS) return false;
    return game->walls[y][x] == 0;
}

static int32_t GhostPeriod(const chase_game* game, int32_t slot) {
    if (slot < 2) return 1;
    if (slot == 2 && game->level >= 2) return 1;
    return 2;
}

static void GhostMove(chase_game* game, chase_ghost* gh) {
    static const int32_t dxs[4] = {0, -1, 0, 1};
    static const int32_t dys[4] = {-1, 0, 1, 0};
    int32_t cx[4];
    int32_t cy[4];
    int32_t cdx[4];
    int32_t cdy[4];
    int32_t count = 0;

    for (int32_t pass = 0; pass < 2 && count == 0; ++pass) {
        for (int32_t i = 0; i < 4; ++i) {
            const int32_t dx = dxs[i];
            const int32_t dy = dys[i];
            const int32_t nx = gh->x + dx;
            const int32_t ny = gh->y + dy;
            if (!Walkable(game, nx, ny)) continue;
            const bool reverse =
                (gh->dx != 0 || gh->dy != 0) && dx == -gh->dx && dy == -gh->dy;
            if (pass == 0 && reverse) continue;
            cx[count] = nx;
            cy[count] = ny;
            cdx[count] = dx;
            cdy[count] = dy;
            count++;
        }
    }
    if (count == 0) return;

    int32_t pick = 0;
    const bool frightened = game->fright > 0 && !gh->eaten;
    if (gh->eaten) {
        int32_t best = 1 << 30;
        for (int32_t i = 0; i < count; ++i) {
            const int32_t ddx = cx[i] - gh->home_x;
            const int32_t ddy = cy[i] - gh->home_y;
            const int32_t dist = (ddx < 0 ? -ddx : ddx) + (ddy < 0 ? -ddy : ddy);
            if (dist < best) {
                best = dist;
                pick = i;
            }
        }
    } else if (frightened) {
        pick = (int32_t)(NextRandom(game) % (uint32_t)count);
    } else {
        int32_t tx = game->player_x;
        int32_t ty = game->player_y;
        if (gh->slot == 1) {
            tx += game->dir_x * 2;
            ty += game->dir_y * 2;
        } else if (gh->slot == 2) {
            tx = 1;
            ty = 1;
        } else if (gh->slot == 3) {
            tx = CHASE_COLS - 2;
            ty = CHASE_ROWS - 2;
        }
        int32_t best = 1 << 30;
        for (int32_t i = 0; i < count; ++i) {
            const int32_t ddx = cx[i] - tx;
            const int32_t ddy = cy[i] - ty;
            const int32_t dist = (ddx < 0 ? -ddx : ddx) + (ddy < 0 ? -ddy : ddy);
            if (dist < best) {
                best = dist;
                pick = i;
            }
        }
    }
    gh->x = cx[pick];
    gh->y = cy[pick];
    gh->dx = cdx[pick];
    gh->dy = cdy[pick];
}

/* Returns 0 none, 1 life lost and actors reset, 2 game over. */
static int32_t ResolveGhostCollisions(chase_game* game, int32_t* evt) {
    for (int32_t i = 0; i < CHASE_GHOSTS; ++i) {
        chase_ghost* gh = &game->ghosts[i];
        if (gh->eaten) continue;
        if (gh->x != game->player_x || gh->y != game->player_y) continue;
        if (game->fright > 0) {
            gh->eaten = true;
            game->score += 200;
            *evt |= CHASE_EVT_GHOST;
        } else {
            game->lives--;
            *evt |= CHASE_EVT_HIT;
            if (game->lives <= 0) {
                game->lives = 0;
                game->alive = false;
                return 2;
            }
            ResetActors(game);
            return 1;
        }
    }
    return 0;
}

/* Ghosts take their beat after the player has (or has not) moved. */
static int32_t AdvanceGhosts(chase_game* game, int32_t evt) {
    int32_t hit = ResolveGhostCollisions(game, &evt);
    if (hit == 2) return evt | CHASE_EVT_OVER;
    if (hit == 1) return evt;

    for (int32_t i = 0; i < CHASE_GHOSTS; ++i) {
        chase_ghost* gh = &game->ghosts[i];
        if (gh->eaten || (game->ticks % GhostPeriod(game, i)) == 0) {
            GhostMove(game, gh);
            if (gh->eaten && gh->x == gh->home_x && gh->y == gh->home_y) {
                gh->eaten = false;
            }
        }
    }

    hit = ResolveGhostCollisions(game, &evt);
    if (hit == 2) return evt | CHASE_EVT_OVER;
    if (hit == 1) return evt;
    if (game->fright > 0) game->fright--;
    return evt;
}

static int32_t MovePlayer(chase_game* game, int32_t dx, int32_t dy) {
    const int32_t nx = game->player_x + dx;
    const int32_t ny = game->player_y + dy;
    game->player_x = nx;
    game->player_y = ny;
    game->dir_x = dx;
    game->dir_y = dy;
    game->ticks++;

    int32_t evt = CHASE_EVT_MOVED;
    const uint8_t dot = game->dots[ny][nx];
    if (dot != 0) {
        game->dots[ny][nx] = 0;
        game->dots_left--;
        if (dot == 2) {
            game->score += 50;
            game->fright = PowerMoves(game);
            evt |= CHASE_EVT_POWER;
        } else {
            game->score += 10;
            evt |= CHASE_EVT_ATE;
        }
        if (game->dots_left <= 0) {
            game->cleared = true;
            return evt | CHASE_EVT_CLEAR;
        }
    }
    return AdvanceGhosts(game, evt);
}

static void Cardinal(int32_t* dx, int32_t* dy) {
    if (*dx != 0) {
        *dx = *dx > 0 ? 1 : -1;
        *dy = 0;
    } else if (*dy != 0) {
        *dy = *dy > 0 ? 1 : -1;
    }
}

int32_t ChaseMove(chase_game* game, int32_t dx, int32_t dy) {
    if (game == NULL || !game->alive || game->cleared) return 0;
    Cardinal(&dx, &dy);
    if (dx == 0 && dy == 0) return 0;
    if (!Walkable(game, game->player_x + dx, game->player_y + dy)) return 0;
    return MovePlayer(game, dx, dy);
}

int32_t ChaseStep(chase_game* game, int32_t want_dx, int32_t want_dy) {
    if (game == NULL || !game->alive || game->cleared) return 0;
    Cardinal(&want_dx, &want_dy);
    if ((want_dx != 0 || want_dy != 0) &&
        Walkable(game, game->player_x + want_dx, game->player_y + want_dy)) {
        return MovePlayer(game, want_dx, want_dy);
    }
    if ((game->dir_x != 0 || game->dir_y != 0) &&
        Walkable(game, game->player_x + game->dir_x, game->player_y + game->dir_y)) {
        return MovePlayer(game, game->dir_x, game->dir_y);
    }
    /* Blocked: the player waits at the wall, the ghosts keep coming. */
    game->ticks++;
    return AdvanceGhosts(game, 0);
}
