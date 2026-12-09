# X4 integration: verify at your PC

Everything below is written from memory of X4's modding surface and has **never run in X4**.
Game calls are isolated in `mod/x4mp_core/ui/x4mp/x4_adapter.lua`; MD in `md/x4mp.xml`.

1. **Extension loads.** Copy `mod/x4mp_core` to `<X4>/extensions/`, enable it, check the debug log
   (`-debug all -logfile`) for XML/diff errors.
2. **Diff patches.** Unpack `libraries/jobs.xml` / `god.xml` from the game catalogs and confirm the
   root and XPaths in our `libraries/*.xml`. Removing all of `god.xml` products may break start-up.
3. **DLL loading from Lua.** Does `ffi.load("extensions/x4mp_core/x4mp_plugin.dll")` work in the UI
   Lua sandbox? If not, alternatives: a proxy DLL, or an existing loader (e.g. SirNukes mod support APIs).
   Build the DLL on Windows: `cmake -S client/native -B build -A x64` (Winsock path is uncompiled so far).
4. **Moving proxy ships each frame (the real blocker).** Find an exported setter (position/velocity)
   usable from Lua FFI, or fall back to MD-driven movement. Until then `adapter.move` is a no-op.
5. **Local ship sampling.** Confirm `GetPlayerOccupiedShipID`, `GetComponentData` attribute names,
   units, handedness (X4 is left-handed Y-up; wire format assumes the same everywhere), rotation->quaternion, velocity.
6. **Per-frame hook** for `Bridge.frame()` and the `require` path for extension Lua files.
7. **MD:** `create_ship` / `destroy_object` attributes; ui-event param passing.
8. **Pause/SETA lockout:** not started; needs a Lua/MD hook found in step 6.

What *is* tested without X4: relay (cargo test), core + session (test_core), UDP worker (bot e2e),
and the plugin's C ABI exactly as Lua would call it (`tools/plugin_e2e.py`).
