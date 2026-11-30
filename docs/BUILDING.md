# Building DXFS with Qt 6

DX Studio uses Qt 6 Widgets for its desktop interface. The command-line utility remains independent of Qt.

## 1. Install Python and aqt

Install Python 3 and make sure the Python launcher is available:

```powershell
py --version
py -m pip install --upgrade pip
py -m pip install aqtinstall
```

## 2. Install the Qt 6 MSVC kit into C:/Qt

Open a Visual Studio Developer PowerShell that matches the compiler you intend to use. The following example installs Qt 6.8.3 for 64-bit MSVC 2022:

```powershell
py -m aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 -O C:/Qt
```

The expected Qt CMake package directory is:

```text
C:/Qt/6.8.3/msvc2022_64
```

If you use another Qt 6 version or compiler kit, keep the Qt installation and CMake compiler toolchain matched. For MinGW, install the matching MinGW Qt kit and build with that MinGW toolchain instead of MSVC.

## 3. Add Qt to Windows environment variables\n\nTo let CMake discover Qt without passing `-DCMAKE_PREFIX_PATH` on every configure, add both of these environment variables in **System Properties → Advanced → Environment Variables** (use the actual version and kit you installed):\n\n- Add `C:\\Qt\\6.8.3\\msvc2022_64\\bin` to the system `Path` so Qt tools and runtime utilities are available in terminals.\n- Create or update `CMAKE_PREFIX_PATH` with `C:\\Qt\\6.8.3\\msvc2022_64`. This is the variable CMake uses to find `Qt6Config.cmake`; adding only the `bin` folder to `Path` is not sufficient for `find_package(Qt6)`.\n\nClose and reopen terminals and Visual Studio after changing system variables. Verify with `echo $env:CMAKE_PREFIX_PATH` and `where.exe windeployqt`.\n\n## 4. Configure and build

From the DXFS repository root:

```powershell
cmake -S . -B build -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/msvc2022_64" -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The desktop application is produced as `build/bin/dxstudio.exe`. The CLI is `build/bin/dxtool.exe`.

If CMake cannot find Qt, verify that `CMAKE_PREFIX_PATH` points to the kit directory containing `lib/cmake/Qt6/Qt6Config.cmake`.

## 5. Deploy Qt runtime libraries

For a portable Windows build, run Qt's deployment tool from the same kit after building:

```powershell
C:/Qt/6.8.3/msvc2022_64/bin/windeployqt.exe build/bin/dxstudio.exe
```

Run deployment from a Visual Studio environment with the matching MSVC runtime available. Package the generated Qt DLLs and platform plugin directory alongside the application.

## Build notes

- C++20 is required by the current project.
- Qt 6 Widgets and Qt 6 Concurrent are used by DX Studio.
- The CLI and format library do not depend on Qt.
- Release builds are recommended for performance measurements.
