#!/bin/bash

# fifo carries commands
# pid identifies the game process
fifo="implementation/game.fifo"
game_pid=""

# retry while the game and fifo get ready
for ((attempt = 0; attempt < 200; attempt++)); do
    # ppid: parent pid
    # -P: its children
    # -x: exact process name
    candidate=$(pgrep -P "$PPID" -x game)

    # game may also be this script's direct parent
    if [[ "$(ps -p "$PPID" -o comm=)" == "game" ]]; then
        candidate="$PPID"
    fi

    # require a numeric pid and a named pipe
    if [[ "$candidate" =~ ^[0-9]+$ && -p "$fifo" ]]; then
        game_pid="$candidate"
        break
    fi

    sleep 0.05 # wait 50 ms before retrying
done

if [[ -z "$game_pid" ]]; then
    # >&2 sends the error to stderr, exit 1 means failure
    printf 'ctl.sh: game or fifo was not ready.\n' >&2
    exit 1
fi

# write command bytes to the game's fifo
send_command()
{
    [[ -p "$fifo" ]] || return 1
    # signal 0 checks existence and permission without sending a signal
    kill -0 "$game_pid" 2>/dev/null || return 1
    # open write end, send without newline, then close
    # opening waits for a reader if none is connected
    printf '%s' "$1" > "$fifo"
}

# repeat a direction with a short delay
move()
{
    # positional arguments, variables local to this function
    local direction="$1"
    local steps="$2"
    local i

    for ((i = 0; i < steps; i++)); do
        # || returns early if sending fails
        send_command "$direction" || return 1
        sleep 0.15
    done
}

# usr1 toggles pause through the game's signal handler
kill -USR1 "$game_pid" || exit 1
sleep 2

# request shield child, then shoot
send_command "sf" || exit 1
sleep 0.15

# toggle pause again after sending commands
kill -USR1 "$game_pid" || exit 1
sleep 0.15

# follow the route, stop the script if a move fails
move u 11 || exit 1
move l 2  || exit 1
move u 14 || exit 1
move l 1  || exit 1
move u 4  || exit 1
move r 1  || exit 1
move u 17 || exit 1
move r 2  || exit 1
move u 8  || exit 1
move r 2  || exit 1
move u 7  || exit 1
move l 2  || exit 1
