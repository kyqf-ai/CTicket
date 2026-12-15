# cticket

[中文](README.md)

A C99 library for multi-part tickets and multi-page reports on dot-matrix printers, with a Win32
printing backend: grid-based templates, variable binding, deterministic layout, preview, a
UI-independent visual editor core, and import of FastReport 2.x (`.frf`) templates.
No third-party dependencies. MIT licensed.

**Status: preview (0.x).** The portable core is tested with ASan/UBSan. The Win32 layer has been
exercised against a mock GDI only and has **not** been validated on real printers.

## Build

    sh build.sh                                   # Linux / macOS: build and test
    cmake -S . -B build && cmake --build build    # CMake

Or add `dist/cticket.h` and `dist/cticket.c` to your project
(define `CTICKET_OMIT_WIN32` on non-Windows platforms).

Detailed documentation in `docs/` is currently in Chinese. The public API is in `include/cticket.h`.
