#ifndef TRANSPORT_H
#define TRANSPORT_H

void transport_init(void);
char *transport_read_message(void);
void transport_send_message(const char *json_payload);

#endif
