#!/usr/bin/env bash
# Safe compatibility entry point. No wildcard rm, no force bypass of leases.
# Active v4 users cause exit code 2. Old unleased resources are left alone.
set -eu
script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# Old -y flags remain accepted but never bypass the active-user check.
case "${1:-}" in -y|--yes|--force) shift ;; esac
for cleanup_program in "$script_dir/autodrrt_comm_cleanup" "$script_dir/../prebuilt/autodrrt_comm_cleanup"; do
  if [[ -x "$cleanup_program" ]]; then
    exec "$cleanup_program" "$@"
  fi
done
printf '%s\n' 'autodrrt_comm_cleanup is missing. Build/install the matching package; no resources were deleted.' >&2
exit 1
