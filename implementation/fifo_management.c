#include "fifo_management.h" // fifo path and command codes
#include <unistd.h> // read, close, unlink and ssize_t

#include <errno.h> // errno and error codes
#include <fcntl.h> // open and fd flags
#include <sys/stat.h> // fifo creation and file metadata


/*
fd: number for an open file or pipe
0: stdin
1: stdout
2: stderr
fifo: named pipe for communication between processes
bytes stay in a kernel buffer, not a regular file
*/
static int fifo_fd = -1; // -1 means fifo is not open



/*
create fifo and open read end
return 0 on success, -1 on error

errno: error code after a failed system call
*/
int fifo_init(void)
{
    if (fifo_fd != -1) {
        return 0; // already open
    }

/*
mkfifo(path, mode): create named pipe
mode 0600: owner read + write, no access for group or others
leading 0: octal
existing path keeps its permissions
return -1 on error, EEXIST means path already exists
*/
    if (mkfifo(FIFO_PATH, 0600) == -1 && errno != EEXIST) {
        return -1;
    }

    struct stat info; // file type and permissions


    // lstat: get metadata(&info) without following symlinks
    if (lstat(FIFO_PATH, &info) == -1) {
        return -1;
    }

    /*
    st_mode: type + permissions
    S_ISFIFO checks type
    */
    if (!S_ISFIFO(info.st_mode)) {
        errno = EINVAL; // invalid path type
        return -1;
    }

    /*
    open: return fd, or -1 on error
    flags joined with bitwise OR (|)
    flag O_RDONLY: read only
    flag O_NONBLOCK: no waiting for writers or data
    flag O_CLOEXEC: close fd on successful exec
    fork still inherits the fd
    */
    fifo_fd = open(FIFO_PATH, O_RDONLY | O_NONBLOCK | O_CLOEXEC);

    if (fifo_fd == -1) {
        return -1;
    }

    return 0;
}

/*
read next command
return op or spawn code, -1 for no command or error
*/
int fifo_read(void)
{
    if (fifo_fd == -1) {
        return -1; // fifo not open
    }

    while (1) {
        char command; // one byte per command
        /*
        read: copy one byte into command
        ssize_t: signed byte count, allows -1 for errors
        fifo is a byte stream, no message boundaries
        */
        ssize_t bytes_read = read(fifo_fd, &command, 1);

        if (bytes_read <= 0) {
            // signal interrupted read, retry on EINTR
            if (bytes_read == -1 && errno == EINTR) {
                continue;
            }

            /*
            eof (0): empty pipe, no writers
            fd stays open for future writers
            error EAGAIN/EWOULDBLOCK: writer exists, no data yet
            other errors also return -1
            errno matters only when read returns -1
            */
            return -1;
        }

        // controller letters to game ops
        switch (command) {
            case CMD_UP:
                return OP_UP;

            case CMD_DOWN:
                return OP_DOWN;

            case CMD_LEFT:
                return OP_LEFT;

            case CMD_RIGHT:
                return OP_RIGHT;

            case CMD_SHOOT:
                return OP_SHOOT;

            /*
            shield/gather: request a child process
            spawn code = OP_COUNT + op
            caller creates the child
            */
            case CMD_SHIELD:
                return FIFO_SPAWN(OP_SHIELD_ACTIVATE);

            case CMD_GATHER:
                return FIFO_SPAWN(OP_GATHER);
        }

        /*
        child sends '0' + op, subtract '0' to decode
        valid ops are below OP_COUNT
        run the op without spawning another child
        */
        if (command == FIFO_OP_CHAR(OP_SHIELD_ACTIVATE) ||
            command == FIFO_OP_CHAR(OP_GATHER)) {
            return command - '0';
        }

        // skip unknown characters
    }
}

/*
close fd and remove fifo path
return 0 on success, -1 on error
already closed or removed is okay
*/
int fifo_destroy(void)
{
    int result = 0; // keep error result during cleanup

    if (fifo_fd != -1) {
        // close fd, keep fifo path
        if (close(fifo_fd) == -1) {
            result = -1;
        }

        fifo_fd = -1; // stop using old fd
    }

    struct stat info;

    // check path itself, not symlink target
    if (lstat(FIFO_PATH, &info) == -1) {
        if (errno == ENOENT) {
            return result; // path gone, keep close result
        }

        return -1; // metadata error
    }

    // only remove a fifo
    if (!S_ISFIFO(info.st_mode)) {
        errno = EINVAL;
        return -1;
    }

    /*
    unlink: remove path, other open fds still work
    fifo lives until last open reference is closed

    error ENOENT: path already gone, okay
    path can change between lstat and unlink
    */
    if (unlink(FIFO_PATH) == -1 && errno != ENOENT) {
        result = -1;
    }

    return result;
}
