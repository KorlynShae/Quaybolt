#!/usr/bin/env bash
set -euo pipefail
if (( $# == 0 )); then set -- 24.04 26.04; fi
for version in "$@"; do
    bash "$(dirname "$0")/run.sh" ubuntu "$version"
done
