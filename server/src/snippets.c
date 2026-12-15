#include "snippets.h"
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    const char *label;
    const char *detail;
    const char *doc;
    const char *body;
} SnippetDef;

static const SnippetDef SNIPPETS[] = {
    {
        "function",
        "function [out] = name(args)",
        "Function definition with output and input arguments",
        "function [${1:out}] = ${2:func_name}(${3:args})\n\t${0}\nend"
    },
    {
        "fn",
        "function name(args) (void)",
        "Void function definition without return values",
        "function ${1:func_name}(${2:args})\n\t${0}\nend"
    },
    {
        "for",
        "for i = 1:N ... end",
        "For loop over a range or vector",
        "for ${1:i} = ${2:1}:${3:N}\n\t${0}\nend"
    },
    {
        "while",
        "while cond ... end",
        "While loop",
        "while ${1:condition}\n\t${0}\nend"
    },
    {
        "if",
        "if cond ... end",
        "Conditional if block",
        "if ${1:condition}\n\t${0}\nend"
    },
    {
        "ifelse",
        "if cond ... else ... end",
        "Conditional if-else block",
        "if ${1:condition}\n\t${2}\nelse\n\t${0}\nend"
    },
    {
        "switch",
        "switch expr ... case ... otherwise ... end",
        "Switch-case conditional block",
        "switch ${1:expr}\n\tcase ${2:val1}\n\t\t${3}\n\totherwise\n\t\t${0}\nend"
    },
    {
        "try",
        "try ... catch err ... end",
        "Try-catch exception handling block",
        "try\n\t${1}\ncatch ${2:err}\n\t${0}\nend"
    },
    {
        "classdef",
        "classdef ClassName ... end",
        "MATLAB/Octave class definition with properties and methods",
        "classdef ${1:ClassName}\n\tproperties\n\t\t${2:Prop}\n\tend\n\n\tmethods\n\t\tfunction obj = ${1:ClassName}(${3:args})\n\t\t\t${0}\n\t\tend\n\tend\nend"
    },
    {
        "plot",
        "figure; plot(x, y); grid on;",
        "Create a formatted 2D figure with labels and grid",
        "figure;\nplot(${1:x}, ${2:y}, '${3:-o}', 'LineWidth', ${4:1.5});\nxlabel('${5:x}');\nylabel('${6:y}');\ntitle('${7:Title}');\ngrid on;\n${0}"
    },
    {
        "fprintf",
        "fprintf('...\\n', args)",
        "Formatted console output",
        "fprintf('${1:value = %g}\\n', ${2:val});${0}"
    }
};

static void extract_word_prefix(const char *src, size_t line, size_t column, char *out, size_t out_size) {
    out[0] = '\0';
    if (!src || out_size == 0) return;

    size_t cur_line = 0;
    size_t idx = 0;
    while (src[idx] != '\0' && cur_line < line) {
        if (src[idx] == '\n') cur_line++;
        idx++;
    }

    size_t line_start = idx;
    size_t cur_col = 0;
    while (src[idx] != '\0' && src[idx] != '\n' && cur_col < column) {
        idx++;
        cur_col++;
    }

    size_t word_end = idx;
    size_t word_start = word_end;
    while (word_start > line_start) {
        unsigned char c = (unsigned char)src[word_start - 1];
        if (isalnum(c) || c == '_') {
            word_start--;
        } else {
            break;
        }
    }

    size_t len = word_end - word_start;
    if (len >= out_size) len = out_size - 1;
    memcpy(out, src + word_start, len);
    out[len] = '\0';
}

void snippets_append_to_json(cJSON *completion_array, const char *src, size_t line, size_t column) {
    if (!completion_array) return;

    char prefix[128];
    extract_word_prefix(src, line, column, prefix, sizeof(prefix));
    size_t prefix_len = strlen(prefix);

    size_t count = sizeof(SNIPPETS) / sizeof(SNIPPETS[0]);
    for (size_t i = 0; i < count; i++) {
        const SnippetDef *snip = &SNIPPETS[i];
        if (prefix_len > 0 && strncmp(snip->label, prefix, prefix_len) != 0) {
            continue;
        }

        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "label", snip->label);
        cJSON_AddStringToObject(item, "detail", snip->detail);
        cJSON_AddNumberToObject(item, "kind", 15);
        cJSON_AddNumberToObject(item, "insertTextFormat", 2);
        cJSON_AddStringToObject(item, "insertText", snip->body);

        char md[1024];
        snprintf(md, sizeof(md), "%s\n\n```matlab\n%s\n```", snip->doc, snip->body);
        cJSON *doc_obj = cJSON_CreateObject();
        cJSON_AddStringToObject(doc_obj, "kind", "markdown");
        cJSON_AddStringToObject(doc_obj, "value", md);
        cJSON_AddItemToObject(item, "documentation", doc_obj);

        cJSON_AddItemToArray(completion_array, item);
    }
}
