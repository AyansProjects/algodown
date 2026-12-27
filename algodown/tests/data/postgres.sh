#!/bin/sh
# A private disposable PostgreSQL instance. Never use an existing cluster.
set -eu
cd "$(dirname "$0")/../../.."
temp=$(mktemp -d /tmp/algodown-pg.XXXXXXXX)
cleanup() {
    if [ -f "$temp/db/postmaster.pid" ]; then
        pg_ctl -D "$temp/db" -m fast -w stop >/dev/null || return 1
    fi
    rm -rf "$temp"
}
trap cleanup EXIT
initdb -D "$temp/db" -E UTF8 --no-locale --username=algodown --auth-local=trust --auth-host=reject >/dev/null
pg_ctl -D "$temp/db" -l "$temp/server.log" -o "-c listen_addresses='' -k $temp" -w start >/dev/null
ALGODOWN_POSTGRES_SOCKET="$temp" "${PYTHON:-python3}" algodown/tests/data/parity.py postgres
