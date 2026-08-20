#!/bin/sh
set -eu

source_dir=${1:?}
output_dir=${2:?}
mkdir -p "$output_dir"
install -m 0755 "$source_dir/thermostat-app" "$output_dir/madoka-matter-armv6"
install -m 0644 "$source_dir/elf-attributes.txt" "$source_dir/qemu-smoke.txt" "$output_dir/"
