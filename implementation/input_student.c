#include "input_student.h" // signals, paths and ring declarations
#include <errno.h> // system call errors
#include <stddef.h> // null pointer macro
#include <dlfcn.h> // runtime library loading
#include <unistd.h> // fork, execl and _exit
#include "fifo_management.h" // fifo command encoding
#include <time.h> // clock_gettime and timespec
#include <sys/wait.h> // waitpid and WNOHANG
#include <sys/select.h> // pselect

// circular queue shared by normal input flow and signal handler
enum input_op ring[RING_SIZE];
int ring_head = 0; // next read position
int ring_tail = 0; // next write position
int ring_count = 0; // queued op count

static void *so_handle = NULL; // library handle, private to this file

// reset queue positions, old entries no longer count
void ring_init(void)
{
    ring_head = 0;
    ring_tail = 0;
    ring_count = 0;
}

// add op at tail, caller handles signal blocking
void ring_push(enum input_op op)
{
    if (ring_count == RING_SIZE) {
        return; // full queue, drop new op
    }

    ring[ring_tail] = op;
    ring_tail = (ring_tail + 1) % RING_SIZE; // wrap at end of array
    ring_count++;
}

// copy oldest op to caller, return 0 if empty or 1 if found
int ring_pop(enum input_op *op)
{
    if (ring_count == 0) {
        return 0;
    }

    *op = ring[ring_head]; // write through caller's pointer
    ring_head = (ring_head + 1) % RING_SIZE;
    ring_count--;

    return 1;
}

// signal handler queues an op for the game loop
void signal_handler(int signum)
{
    int saved_errno = errno; // preserve interrupted code's error state

    // usr1 means pause, term means quit
    if (signum == SIG_PAUSE) {
        ring_push(OP_PAUSE);
    } else if (signum == SIG_QUIT) {
        ring_push(OP_QUIT);
    }

    errno = saved_errno;
}

// install handlers, return 0 on success or -1 on failure
int signal_register(void)
{
    struct sigaction action = {0}; // start with zeroed settings

    action.sa_handler = signal_handler; // function called on delivery
    action.sa_flags = 0; // no SA_RESTART, interrupted calls may return EINTR

    // block both input signals while either handler runs
    sigemptyset(&action.sa_mask);
    sigaddset(&action.sa_mask, SIG_PAUSE);
    sigaddset(&action.sa_mask, SIG_QUIT);

    // install new action, NULL means old action is not saved
    if (sigaction(SIG_PAUSE, &action, NULL) == -1) {
        return -1;
    }

    if (sigaction(SIG_QUIT, &action, NULL) == -1) {
        // undo registration, keep the original error
        int saved_errno = errno;
        signal_unregister();
        errno = saved_errno;
        return -1;
    }

    return 0;
}

// restore default actions, not previously installed custom handlers
void signal_unregister(void)
{
    struct sigaction action = {0};

    action.sa_handler = SIG_DFL; // use the os default signal action
    sigemptyset(&action.sa_mask);

    sigaction(SIG_PAUSE, &action, NULL);
    sigaction(SIG_QUIT, &action, NULL);
}

// load shared library and check required functions
int so_load(const char *path)
{
    if (path == NULL || so_handle != NULL) {
        return -1;
    }

    void *handle = dlopen(path, RTLD_NOW); // resolve symbols immediately

    if (handle == NULL) {
        return -1;
    }

    const char *symbols[] = { // init, read and cleanup entry points
        SO_SYM_INIT,
        SO_SYM_READ,
        SO_SYM_DESTROY
    };

    for (int i = 0; i < 3; i++) {
        dlerror(); // clear previous loader error

        void *address = dlsym(handle, symbols[i]); // find symbol by name
        const char *error = dlerror(); // loader errors use dlerror, not errno

        if (error != NULL || address == NULL) {
            dlclose(handle); // release library if a required symbol is missing
            return -1;
        }
    }

    so_handle = handle; // keep handle only after all checks pass
    return 0;
}

// release our library reference and clear handle
void so_unload(void)
{
    if (so_handle != NULL) {
        dlclose(so_handle);
        so_handle = NULL;
    }
}


// look up and call a library function by name
int so_call(const char *symbol)
{
    if (so_handle == NULL || symbol == NULL) {
        return -1;
    }

    dlerror(); // clear old loader error before lookup

    void *address = dlsym(so_handle, symbol);
    const char *error = dlerror();

    if (error != NULL || address == NULL) {
        return -1;
    }

    // function pointer: no arguments, returns int
    int (*function)(void) = (int (*)(void))address;

    return function(); // pass library result back to caller
}

// fork a child and replace it with the selected helper
pid_t child_create(enum input_op op)
{
    const char *path;

    // only shield and gather have helper programs
    if (op == OP_SHIELD_ACTIVATE) {
        path = SHIELD_PATH;
    } else if (op == OP_GATHER) {
        path = GATHER_PATH;
    } else {
        errno = EINVAL; // unsupported operation
        return -1;
    }

    // fork: -1 on failure, 0 in child, child pid in parent
    pid_t pid = fork();

    if (pid == -1) {
        return -1;
    }

    if (pid == 0) {
        signal_unregister(); // child inherited parent's handlers

        // fork also copies the signal mask
        sigset_t input_signals;
        sigemptyset(&input_signals);
        sigaddset(&input_signals, SIG_PAUSE);
        sigaddset(&input_signals, SIG_QUIT);

        // unblock input signals before exec, which preserves the mask
        if (sigprocmask(SIG_UNBLOCK, &input_signals, NULL) == -1) {
            _exit(127);
        }

        // replace child program, second path is argv[0], NULL ends arguments
        execl(path, path, (char *)NULL);

        _exit(127); // exec failed, exit without flushing inherited stdio buffers
    }

    return pid; // parent continues, exec success is not checked here
}


