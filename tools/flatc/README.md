Place bundled Linux `flatc` here for offline builds.

Directory layout:

- `tools/flatc/linux/flatc` (preferred)
- `tools/flatc/linux/flatc.exe` (accepted fallback)

Resolution order in `ShmRpcSidl.cmake`:

1. `FLATC_EXECUTABLE` argument passed to `shmrpc_generate_sidl()`
2. system `flatc` from `PATH`
3. bundled binary under `tools/flatc/linux/`

Config knobs:

- `SHMRPC_FLATC_USE_BUNDLED` (default `ON`)
- `SHMRPC_FLATC_BUNDLED_ROOT` (default `tools/flatc/linux`)
    