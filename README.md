# libcashcode

C library for communicating with CashCode bill validators over serial port using the CCNET protocol.

## Structure

```
├── inc/
│   ├── cashcode.h
│   └── serial.h
├── src/
│   ├── cashcode.c
│   └── serial.c
├── tests/
│   └── check.c
└── Makefile
```

## Build

```bash
make
```

## Usage

```bash
./build/check <port> <baud> [noescrow] [hw_serial]
```

```bash
./build/check /dev/ttyUSB0 9600
./build/check /dev/ttyUSB0 9600 noescrow
./build/check /dev/ttyUSB0 9600 SN123456
```