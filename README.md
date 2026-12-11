# 3dfx Glide API

This is the source code of 3dfx Glide for Voodoo graphics accelerators. It's forked from the original CVS repository of the Glide open source project on SourceForge: https://sourceforge.net/projects/glide/

The code has been ported to x64 and CMake and works on all major modern platforms (Linux, macOS and Windows). It retains support for cross-compilation targeting Windows 9x / 2000 / XP and DOS. All builds are automated in the CI.

The source is licensed under the 3DFX GLIDE Source Code General Public License.

## CI Status

![win-glide3-voodoo345-msvc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo45_msvc.yml/badge.svg)
![win-glide3-voodoo345-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo45_gcc.yml/badge.svg)
![glide3-voodoo45-csim-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo45_csim.yml/badge.svg)
![glide3-voodoo45-3dfx-examples](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo45_3dfx_examples.yml/badge.svg)
![linux-glide3-voodoo45-dri-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo45_dri.yml/badge.svg)
![win-glide3-voodoo2-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide3_voodoo2.yml/badge.svg)
![win-glide2-voodoo3-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide2_voodoo3.yml/badge.svg)
![win-glide2-voodoo2-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide2_voodoo2.yml/badge.svg)
![linux-glide2-voodoo2-gcc-build](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_glide2_linux.yml/badge.svg)

## Motivation

Although 3dfx disappeared from the market in 2000, there is still a large community of enthusiasts that enjoy using 3dfx video cards up to this day.
A part of these enthusiasts focus on providing software for modern-day operating systems, and this is where this project comes in.

The Glide API is, similar to OpenGL or Direct3D, a 3D API. It is used by many old-school video games, and in order to run these games on present-day operating systems, the Glide API libraries need to be available.

This project is a port of the Open-Source Linux Glide libraries to CMake and adds x64 support to make cross-platform builds possible, and get rid of a large set of hard-to-use makefiles.

## Differences from Original 3dfx Glide

This library does not intend to change the original 3dfx Glide API or its behavior - the goal is compatibility with existing Glide games and applications. However, occasional exceptions are necessary to fix bugs in the original sources or to support modern systems and displays:

