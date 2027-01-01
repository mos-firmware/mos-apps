/* Star Swarm engine — see swarm.h. */
#include "swarm.h"

#include <string.h>

static uint32_t NextRandom(swarm_game* game) {
    uint32_t x = game->rng;
    if (x == 0) x = 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    game->rng = x;
    return x;
}

static int32_t BaseX(int32_t slot) {
    return 3 + (slot % SWARM_ENEMY_COLS) * 2;
}

static int32_t BaseY(int32_t slot) {
    return 2 + (slot / SWARM_ENEMY_COLS) * 2;
}

static int32_t EnemyPoints(int32_t slot) {
    const int32_t row = slot / SWARM_ENEMY_COLS;
    if (row == 0) return 30;
    if (row == 1) return 20;
    return 10;
}

static void SyncOne(swarm_game* game, swarm_enemy* enemy) {
    enemy->x = BaseX(enemy->slot) + game->form_x;
    enemy->y = BaseY(enemy->slot) + game->drop;
}

static void SyncFormation(swarm_game* game) {
    for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
        swarm_enemy* enemy = &game->enemies[i];
        if (enemy->alive && !enemy->diving) SyncOne(game, enemy);
    }
}

static void ClearEnemyBullets(swarm_game* game) {
    for (int32_t i = 0; i < SWARM_MAX_BULLETS; ++i) {
        game->enemy_bullets[i].alive = false;
    }
}

static void StartWave(swarm_game* game) {
    for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
        swarm_enemy* enemy = &game->enemies[i];
        enemy->slot = i;
        enemy->alive = true;
        enemy->diving = false;
    }
    game->form_x = 0;
    game->form_dir = 1;
    game->drop = 0;
    game->sway_period = game->wave >= 3 ? 2 : (game->wave == 2 ? 3 : 4);
    game->sway_count = game->sway_period;
    game->fire_countdown = 4;
    game->dive_countdown = 9;
    game->enemy_alive = SWARM_ENEMIES;
    game->player_x = SWARM_COLS / 2;
    game->player_y = SWARM_PLAYER_Y;
    game->player_bullet = false;
    game->ticks = 0;
    game->cleared = false;
    ClearEnemyBullets(game);
    SyncFormation(game);
}

void SwarmInit(swarm_game* game, uint32_t seed) {
    memset(game, 0, sizeof(*game));
    game->rng = seed != 0 ? seed : 0x9E3779B9u;
    game->lives = SWARM_LIVES;
    game->score = 0;
    game->wave = 1;
    game->alive = true;
    game->over = false;
    StartWave(game);
}

void SwarmNextWave(swarm_game* game) {
    if (game == NULL) return;
    game->wave++;
    game->alive = true;
    game->over = false;
    StartWave(game);
}

static bool LoseLife(swarm_game* game) {
    game->lives--;
    ClearEnemyBullets(game);
    if (game->lives <= 0) {
        game->lives = 0;
        game->alive = false;
        game->over = true;
        return true;
    }
    return false;
}

