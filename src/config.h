// config.h - reads the settings file (KEY = value or KEY = min-max).
#ifndef CONFIG_H
#define CONFIG_H

#include <stdio.h>
#include "common.h"

// Fills *cfg with defaults, then with the file's values. 0 = OK, -1 = error.
int load_config(const char *path, Config *cfg);

// Fills *cfg with the default values only.
void config_defaults(Config *cfg);

#endif
