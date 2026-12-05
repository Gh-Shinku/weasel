---
name: weasel-build-package
description: Configure dependencies (librime, Boost 1.84.0), build x64 and Win32 Release binaries with Visual Studio 2022, and package a Weasel NSIS installer without disrupting an active WeaselServer.
---

# Weasel Local Build & NSIS Packaging

Use this workflow inside a build worktree (never inside the read-only `weasel-master/`).

## 1. Install Prebuilt `librime`

To avoid killing the user's running `WeaselServer.exe`, run `get-rime.ps1` with `-extract $true` (do **not** pass `-use dev` while typing with Weasel):

```powershell
.\get-rime.ps1 -extract $true
```

Copy extracted files into the worktree:
- `rime-*-x86\dist\include\rime_*.h` -> `include\`
- `rime-*-x86\dist\lib\rime.lib` -> `lib\`
- `rime-*-x86\dist\lib\rime.dll` (+ `.pdb`) -> `output\Win32\`
- `rime-*-x64\dist\lib\rime.lib` -> `lib64\`
- `rime-*-x64\dist\lib\rime.dll` (+ `.pdb`) -> `output\`
- `rime-*-x64\share\opencc\*.*` -> `output\data\opencc\`

Remove temporary `rime-*.7z` and extracted `rime-*` directories afterward.

## 2. Build Boost 1.84.0 Static Libraries

1. Download and extract `boost_1_84_0.7z` to `deps\boost_1_84_0`.
2. Run `bootstrap.bat` inside `deps\boost_1_84_0`.
3. If VS 2022 uses MSVC `14.4x`, update `deps\boost_1_84_0\project-config.jam` with explicit `cl.exe` and `vcvarsall.bat` paths:
   ```jam
   using msvc : 14.3 : "C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Tools/MSVC/<ver>/bin/Hostx64/x64/cl.exe" : <setup>"C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Auxiliary/Build/vcvarsall.bat" ;
   ```
4. Build Release static libraries for both x64 and Win32:
   ```cmd
   b2 -j%NUMBER_OF_PROCESSORS% --with-filesystem --with-json --with-locale --with-regex --with-serialization --with-system --with-thread define=BOOST_USE_WINAPI_VERSION=0x0603 toolset=msvc-14.3 link=static runtime-link=static variant=release threading=multi architecture=x86 address-model=64 stage
   b2 -j%NUMBER_OF_PROCESSORS% --with-filesystem --with-json --with-locale --with-regex --with-serialization --with-system --with-thread define=BOOST_USE_WINAPI_VERSION=0x0603 toolset=msvc-14.3 link=static runtime-link=static variant=release threading=multi architecture=x86 address-model=32 stage
   ```

## 3. Configure `env.bat`, `weasel.props`, and Build

1. Create `env.bat` setting `WEASEL_ROOT`, `BOOST_ROOT=%WEASEL_ROOT%\deps\boost_1_84_0`, `BJAM_TOOLSET=msvc-14.3`, `PLATFORM_TOOLSET=v143`.
2. Generate `weasel.props` from a VS 2022 Developer Command Prompt:
   ```cmd
   cscript.exe //Nologo render.js weasel.props BOOST_ROOT PLATFORM_TOOLSET VERSION_MAJOR VERSION_MINOR VERSION_PATCH PRODUCT_VERSION FILE_VERSION
   ```
3. **MFC-free VS 2022 workaround**: If `.rc` compilation fails with missing `afxres.h`, create gitignored `deps\rc_shim\afxres.h` containing `#include <winres.h>` and add `<IncludePath>$(SolutionDir)deps\rc_shim;$(IncludePath)</IncludePath>` to generated `weasel.props` (do not edit tracked `.rc` files).
4. Build both platforms:
   ```cmd
   msbuild.exe weasel.sln /t:Build /m /p:Configuration=Release /p:Platform=x64 /v:minimal
   msbuild.exe weasel.sln /t:Build /m /p:Configuration=Release /p:Platform=Win32 /v:minimal
   ```

## 4. Package NSIS Installer

Always distribute/install updates via the NSIS installer rather than overwriting DLLs in `Program Files` directly:

1. Ensure `makensis.exe` is installed (e.g. `scoop install nsis`).
2. Stage `LICENSE.txt`, `README.md` -> `output\README.txt`, `rime-install.bat`, `output\data\*`, `output\data\opencc\*`, and create `output\archives\`.
3. Build the installer:
   ```powershell
   makensis.exe /DWEASEL_VERSION=0.17.4 /DWEASEL_BUILD=<N> /DPRODUCT_VERSION=<ver> output\install.nsi
   ```
4. Output is written to `output\archives\weasel-<ver>-installer.exe`. After installing, sign out or reboot Windows so all processes unload old TSF DLLs.
