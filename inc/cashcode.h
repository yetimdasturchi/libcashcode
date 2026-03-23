#pragma once

#include <stddef.h>
#include <stdint.h>

#include "serial.h"

#define CC_SYNC          0x02
#define CC_ADDR_BV       0x03
#define CC_MAX_FRAME     255
#define CC_MAX_PAYLOAD   (CC_MAX_FRAME - 5)
#define CC_MAX_BILLS     24

#define CC_CMD_RESET             0x30
#define CC_CMD_GET_STATUS        0x31
#define CC_CMD_SET_SECURITY      0x32
#define CC_CMD_POLL              0x33
#define CC_CMD_ENABLE_BILL_TYPES 0x34
#define CC_CMD_STACK             0x35
#define CC_CMD_RETURN            0x36
#define CC_CMD_IDENTIFICATION    0x37
#define CC_CMD_HOLD              0x38
#define CC_CMD_GET_BILL_TABLE    0x41

#define CC_ACK     0x00
#define CC_NAK     0xFF
#define CC_ILLEGAL 0x30

#define CC_OK           0
#define CC_ERR_TIMEOUT  (-1)
#define CC_ERR_NAK      (-2)
#define CC_ERR_ILLEGAL  (-3)
#define CC_ERR_CRC      (-4)
#define CC_ERR_SYNC     (-5)
#define CC_ERR_IO       (-6)
#define CC_ERR_PARAM    (-7)

typedef struct {
    char    part[16];
    char    serial_no[13];
    uint8_t asset[7];
} cc_ident_t;

typedef struct {
    char    description[48];
    uint8_t code1;
    uint8_t code5;
    int     valid;
} cc_bill_entry_t;

typedef struct {
    cc_bill_entry_t bills[CC_MAX_BILLS];
    int             count;
} cc_bill_table_t;

typedef struct {
    uint32_t enabled;
    uint32_t security;
    uint32_t routing;
    int      has_routing;
} cc_setup_status_t;

uint16_t cc_crc(const uint8_t *data, size_t len);
int cc_build_cmd(uint8_t *out, size_t out_sz,
                 uint8_t cmd,
                 const uint8_t *data, size_t data_len);
int cc_read_frame(cc_serial_t *s, uint8_t *payload, size_t payload_sz, int timeout_ms);
int cc_send_ack(cc_serial_t *s);
int cc_transact(cc_serial_t *s,
                uint8_t cmd,
                const uint8_t *data, size_t data_len,
                uint8_t *resp, size_t resp_sz,
                int pause_ms);
int cc_poll(cc_serial_t *s, uint8_t *resp, size_t resp_sz);
void cc_hardware_bus_reset(cc_serial_t *s, int duration_ms);
int cc_reset(cc_serial_t *s);
int cc_get_identification(cc_serial_t *s, cc_ident_t *ident);
int cc_get_bill_table(cc_serial_t *s, cc_bill_table_t *table);
int cc_get_status(cc_serial_t *s, cc_setup_status_t *out);
int cc_set_security(cc_serial_t *s, uint32_t mask);
int cc_enable_bill_types(cc_serial_t *s, uint32_t enable_mask, uint32_t escrow_mask);
int cc_stack(cc_serial_t *s);
int cc_return_bill(cc_serial_t *s);
int cc_hold(cc_serial_t *s);
uint32_t    cc_bill_mask_from_table(const cc_bill_table_t *table);
void        cc_mask_to_3bytes(uint32_t mask, uint8_t out[3]);
uint32_t    cc_3bytes_to_mask(const uint8_t data[3]);
char *cc_status_string(const uint8_t *resp, int resp_len,
                       const cc_bill_table_t *table,
                       char *out, size_t out_sz);
const char *cc_strerror(int err);