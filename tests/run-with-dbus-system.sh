#!/bin/sh
set -eu

: "${DBUS_SESSION_BUS_ADDRESS:?dbus-run-session is required}"
export DBUS_SYSTEM_BUS_ADDRESS="$DBUS_SESSION_BUS_ADDRESS"

exec "$@"
