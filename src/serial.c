#include "serial.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/time.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

struct cc_serial {
    int fd;
};

static speed_t baud_to_speed(int baud) {
    switch (baud) {
        case 1200:   return B1200;
        case 2400:   return B2400;
        case 4800:   return B4800;
        case 9600:   return B9600;
        case 19200:  return B19200;
        case 38400:  return B38400;
        case 57600:  return B57600;
        case 115200: return B115200;
        default:
            fprintf(stderr, "[serial] Unsupported baud %d, defaulting to 9600\n", baud);
            return B9600;
    }
}

cc_serial_t *cc_serial_open(const char *port, int baud) {
    int fd = open(port, O_RDWR | O_NOCTTY | O_NDELAY);
    if (fd < 0) {
        fprintf(stderr, "[serial] open(%s): %s\n", port, strerror(errno));
        return NULL;
    }

    fcntl(fd, F_SETFL, 0);

    struct termios tty;
    memset(&tty, 0, sizeof(tty));
    if (tcgetattr(fd, &tty) != 0) {
        fprintf(stderr, "[serial] tcgetattr: %s\n", strerror(errno));
        close(fd);
        return NULL;
    }

    speed_t spd = baud_to_speed(baud);
    cfsetispeed(&tty, spd);
    cfsetospeed(&tty, spd);

    tty.c_cflag &= ~(PARENB | CSTOPB | CSIZE | CRTSCTS);
    tty.c_cflag |= CS8 | CREAD | CLOCAL;
    tty.c_lflag &= ~(ICANON | ECHO | ECHOE | ISIG);
    tty.c_iflag &= ~(IXON | IXOFF | IXANY | ICRNL | INLCR | IGNCR);
    tty.c_oflag &= ~OPOST;

    tty.c_cc[VMIN]  = 0;
    tty.c_cc[VTIME] = 0;

    if (tcsetattr(fd, TCSANOW, &tty) != 0) {
        fprintf(stderr, "[serial] tcsetattr: %s\n", strerror(errno));
        close(fd);
        return NULL;
    }

    tcflush(fd, TCIOFLUSH);

    cc_serial_t *s = malloc(sizeof(*s));
    if (!s) { close(fd); return NULL; }
    s->fd = fd;
    return s;
}

void cc_serial_close(cc_serial_t *s) {
    if (!s) return;
    close(s->fd);
    free(s);
}

int cc_serial_write(cc_serial_t *s, const uint8_t *buf, size_t len) {
    ssize_t n = write(s->fd, buf, len);
    if (n < 0) {
        fprintf(stderr, "[serial] write: %s\n", strerror(errno));
        return -1;
    }
    tcdrain(s->fd);
    return (int)n;
}

int cc_serial_read_exact(cc_serial_t *s, uint8_t *buf, size_t len, int timeout_ms) {
    size_t got = 0;

    struct timeval deadline;
    gettimeofday(&deadline, NULL);
    deadline.tv_sec  += timeout_ms / 1000;
    deadline.tv_usec += (timeout_ms % 1000) * 1000;
    if (deadline.tv_usec >= 1000000) {
        deadline.tv_sec++;
        deadline.tv_usec -= 1000000;
    }

    while (got < len) {
        struct timeval now;
        gettimeofday(&now, NULL);

        long diff_us = (deadline.tv_sec - now.tv_sec) * 1000000L
                     + (deadline.tv_usec - now.tv_usec);
        if (diff_us <= 0) break;

        struct timeval tv;
        tv.tv_sec  = diff_us / 1000000;
        tv.tv_usec = diff_us % 1000000;

        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(s->fd, &fds);

        int r = select(s->fd + 1, &fds, NULL, NULL, &tv);
        if (r <= 0) break;

        ssize_t n = read(s->fd, buf + got, len - got);
        if (n > 0) got += (size_t)n;
    }

    return (int)got;
}

void cc_serial_set_rts(cc_serial_t *s, int level) {
    int status;
    if (ioctl(s->fd, TIOCMGET, &status) < 0) return;
    if (level)
        status |= TIOCM_RTS;
    else
        status &= ~TIOCM_RTS;
    ioctl(s->fd, TIOCMSET, &status);
}

void cc_serial_flush(cc_serial_t *s) {
    tcflush(s->fd, TCIOFLUSH);
}