### New Features
- **Widescreen resolutions** ([#45](https://github.com/Danaozhong/3dfx-Glide-API/pull/45)): Adds `GR_RESOLUTION_1280x720` through `GR_RESOLUTION_1400x600` to Glide3x, using the same resolution constants as `NejcDolicanin/3dfx_glide_sourceforge`.
- **BIOS-less card boot on Linux** ([#47](https://github.com/Danaozhong/3dfx-Glide-API/pull/47), [#55](https://github.com/Danaozhong/3dfx-Glide-API/pull/55)): Initializes Voodoo Banshee/3/4/5 cards on UEFI-hosted systems without a legacy BIOS POST.

### Bugfixes
- **Voodoo Banshee / Voodoo3 direct frame-buffer access on Linux** ([#54](https://github.com/Danaozhong/3dfx-Glide-API/pull/54), [#58](https://github.com/Danaozhong/3dfx-Glide-API/pull/58)): Maps the full 32 MB. This resolves crashes in games that directly access the frame buffer on Voodoo Banshee/3 (Linux only).
- **FXT1 alpha texture compression fix** ([#52](https://github.com/Danaozhong/3dfx-Glide-API/pull/52)): Fixes misclassifying partially transparent FXT1 texture blocks. This resolves visual artifacts on partially transparent compressed textures (all platforms).
- **SourceForge, 64-bit, and MinGW fixes** ([#39](https://github.com/Danaozhong/3dfx-Glide-API/pull/39), [#43](https://github.com/Danaozhong/3dfx-Glide-API/pull/43)): Fixes an out-of-bounds loop in `_grBufferNumPending` and incorrect pointer arithmetic in 32-bit MinGW builds. These bugs were introduced by the community in ~2003 and do not affect the original Glide releases.
- **Command FIFO stall when the FIFO is empty** ([#69](https://github.com/Danaozhong/3dfx-Glide-API/pull/69)): Glide2/3 could wait forever on the FIFO when the writer had come exactly one full lap around (the chip had consumed everything in one cycle). The bug and the fix were found by **gtxe** in [voodoo5_glide2x.ovl](https://codeberg.org/gtxe/voodoo5_glide2x.ovl).

## 3dfx Windows 10/11 Driver

This repository also contains a basic display driver for Windows 10 or newer. It supports 2D desktop rendering and 3dfx Glide applications. OpenGL and DirectX are not supported yet.

For more details, please read [the documentation](drivers/win_kmdf/README.md).

## `CSIM` - The Chip Simulator

![Utah teapot rendered on the chip simulator](docs/csim_progress/v1_teapot.png)

The [Utah teapot](https://en.wikipedia.org/wiki/Utah_teapot) rendered with the Glide3 API from this repository on a 3dfx Napalm (VSA-100) chip simulator.

> The process of driver development and testing with the CSIM will allow significant portions of the hardware design and driver implementation to be verified well before chips come back. The act of writing the driver should flesh out any problems with the software interface to the chip. [...]

(quote of the 3dfx documentation)

3dfx engineers initially used a software implementation (`CSIM`) of the Napalm chip to test driver development. Although leaked, the source code of this simulator is proprietary. However, it gives us insights into how the Napalm chip behaves internally: how the command FIFO takes the commands from the driver, how the registers are mapped, and more. This knowledge was used to re-implement the chip simulator in C++ (`swlibs/csim`).

![The first time the chip simulator displayed something](docs/csim_progress/v1_first_triangles.png)
The first time the chip simulator displayed an output.

The simulator allows developing and testing the Glide API even for systems where 3dfx hardware is not available. It can be used on all major platforms (Windows, Linux and macOS). The simulator opens a window, where the output of the video card is displayed.

The current implementation supports triangle rendering with both TMUs, alpha blending and fog, but not yet anti-aliasing. Geometry transformation and lighting are calculated on the CPU, just like in real Glide games of the time. [The progress of the chip simulator](docs/csim_progress.md) shows what it could render at each stage of development.

The chip simulator is not a Glide emulator: it does not wrap the Glide calls to a different rendering API such as OpenGL. Instead, this simulator sits one level lower and simulates the 3dfx chip itself. The Glide API works exactly as it does with a real 3dfx video card. The chip simulator pretends to be a 3dfx device (`0x121A`), and is then initialized by the Glide API.

The simulator is very slow, but speed was not the goal. Instead, `CSIM` was developed to replicate the real 3dfx hardware as accurately as possible. Although not implemented yet, it will include all the original features and quirks, such as T-Buffer effects, RGSS anti-aliasing, and SLI artifacts.

### Sample Programs

This repository has a couple of sample programs to test the Glide API:

- [Utah teapot](examples/teapot/README.md): the Utah teapot, lit per vertex and Gouraud shaded.
- [LibreQuake](examples/quake/README.md): draws a map of LibreQuake like GLQuake did on a Voodoo2.
- [The 3dfx SDK examples](examples/3dfx/README.md): the original test programs of the 3dfx Glide3 SDK, which also run on the chip simulator.

All samples are built and run (using the simulator) in [GitHub Actions](https://github.com/Danaozhong/3dfx-Glide-API/actions).

## Build Variants & How to Build

This codebase supports builds for all platforms, from DOS and Windows 9x retro systems to modern Linux x64 systems running on UEFI. It also supports macOS (not on real hardware, but on the chip simulator). You can find an overview of all build variants [here](docs/build_variants.md).

![Running the Glide Lib built by the CI on Win98](docs/win98_running_glide_lib_built_by_ci.jpeg)
The Glide3 library compiled from this repository running on Windows 98.

![Running Glide3x on Linux x64 with a Voodoo Banshee](docs/linux_x64_banshee.jpg)
3dfx sample programs running on Linux Mint x64 on a modern UEFI system, using a Voodoo Banshee.

The Glide API comes in two versions, Glide2x and Glide3x. Both versions have different libraries for the video card series they are supporting:

* sst1 is for Voodoo1 cards
* cvg is for Voodoo2 cards
* h3 (Glide2x only) is for Voodoo Banshee/Voodoo3/Velocity and Voodoo4/5 cards. It is one source tree with two configurations, built as two libraries: `glide2x_voodoo3` without the Napalm support (`FX_GLIDE_NAPALM` off), and `glide2x_voodoo45` with it. The Voodoo4/5 support was taken over from [voodoo5_glide2x.ovl](https://codeberg.org/gtxe/voodoo5_glide2x.ovl) (KoolSmoky and gtxe). Both use the hardware layer of `glide3x/h5`. The DOS/Watcom build of that repository is not part of it. Only compile-tested here, not run on hardware.
* h5 (Glide3x) is for Voodoo Banshee/Voodoo3/Velocity and Voodoo4/5 cards. It is one source tree with two configurations:
  * By default it is built with the Voodoo4/5 (Napalm, `FX_GLIDE_NAPALM`) support, and is meant for Voodoo4/5 cards.
  * With `-DGLIDE_NAPALM=OFF` it is built without it, for the Voodoo Banshee and Voodoo3. This is the configuration of the former `glide3x/h3`, which has none of the Napalm registers and state.

All variants are built by the CI, which should be the main reference on how to build the libraries. Hence, the simplest way to build the libraries is to use the provided Docker container, and refer to the build steps of the GitHub Actions.

The CMake project in the repository root builds all libraries, except the sst1 ones (not implemented yet). `GLIDE_LIBRARIES` selects which ones, as a `;`-separated list of:
* `glide2x_voodoo2` (`glide2x/cvg`)
* `glide2x_voodoo3` (`glide2x/h3`)
* `glide2x_voodoo45` (`glide2x/h3`, with the Napalm support)
* `glide3x_voodoo2` (`glide3x/cvg`)
* `glide3x_voodoo345` (`glide3x/h5`)

By default all of them are built. With `-DBUILD_HAL_CSIM=ON`, `-DUSE_DRI=ON`, or on ARM, only `glide3x_voodoo345` is built, as the others only exist for x86 hardware. For example, to build only the Glide2x libraries:
```sh
cmake "-DGLIDE_LIBRARIES=glide2x_voodoo2;glide2x_voodoo3" ..
```
`glide2x/cvg` and `glide3x/cvg` can also be built on their own, from their directories.

The build number header (`fxbldno.h`) and struct offset headers (`fxgasm.h` and `fxinline.h`) are generated automatically during the build. Manual copy steps are no longer needed.

## Where to Download?

The libraries are automatically built by the CI for every commit, so you can also use the CI builds (see the ["Actions" tab](https://github.com/Danaozhong/3dfx-Glide-API/actions) for the download link).

## Gratitude

This project would not be possible without MinGW, which still supports 32-bit compilation for Pentium. Thank you so, so, so much for your amazing work!
Your work helps keep the 3dfx community alive. When you visit Japan, please let me know, so that I can treat you to a drink of your choice!
