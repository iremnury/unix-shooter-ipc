#include "fifo_management.h" // fifo path and operation codes

#include <errno.h> // errno and EINTR
#include <fcntl.h> // open and fd flags
#include <sys/stat.h> // fstat and file type check
#include <unistd.h> // write, close and sleep

// child sends one shield op, exit 0 on success or 1 on failure
int main(void)
{
    // write only, nonblocking open fails with ENXIO if no reader exists
    int fd = open(FIFO_PATH, O_WRONLY | O_NONBLOCK);

    if (fd == -1) {
        return 1;
    }

    struct stat info; // metadata for the opened descriptor

    // fstat checks the opened object, S_ISFIFO checks its type
    if (fstat(fd, &info) == -1 || !S_ISFIFO(info.st_mode)) {
        close(fd); // release fd before leaving on error
        return 1;
    }

    char command = FIFO_OP_CHAR(OP_SHIELD_ACTIVATE); // encode op as '0' + op
    ssize_t bytes_written; // signed count, -1 means write error

    // send one byte, retry only if interrupted by a signal
    // full nonblocking pipe gives EAGAIN, handled as failure below
    do {
        bytes_written = write(fd, &command, 1);
    } while (bytes_written == -1 && errno == EINTR);

    int close_status = close(fd); // release write end, keep close result

    // both writing and closing must succeed
    if (bytes_written != 1 || close_status == -1) {
        return 1;
    }

    sleep(1); // wait up to one second after sending, signals may interrupt

    return 0;
}
