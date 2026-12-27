// Talks to plex.tv (sign-in, finding servers) and to the server itself. All calls block.
#pragma once
#include <stdbool.h>
#include "now_playing.h"

typedef enum {
    PLEX_OK = 0,
    PLEX_ERR_NETWORK,   // could not reach it, or got an unexpected answer
    PLEX_ERR_AUTH,      // the token was refused
    PLEX_ERR_NO_SERVER, // this account owns no server
} plex_err_t;

typedef struct {
    long id;
    char code[16];
    int expires_in;     // seconds
} plex_pin_t;

plex_err_t plex_pin_create(plex_pin_t *pin);
// Puts the account token in `token` once the code has been entered; leaves it empty until then.
plex_err_t plex_pin_check(const plex_pin_t *pin, char *token, size_t size);

// Finds this account's servers, or uses the address from the settings.
plex_err_t plex_connect(void);
plex_err_t plex_get_now_playing(now_playing_t *out);
