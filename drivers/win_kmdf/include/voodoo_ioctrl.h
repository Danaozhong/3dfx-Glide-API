#ifndef _VOODOO_IOCTRL_H_
#define _VOODOO_IOCTRL_H_

#ifdef _KERNEL_MODE
#include <ntddk.h>
#else // user mode
#include <windows.h>
#include <winioctl.h>
#endif

#include "voodoo_guid.h"

#define IOCTL_VOODOO_GET_DEVICE_INFO                                           \
  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct _VOODOO_DEVICE_INFO {
  /// The Vendor ID of the 3dfx card (should be 0x121A).
  UINT16 VendorId;

  /// The Device ID of the 3dfx card.
  UINT16 DeviceId;

  /// The bus number of the 3dfx card.
  UINT32 Bus;

  /// The slot number of the 3dfx card.
  UINT16 Slot;

  /// The function of the 3dfx chip (SLI shared multiple functions in one card).
  UINT16 Function;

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

#define IOCTL_VOODOO_MAP_BAR                                                   \
  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct _VOODOO_MAP_BAR_REQUEST {
  /// The BARx requested.
  UINT32 BarIndex;
} VOODOO_MAP_BAR_REQUEST;

typedef struct _VOODOO_MAP_BAR_RESPONSE {
  /// The virtual address of the memory bar in user space.
  UINT64 UserAddress;
} VOODOO_MAP_BAR_RESPONSE;

#define IOCTL_VOODOO_PCI_CONFIG                                                \
  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef enum _IOCTRL_TYPE {
  IOCTRL_TYPE_WRITE = 0,
  IOCTRL_TYPE_READ = 1,
} IOCTRL_TYPE;

typedef struct _VOODOO_IO_REQUEST {
  IOCTRL_TYPE RequestType;

  /// Which function (i.e. SLI chip) the address goes to (0..7).
  /// 0 is for the master or all chips. Provide a value > 0 for a specific SLI
  /// chip.
  UINT8 Function;

  /// The PCI configuration space offset memory (if reading PCI configuration),
  /// or the Port I/O.
  UINT8 Offset;

  /// The length of the data to read or write in bytes (1, 2 or 4).
  UINT8 Length;

  /// (Optional) Only set when RequestType is IOCTRL_TYPE_WRITE.
  UINT32 Value;
} VOODOO_IO_REQUEST;

typedef struct _VOODOO_IO_RESPONSE {
  /// The value read from the PCI configuration space.
  UINT32 Value;
} VOODOO_IO_RESPONSE;

#define IOCTL_VOODOO_PORT_IO                                                   \
  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define IOCTL_VOODOO_ACQUIRE_EXCLUSIVE                                         \
  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x804, METHOD_BUFFERED, FILE_ANY_ACCESS)

#define IOCTL_VOODOO_RELEASE_EXCLUSIVE                                         \
  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x805, METHOD_BUFFERED, FILE_ANY_ACCESS)

typedef struct _VOODOO_WATCH_EXCLUSIVE_REQUEST {
  /// The last generation the IDD driver (2D Windows) saw.
  UINT32 LastSeenGeneration;
} VOODOO_WATCH_EXCLUSIVE_REQUEST;

typedef struct _VOODOO_WATCH_EXCLUSIVE_RESPONSE {
  UINT32 IsExclusive; // 1 = Glide owns card, 0 = IDD owns card
  UINT32 Generation;
} VOODOO_WATCH_EXCLUSIVE_RESPONSE;

#define IOCTL_VOODOO_WATCH_EXCLUSIVE                                           \
  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x806, METHOD_BUFFERED, FILE_ANY_ACCESS)

#endif // _VOODOO_IOCTRL_H_
