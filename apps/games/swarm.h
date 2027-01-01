/*
 * Star Swarm engine — a clean-room fixed shooter in the Galaga spirit.
 *
 * 15x17 grid. A 3x5 formation of bugs sways side to side and drops a row at
 * each edge; one bug at a time dives toward the player and enemy bullets fall
 * down. Every input is one beat: move left/right, fire, or wait.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SWARM_COLS 15
#define SWARM_ROWS 17
#define SWARM_ENEMY_ROWS 3
#define SWARM_ENEMY_COLS 5
#define SWARM_ENEMIES (SWARM_ENEMY_ROWS * SWARM_ENEMY_COLS)
#define SWARM_LIVES 3
#define SWARM_MAX_BULLETS 8
#define SWARM_PLAYER_Y (SWARM_ROWS - 2)
#define SWARM_FORM_MIN_X (-2)
#define SWARM_FORM_MAX_X 2

typedef struct {
    int32_t x, y;
    int32_t slot;
    bool alive;
    bool diving;
} swarm_enemy;

typedef struct {
    int32_t x, y;
    bool alive;
} swarm_bullet;

typedef struct {
    swarm_enemy enemies[SWARM_ENEMIES];
    swarm_bullet enemy_bullets[SWARM_MAX_BULLETS];
    int32_t player_x;
    int32_t player_y;
    int32_t player_bullet_x;
    int32_t player_bullet_y;
    bool player_bullet;
    int32_t lives;
    int32_t score;
    int32_t wave;
    int32_t ticks;
    int32_t form_x;
    int32_t form_dir;
    int32_t drop;
    int32_t sway_count;
    int32_t sway_period;
    int32_t fire_countdown;
    int32_t dive_countdown;
    int32_t enemy_alive;
    bool cleared;
    bool alive;
    bool over;
    uint32_t rng;
} swarm_game;

void SwarmInit(swarm_game* game, uint32_t seed);

/* After cleared: start the next wave (keeps score and lives). */
void SwarmNextWave(swarm_game* game);

/* Each input applies its action then advances the world one beat. */
void SwarmMove(swarm_game* game, int32_t dir);
void SwarmFire(swarm_game* game);
void SwarmWait(swarm_game* game);
/* Clock-driven play: steer or fire without spending a beat; SwarmWait() is the
 * beat. A shot needs the previous one gone, as with SwarmFire(). */
void SwarmShift(swarm_game* game, int32_t dir);
void SwarmShoot(swarm_game* game);
