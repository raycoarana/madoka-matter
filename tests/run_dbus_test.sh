#!/bin/sh
set -eu

runtime_dir="$(mktemp -d)"
address_file="$runtime_dir/address"
pid_file="$runtime_dir/pid"

cleanup() {
  if [ -s "$pid_file" ]; then
    kill "$(cat "$pid_file")" 2>/dev/null || true
  fi
  rm -rf "$runtime_dir"
}
trap cleanup EXIT INT TERM

dbus-daemon --session --fork --print-address=3 --print-pid=4 3>"$address_file" 4>"$pid_file"
DBUS_SYSTEM_BUS_ADDRESS="$(cat "$address_file")" "$1"
