# Supported Build Variants

## Windows Build

### Windows 9x / 2000 / XP (32-bit, MinGW cross-compile)

![Running the Glide Lib built by the CI on Win98](win98_running_glide_lib_built_by_ci.jpeg)
Verified on real Windows 98 hardware with the CI-built 32-bit MinGW `glide3x.dll`, running Unreal Tournament on Windows 98 on a Voodoo 5 5500.

Windows 9x requires a 32-bit MinGW build. The `mingw-w64-x86_32.cmake` toolchain file sets up everything needed for it:
* code is generated for Pentium CPUs (override with `-DGLIDE_TARGET_CPU=...`),
* the DLL is marked as compatible with Windows 4.0,
* libgcc is linked statically.

All libraries, from the repository root:
```sh
mkdir bin_win_x32
cd bin_win_x32
cmake -DCMAKE_TOOLCHAIN_FILE=../mingw-w64-x86_32.cmake ..
cmake --build .
```
The DLLs are in the directories of the libraries, e.g. `glide3x/h5/glide3x.dll` and `glide2x/cvg/glide2x.dll`.

### Windows (Visual Studio, 32-bit / 64-bit)

Let's build the Glide3 DLL for Voodoo3/4/5 using Visual Studio. Note that the DLLs only work on Windows 9x when built with a compiler that still supports it (Visual Studio 2005 or older); current Visual Studio versions cannot target Windows 9x. Windows 64-bit has no 3dfx kernel driver, so 64-bit Windows builds are mainly used with the chip simulator (`CSIM`).

From the repository root, generate the Visual Studio solution and build the DLL. 32-bit builds need [NASM](https://www.nasm.us/).
```ps1
mkdir bin_win32
cd bin_win32
cmake -A Win32 -DGLIDE_LIBRARIES=glide3x_voodoo345 ..
cmake --build .
```
The `glide3x.dll` should be generated in the `bin_win32\glide3x\h5\Debug` directory, ready for use.

## DOS Build (32-bit protected mode, DJGPP cross-compile)

Glide2x for Voodoo2 (`glide2x/cvg`) builds for DOS with the DJGPP cross compiler, using `cmake/djgpp-i586.cmake`. The result is `libglide2x.a` to link into DJGPP programs, and `glide2x.dxe` (a DJGPP dynamic module) with its import library `libglide2i.a`. PCI access goes through DPMI. The CI Docker image has DJGPP in `/opt/djgpp`.

Needs the DJGPP cross compiler (GCC 12.2, e.g. the [build-djgpp](https://github.com/andrewwutw/build-djgpp) releases) in the `PATH`, and NASM. The `djgpp-i586.cmake` toolchain file generates code for Pentium CPUs (override with `-DGLIDE_TARGET_CPU=...`):
```sh
export PATH=/opt/djgpp/bin:$PATH
cmake -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/djgpp-i586.cmake -S glide2x/cvg -B bin_dos
cmake --build bin_dos
```
`bin_dos` then has `libglide2x.a`, `glide2x.dxe` and `libglide2i.a`. This replaces `glide2x/Makefile.DJ`, which no longer works (it still looks for `fxgasm.c` in the old place, and the assembler sources have changed since). The `.OVL` module of the original 3dfx DOS drivers is built with a different (Watcom) toolchain and is not part of this build.


## Linux Build

Glide3x for Voodoo3/4/5 can be built in two ways on Linux:
* **Standalone (default)**: Glide accesses the card itself, through `minihwc`. It sets the video mode and accesses the hardware directly, so it needs root rights, and takes over the screen. This is what Glide games and the examples use.
* **DRI** (`-DUSE_DRI=ON`): Glide is the backend of Mesa's `tdfx` OpenGL driver (`tdfx_dri.so`), and cannot be used directly by programs. The DRI build is obsolete, as all the other parts have been removed from Linux.

### Modern Linux (x86 / x64, standalone)

Native Linux builds drive the card directly through `minihwc` without a kernel framebuffer driver (requires root and Secure Boot disabled so memory resources can be mapped). For UEFI support, Glide can boot the card itself using the configuration table in the BIOS ROM.


![Running Glide3x on Linux x64 with a Voodoo Banshee](linux_x64_banshee.jpg)
Tested on Linux Mint x64 (UEFI host) with a Guillemot Maxi Gamer Phoenix (Voodoo Banshee) behind an ASM1083 PCIe-to-PCI bridge. The Voodoo runs as a secondary video card, and both Glide and test applications are native x64 builds.

### Linux DRI / `tdfx` Build (Obsolete)

In the DRI build, Glide is the backend of Mesa's `tdfx` OpenGL driver (`tdfx_dri.so`), and cannot be used directly. The X server (`xf86-video-tdfx`) and the `tdfx` kernel module own the card. Mesa hands Glide the mapped registers, the frame buffer and the window position through the `grDRI*` functions in `glide3x/h5/minihwc/linhwc.c`.

The DRI build is obsolete, as all the other parts have been removed from Linux:
* Mesa removed the `tdfx` driver in Mesa 8.0 (February 2012).
* The `tdfx` kernel module was removed in Linux 6.3 (April 2023).

So it only works on Linux distributions from 2011 or older.

The DRI build needs the X11 headers (`libx11-dev` and `libxxf86vm-dev` on Debian/Ubuntu):
```sh
mkdir bin_dri
cd bin_dri
cmake -DCMAKE_BUILD_TYPE=Release -DUSE_DRI=ON ..
cmake --build .
```
Mesa's `tdfx_dri.so` loads `libglide3-v5.so` (Voodoo4/5) or `libglide3.so`, so install the built `glide3x/h5/libGlide3x.so` under one of these names. Due to the lack of an old Linux system, I have never tested this build; I keep it for legacy reasons only (compiled in CI only).

## Memory Test (Linux)

The Linux builds also build a memory test tool (located under `tools/memtest/voodoo_memtest`), which tests the frame buffer memory of a Voodoo Banshee/3/4/5. It tests the data and address lines, then fills the whole memory with several patterns:
```sh
sudo ./tools/memtest/voodoo_memtest --passes 3
```
The content of the memory is restored after the test. On a Voodoo5 5500, only the memory of the first chip is tested.

## Chip Simulator (`CSIM`)

Build with `-DBUILD_HAL_CSIM=ON` on Linux, Windows, or macOS to run Glide3x against the software VSA-100 simulator without 3dfx hardware, including on macOS and ARM64.


