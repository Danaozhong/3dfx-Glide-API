/**
 * @file voodoo_device.h
 * @brief Shared WDF device and file context structures for voodoo_kmdf.
 */
#ifndef VOODOO_DEVICE_H
#define VOODOO_DEVICE_H

#include <ntddk.h>
#include <wdf.h>

#include "hwcbios.h"

typedef struct _BAR_MEMORY {
  PHYSICAL_ADDRESS PhysAddr;
  ULONG Length;
  PVOID VirtualAddr;
} BAR_MEMORY;

typedef struct _VOODOO_DEVICE_CONTEXT {
  USHORT VendorId;
  USHORT DeviceId;

  // Direct PCI addressing is needed for SLI
  ULONG Bus;
  USHORT Slot;
  USHORT Function;

  // For the SLI slave chips, we use direct PCI access and bypass Windows,
  // therefore a spinlock is needed to synchronize access to the I/O ports.
  WDFSPINLOCK IoLock;

  BAR_MEMORY MemBar[2]; // BAR0 is MMIO, BAR1 is the LFB (local frame buffer)
  ULONG MemBarCount;
  PHYSICAL_ADDRESS IoPhysAddr; // BAR2 is the I/O base
  ULONG IoLength;
  BUS_INTERFACE_STANDARD PciBus;
  BOOLEAN HasPciBus;

  // Cached BIOS OEM configuration parsed from the PCI Expansion ROM during
  // PrepareHardware so EvtDeviceD0Entry can re-boot the card on every D0
  // transition (initial boot, Windows Fast Startup / S4 resume, sleep/wake).
  hwcBiosCfg BiosCfg;
  BOOLEAN HasBiosCfg;

  // The application that has exclusive access to the video card.
  // NULL when the IDD driver (2D Windows) owns the cards, otherwise the file
  // handle of the Glide application/game.
  WDFFILEOBJECT ExclusiveOwner;

  // Increment on every state change to handle super-fast acquire+release (i.e.
  // user pressing Alt+Tab very quickly).
  UINT32 ExclusiveGeneration;

  WDFQUEUE StateWatchQueue;
} VOODOO_DEVICE_CONTEXT;

// Generate the GetVoodooDeviceContext() accessor function
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(VOODOO_DEVICE_CONTEXT,
                                   GetVoodooDeviceContext);

/// The context per user of the driver (e.g. for each application)
typedef struct _FILE_OBJECT_CONTEXT {
  PVOID UserSpacePtr[2];
  PMDL MemoryDescriptorList[2];
} FILE_OBJECT_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(FILE_OBJECT_CONTEXT, GetFileObjectContext);

#endif /* VOODOO_DEVICE_H */
