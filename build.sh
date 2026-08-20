#!/bin/sh
set -eu
case "${1:-}" in
 native) docker build --platform linux/amd64 --target native -f packaging/Dockerfile -t madoka-bridge-native:0.1.0 . ;;
 test) docker build --platform linux/amd64 --target test -f packaging/Dockerfile -t madoka-bridge-test:0.1.0 .; docker run --rm --platform linux/amd64 madoka-bridge-test:0.1.0 ;;
 format) docker build --platform linux/amd64 --target tooling -f packaging/Dockerfile -t madoka-bridge-tooling:0.1.0 .; docker run --rm --platform linux/amd64 -v "$PWD:/src" madoka-bridge-tooling:0.1.0 tools/format.sh format ;;
 lint) docker build --platform linux/amd64 --target tooling -f packaging/Dockerfile -t madoka-bridge-tooling:0.1.0 .; docker run --rm --platform linux/amd64 -v "$PWD:/src:ro" madoka-bridge-tooling:0.1.0 tools/format.sh check ;;
 package-armv6) docker build --platform linux/amd64 --target armv6 -f packaging/Dockerfile -t madoka-bridge-builder:0.1.0 .; mkdir -p dist; docker run --rm --platform linux/amd64 -v "$PWD/dist:/out" madoka-bridge-builder:0.1.0 ;;
 matter) docker build --platform linux/amd64 --target matter-armv6 -f packaging/Dockerfile -t madoka-matter:1.5.1.0 .; mkdir -p dist/matter; docker run --rm --platform linux/amd64 -v "$PWD/dist/matter:/out" madoka-matter:1.5.1.0 ;;
 *) echo "Usage: $0 native|test|format|lint|package-armv6|matter" >&2; exit 2 ;;
esac
