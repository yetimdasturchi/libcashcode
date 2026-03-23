#include "cashcode.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void msleep(int ms) {
    struct timespec ts;
    ts.tv_sec  = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

uint16_t cc_crc(const uint8_t *data, size_t len) {
    uint16_t crc  = 0;
    uint16_t poly = 0x8408;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            if (crc & 0x0001)
                crc = (uint16_t)((crc >> 1) ^ poly);
            else
                crc >>= 1;
        }
    }
    return crc;
}

int cc_build_cmd(uint8_t *out, size_t out_sz,
                 uint8_t cmd,
                 const uint8_t *data, size_t data_len) {
    size_t total = 6 + data_len;
    if (total > out_sz) return -1;

    out[0] = CC_SYNC;
    out[1] = CC_ADDR_BV;
    out[2] = (uint8_t)total;
    out[3] = cmd;
    if (data_len > 0) memcpy(out + 4, data, data_len);

    uint16_t crc = cc_crc(out, 4 + data_len);
    out[4 + data_len] = (uint8_t)(crc & 0xFF);
    out[5 + data_len] = (uint8_t)((crc >> 8) & 0xFF);

    return (int)total;
}

static int build_resp(uint8_t *out, size_t out_sz,
                      const uint8_t *data, size_t data_len) {
    size_t total = 5 + data_len;
    if (total > out_sz) return -1;

    out[0] = CC_SYNC;
    out[1] = CC_ADDR_BV;
    out[2] = (uint8_t)total;
    if (data_len > 0) memcpy(out + 3, data, data_len);

    uint16_t crc = cc_crc(out, 3 + data_len);
    out[3 + data_len] = (uint8_t)(crc & 0xFF);
    out[4 + data_len] = (uint8_t)((crc >> 8) & 0xFF);

    return (int)total;
}

int cc_read_frame(cc_serial_t *s, uint8_t *payload, size_t payload_sz, int timeout_ms) {
    uint8_t hdr[3];
    int n = cc_serial_read_exact(s, hdr, 3, timeout_ms);
    if (n < 3) return CC_ERR_TIMEOUT;

    if (hdr[0] != CC_SYNC) {
        fprintf(stderr, "[cc] Bad SYNC: 0x%02X\n", hdr[0]);
        return CC_ERR_SYNC;
    }

    int total_len = hdr[2];
    if (total_len < 5) {
        fprintf(stderr, "[cc] Frame too short: %d\n", total_len);
        return CC_ERR_IO;
    }

    int rest_len = total_len - 3;
    uint8_t rest[CC_MAX_FRAME];
    if (rest_len > (int)sizeof(rest)) return CC_ERR_IO;

    n = cc_serial_read_exact(s, rest, rest_len, timeout_ms);
    if (n < rest_len) return CC_ERR_TIMEOUT;

    uint8_t full[CC_MAX_FRAME];
    memcpy(full, hdr, 3);
    memcpy(full + 3, rest, rest_len);

    uint16_t rx_crc   = (uint16_t)(full[total_len - 2] | (full[total_len - 1] << 8));
    uint16_t calc_crc = cc_crc(full, total_len - 2);
    if (rx_crc != calc_crc) {
        fprintf(stderr, "[cc] CRC mismatch: rx=0x%04X calc=0x%04X\n", rx_crc, calc_crc);
        return CC_ERR_CRC;
    }

    int payload_len = total_len - 5;
    if (payload_len < 0) payload_len = 0;
    if ((size_t)payload_len > payload_sz) payload_len = (int)payload_sz;

    memcpy(payload, full + 3, payload_len);
    return payload_len;
}

int cc_send_ack(cc_serial_t *s) {
    uint8_t frame[16];
    uint8_t ack_byte = CC_ACK;
    int len = build_resp(frame, sizeof(frame), &ack_byte, 1);
    if (len < 0) return CC_ERR_IO;
    return cc_serial_write(s, frame, len) > 0 ? CC_OK : CC_ERR_IO;
}

