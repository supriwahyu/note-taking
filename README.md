# Skyrim Chronicles — C Note-Taking App for Android

A pure **C11 + OpenGL ES 2.0** note-taking app for Android (`NativeActivity`) styled after an **old Skyrim leather-bound journal & aged parchment notebook**.

## Features
- **Old Skyrim Tome Aesthetic**: Procedural GLES2 aged parchment shader (paper grain, tea-stained blotches, burned vignette edges, candlelight warmth, ruled ink lines), weathered leather header with brass corner brackets, crimson wax-seal `+` button, and Skyrim-style diamond quest markers (`◆`).
- **Serif Book Typography**: Embedded anti-aliased `Noto Serif` font atlas (`src/font_atlas.h`) with zero external runtime font dependencies.
- **Journal Management**:
  - **Chronicles Index**: Search/filter entries, tap the left diamond to pin/bookmark, tap an entry to open, or tap the wax seal `+` to inscribe a new entry.
  - **Parchment Editor**: Editable title & word-wrapped body, tap-to-place cursor, auto-save (`Inscribed`), pin toggle, soft keyboard toggle, and `"Burn this parchment?"` delete confirmation modal.
- **Atomic Persistence**: Stores notes as UTF-8 `.txt` files in Android `internalDataPath` (or `~/.local/share/skyrim-notes` on Linux) using temp-file + `rename()`.

## Project Structure
- `src/notes_store.h` / `src/notes_store.c` — Note data model & atomic disk persistence
- `src/renderer.h` / `src/renderer_gles2.c` — OpenGL ES 2.0 procedural parchment/leather shaders & text batcher
- `src/font_atlas.h` — Embedded Noto Serif font atlas
- `src/ui.h` / `src/ui.c` — Journal UI, word-wrapping, touch & keyboard handling
- `src/platform.h` — Platform abstraction
- `src/platform_android.c` — Android `NativeActivity` + EGL + JNI soft keyboard backend
- `src/platform_sdl.c` — Linux SDL2 + OpenGL ES 2.0 desktop preview backend
- `android/` — Gradle + CMake NDK project (`com.skyrimnotes.app`)
- `tests/test_notes.c` — C unit tests for note persistence

## Building & Testing on Linux (Desktop Simulator)
```bash
make
make test
./skyrim-notes
```

## Building the Android APK
Open `android/` in Android Studio (with Android NDK & CMake 3.22.1 installed), or build from the command line with Gradle:
```bash
cd android
gradle assembleDebug
```
The resulting APK (`android/app/build/outputs/apk/debug/app-debug.apk`) can be installed with `adb install`.
