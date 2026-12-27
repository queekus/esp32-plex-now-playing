#pragma once
#include <stdbool.h>

void network_start(void);      // joins the saved Wi-Fi and keeps reconnecting
bool network_is_up(void);