int cc_transact(cc_serial_t *s,
                uint8_t cmd,
                const uint8_t *data, size_t data_len,
                uint8_t *resp, size_t resp_sz,
                int pause_ms) {
    uint8_t frame[CC_MAX_FRAME];
    int flen = cc_build_cmd(frame, sizeof(frame), cmd, data, data_len);
    if (flen < 0) return CC_ERR_PARAM;

    if (cc_serial_write(s, frame, flen) < 0) return CC_ERR_IO;
    if (pause_ms > 0) msleep(pause_ms);

    uint8_t buf[CC_MAX_PAYLOAD];
    int n = cc_read_frame(s, buf, sizeof(buf), 1000);
    if (n < 0) return n;

    if (n == 1 && buf[0] == CC_ACK) {
        if (resp && resp_sz >= 1) resp[0] = CC_ACK;
        return 1;
    }
    if (n == 1 && buf[0] == CC_NAK)     return CC_ERR_NAK;
    if (n == 1 && buf[0] == CC_ILLEGAL) return CC_ERR_ILLEGAL;

    cc_send_ack(s);

    if (resp) {
        int copy = (n < (int)resp_sz) ? n : (int)resp_sz;
        memcpy(resp, buf, copy);
    }
    return n;
}

int cc_poll(cc_serial_t *s, uint8_t *resp, size_t resp_sz) {
    uint8_t frame[CC_MAX_FRAME];
    int flen = cc_build_cmd(frame, sizeof(frame), CC_CMD_POLL, NULL, 0);
    if (flen < 0) return CC_ERR_PARAM;

    if (cc_serial_write(s, frame, flen) < 0) return CC_ERR_IO;

    uint8_t buf[CC_MAX_PAYLOAD];
    int n = cc_read_frame(s, buf, sizeof(buf), 1000);
    if (n < 0) return n;

    if (n == 1 && (buf[0] == CC_ACK || buf[0] == CC_NAK || buf[0] == CC_ILLEGAL)) {
        if (resp && resp_sz >= 1) resp[0] = buf[0];
        return n;
    }

    cc_send_ack(s);

    if (resp) {
        int copy = (n < (int)resp_sz) ? n : (int)resp_sz;
        memcpy(resp, buf, copy);
    }
    return n;
}

void cc_hardware_bus_reset(cc_serial_t *s, int duration_ms) {
    printf("[cc] Hardware bus reset via RTS (%d ms)...\n", duration_ms);
    cc_serial_set_rts(s, 0);
    msleep(50);
    cc_serial_set_rts(s, 1);
    msleep(duration_ms);
    cc_serial_set_rts(s, 0);
    msleep(500);
    printf("[cc] Hardware bus reset done.\n");
}

int cc_reset(cc_serial_t *s) {
    uint8_t resp[8];
    return cc_transact(s, CC_CMD_RESET, NULL, 0, resp, sizeof(resp), 20);
}

int cc_get_identification(cc_serial_t *s, cc_ident_t *ident) {
    if (!ident) return CC_ERR_PARAM;

    uint8_t buf[64];
    int n = cc_transact(s, CC_CMD_IDENTIFICATION, NULL, 0, buf, sizeof(buf), 20);
    if (n < 0) return n;
    if (n != 34) {
        fprintf(stderr, "[cc] IDENTIFICATION: unexpected length %d\n", n);
        return CC_ERR_IO;
    }

    memset(ident, 0, sizeof(*ident));
    memcpy(ident->part,      buf + 0,  15);
    memcpy(ident->serial_no, buf + 15, 12);
    memcpy(ident->asset,     buf + 27, 7);
    for (int i = 14; i >= 0 && ident->part[i] == ' '; i--)      ident->part[i] = '\0';
    for (int i = 11; i >= 0 && ident->serial_no[i] == ' '; i--) ident->serial_no[i] = '\0';
    return CC_OK;
}

static void decode_amount(uint8_t code1, uint8_t code5, char *out, size_t sz) {
    int sig = code1 & 0x0F;
    if (sig == 0 && code5 == 0) {
        snprintf(out, sz, "0");
        return;
    }
    if (code5 & 0x80) {
        int decimals = code5 & 0x7F;
        double val = sig;
        for (int i = 0; i < decimals; i++) val /= 10.0;
        snprintf(out, sz, "%g", val);
    } else {
        int zeros = code5 & 0x7F;
        long val = sig;
        for (int i = 0; i < zeros; i++) val *= 10;
        snprintf(out, sz, "%ld", val);
    }
}

int cc_get_bill_table(cc_serial_t *s, cc_bill_table_t *table) {
    if (!table) return CC_ERR_PARAM;

    uint8_t buf[128];
    int n = cc_transact(s, CC_CMD_GET_BILL_TABLE, NULL, 0, buf, sizeof(buf), 20);
    if (n < 0) return n;

    memset(table, 0, sizeof(*table));
    int words = n / 5;
    if (words > CC_MAX_BILLS) words = CC_MAX_BILLS;

    int count = 0;
    for (int i = 0; i < words; i++) {
        const uint8_t *w = buf + i * 5;
        if (w[0] == 0 && w[1] == 0 && w[2] == 0 && w[3] == 0 && w[4] == 0) continue;

        uint8_t code1 = w[0];
        char    country[4];
        uint8_t code5 = w[4];
        memcpy(country, w + 1, 3);
        country[3] = '\0';

        char amount[24];
        decode_amount(code1, code5, amount, sizeof(amount));

        cc_bill_entry_t *e = &table->bills[i];
        snprintf(e->description, sizeof(e->description),
                 "%.3s %s (c=%02X/%02X)", country, amount, code1, code5);
        e->code1 = code1;
        e->code5 = code5;
        e->valid = 1;
        count++;
    }
    table->count = count;
    return CC_OK;
}

