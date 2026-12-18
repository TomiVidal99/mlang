#include "config.h"
#include <stdlib.h>
#include <string.h>

static char *dup_str(const char *s) {
  if (!s) return NULL;
  size_t len = strlen(s);
  char *copy = malloc(len + 1);
  if (!copy) return NULL;
  memcpy(copy, s, len + 1);
  return copy;
}

void config_init(MlangConfig *cfg) {
  cfg->dialect = MLANG_DIALECT_OCTAVE;
  cfg->default_path = NULL;
}

void config_set_dialect(MlangConfig *cfg, const char *name) {
  if (!name) return;
  if (strcmp(name, "matlab") == 0 || strcmp(name, "MATLAB") == 0) {
    cfg->dialect = MLANG_DIALECT_MATLAB;
  } else if (strcmp(name, "octave") == 0 || strcmp(name, "Octave") == 0) {
    cfg->dialect = MLANG_DIALECT_OCTAVE;
  }
}

void config_set_default_path(MlangConfig *cfg, const char *path) {
  free(cfg->default_path);
  cfg->default_path = (path && path[0] != '\0') ? dup_str(path) : NULL;
}

void config_free(MlangConfig *cfg) {
  free(cfg->default_path);
  cfg->default_path = NULL;
}
