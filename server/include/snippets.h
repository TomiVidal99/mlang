#ifndef SNIPPETS_H
#define SNIPPETS_H

#include "cJSON.h"
#include <stddef.h>

void snippets_append_to_json(cJSON *completion_array, const char *src, size_t line, size_t column);

#endif
