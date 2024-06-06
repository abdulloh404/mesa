#!/bin/sh

echo "My PID: $$"
echo "Parent PID: $PPID"
echo "Process group: $(ps -o pgid= -p $$)"

# String to hold child process IDs
child_pids=""
SLEEP_TIME_SEC=300

# Function to start a child process
start_child() {
    # Example child process (sleeps for a long time)
    sleep $SLEEP_TIME_SEC &
    echo "Child $! sleeping for $SLEEP_TIME_SEC seconds"
    # Append the PID of the child process to the string
    child_pids="$child_pids $!"
    echo "Started child process with PID $!"
}

# Function to be executed when SIGTERM is received
handle_sigterm() {
    echo "SIGTERM received by PID $$ at $(date)" | tee -a /tmp/sigterm_test.log
    echo "Process tree before cleanup:" | tee -a /tmp/sigterm_test.log
    ps auxww | tee -a /tmp/sigterm_test.log

    # Loop over child PIDs and send SIGTERM
    for pid in $child_pids; do
        if kill -0 "$pid" 2>/dev/null; then
            echo "Sending SIGTERM to child process $pid" | tee -a /tmp/sigterm_test.log
            kill -SIGTERM "$pid" 2>/dev/null
        else
            echo "Child process $pid already terminated" | tee -a /tmp/sigterm_test.log
        fi
    done

    echo "Waiting for children to terminate..." | tee -a /tmp/sigterm_test.log
    sleep 2

    echo "Process tree after cleanup:" | tee -a /tmp/sigterm_test.log
    ps auxww | tee -a /tmp/sigterm_test.log

    # Exit the script
    echo "Exiting gracefully" | tee -a /tmp/sigterm_test.log
    exit 0
}

# Trap multiple signals for better coverage
trap 'handle_sigterm' TERM INT QUIT

echo "Signal handlers installed, starting child processes..." | tee -a /tmp/sigterm_test.log

# Start a few child processes
start_child
start_child
start_child

echo "All children started, waiting..." | tee -a /tmp/sigterm_test.log

# Wait for child processes to finish
wait

