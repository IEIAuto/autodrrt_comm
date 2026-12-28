# Prebuilt Community Edition Runtime Binaries

Download the matching architecture archive (`x86_64` or `aarch64`) from the
GitHub Releases page and unpack its `prebuilt/` files into this directory:

- `libautodrrt_comm.so` / `libautodrrt_comm.so.1` / `libautodrrt_comm.so.0.5.0`
- `libautodrrt_comm_heaphook.so` / `libautodrrt_comm_heaphook.so.1` / `libautodrrt_comm_heaphook.so.0.5.0`
- `autodrrt_comm_cleanup`

Verify SHA256 checksums against the release `.SHA256SUMS` file before use.
Runtime binaries are governed by `LICENSE-SDK` (free Community Edition,
full zero-copy performance, up to 1 active topic at a time per UID).
