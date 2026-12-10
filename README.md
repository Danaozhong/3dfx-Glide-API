# 3dfx Glide API

This is the source code of 3dfx Glide for Voodoo graphics accelerators. It's forked from the original CVS repository of the Glide open source project on SourceForge: https://sourceforge.net/projects/glide/

The code has been ported to CMake and works on all major modern platforms (Linux, macOS and Windows), and supports cross-compilation for Win9x. All builds are automated in the CI.

The source is licensed under the 3DFX GLIDE Source Code General Public License.


## CI Status
![win-glide3-voodoo345-msvc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo45_msvc.yml/badge.svg)
![win-glide3-voodoo345-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo45_gcc.yml/badge.svg)
![glide3-voodoo45-csim-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo45_csim.yml/badge.svg)
![glide3-voodoo45-3dfx-examples](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo45_3dfx_examples.yml/badge.svg)
![linux-glide3-voodoo45-dri-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo45_dri.yml/badge.svg)
![win-glide3-voodoo2-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo2.yml/badge.svg)
![win-glide2-voodoo45-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide2_voodoo45.yml/badge.svg)
![win-glide2-voodoo3-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide2_voodoo3.yml/badge.svg)
![win-glide2-voodoo2-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide2_voodoo2.yml/badge.svg)
![linux-glide2-voodoo2-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide2_linux.yml/badge.svg)

## Motivation
Although 3dfx disappeared from the market in 2000, there is still a large community of enthusiasts that enjoy using 3dfx video cards up to this day.
A part of these enthusiasts focus on providing software for modern-day operating systems, and this is where this project comes in.

The Glide API is, similar to OpenGL/Direct3D, a 3D API. It is used by many old-school video games, and in order to run these games on present-day operating systems, the Glide API libraries need to be available.

This project is a port of the Open-Source Linux Glide libraries to CMake to make cross-platform builds possible, and get rid of a large set of hard-to-use makefiles.

## Differences from Original 3dfx Glide

This library does not intend to change the original 3dfx Glide API or its behavior - the goal is compatibility with existing Glide games and applications. However, occasional exceptions are necessary to fix bugs in the original sources or to support modern systems and displays:

