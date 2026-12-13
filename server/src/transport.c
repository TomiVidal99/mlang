#include "transport.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#define HEADER_BUF_SIZE 256

void transport_init(void) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
}

static int read_content_length(void) {
    char line[HEADER_BUF_SIZE];
    int content_length = -1;

    while (fgets(line, sizeof(line), stdin) != NULL) {
        if (strcmp(line, "\r\n") == 0 || strcmp(line, "\n") == 0) {
            break;
        }
        if (strncmp(line, "Content-Length:", 15) == 0) {
            content_length = atoi(line + 15);
        }
    }
    return content_length;
}

char *transport_read_message(void) {
    int length = read_content_length();
    if (length <= 0) {
        return NULL;
    }

    char *buffer = malloc((size_t)length + 1);
    if (!buffer) {
        return NULL;
    }

    size_t bytes_read = fread(buffer, 1, (size_t)length, stdin);
    if (bytes_read != (size_t)length) {
        free(buffer);
        return NULL;
    }

    buffer[length] = '\0';
    return buffer;
}

void transport_send_message(const char *json_payload) {
    size_t len = strlen(json_payload);
    fprintf(stdout, "Content-Length: %zu\r\n\r\n%s", len, json_payload);
    fflush(stdout);
}
