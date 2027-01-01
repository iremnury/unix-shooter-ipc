# UNIX process control for a terminal shooter

This is the input and process-control layer for a terminal game. The course supplied the game engine, the level, interface headers and build system. İremnur Yıldız implemented the controller and the four C source files under [implementation](implementation/).

## Following a command

1. [ctl.sh](implementation/ctl.sh) writes a command byte to a named pipe. It can also signal the game process to pause.
2. [fifo_management.c](implementation/fifo_management.c) decodes movement and shooting commands. Shield and gather requests instead trigger a helper process.
3. [input_student.c](implementation/input_student.c) dynamically loads the FIFO library, queues input in a 64-slot ring and uses `fork` and `exec` for the helpers.
4. [shield.c](implementation/shield.c) and [gather.c](implementation/gather.c) send an encoded operation back through the pipe. The encoding separates a completed action from a request to spawn a child.

## Build and run locally

The original Linux environment uses GCC, Make, Bash, ncurses and libdl. Start with the original course scaffold and copy the four C files and the shell script from this repository into its `implementation/` directory. Keep the supplied `fifo_management.h` and `input_student.h` there. The game engine, interface headers, Makefile and level files are excluded from Git.

```bash
make fifo
bash run.sh 0000000001 fifo 1
```

The example uses a ten-digit demo seed. The automatic controller's route was written for the submission seed, so a different seed can change the outcome. The supplied launcher clears the previous `implementation/game.fifo` before each run. Run one session at a time in this folder.

A local smoke test checked the movement and firing commands, both helper processes and FIFO cleanup. It did not play through a full level.

Boğaziçi University · CMPE 322 · Fall 2026