- **Widescreen resolutions** ([#45](https://github.com/Danaozhong/3dfx-Glide-API/pull/45)): Adds `GR_RESOLUTION_1280x720` through `GR_RESOLUTION_1400x600` to Glide3x for Voodoo3/4/5, using the same resolution constants as `NejcDolicanin/3dfx_glide_sourceforge` (along with fixes ported from that fork in [#44](https://github.com/Danaozhong/3dfx-Glide-API/pull/44)).
- **Voodoo Banshee / Voodoo3 direct frame-buffer access on Linux** ([#54](https://github.com/Danaozhong/3dfx-Glide-API/pull/54), [#58](https://github.com/Danaozhong/3dfx-Glide-API/pull/58)): Maps the full 32 MB for both memory ranges on Linux. This resolves crashes and lockups in games that directly access the frame buffer when running a Voodoo Banshee/Voodoo3 on Linux.
- **FXT1 alpha texture compression fix** ([#52](https://github.com/Danaozhong/3dfx-Glide-API/pull/52)): Fixes `texus2` misclassifying partially transparent FXT1 blocks. This resolves visual artifacts on partially transparent compressed textures (all platforms).
- **BIOS-less card boot on Linux** ([#47](https://github.com/Danaozhong/3dfx-Glide-API/pull/47), [#55](https://github.com/Danaozhong/3dfx-Glide-API/pull/55)): Initializes secondary or UEFI-hosted Voodoo Banshee/3/4/5 cards from the OEM configuration table in their ROM so that they work without a legacy BIOS POST.
- **SourceForge, 64-bit, and MinGW fixes** ([#39](https://github.com/Danaozhong/3dfx-Glide-API/pull/39), [#43](https://github.com/Danaozhong/3dfx-Glide-API/pull/43)): Fixes an out-of-bounds loop in `_grBufferNumPending` and 32-bit MinGW thread-local context lookup. These bugs were introduced by the community in ~2003 and do not affect the original Glide releases.
- **Command FIFO stall when the FIFO is empty** ([PR](https://github.com/Danaozhong/3dfx-Glide-API/pulls?q=task%2Ffix-fifo-stall-empty)): `_FifoMakeRoom` / `_grCommandTransportMakeRoom` could wait forever when the writer had come one full lap around to the hardware read pointer and the chip had consumed everything, because the read-pointer distance is then 0 instead of one FIFO length. The lap is now counted explicitly, in every Glide2x and Glide3x tree that has this wait loop (Voodoo Graphics/Rush `init96`, Voodoo2, Voodoo3, Voodoo4/5). The bug and the fix were found by **gtxe** in [voodoo5_glide2x.ovl](https://codeberg.org/gtxe/voodoo5_glide2x.ovl) (a fork of KoolSmoky's Glide), where it showed up as a hang in Schleichfahrt on a Voodoo5. Only the Voodoo3 and Voodoo4/5 trees are compile-tested here; the others are patched but not built or run on hardware.

## Build Targets

### Windows 9x / 2000 / XP (32-bit, MinGW cross-compile)

Cross-compiled on Linux with `mingw-w64` using `mingw-w64-x86_32.cmake`. The toolchain targets Pentium CPUs, sets Windows 9x compatibility and uses MSVC6-compatible symbol mangling ([#13](https://github.com/Danaozhong/3dfx-Glide-API/pull/13)).

**Test evidence:** Verified on real Windows 98 hardware with the CI-built 32-bit MinGW `glide3x.dll`, running Unreal Tournament on Windows 98 on a Voodoo 5 5500:

![Running the Glide Lib built by the CI on Win98](docs/win98_running_glide_lib_built_by_ci.jpeg)

### Modern Linux (x86 / x64, standalone)

Native Linux builds drive the card directly through `minihwc` without a kernel framebuffer driver (requires root and Secure Boot disabled so memory resources can be mapped). On UEFI machines without CSM, Glide boots uninitialized cards from their ROM configuration table, similar to what the original card BIOS does on older platforms ([#47](https://github.com/Danaozhong/3dfx-Glide-API/pull/47), [#55](https://github.com/Danaozhong/3dfx-Glide-API/pull/55)).

**Test evidence:** Tested on Linux Mint x64 (UEFI host) with a Guillemot Maxi Gamer Phoenix (Voodoo Banshee, 16 MB SGRAM) behind an ASM1083 PCIe-to-PCI bridge. The Voodoo runs as a secondary video card, and both Glide and test applications are native x64 builds.

![Running Glide3x on Linux x64 with a Voodoo Banshee](docs/linux_x64_banshee.jpg)

### DOS (32-bit protected mode, DJGPP cross-compile)

Glide2x for Voodoo2 (`glide2x/cvg`) builds for DOS with the DJGPP cross compiler, using `cmake/djgpp-i586.cmake`. The result is `libglide2x.a` to link into DJGPP programs, and `glide2x.dxe` (a DJGPP dynamic module) with its import library `libglide2i.a`. The PCI access goes through DPMI. The CI Docker image has DJGPP in `/opt/djgpp`.

### Other Targets

- **Windows (Visual Studio, 32-bit / 64-bit):** Builds Glide3x for Voodoo3/4/5 natively. Current Visual Studio versions cannot target Windows 9x, and Windows 64-bit has no 3dfx kernel driver, so 64-bit Windows builds are mainly used with the chip simulator (`CSIM`).
- **Linux legacy DRI / `tdfx` (`-DUSE_DRI=ON`):** Backend for Mesa's old `tdfx` OpenGL driver (Mesa <= 7.11, Linux < 6.3). Compiled in CI only.
- **Chip Simulator (`-DBUILD_HAL_CSIM=ON`, Linux / Windows / macOS):** Runs Glide3x against the software VSA-100 simulator without 3dfx hardware, including on macOS and ARM64.


## `CSIM` - The Chip Simulator

![Utah teapot rendered on the chip simulator](docs/csim_progress/v1_teapot.png)

The [Utah teapot](https://en.wikipedia.org/wiki/Utah_teapot) rendered with the Glide3 API from this repository on a 3dfx Napalm (VSA-100) chip simulator.

> The process of driver development and testing with the CSIM will allow significant portions of the hardware design and driver implementation to be verified well before chips come back. The act of writing the driver should flesh out any problems with the software interface to the chip. [...]

(quote of the 3dfx documentation)

3dfx engineers initially used a software implementation (`CSIM`) of the Napalm chip to test driver development. Although leaked, the source code of this simulator is proprietary. However, it gives us insights into how the Napalm chip behaves internally: how the command FIFO takes the commands from the driver, how the registers are mapped, and more. This knowledge was used to re-implement the chip simulator in C++ (`swlibs/csim`).

![The first time the chip simulator displayed something](docs/csim_progress/v1_first_triangles.png)

The simulator allows developing and testing the Glide API even for systems where 3dfx hardware is not available. It can be used on all major platforms (Windows, Linux and macOS).

The current implementation supports triangle rendering with both TMUs, alpha blending and fog, but not yet anti-aliasing. Geometry transformation and lighting are calculated on the CPU, just like in real Glide games of the time. [The progress of the chip simulator](docs/csim_progress.md) shows what it could render at each stage of development.

The chip simulator is not a Glide emulator: it does not wrap the Glide calls to a different rendering API such as OpenGL. Instead, this simulator sits one level lower and simulates the 3dfx chip itself. The Glide API works exactly as it does with a real 3dfx video card. The chip simulator pretends to be a 3dfx device (`0x121A`), and is then initialized by the Glide API.

The simulator is very slow, but speed was not the goal. Instead, `CSIM` was developed to replicate the real 3dfx hardware as accurately as possible. Although not implemented yet, it will include all the original features and quirks, such as T-Buffer effects, RGSS anti-aliasing, and SLI artifacts.

### Sample Programs

- [Utah teapot](examples/teapot/README.md): the Utah teapot, lit per vertex and Gouraud shaded.
- [LibreQuake](examples/quake/README.md): draws a map of LibreQuake like GLQuake did on a Voodoo2.
- [The 3dfx SDK examples](examples/3dfx/README.md): the original test programs of the 3dfx Glide3 SDK, which also run on the chip simulator.

## How to Build?
The libraries are built under Linux, using the `mingw-w64` cross-platform compiler. The Glide3x library for Voodoo3/4/5 is also built with Visual Studio in the GitHub Actions CI environment, and its HAL_CSIM build is tested there with the chip simulator.

The Glide API comes in two versions, Glide2x and Glide3x. Both versions have different libraries for the video card series they are supporting:
* sst1 is for Voodoo1 cards
* cvg is for Voodoo2 cards
* h3 (Glide2x only) is for Voodoo Banshee/Voodoo3/Velocity cards
* h5 (Glide2x) is for Voodoo Banshee/Voodoo3/Velocity and Voodoo4/5 cards. It is the Glide2x of `h3` with the Voodoo4/5 (Napalm) support, taken over from [voodoo5_glide2x.ovl](https://codeberg.org/gtxe/voodoo5_glide2x.ovl) (KoolSmoky and gtxe). It uses the hardware layer of `glide3x/h5`. The DOS/Watcom build of that repository is not part of it. It is only compile-tested here, it was not run on hardware.
* h5 (Glide3x) is for Voodoo Banshee/Voodoo3/Velocity and Voodoo4/5 cards. It is one source tree with two configurations:
  * By default it is built with the Voodoo4/5 (Napalm, `FX_GLIDE_NAPALM`) support, and is meant for Voodoo4/5 cards.
  * With `-DGLIDE_NAPALM=OFF` it is built without it, for the Voodoo Banshee and Voodoo3. This is the configuration of the former `glide3x/h3`, which has none of the Napalm registers and state.

The simplest way to build the libraries is to use the provided docker container, and refer to the build steps of the GitHub Actions.

The CMake project in the repository root builds all libraries, except the sst1 ones, which have no CMake build yet. `GLIDE_LIBRARIES` selects which ones, as a `;`-separated list of:
* `glide2x_voodoo2` (`glide2x/cvg`)
* `glide2x_voodoo3` (`glide2x/h3`)
* `glide2x_voodoo45` (`glide2x/h5`)
* `glide3x_voodoo2` (`glide3x/cvg`)
* `glide3x_voodoo345` (`glide3x/h5`)

By default all of them are built. With `-DBUILD_HAL_CSIM=ON`, `-DUSE_DRI=ON`, or on ARM, only `glide3x_voodoo345` is built, as the others only exist for x86 hardware. For example, to build only the Glide2x libraries:
```sh
cmake "-DGLIDE_LIBRARIES=glide2x_voodoo2;glide2x_voodoo3" ..
```
`glide2x/cvg`, `glide2x/h3` and `glide3x/cvg` can also be built on their own, from their directories.

The build number of the Glide3x for Voodoo3/4/5 version (`fxbldno.h`) is generated during the configuration, from the `BUILD_NUMBER` environment variable if set, otherwise from the time. Delete old copies of `glide3x/h5/glide3/src/fxbldno.h`, which would be used instead.


The struct offset headers `fxgasm.h` and `fxinline.h` are generated automatically during the build, with the same compiler and configuration as the DLL. Do not copy them into the source directories, the build stops if it finds old copies there.

### Build Example (Windows 98, MinGW cross compile)

Windows 9x requires a 32-bit MinGW build. The `mingw-w64-x86_32.cmake` toolchain file sets up everything needed for it:
* code is generated for Pentium CPUs (override with `-DGLIDE_TARGET_CPU=...`),
* the DLL is marked as compatible with Windows 4.0,
* libgcc is linked statically.

After linking, the build checks that the DLL does not require a newer Windows version and does not import DLLs that are missing on Windows 9x (e.g. `libgcc_s`, `libwinpthread` or the Universal CRT). This check can be disabled with `-DGLIDE_CHECK_WIN9X=OFF`.

All libraries, from the repository root:
```sh
mkdir bin_win_x32
cd bin_win_x32
cmake -DCMAKE_TOOLCHAIN_FILE=../mingw-w64-x86_32.cmake ..
cmake --build .
```
The DLLs are in the directories of the libraries, e.g. `glide3x/h5/glide3x.dll` and `glide2x/cvg/glide2x.dll`.

`BUILD_32BIT` is detected from the compiler. It only needs to be set for native 32-bit Linux builds (`-DBUILD_32BIT=ON`, which adds `-m32`).

### Build Example (DOS, DJGPP cross compile)

Needs the DJGPP cross compiler (GCC 12.2, e.g. the [build-djgpp](https://github.com/andrewwutw/build-djgpp) releases) in the `PATH`, and NASM. The `djgpp-i586.cmake` toolchain file generates code for Pentium CPUs (override with `-DGLIDE_TARGET_CPU=...`):
```sh
export PATH=/opt/djgpp/bin:$PATH
cmake -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/djgpp-i586.cmake -S glide2x/cvg -B bin_dos
cmake --build bin_dos
```
`bin_dos` then has `libglide2x.a`, `glide2x.dxe` and `libglide2i.a`. This replaces `glide2x/Makefile.DJ`, which no longer works (it still looks for `fxgasm.c` in the old place, and the assembler sources have changed since). The `.OVL` module of the original 3dfx DOS drivers is built with a different (Watcom) toolchain and is not part of this build.

### Build Example (Windows, Visual Studio)

Let's build the Glide3 DLL for Voodoo3/4/5 using Visual Studio. Note that the DLLs only work on Windows 9x when built with a compiler that still supports it (Visual Studio 2005 or older), current Visual Studio versions cannot target Windows 9x.

From the repository root, generate the Visual Studio solution, and build the DLL. 32-bit builds need [NASM](https://www.nasm.us/).
```ps1
mkdir bin_win32
cd bin_win32
cmake -A Win32 -DGLIDE_LIBRARIES=glide3x_voodoo345 ..
cmake --build .
```
The `glide3x.dll` should be generated in the `bin_win32\glide3x\h5\Debug` directory, ready for use.

### Linux DRI / `tdfx` Build (Obsolete)

Glide3x for Voodoo3/4/5 can be built in two ways on Linux:
* **Standalone (the default)**: Glide programs the card itself, through `minihwc`. It sets the video mode and accesses the hardware directly, so it needs root rights or the `/dev/3dfx` device, and takes over the screen. This is what Glide games and the examples use. For UEFI support, Glide detects if the video BIOS did not run and boots the card itself with the register values of the configuration table in its ROM.
* **DRI** (`-DUSE_DRI=ON`): Glide is the backend of Mesa's `tdfx` OpenGL driver (`tdfx_dri.so`), and cannot be used directly by programs. The X server (`xf86-video-tdfx`) and the `tdfx` kernel module own the card. Mesa hands Glide the mapped registers, the frame buffer and the window position through the `grDRI*` functions of `glide3x/h5/minihwc/linhwc.c`, which replaces `minihwc`. This gave OpenGL acceleration on the X desktop, e.g. for Quake 3 on Linux.

The DRI build is obsolete, as all the other parts it needs have been removed from Linux:
* Mesa removed the `tdfx` driver, and all other DRI1 drivers, in Mesa 8.0 (February 2012). Mesa 7.11 is the last version with it.
* The `tdfx` kernel module was marked obsolete in 2016, and removed in Linux 6.3 (April 2023).

So it only works on Linux distributions from 2011 or older, which also had the matching X server.

The DRI build needs the X11 headers (`libx11-dev` and `libxxf86vm-dev` on Debian/Ubuntu):
```sh
mkdir bin_dri
cd bin_dri
cmake -DCMAKE_BUILD_TYPE=Release -DUSE_DRI=ON ..
cmake --build .
```
Mesa's `tdfx_dri.so` loads `libglide3-v5.so` (Voodoo4/5) or `libglide3.so`, so install the built `glide3x/h5/libGlide3x.so` under one of these names. The CI only compiles the DRI build, but I have never tested it with Mesa.

### Memory Test (Linux)

The Linux builds also build `tools/memtest/voodoo_memtest`, which tests the frame buffer memory of a Voodoo3/4/5. It tests the data and address lines, then fills the whole memory with several patterns, and reports which data lines or address bits failed:
```sh
sudo ./tools/memtest/voodoo_memtest --passes 3
```
It does not need Glide: if the video BIOS did not boot the card, the tool boots it like Glide does (`--no-boot` disables this). The content of the memory is restored after the test. On a Voodoo5 5500, only the memory of the first chip is tested.

## Where to Download?
The libraries are automatically built by the CI for every commit, so you can also use the CI builds (see the "Actions" tab https://github.com/Danaozhong/3dfx-Glide-API/actions for the download link).

## Gratitude

This project would not be possible without MinGW, which still supports 32-bit compilation for Pentium. Thank you so, so, so much for your amazing work!
Your work helps keep the 3dfx community alive. When you visit Japan, please let me know, so that I can treat you to a drink of your choice!
