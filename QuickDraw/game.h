/*
 * game.h - game logic: the state machine of Quick Draw.
 *
 * This layer never touches pins or libraries; it only calls the hal_* modules.
 */
#ifndef GAME_H
#define GAME_H

#ifdef __cplusplus
extern "C" {
#endif

void game_init(void);

/* One pass of the main loop. Never blocks (no delay()). */
void game_update(void);

#ifdef __cplusplus
}
#endif

#endif /* GAME_H */
