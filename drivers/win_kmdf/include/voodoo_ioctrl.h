#ifndef _VOODOO_IOCTRL_H_
#define _VOODOO_IOCTRL_H_

#ifdef _KERNEL_MODE
#include <ntddk.h>
#else // user mode
#include <windows.h>
#include <winioctl.h>
#endif

// Device interface GUID (randomly generated)
// {112d25fc-8230-47b6-a43e-2883a30f2905}
DEFINE_GUID(GUID_DEVINTERFACE_Voodoo,
    0x112d25fc,
    0x8230,
    0x47b6,
    0xa4, 0x3e, 0x28, 0x83, 0xa3, 0x0f, 0x29, 0x05
);

#define IOCTL_VOODOO_GET_DEVICE_INFO \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct _VOODOO_DEVICE_INFO {
    /// The Vendor ID of the 3dfx card (should be 0x121A).
    UINT16 VendorId;

    /// The Device ID of the 3dfx card.
    UINT16 DeviceId;

    /// The number of memory bars (should be 2: BAR0 (MMIO) and BAR1 (LFB)).
    UINT32 MemBarCount;

    /// The physical start address of the memory bars.
    UINT64 MemBarPhysAddr[2];

    /// The length of the memory region of each bar.
    UINT32 MemBarLength[2];

    /// The physical start address of the I/O port.
    UINT64 IoPhysAddr;

    /// The length of the I/O port.
    UINT32 IoLength;
} VOODOO_DEVICE_INFO;


#define IOCTL_VOODOO_MAP_BAR \
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct _VOODOO_MAP_BAR_REQUEST {
    /// The BARx requested.
    UINT32 BarIndex;
} VOODOO_MAP_BAR_REQUEST;

typedef struct _VOODOO_MAP_BAR_RESPONSE {
    /// The virtual address of the memory bar in user space.
    UINT64 UserAddress;
} VOODOO_MAP_BAR_RESPONSE;

#endif // _VOODOO_IOCTRL_H_