// drain available fifo commands into queue or spawn helpers
int dispatch(void)
{
    if (so_handle == NULL) {
        return -1;
    }

    sigset_t input_signals; // set of signals to block around queue updates
    sigemptyset(&input_signals);
    sigaddset(&input_signals, SIG_PAUSE);
    sigaddset(&input_signals, SIG_QUIT);

    while (1) {
        int code = so_call(SO_SYM_READ); // read through loaded fifo library

        if (code == -1) {
            break; // no command or read error, same return code
        }

        if (code == FIFO_SPAWN(OP_SHIELD_ACTIVATE) ||
            code == FIFO_SPAWN(OP_GATHER)) {
            enum input_op op = (enum input_op)(code - OP_COUNT); // decode spawn request

            if (child_create(op) == -1) {
                return -1;
            }
        } else if (code >= 0 && code < OP_COUNT) {
            sigset_t previous_mask; // save current mask for restoration

            // keep signal handler from interrupting this queue update
            if (sigprocmask(SIG_BLOCK, &input_signals,
                            &previous_mask) == -1) {
                return -1;
            }

            ring_push((enum input_op)code);

            // restore exact old mask, including any already blocked signals
            if (sigprocmask(SIG_SETMASK, &previous_mask, NULL) == -1) {
                return -1;
            }
        }
    }

    return 0;
}

// prepare queue, library, signals and fifo in order
int input_init(void)
{
    ring_init();

    if (so_load(SO_PATH) == -1) {
        return -1;
    }

    if (signal_register() == -1) {
        so_unload(); // release what was already initialized
        return -1;
    }

    if (so_call(SO_SYM_INIT) == -1) {
        // undo partial setup if fifo initialization fails
        so_call(SO_SYM_DESTROY);
        signal_unregister();
        so_unload();
        return -1;
    }

    return 0;
}

// clean up fifo before unloading its library
void input_shutdown(void)
{
    so_call(SO_SYM_DESTROY);
    signal_unregister();
    so_unload();
}


// elapsed-time clock, unaffected by wall clock adjustments
static long long monotonic_ns(void)
{
    struct timespec now; // seconds + nanoseconds

    if (clock_gettime(CLOCK_MONOTONIC, &now) == -1) {
        return -1;
    }

    return (long long)now.tv_sec * 1000000000LL + now.tv_nsec; // total ns
}

// collect finished children so they do not stay as zombies
static void reap_children(void)
{
    while (1) {
        // -1: any child, NULL: ignore status, WNOHANG: do not wait
        pid_t pid = waitpid(-1, NULL, WNOHANG);

        if (pid > 0) {
            continue; // collected one child, check for more
        }

        if (pid == -1 && errno == EINTR) {
            continue; // interrupted by signal, retry
        }

        break; // no finished child or another wait error
    }
}


// return op count, or -1 on failure, wait up to timeout_ms
int input_poll(int timeout_ms, enum input_op *ops, int max_ops)
{
    if (ops == NULL || max_ops <= 0) {
        return 0; // no output space
    }

    if (so_handle == NULL) {
        return -1;
    }

    long long start = monotonic_ns(); // start of timeout budget

    if (start == -1) {
        return -1;
    }

    sigset_t input_signals;
    sigset_t previous_mask;
    sigemptyset(&input_signals);
    sigaddset(&input_signals, SIG_PAUSE);
    sigaddset(&input_signals, SIG_QUIT);

    // block input signals while reading and changing the queue
    if (sigprocmask(SIG_BLOCK, &input_signals, &previous_mask) == -1) {
        return -1;
    }

    int result = 0; // number of ops copied, -1 on error

    while (1) {
        reap_children();

        if (dispatch() == -1) {
            result = -1;
            break;
        }

        // drain queue without exceeding caller's array capacity
        while (result < max_ops && ring_pop(&ops[result])) {
            result++;
        }

        // return immediately if input arrived or waiting is disabled
        if (result > 0 || timeout_ms <= 0) {
            break;
        }

        long long now = monotonic_ns();

        if (now == -1) {
            result = -1;
            break;
        }

        // convert ms to ns and subtract time already spent
        long long remaining =
            (long long)timeout_ms * 1000000LL - (now - start);

        if (remaining <= 0) {
            break;
        }

        // cap each wait at 1 ms to check fifo again soon
        if (remaining > 1000000LL) {
            remaining = 1000000LL;
        }

        struct timespec delay = {0, (long)remaining}; // seconds, nanoseconds

        // no fds watched, sleep with previous signal mask temporarily restored
        // pselect swaps mask atomically, restores blocked mask on return
        // signal interruption is expected, loop again to collect queued ops
        if (pselect(0, NULL, NULL, NULL, &delay, &previous_mask) == -1 &&
            errno != EINTR) {
            result = -1;
            break;
        }
    }

    int saved_errno = errno; // keep error while restoring caller's mask

    if (sigprocmask(SIG_SETMASK, &previous_mask, NULL) == -1) {
        return -1;
    }

    errno = saved_errno;
    return result;
}