static void StepWorld(swarm_game* game) {
    if (!game->alive || game->cleared) return;
    game->ticks++;

    /* Player shot moves up and checks hits. */
    if (game->player_bullet) {
        game->player_bullet_y--;
        if (game->player_bullet_y < 0) {
            game->player_bullet = false;
        } else {
            for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
                swarm_enemy* enemy = &game->enemies[i];
                if (!enemy->alive) continue;
                if (enemy->x == game->player_bullet_x &&
                    enemy->y == game->player_bullet_y) {
                    enemy->alive = false;
                    game->enemy_alive--;
                    game->score += EnemyPoints(enemy->slot) + (enemy->diving ? 20 : 0);
                    game->player_bullet = false;
                    if (game->enemy_alive <= 0) {
                        game->cleared = true;
                        game->score += 100;
                        ClearEnemyBullets(game);
                        return;
                    }
                    break;
                }
            }
        }
    }

    /* Enemy bullets fall; any hit costs one life and clears the volley. */
    bool hit = false;
    for (int32_t i = 0; i < SWARM_MAX_BULLETS; ++i) {
        swarm_bullet* bullet = &game->enemy_bullets[i];
        if (!bullet->alive) continue;
        bullet->y++;
        if (bullet->y >= SWARM_ROWS) {
            bullet->alive = false;
            continue;
        }
        if (bullet->x == game->player_x && bullet->y == game->player_y) {
            bullet->alive = false;
            hit = true;
        }
    }
    if (hit) {
        LoseLife(game);
        return;
    }

    /* Diving enemies move toward the player's column while descending. */
    for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
        swarm_enemy* enemy = &game->enemies[i];
        if (!enemy->alive || !enemy->diving) continue;
        if (enemy->x < game->player_x) {
            enemy->x++;
        } else if (enemy->x > game->player_x) {
            enemy->x--;
        }
        enemy->y++;
        if (enemy->x == game->player_x && enemy->y == game->player_y) {
            enemy->diving = false;
            SyncOne(game, enemy);
            if (LoseLife(game)) return;
            return;
        }
        if (enemy->y >= SWARM_ROWS - 1) {
            enemy->diving = false;
            SyncOne(game, enemy);
        }
    }

    /* Formation sways; at the edge it reverses and drops a row. */
    game->sway_count--;
    if (game->sway_count <= 0) {
        game->sway_count = game->sway_period;
        const int32_t next = game->form_x + game->form_dir;
        if (next < SWARM_FORM_MIN_X || next > SWARM_FORM_MAX_X) {
            game->form_dir = -game->form_dir;
            game->drop++;
        } else {
            game->form_x = next;
        }
        SyncFormation(game);
        for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
            swarm_enemy* enemy = &game->enemies[i];
            if (!enemy->alive || enemy->diving) continue;
            if (enemy->y >= SWARM_PLAYER_Y - 1) {
                game->lives = 0;
                game->alive = false;
                game->over = true;
                return;
            }
        }
    }

    /* One diver at a time. */
    game->dive_countdown--;
    if (game->dive_countdown <= 0) {
        game->dive_countdown = 12 - game->wave;
        if (game->dive_countdown < 6) game->dive_countdown = 6;
        game->dive_countdown += (int32_t)(NextRandom(game) % 3u);
        bool diving = false;
        for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
            if (game->enemies[i].alive && game->enemies[i].diving) diving = true;
        }
        if (!diving) {
            int32_t candidates[SWARM_ENEMIES];
            int32_t count = 0;
            for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
                if (game->enemies[i].alive && !game->enemies[i].diving) {
                    candidates[count++] = i;
                }
            }
            if (count > 0) {
                const int32_t pick = (int32_t)(NextRandom(game) % (uint32_t)count);
                game->enemies[candidates[pick]].diving = true;
            }
        }
    }

    /* Formation bugs fire down at intervals that tighten with the wave. */
    game->fire_countdown--;
    if (game->fire_countdown <= 0) {
        int32_t period = 6 - game->wave;
        if (period < 2) period = 2;
        game->fire_countdown = period + (int32_t)(NextRandom(game) % 3u);
        int32_t slot = -1;
        for (int32_t i = 0; i < SWARM_MAX_BULLETS; ++i) {
            if (!game->enemy_bullets[i].alive) {
                slot = i;
                break;
            }
        }
        if (slot >= 0) {
            int32_t candidates[SWARM_ENEMIES];
            int32_t count = 0;
            for (int32_t i = 0; i < SWARM_ENEMIES; ++i) {
                if (game->enemies[i].alive) candidates[count++] = i;
            }
            if (count > 0) {
                const int32_t pick = (int32_t)(NextRandom(game) % (uint32_t)count);
                const swarm_enemy* enemy = &game->enemies[candidates[pick]];
                game->enemy_bullets[slot].x = enemy->x;
                game->enemy_bullets[slot].y = enemy->y + 1;
                game->enemy_bullets[slot].alive = true;
            }
        }
    }
}

void SwarmMove(swarm_game* game, int32_t dir) {
    if (game == NULL || !game->alive || game->cleared) return;
    if (dir < 0) dir = -1;
    if (dir > 0) dir = 1;
    int32_t x = game->player_x + dir;
    if (x < 0) x = 0;
    if (x >= SWARM_COLS) x = SWARM_COLS - 1;
    game->player_x = x;
    StepWorld(game);
}

void SwarmFire(swarm_game* game) {
    if (game == NULL || !game->alive || game->cleared) return;
    if (!game->player_bullet) {
        game->player_bullet = true;
        game->player_bullet_x = game->player_x;
        game->player_bullet_y = game->player_y - 1;
    }
    StepWorld(game);
}

void SwarmWait(swarm_game* game) {
    if (game == NULL || !game->alive || game->cleared) return;
    StepWorld(game);
}

void SwarmShift(swarm_game* game, int32_t dir) {
    if (game == NULL || !game->alive || game->cleared) return;
    if (dir < 0) dir = -1;
    if (dir > 0) dir = 1;
    int32_t x = game->player_x + dir;
    if (x < 0) x = 0;
    if (x >= SWARM_COLS) x = SWARM_COLS - 1;
    game->player_x = x;
}

void SwarmShoot(swarm_game* game) {
    if (game == NULL || !game->alive || game->cleared) return;
    if (!game->player_bullet) {
        game->player_bullet = true;
        game->player_bullet_x = game->player_x;
        game->player_bullet_y = game->player_y - 1;
    }
}
