#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct cc_serial cc_serial_t;

cc_serial_t *cc_serial_open(const char *port, int baud);
void         cc_serial_close(cc_serial_t *s);
int          cc_serial_write(cc_serial_t *s, const uint8_t *buf, size_t len);
int          cc_serial_read_exact(cc_serial_t *s, uint8_t *buf, size_t len, int timeout_ms);
void         cc_serial_set_rts(cc_serial_t *s, int level);
void         cc_serial_flush(cc_serial_t *s);