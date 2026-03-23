#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cashcode.h"

static volatile int g_running = 1;

static void on_sigint(int sig) {
    (void)sig;
    g_running = 0;
}

static void msleep(int ms) {
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static int wait_until_disabled(cc_serial_t *s, int timeout_ms) {
    long deadline = (long)(clock() / (CLOCKS_PER_SEC / 1000)) + timeout_ms;
    uint8_t resp[16];
    char sbuf[64];

    while ((long)(clock() / (CLOCKS_PER_SEC / 1000)) < deadline) {
        int n = cc_poll(s, resp, sizeof(resp));
        if (n < 0) { msleep(100); continue; }

        printf("  wait_disabled: %s\n",
               cc_status_string(resp, n, NULL, sbuf, sizeof(sbuf)));

        if (n == 1 && resp[0] == 0x19) {
            printf("STATE: UNIT DISABLED\n");
            return 1;
        }
        msleep(150);
    }
    fprintf(stderr, "Timeout waiting for UNIT DISABLED\n");
    return 0;
}

static int wait_for_idling(cc_serial_t *s,
                           uint32_t enable_mask, uint32_t escrow_mask,
                           const cc_bill_table_t *bills,
                           int timeout_ms) {
    long deadline = (long)(clock() / (CLOCKS_PER_SEC / 1000)) + timeout_ms;
    uint8_t resp[16];
    char sbuf[64];
    int attempt = 0;

    while ((long)(clock() / (CLOCKS_PER_SEC / 1000)) < deadline) {
        int n = cc_poll(s, resp, sizeof(resp));
        if (n < 0) { msleep(100); continue; }

        printf("  -> %s\n", cc_status_string(resp, n, bills, sbuf, sizeof(sbuf)));

        if (n == 1 && resp[0] == 0x14) {
            printf("IDLING — validator ready\n");
            return 1;
        }

        if (n == 1 && resp[0] == 0x19) {
            if (attempt % 2 == 0) {
                cc_setup_status_t st;
                if (cc_get_status(s, &st) == CC_OK) {
                    printf("  GET_STATUS: enabled=0x%06X security=0x%06X\n",
                           st.enabled, st.security);
                    if (st.enabled == 0)
                        printf("  enabled mask still zero; re-sending ENABLE...\n");
                }
            }
            cc_enable_bill_types(s, enable_mask, escrow_mask);
            attempt++;
            msleep(250);
            continue;
        }

        msleep(150);
    }
    fprintf(stderr, "Timeout waiting for IDLING\n");
    return 0;
}

static void print_diagnostics(const cc_ident_t *ident,
                               const cc_bill_table_t *bills,
                               const char *hw_serial) {
    printf("\n========== DIAGNOSTICS ==========\n");
    printf("Part   : %s\n", ident->part);

    if (hw_serial && strcmp(hw_serial, ident->serial_no) != 0)
        printf("Serial : %s  *** MISMATCH WITH HW SERIAL: %s ***\n",
               ident->serial_no, hw_serial);
    else
        printf("Serial : %s\n", ident->serial_no);

    printf("Asset  :");
    for (int i = 0; i < 7; i++) printf(" %02X", ident->asset[i]);
    printf("\n");
    printf("Bills  : %d type(s) found\n", bills->count);
    printf("=================================\n\n");
}

int main(int argc, char *argv[]) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <port> <baud> [escrow|noescrow] [hw_serial]\n", argv[0]);
        return 1;
    }

    const char *port      = argv[1];
    int         baud      = atoi(argv[2]);
    int         escrow_mode = 1;
    const char *hw_serial  = NULL;

    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "noescrow") == 0)
            escrow_mode = 0;
        else
            hw_serial = argv[i];
    }

    signal(SIGINT, on_sigint);

    cc_serial_t *s = cc_serial_open(port, baud);
    if (!s) return 1;

    printf("Connected: %s @ %d\n", port, baud);

    cc_hardware_bus_reset(s, 200);

    printf("SOFTWARE RESET...\n");
    int r = cc_reset(s);
    if (r < 0)
        printf("RESET: %s (continuing anyway)\n", cc_strerror(r));
    else
        printf("RESET OK\n");

    if (!wait_until_disabled(s, 30000)) {
        fprintf(stderr, "Validator did not go DISABLED after reset\n");
        cc_serial_close(s);
        return 1;
    }

    cc_ident_t ident;
    r = cc_get_identification(s, &ident);
    if (r < 0) {
        fprintf(stderr, "IDENTIFICATION failed: %s\n", cc_strerror(r));
        cc_serial_close(s);
        return 1;
    }
    printf("IDENT: part=%s  serial=%s\n", ident.part, ident.serial_no);

    cc_bill_table_t bills;
    r = cc_get_bill_table(s, &bills);
    if (r < 0) {
        fprintf(stderr, "GET_BILL_TABLE failed: %s\n", cc_strerror(r));
        cc_serial_close(s);
        return 1;
    }
    printf("BILL TABLE:\n");
    for (int i = 0; i < CC_MAX_BILLS; i++) {
        if (bills.bills[i].valid)
            printf("  type %02d: %s\n", i, bills.bills[i].description);
    }

    print_diagnostics(&ident, &bills, hw_serial);

    uint32_t bill_mask = cc_bill_mask_from_table(&bills);
    if (bill_mask == 0) bill_mask = 0xFFFFFF;

    uint32_t enable_mask = bill_mask;
    uint32_t escrow_mask = escrow_mode ? bill_mask : 0;

    {
        uint8_t eb[3], sb[3];
        cc_mask_to_3bytes(enable_mask, eb);
        cc_mask_to_3bytes(escrow_mask, sb);
        printf("ENABLE: enable=%02X %02X %02X  escrow=%02X %02X %02X\n",
               eb[0], eb[1], eb[2], sb[0], sb[1], sb[2]);
    }
    
    r = cc_set_security(s, 0);
    if (r < 0) fprintf(stderr, "SET_SECURITY: %s\n", cc_strerror(r));
    else       printf("SET_SECURITY OK\n");

    {
        cc_setup_status_t st;
        if (cc_get_status(s, &st) == CC_OK)
            printf("GET_STATUS before: enabled=0x%06X security=0x%06X\n",
                   st.enabled, st.security);
    }

    r = cc_enable_bill_types(s, enable_mask, escrow_mask);
    if (r < 0) fprintf(stderr, "ENABLE_BILL_TYPES: %s\n", cc_strerror(r));
    else       printf("ENABLE_BILL_TYPES OK\n");

    {
        cc_setup_status_t st;
        if (cc_get_status(s, &st) == CC_OK) {
            printf("GET_STATUS after:  enabled=0x%06X security=0x%06X\n",
                   st.enabled, st.security);
            if (st.enabled == 0)
                printf("WARNING: enabled mask still zero after ENABLE\n");
        }
    }

    printf("Waiting for IDLING...\n");
    if (!wait_for_idling(s, enable_mask, escrow_mask, &bills, 12000)) {
        printf("WARNING: Did not reach IDLING.\n");
        printf("If GET_STATUS shows non-zero but state is still UNIT DISABLED,\n");
        printf("check hardware inhibit / external enable line.\n");
    }

    printf("Polling... Ctrl+C to stop\n");

    uint8_t  resp[16];
    char     sbuf[64];
    char     last_state[64] = {0};
    int      needs_enable   = 0;

    while (g_running) {
        int n = cc_poll(s, resp, sizeof(resp));
        if (n < 0) { msleep(100); continue; }

        cc_status_string(resp, n, &bills, sbuf, sizeof(sbuf));

        if (strcmp(sbuf, last_state) != 0) {
            printf("%s\n", sbuf);
            snprintf(last_state, sizeof(last_state), "%s", sbuf);
        }

        if (n == 1 && resp[0] == 0x13)
            needs_enable = 1;

        else if (n == 1 && resp[0] == 0x19 && needs_enable) {
            msleep(200);
            cc_enable_bill_types(s, enable_mask, escrow_mask);
            needs_enable = 0;
            last_state[0] = '\0';
        }

        else if (n == 2 && resp[0] == 0x80) {
            msleep(50);
            r = cc_stack(s);
            printf("STACK: %s\n", r < 0 ? cc_strerror(r) : "OK");
            last_state[0] = '\0';
        }

        msleep(150);
    }

    printf("\nStopped.\n");
    cc_serial_close(s);
    return 0;
}