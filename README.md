# UNIX interprocess communication for a terminal shooter

I built an input system that lets a Bash controller move a ship, fire and request help from child processes while a terminal game keeps running. The project combines a named pipe (FIFO), UNIX signals, a dynamically loaded C library and a bounded input queue.

The course supplied the game engine and level. This repository contains the [controller and four C source files](implementation/) that connect external processes to the game loop.

## Following a shield request

The controller sends a shield request and a firing command together as `sf`. Those two bytes take different paths through the system.

1. [ctl.sh](implementation/ctl.sh) waits for the game process and its FIFO, then writes the bytes to `implementation/game.fifo`.
2. [fifo_management.c](implementation/fifo_management.c) decodes `f` as an ordinary firing operation. It decodes `s` as a request to start a helper.
3. [input_student.c](implementation/input_student.c) calls `fork` and `execl` to run [shield.c](implementation/shield.c). The helper writes an encoded shield operation back to the FIFO.
4. The input layer queues the returned operation for the game loop. The distinct encoding prevents the reply from spawning another child. [gather.c](implementation/gather.c) uses the same protocol.

Because the helper runs independently, the game can receive the firing operation before the shield reply, even though the controller sent `s` first.

## Keeping the game loop responsive

| Concern | Implementation |
| --- | --- |
| Input without a writer | The FIFO opens in nonblocking mode, so the game can continue while the controller is idle. |
| Pause and quit | Signal handlers queue operations for `SIGUSR1` and `SIGTERM`. The polling code masks these signals while updating the shared queue. |
| Bursts of commands | A 64-slot ring buffer preserves the order of queued operations. When full, it drops new arrivals. |
| Idle time and cleanup | `pselect` bounds each wait. `waitpid` with `WNOHANG` collects finished helpers without waiting for active ones. |
| Library lifetime | The input layer loads the FIFO library with `dlopen`, resolves its functions with `dlsym` and destroys the FIFO before unloading the library. |

## Build and run with the course files

Use the original Linux game scaffold with GCC, Make, Bash, ncurses and libdl. Copy the contents of [implementation/](implementation/) into the scaffold’s directory of the same name. Keep the supplied `fifo_management.h` and `input_student.h` in place. The engine, headers, launcher, Makefile and levels are excluded from this repository.

From the game root, build the FIFO target and run level 1 with a ten-digit demo seed.

```bash
make fifo
bash run.sh 0000000001 fifo 1
```

The launcher clears the previous FIFO on startup, so run one session per directory. The scripted route depends on the seed. With the demo seed, the game outcome may differ from the course run.

## Verification

A local smoke test checked movement and firing commands, both helper processes and FIFO cleanup. Completing the level with the scripted route is a separate gameplay check.

## Credits

İremnur Yıldız · Boğaziçi University · CMPE 322 · Fall 2026

Individual project. I implemented the controller, FIFO library, input handling and helper processes.
