#ifndef CONFIG_H
#define CONFIG_H

#include <stddef.h>

typedef enum {
    MLANG_DIALECT_OCTAVE = 0,
    MLANG_DIALECT_MATLAB
} MlangDialect;

typedef struct {
    MlangDialect dialect;   /* "octave" or "matlab" */
    char *default_path;     /* fallback root / library directory (nullable) */
} MlangConfig;

void config_init(MlangConfig *cfg);
void config_set_dialect(MlangConfig *cfg, const char *name);
void config_set_default_path(MlangConfig *cfg, const char *path);
void config_free(MlangConfig *cfg);

#endif