int cc_get_status(cc_serial_t *s, cc_setup_status_t *out) {
    if (!out) return CC_ERR_PARAM;

    uint8_t buf[16];
    int n = cc_transact(s, CC_CMD_GET_STATUS, NULL, 0, buf, sizeof(buf), 20);
    if (n < 0) return n;

    memset(out, 0, sizeof(*out));
    if (n >= 3) out->enabled  = cc_3bytes_to_mask(buf + 0);
    if (n >= 6) out->security = cc_3bytes_to_mask(buf + 3);
    if (n >= 9) { out->routing = cc_3bytes_to_mask(buf + 6); out->has_routing = 1; }
    return CC_OK;
}

int cc_set_security(cc_serial_t *s, uint32_t mask) {
    uint8_t data[3];
    cc_mask_to_3bytes(mask, data);
    uint8_t resp[8];
    return cc_transact(s, CC_CMD_SET_SECURITY, data, 3, resp, sizeof(resp), 20);
}

int cc_enable_bill_types(cc_serial_t *s, uint32_t enable_mask, uint32_t escrow_mask) {
    uint8_t data[6];
    cc_mask_to_3bytes(enable_mask, data + 0);
    cc_mask_to_3bytes(escrow_mask, data + 3);
    uint8_t resp[8];
    return cc_transact(s, CC_CMD_ENABLE_BILL_TYPES, data, 6, resp, sizeof(resp), 20);
}

int cc_stack(cc_serial_t *s) {
    uint8_t resp[8];
    return cc_transact(s, CC_CMD_STACK, NULL, 0, resp, sizeof(resp), 20);
}

int cc_return_bill(cc_serial_t *s) {
    uint8_t resp[8];
    return cc_transact(s, CC_CMD_RETURN, NULL, 0, resp, sizeof(resp), 20);
}

int cc_hold(cc_serial_t *s) {
    uint8_t resp[8];
    return cc_transact(s, CC_CMD_HOLD, NULL, 0, resp, sizeof(resp), 20);
}

uint32_t cc_bill_mask_from_table(const cc_bill_table_t *table) {
    uint32_t mask = 0;
    if (!table) return 0;
    for (int i = 0; i < CC_MAX_BILLS; i++) {
        if (table->bills[i].valid)
            mask |= (1u << i);
    }
    return mask;
}

void cc_mask_to_3bytes(uint32_t mask, uint8_t out[3]) {
    out[0] = (uint8_t)((mask >> 16) & 0xFF);
    out[1] = (uint8_t)((mask >>  8) & 0xFF);
    out[2] = (uint8_t)( mask        & 0xFF);
}

uint32_t cc_3bytes_to_mask(const uint8_t data[3]) {
    return ((uint32_t)data[0] << 16) | ((uint32_t)data[1] << 8) | data[2];
}

static const struct { uint8_t code; const char *msg; } STATUS_1BYTE[] = {
    { 0x10, "POWER UP" },
    { 0x11, "POWER UP WITH BILL IN VALIDATOR" },
    { 0x12, "POWER UP WITH BILL IN STACKER" },
    { 0x13, "INITIALIZE" },
    { 0x14, "IDLING" },
    { 0x15, "ACCEPTING" },
    { 0x17, "STACKING" },
    { 0x18, "RETURNING" },
    { 0x19, "UNIT DISABLED" },
    { 0x1A, "HOLDING" },
    { 0x41, "DROP CASSETTE FULL" },
    { 0x42, "DROP CASSETTE OUT OF POSITION" },
    { 0x43, "VALIDATOR JAMMED" },
    { 0x44, "DROP CASSETTE JAMMED" },
    { 0x45, "CHEATED" },
    { 0x46, "PAUSE" },
};

