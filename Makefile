CC      = gcc
CFLAGS  = -Wall -Wextra -O2 -std=c99 -D_DEFAULT_SOURCE -I$(INC_DIR)
LDFLAGS =

SRC_DIR   = src
INC_DIR   = inc
TEST_DIR  = tests
BUILD_DIR = build

LIB_SRC = $(SRC_DIR)/serial.c $(SRC_DIR)/cashcode.c
LIB_OBJ = $(patsubst $(SRC_DIR)/%.c, $(BUILD_DIR)/%.o, $(LIB_SRC))

TEST_SRC = $(TEST_DIR)/check.c
TEST_BIN = $(BUILD_DIR)/check

.PHONY: all clean

all: $(TEST_BIN)

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TEST_BIN): $(LIB_OBJ) $(TEST_SRC) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -o $@ $(LIB_OBJ) $(TEST_SRC) $(LDFLAGS)

clean:
	rm -rf $(BUILD_DIR)