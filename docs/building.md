# Building

Requires [premake](https://premake.github.io/) and a C++20 compiler.

Clone with submodules:

```powershell
git clone --recurse-submodules https://github.com/metava8265/gtaviscripthook.git
cd gtaviscripthook
```

Then build:

```powershell
.\release.ps1
```

This builds `build/winmm.dll` and the native bindings in `ext/natives/`.

The first build downloads wasmtime.

If MSYS2 is not in `C:/msys64`, set `MSYS2_ROOT`.
