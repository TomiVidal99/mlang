#ifndef RPC_H
#define RPC_H

#include <stdbool.h>

void rpc_init(void);
bool rpc_handle_message(const char *raw_json);
void rpc_shutdown(void);

#endif
