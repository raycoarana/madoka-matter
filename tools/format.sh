#!/bin/sh
set -eu

mode=${1:-format}
files=$(find include matter src tests -type f \( -name '*.cpp' -o -name '*.hpp' \) | sort)

case "$mode" in
  format)
    # shellcheck disable=SC2086
    clang-format -i $files
    ;;
  check)
    # --dry-run with -Werror provides a non-mutating CI check.
    # shellcheck disable=SC2086
    clang-format --dry-run --Werror $files
    ;;
  *)
    echo "Usage: $0 format|check" >&2
    exit 2
    ;;
esac
