# X-Plane crash after the A380 is reloaded or swapped (Windows)

`A380XWasm` runs FlyByWire's modules with wasmtime 51. On Windows, wasmtime registers two process-wide exception
handlers the first time an `Engine` is made. `XPluginStop` was empty, so they stayed registered when X-Plane unloaded
the plugin. The next exception anywhere in X-Plane, even one that would be handled normally, then called code that was no
longer in memory, and X-Plane closed with `0xc0000005` in `ntdll.dll`.

## Fix

- `XPluginStop` calls wasmtime's `Engine::unload_process_handlers()` on Windows. `ENGINE` keeps one engine for it.
- That call panics if another `Engine` is alive. Each module's `wasm-epoch` thread holds one and was never waited for,
  so `MsfsModule`'s `Drop` now joins it. The thread could also have woken up in unloaded code.
- macOS behaves as before, apart from the joined threads.

## Status

- **This source has not been compiled or run yet.** It needs a Windows build and a reload test.
- The same removal, patched into the Windows binary of build 0.2.0-alpha.20261224, was tested in X-Plane at EDDF: three
  aircraft reloads, then a swap to the Cessna 172 and back, without a crash. Without the patch the first reload crashed.

Test after a build: load the A380, run `sim/operation/reload_aircraft` a few times, switch to another aircraft and back.
`Log.txt` must not contain `panic in XPluginStop`.