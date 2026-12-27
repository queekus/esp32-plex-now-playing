#!/bin/sh
# Tests the Plex parsing on a PC. Needs IDF_PATH (for cJSON) and gcc.
set -e
cd "$(dirname "$0")"
J="$IDF_PATH/components/json/cJSON"
gcc -Wall -Wextra -g -fsanitize=address,undefined -I../main -I"$J" test_now_playing.c ../main/now_playing.c "$J/cJSON.c" -lm -o /tmp/test_now_playing
/tmp/test_now_playing
