Local alterations to DXVK 9e57fa0b2c5b495ba1c890017d659935e5f1df65.
These patches are not upstream source versions. Apply only to the pinned source.
The original source and these alterations retain the accompanying zlib license.

- d3d9-factory-reference.patch: balance Direct3DCreate9's owned factory reference
  after Com acquires its own; reject a null factory before querying the bridge.
- native-shared-runtime.patch: use the host C++/GCC shared runtime for native
  modules, preserving Windows linkage. This avoids duplicate exception pools
  retained by statically bundled libstdc++ when unloading native libraries.
- sdl3-live-fullscreen-mode.patch: apply a new display mode to the existing
  SDL3 fullscreen window and synchronize it before resetting the back buffer.
- quiet-default-render-states.patch: let the Wayland compositor place its
  toplevels and log only non-default unsupported render states as warnings.

Reference: https://github.com/doitsujin/dxvk/commit/9e57fa0b2c5b495ba1c890017d659935e5f1df65
Original constructor: Jeff <alpyne.dreams@gmail.com>, commit
60e523b4bf9c30d4794094710c5ac5214ad78561.
Original native runtime flags: Joshua Ashton <joshua@froggi.es>, commit
1157b235ccc2e93be1166978e8610908ec7d9c8d.

The full GPU shutdown sanitizer gate is still open: this environment's Mesa
llvmpipe reports 320 bytes after Vulkan driver teardown. The factory and native
exception-pool leaks are corrected, not suppressed. No game-playability claim.
