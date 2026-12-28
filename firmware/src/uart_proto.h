#ifndef UART_PROTO_H
#define UART_PROTO_H

#include <stdint.h>

/* Returns 1 once at least one valid frame command has been received,
 * allowing main() to switch from the boot demo to live UART control. */
void uart_proto_init(void);
void uart_proto_poll(uint32_t now_ms);
uint8_t uart_proto_has_host_frame(void);

#endif /* UART_PROTO_H */
