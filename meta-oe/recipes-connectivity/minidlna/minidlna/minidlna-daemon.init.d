#!/bin/sh

NAME="minidlna"
DAEMON=/usr/sbin/minidlnad
SCRIPTNAME=/etc/init.d/$NAME
# minidlnad forks into the background and writes this file itself, there is no pid of it to be had here ($! is empty)
PIDFILE=/var/run/$NAME/$NAME.pid
CONF=/etc/$NAME.conf
ARGS="-f $CONF"

# Exit if the package is not installed
[ -x "$DAEMON" ] || exit 0

# PID: the pids of the daemon and of its scanner, which has the same name; fails when it does not run. The pid file may be stale
# or missing (a daemon started with another one), so the name is the fallback.
find_pid() {
    PID=
    [ -r "$PIDFILE" ] && PID=`cat "$PIDFILE"`
    if [ -n "$PID" ] && kill -0 $PID 2>/dev/null; then
        return 0
    fi
    PID=`pidof minidlnad 2>/dev/null`
    [ -n "$PID" ]
}

is_running() {
    for p in $PID; do
        kill -0 $p 2>/dev/null && return 0
    done
    return 1
}

start_function() {

    export PATH=$PWD:$PATH

    if find_pid; then
        echo "$SCRIPTNAME already running with PID #$PID";
        exit 0
    fi
    rm -f ${PIDFILE}

    $DAEMON $ARGS
}

stop_function() {

    export PATH=$PWD:$PATH

    if ! find_pid; then
        echo "${SCRIPTNAME} not running";
        rm -f ${PIDFILE}
        exit 1;
    fi
    kill -INT $PID

    # the daemon closes its database first: do not return before it is gone, a caller looks at once whether it still runs
    tries=0
    while is_running && [ $tries -lt 10 ]; do
        sleep 1
        tries=`expr $tries + 1`
    done
    rm -f ${PIDFILE}
}

case $1 in
    "start")
        start_function
        ;;
    "stop")
        stop_function
        ;;
    *)
    echo "Usage: $0 {start | stop}"

esac
