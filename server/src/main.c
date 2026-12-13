#include "rpc.h"
#include "transport.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

int main(void) {
  transport_init();
  rpc_init();

  while (1) {
    char *msg = transport_read_message();
    if (!msg) {
      if (feof(stdin)) {
        break;
      }
      continue;
    }

    bool keep_running = rpc_handle_message(msg);
    free(msg);

    if (!keep_running) {
      break;
    }
  }

  rpc_shutdown();
  return 0;
}
