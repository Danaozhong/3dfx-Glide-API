# Windows 10/11 3dfx Voodoo Driver

This folder contains a display driver for 3dfx Voodoo cards. It supports all cards from
Voodoo Banshee onwards, and contains the following deliverables:

1. A kernel-mode KMDF driver, which exposes the Voodoo memory regions and I/O ports to user-space applications.
2. A user-space Indirect Display Driver (IDD), which displays the Windows desktop.
3. Glide2/Glide3 DLLs for running Glide applications.

## How Does It Work?

The driver is a newly developed driver that borrows no source code from the original
(leaked) 3dfx driver: it is no longer based on the legacy Windows NT display driver
architecture, but instead uses the Kernel-Mode Driver Framework (KMDF) introduced with
Windows XP.
The new KMDF driver is very lightweight, and only maps the Voodoo's frame buffer and
MMIO registers from the kernel to user space. A new backend in the Glide2/3 API then
directly writes into these memory areas to control the video card.
Glide is very close to the hardware, which makes this approach possible.

## 2D Visualization

For 2D desktop applications, a user-space Indirect Display Driver (IDD) makes
visualization of the Windows desktop on the Voodoo possible. Modern desktops are rendered
using DirectX 11, which the Voodoo doesn't support; the 2D engine of the Voodoo is
(almost) useless today.
Instead, the desktop is rendered by the primary video card (or the CPU). The changes from
the last frame (dirty rects, moved areas) are then copied into CPU memory and written via
PCI into the Voodoo frame buffer. The only part of the Voodoo 2D engine that is still in
use is for moving areas, where `BitBLT` hardware acceleration is used.

### The IDD Driver

The KMDF driver is a lightweight kernel driver and doesn't do much except map the memory
regions to user space. However, it also creates a virtual display device that the IDD can
attach to. The display device is purely logical to ensure the IDD can load and execute.
Internally, the IDD then fetches the 2D display data from the host CPU and copies it into
the frame buffer.
It also takes care of resolution changes and analog display timings.

## UEFI Support

The IDD and Glide also take care of hardware initialization on UEFI systems.
This works by reading the configuration settings from the BIOS and applying them
(e.g. PLL initialization, clock setting, memory initialization, chip reset).

## SLI Support

In theory, the driver should also support SLI, but I have not been able to test this yet.
If you would like to volunteer to help me test a Voodoo5 on a modern system (e.g. using a
PCIe-to-PCI adapter), please reach out to me — I would be very grateful.

## DirectX 6 Support

Windows 10 and newer no longer support legacy XDDM hardware drivers for DirectDraw /
Direct3D 6–7. However, it is possible to implement custom DirectX DLLs (e.g. `ddraw.dll`)
that directly program the Voodoo through the KMDF driver, entirely bypassing the OS
DirectX stack.
If you would like to give it a try, feel free to open a PR in this repository —
contributions are greatly appreciated.

## Voodoo Tools

I haven't looked yet at the possibility of reusing the original 3dfx Voodoo Tools with
this driver, though in theory it might be possible. However, the original Voodoo Tools
are copyright-protected. I am wondering if a re-implementation with the same layout,
e.g. using Qt, is feasible.

## Download & Installation

The driver is built by CI. You can download it from
[the GitHub Actions page](https://github.com/Danaozhong/3dfx-Glide-API/actions/workflows/build_driver_windows.yml).

The driver is only test-signed (not WHQL-signed), so you need to disable Secure Boot,
enable Windows test-signing mode (`bcdedit /set testsigning on`), import the included
`voodoo_test.cer` certificate into your `Root` and `TrustedPublisher` stores, and install
`voodoo_kmdf.inf` and `voodoo_idd.inf` (e.g. via `pnputil /add-driver <inf> /install`).
The Glide libraries need to be copied either into the game's directory or into
`C:\Windows\SysWOW64` (for 32-bit DLLs) and `C:\Windows\System32` (for 64-bit DLLs).
