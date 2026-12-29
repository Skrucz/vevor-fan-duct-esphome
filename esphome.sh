#!/usr/bin/env bash
# ESPHome at a pinned version, run in Docker (the local Python cannot run it).
# Usage: ./esphome.sh config|compile|run|logs vevor-fan.yaml [--device /dev/ttyUSB0|<ip>]
set -euo pipefail

IMAGE=ghcr.io/esphome/esphome:2026.10.1
cd "$(dirname "$0")"

# label=disable: on Fedora SELinux blocks the container from reading the repo.
args=(--rm --security-opt label=disable -v "$PWD":/config -v esphome-vevor-cache:/cache --network host)
# Log viewing (logs, run) subscribes to states by default, and then the ESP takes it for HA
# and does not end the takeover after 5 min without HA.
args+=(-e ESPHOME_LOG_STATES=false)
[ -t 0 ] && [ -t 1 ] && args+=(-it)

# The container gets serial ports only for commands that talk to the module.
case "${1:-}" in
  run | upload | logs)
    for dev in /dev/ttyUSB* /dev/ttyACM*; do
      [ -e "$dev" ] && args+=(--device "$dev")
    done
    ;;
esac

exec docker run "${args[@]}" "$IMAGE" "$@"