static const struct { uint8_t code; const char *msg; } REJECT_CODES[] = {
    { 0x60, "INSERTION ERROR" },    { 0x61, "MAGNETIC ERROR" },
    { 0x62, "BILL REMAINING IN HEAD" }, { 0x63, "MULTIPLYING ERROR" },
    { 0x64, "CONVEYING ERROR" },    { 0x65, "IDENTIFICATION ERROR" },
    { 0x66, "VERIFICATION ERROR" }, { 0x67, "OPTIC ERROR" },
    { 0x68, "INHIBIT ERROR" },      { 0x69, "CAPACITANCE ERROR" },
    { 0x6A, "OPERATION ERROR" },    { 0x6C, "LENGTH ERROR" },
};

static const struct { uint8_t code; const char *msg; } FAIL_CODES[] = {
    { 0x50, "STACK MOTOR FAILURE" },         { 0x51, "TRANSPORT MOTOR SPEED FAILURE" },
    { 0x52, "TRANSPORT MOTOR FAILURE" },     { 0x53, "ALIGNING MOTOR FAILURE" },
    { 0x54, "INITIAL CASSETTE STATUS FAILURE" }, { 0x55, "OPTIC CANAL FAILURE" },
    { 0x56, "MAGNETIC CANAL FAILURE" },      { 0x5F, "CAPACITANCE CANAL FAILURE" },
};

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

static const char *find_status1(uint8_t code) {
    for (size_t i = 0; i < ARRAY_LEN(STATUS_1BYTE); i++)
        if (STATUS_1BYTE[i].code == code) return STATUS_1BYTE[i].msg;
    return NULL;
}
static const char *find_reject(uint8_t code) {
    for (size_t i = 0; i < ARRAY_LEN(REJECT_CODES); i++)
        if (REJECT_CODES[i].code == code) return REJECT_CODES[i].msg;
    return NULL;
}
static const char *find_fail(uint8_t code) {
    for (size_t i = 0; i < ARRAY_LEN(FAIL_CODES); i++)
        if (FAIL_CODES[i].code == code) return FAIL_CODES[i].msg;
    return NULL;
}

char *cc_status_string(const uint8_t *resp, int resp_len,
                       const cc_bill_table_t *table,
                       char *out, size_t out_sz) {
    if (!out || out_sz == 0) return out;

    if (resp_len == 1) {
        uint8_t b = resp[0];
        if (b == CC_ACK)     { snprintf(out, out_sz, "ACK");             return out; }
        if (b == CC_NAK)     { snprintf(out, out_sz, "NAK");             return out; }
        if (b == CC_ILLEGAL) { snprintf(out, out_sz, "ILLEGAL COMMAND"); return out; }
        const char *s = find_status1(b);
        if (s) snprintf(out, out_sz, "%s", s);
        else   snprintf(out, out_sz, "STATUS 0x%02X", b);
        return out;
    }

    if (resp_len == 2) {
        uint8_t b0 = resp[0], b1 = resp[1];
        const char *bill_desc = NULL;
        if (table) bill_desc = table->bills[b1].valid ? table->bills[b1].description : "unknown";
        else       bill_desc = "unknown";

        if (b0 == 0x80) { snprintf(out, out_sz, "ESCROW   bill_type=%d -> %s", b1, bill_desc); return out; }
        if (b0 == 0x81) { snprintf(out, out_sz, "STACKED  bill_type=%d -> %s", b1, bill_desc); return out; }
        if (b0 == 0x82) { snprintf(out, out_sz, "RETURNED bill_type=%d -> %s", b1, bill_desc); return out; }
        if (b0 == 0x1C) {
            const char *r = find_reject(b1);
            snprintf(out, out_sz, "REJECT 0x%02X %s", b1, r ? r : "UNKNOWN");
            return out;
        }
        if (b0 == 0x47) {
            const char *f = find_fail(b1);
            snprintf(out, out_sz, "FAIL 0x%02X %s", b1, f ? f : "UNKNOWN");
            return out;
        }
        snprintf(out, out_sz, "2-byte: %02X %02X", b0, b1);
        return out;
    }

    snprintf(out, out_sz, "data(%d bytes)", resp_len);
    return out;
}

const char *cc_strerror(int err) {
    switch (err) {
        case CC_OK:          return "OK";
        case CC_ERR_TIMEOUT: return "TIMEOUT";
        case CC_ERR_NAK:     return "NAK";
        case CC_ERR_ILLEGAL: return "ILLEGAL COMMAND";
        case CC_ERR_CRC:     return "CRC MISMATCH";
        case CC_ERR_SYNC:    return "BAD SYNC BYTE";
        case CC_ERR_IO:      return "IO ERROR";
        case CC_ERR_PARAM:   return "INVALID PARAMETER";
        default:             return "UNKNOWN ERROR";
    }
}