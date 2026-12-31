#include <initguid.h>
#include <ntddk.h>
#include <wdf.h>
#include <wdmguid.h>

#include "voodoo_ioctrl.h"
#include "hwcboot.h"
#include "h3defs.h"

// Forward declarations
DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD VoodooEvtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE VoodooEvtDevicePrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE VoodooEvtDeviceReleaseHardware;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL VoodooEvtIoDeviceControl;
EVT_WDF_DEVICE_FILE_CREATE VoodooEvtDeviceFileCreate;
EVT_WDF_FILE_CLEANUP VoodooEvtFileCleanup;
EVT_WDF_FILE_CLOSE VoodooEvtFileClose;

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
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(FILE_OBJECT_CONTEXT, GetFileObjectContext)

static const ULONG kPciEnable = 0x80000000;
static const PULONG kPciConfigAddressRegister = (PULONG)0xCF8;
static const PUCHAR kPciConfigDataRegister = (PUCHAR)0xCFC;

// The driver creates a virtual IDD (display) device for the IDD driver to
// attach to. Below properties are used to create the virtual IDD device.
DECLARE_CONST_UNICODE_STRING(VoodooIddDeviceId, L"VOODOO\\Display");
DECLARE_CONST_UNICODE_STRING(VoodooIddHardwareId, L"VOODOO\\Display");
DECLARE_CONST_UNICODE_STRING(VoodooIddInstanceId, L"0");
DECLARE_CONST_UNICODE_STRING(VoodooIddDeviceText,
                             L"Voodoo Local Display Adapter");
DECLARE_CONST_UNICODE_STRING(VoodooIddDeviceLocation,
                             L"on 3dfx Voodoo PCI Adapter");


// Helper functions forward-declarations
static VOID VoodooNotifyWatchers(_In_ VOODOO_DEVICE_CONTEXT *deviceContext,
  _In_ UINT32 isExclusive,
  _In_ UINT32 generation);

NTSTATUS VoodooCreateQueue(_In_ WDFDEVICE Device);
NTSTATUS VoodooCreateDisplayPdo(_In_ WDFDEVICE ParentDevice);


NTSTATUS
DriverEntry(_In_ PDRIVER_OBJECT DriverObject,
            _In_ PUNICODE_STRING RegistryPath) {
  NTSTATUS status = STATUS_SUCCESS;
  WDF_DRIVER_CONFIG config = {0};

  KdPrintEx(
      (DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, "voodoo_kmdf: DriverEntry\n"));

  // Initialize driver configuration and register the DeviceAdd callback
  WDF_DRIVER_CONFIG_INIT(&config, VoodooEvtDeviceAdd);

  // Create the framework driver object
  status = WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES,
                           &config, WDF_NO_HANDLE);

  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "WdfDriverCreate failed: 0x%x\n", status));
  }

  return status;
}

NTSTATUS
VoodooEvtDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit) {
  UNREFERENCED_PARAMETER(Driver);

  KdPrintEx(
      (DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, "voodoo_kmdf: EvtDeviceAdd\n"));

  WDF_PNPPOWER_EVENT_CALLBACKS callbacks;
  WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&callbacks);
  callbacks.EvtDevicePrepareHardware = &VoodooEvtDevicePrepareHardware;
  callbacks.EvtDeviceReleaseHardware = &VoodooEvtDeviceReleaseHardware;
  WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &callbacks);

  // Initialize object attributes and associate DEVICE_CONTEXT with the device
  WDF_OBJECT_ATTRIBUTES deviceAttributes;
  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&deviceAttributes,
                                          VOODOO_DEVICE_CONTEXT);

  WDF_FILEOBJECT_CONFIG fileConfig = {0};
  WDF_OBJECT_ATTRIBUTES fileAttributes = {0};

  // Initialize the config structure with your callbacks
  WDF_FILEOBJECT_CONFIG_INIT(
      &fileConfig, VoodooEvtDeviceFileCreate, VoodooEvtFileClose,
      VoodooEvtFileCleanup // Or WDF_NO_EVENT_CALLBACK if not needed
  );

  // Initialize attributes and attach the custom context type
  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&fileAttributes, FILE_OBJECT_CONTEXT);
  fileAttributes.SynchronizationScope = WdfSynchronizationScopeNone;

  // Register the file object configuration on DeviceInit
  WdfDeviceInitSetFileObjectConfig(DeviceInit, &fileConfig, &fileAttributes);

  // Create the framework device object
  WDFDEVICE hDevice = NULL;
  NTSTATUS status = WdfDeviceCreate(&DeviceInit, &deviceAttributes, &hDevice);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "WdfDeviceCreate failed: 0x%x\n", status));
    return status;
  }

  // Register a device interface GUID (user-mode code will open this)
  status =
      WdfDeviceCreateDeviceInterface(hDevice, &GUID_DEVINTERFACE_Voodoo, NULL);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "WdfDeviceCreateDeviceInterface failed: 0x%x\n", status));
    return status;
  }

  // Create the default I/O queue
  status = VoodooCreateQueue(hDevice);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooCreateQueue failed: 0x%x\n", status));
    return status;
  }

  // Initialize the spinlock for the I/O ports

  VOODOO_DEVICE_CONTEXT *deviceContext = GetVoodooDeviceContext(hDevice);
  if (deviceContext == NULL) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "GetVoodooDeviceContext failed\n"));
    return STATUS_UNSUCCESSFUL;
  }

  WDF_OBJECT_ATTRIBUTES attributes = {0};
  WDF_OBJECT_ATTRIBUTES_INIT(&attributes);
  attributes.ParentObject = hDevice;

  status = WdfSpinLockCreate(&attributes, &deviceContext->IoLock);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "WdfSpinLockCreate failed: 0x%x\n", status));
    return status;
  }

  deviceContext->Bus = 0;
  deviceContext->Slot = 0;
  deviceContext->Function = 0;

  // Create a virtual display device object for our IDD driver (2D) to attach
  // to.
  status = VoodooCreateDisplayPdo(hDevice);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooCreateDisplayPdo failed: 0x%x\n", status));
    return status;
  }
  return status;
}

NTSTATUS MapMemoryBars(_In_ VOODOO_DEVICE_CONTEXT *deviceContext) {
  // BAR0 is the MMIO, where caching cannot be used (caching multiple commands
  // would corrupt the I/O registers).
  if (deviceContext->MemBarCount > 0) {
    deviceContext->MemBar[0].VirtualAddr =
        MmMapIoSpace(deviceContext->MemBar[0].PhysAddr,
                     deviceContext->MemBar[0].Length, MmNonCached);
    if (deviceContext->MemBar[0].VirtualAddr == NULL) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtDevicePrepareHardware: MmMapIoSpace failed for BAR0\n"));
      return STATUS_INSUFFICIENT_RESOURCES;
    }
  }
  // BAR1 is the LFB (local frame buffer), where we want to combine and cache
  // writes to enable fast burst transactions over the PCI bus
  if (deviceContext->MemBarCount > 1) {
    deviceContext->MemBar[1].VirtualAddr =
        MmMapIoSpace(deviceContext->MemBar[1].PhysAddr,
                     deviceContext->MemBar[1].Length, MmWriteCombined);
    if (deviceContext->MemBar[1].VirtualAddr == NULL) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtDevicePrepareHardware: MmMapIoSpace failed for BAR1\n"));
      return STATUS_INSUFFICIENT_RESOURCES;
    }
  }

  // base I/O ports are not memory mapped, because we don't use legacy VGA.
  return STATUS_SUCCESS;
}

void UnmapMemoryBars(_In_ VOODOO_DEVICE_CONTEXT *deviceContext) {
  for (ULONG i = 0; i < deviceContext->MemBarCount; i++) {
    if (deviceContext->MemBar[i].VirtualAddr != NULL) {
      MmUnmapIoSpace(deviceContext->MemBar[i].VirtualAddr,
                     deviceContext->MemBar[i].Length);
      deviceContext->MemBar[i].VirtualAddr = NULL;
    }
  }
}

#define VOODOO_ROM_POOL_TAG 'mooV'
#define VOODOO_ROM_MIN_SIZE 512u
#define VOODOO_ROM_MAX_SIZE (1024u * 1024u)

/**
 * Un UEFI systems, the BIOS on the card did not run, and the cars is still unitialized.
 * This function reads the PCI expansion ROM (the ROM on the Voodoo card, at PCI offset
 * 0x30), and boots the card, if the Video card BIOS did not run.
 * In detail, this function performs the following:
 * 1. Probe the Expansion ROM BAR.
 * 2. If the address seems valid, attempts to read the ROM image from the card.
 * 3. Prints the BIOS configuration and VPD data.
 * 4. Boots the card, if the Video card BIOS did not run.
 */
static VOID VoodooBootFromRom(_In_ VOODOO_DEVICE_CONTEXT *deviceContext,
                              _In_ const PCI_COMMON_CONFIG *pciConfig) {
  const ULONG romBarOffset =
      FIELD_OFFSET(PCI_COMMON_CONFIG, u.type0.ROMBaseAddress);
  ULONG origRomBar = pciConfig->u.type0.ROMBaseAddress;
  ULONG probeVal = 0xFFFFF800u;
  ULONG romMask = 0;
  ULONG romSize = 0;
  ULONG romPhysAddr = 0;
  ULONG enableRom = 0;
  PHYSICAL_ADDRESS romPhys = {0};
  PVOID romVa = NULL;
  PUCHAR romBuf = NULL;
  FxBool isNapalm = FXFALSE;

  if (!deviceContext->HasPciBus || deviceContext->MemBarCount < 1 ||
      deviceContext->MemBar[0].VirtualAddr == NULL) {
    return;
  }

  // Probe the Expansion ROM BAR size.
  deviceContext->PciBus.SetBusData(deviceContext->PciBus.Context,
                                   PCI_WHICHSPACE_CONFIG, &probeVal,
                                   romBarOffset, sizeof(probeVal));
  deviceContext->PciBus.GetBusData(deviceContext->PciBus.Context,
                                   PCI_WHICHSPACE_CONFIG, &romMask,
                                   romBarOffset, sizeof(romMask));
  deviceContext->PciBus.SetBusData(deviceContext->PciBus.Context,
                                   PCI_WHICHSPACE_CONFIG, &origRomBar,
                                   romBarOffset, sizeof(origRomBar));

  romSize = (~(romMask & ~0x7FFu)) + 1u;
  romPhysAddr = origRomBar & ~0x7FFu;

  KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
             "voodoo_kmdf: Expansion ROM BAR=0x%08lx mask=0x%08lx size=0x%lx\n",
             origRomBar, romMask, romSize));

  if (romPhysAddr == 0) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "voodoo_kmdf: Expansion ROM BAR is unassigned (0x0); skipping "
               "kernel BIOS boot\n"));
    return;
  }

  if (romSize < VOODOO_ROM_MIN_SIZE || romSize > VOODOO_ROM_MAX_SIZE) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_WARNING_LEVEL,
               "voodoo_kmdf: Unexpected Expansion ROM size 0x%lx; skipping\n",
               romSize));
    return;
  }

  romBuf = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, romSize,
                VOODOO_ROM_POOL_TAG);

  if (romBuf == NULL) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "voodoo_kmdf: Failed to allocate %lu bytes for ROM image\n",
               romSize));
    return;
  }

  // Temporarily enable Expansion ROM decode and copy the ROM image.
  enableRom = romPhysAddr | 0x1u;
  deviceContext->PciBus.SetBusData(deviceContext->PciBus.Context,
                                   PCI_WHICHSPACE_CONFIG, &enableRom,
                                   romBarOffset, sizeof(enableRom));

  romPhys.QuadPart = (LONGLONG)romPhysAddr;
  romVa = MmMapIoSpace(romPhys, romSize, MmNonCached);
  if (romVa != NULL) {
    READ_REGISTER_BUFFER_UCHAR((volatile UCHAR *)romVa, romBuf, romSize);
    MmUnmapIoSpace(romVa, romSize);
  }

  // Restore original ROM BAR (disables ROM decode again).
  deviceContext->PciBus.SetBusData(deviceContext->PciBus.Context,
                                   PCI_WHICHSPACE_CONFIG, &origRomBar,
                                   romBarOffset, sizeof(origRomBar));

  if (romVa == NULL) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "voodoo_kmdf: MmMapIoSpace failed for Expansion ROM at 0x%08lx\n",
               romPhysAddr));
    ExFreePoolWithTag(romBuf, VOODOO_ROM_POOL_TAG);
    return;
  }

  isNapalm = (deviceContext->DeviceId == 0x0009 ||
              deviceContext->DeviceId == 0x000B)
                 ? FXTRUE
                 : FXFALSE;

  // Parse the BIOS data.
  hwcBiosCfg cfg = {0};
  if (!hwcBiosParseCfg(romBuf, romSize, isNapalm, &cfg)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "voodoo_kmdf: Failed to parse BIOS data\n"));
    ExFreePoolWithTag(romBuf, VOODOO_ROM_POOL_TAG);
    return;
  }

  // Log the BIOS configuration.
  KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
             "voodoo_kmdf: BIOS configuration: pciInit0=0x%08lx, miscInit0=0x%08lx, miscInit1=0x%08lx, dramInit0=0x%08lx, dramInit1=0x%08lx, agpInit0=0x%08lx, pllCtrl1=0x%08lx, pllCtrl2=0x%08lx, sgramMode=0x%08lx, hasTmuGbeInit=%d, tmuGbeInit=0x%08lx\n",
             cfg.pciInit0, cfg.miscInit0, cfg.miscInit1, cfg.dramInit0, cfg.dramInit1, cfg.agpInit0, cfg.pllCtrl1, cfg.pllCtrl2, cfg.sgramMode, cfg.hasTmuGbeInit, cfg.tmuGbeInit));
  
  // Print the clocking rate for curious users.
  FxU32 clkKHz = hwcBiosPllToKHz(cfg.pllCtrl1);
  KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
            "voodoo_kmdf: Clocking rate: %lu.%03lu MHz (%lu kHz)\n",
            (ULONG)(clkKHz / 1000), (ULONG)(clkKHz % 1000), (ULONG)clkKHz));

  // Print the memory timings.
  FxU32 tRRD = (cfg.dramInit0 & SST_SGRAM_RRD) >> SST_SGRAM_RRD_SHIFT;
  FxU32 tRCD = (cfg.dramInit0 & SST_SGRAM_RCD) >> SST_SGRAM_RCD_SHIFT;
  FxU32 tRP = (cfg.dramInit0 & SST_SGRAM_RP) >> SST_SGRAM_RP_SHIFT;
  FxU32 tRAS = (cfg.dramInit0 & SST_SGRAM_RAS) >> SST_SGRAM_RAS_SHIFT;
  FxU32 tRC = (cfg.dramInit0 & SST_SGRAM_RC) >> SST_SGRAM_RC_SHIFT;
  FxU32 CAS = (cfg.dramInit0 & SST_SGRAM_CAS) >> SST_SGRAM_CAS_SHIFT;
  KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
            "voodoo_kmdf: Memory timings: tRRD=%lu, tRCD=%lu, tRP=%lu, tRAS=%lu, tRC=%lu, CAS=%lu\n",
            tRRD, tRCD, tRP, tRAS, tRC, CAS));

  // Additionally, if available, print the VPD (Vital Product Data) content.
  hwcBiosVpd vpd = {0};
  if (hwcBiosParseVpd(romBuf, romSize, &vpd)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
                "voodoo_kmdf: BIOS VPD [%s] PN=%s EC=%s SN=%s RL=%s\n",
                vpd.id, vpd.partNumber, vpd.engChange, vpd.serialNumber,
                vpd.releaseLevel));
  }
  
  if (hwcBootNeeded((SstIORegs *)deviceContext->MemBar[0].VirtualAddr, &cfg)) {
    hwcBootWithCfg((SstIORegs *)deviceContext->MemBar[0].VirtualAddr, &cfg);
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
      "voodoo_kmdf: Booted card (dev 0x%04x) using BIOS ROM configuration.\n",
      deviceContext->DeviceId));
  } else {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
      "voodoo_kmdf: Booting the card is not needed\n"));
  }
  ExFreePoolWithTag(romBuf, VOODOO_ROM_POOL_TAG);
}

NTSTATUS
VoodooEvtDevicePrepareHardware(_In_ WDFDEVICE Device,
                               _In_ WDFCMRESLIST ResourcesRaw,
                               _In_ WDFCMRESLIST ResourcesTranslated) {
  VOODOO_DEVICE_CONTEXT *deviceContext = NULL;
  NTSTATUS status = STATUS_SUCCESS;
  PCI_COMMON_CONFIG pciConfig = {0};
  ULONG bytesRead = 0;

  UNREFERENCED_PARAMETER(ResourcesRaw);

  deviceContext = GetVoodooDeviceContext(Device);
  if (deviceContext == NULL) {
    KdPrintEx(
        (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
         "VoodooEvtDevicePrepareHardware: GetVoodooDeviceContext failed\n"));
    return STATUS_UNSUCCESSFUL;
  }

  deviceContext->MemBarCount = 0;
  deviceContext->IoPhysAddr.QuadPart = 0;
  deviceContext->IoLength = 0;
  RtlZeroMemory(&deviceContext->PciBus, sizeof(deviceContext->PciBus));
  deviceContext->HasPciBus = FALSE;
  deviceContext->Slot = 0;
  deviceContext->Function = 0;
  deviceContext->Bus = 0;

  // Query the bus / slot / function of the card.
  status = WdfDeviceQueryProperty(Device, DevicePropertyBusNumber,
                                  sizeof(ULONG),       // BufferLength
                                  &deviceContext->Bus, // PropertyBuffer
                                  &bytesRead           // ResultLength
  );
  if (!NT_SUCCESS(status) || bytesRead != sizeof(ULONG)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooEvtDevicePrepareHardware: Query DevicePropertyBusNumber "
               "failed: 0x%lx\n",
               status));
    return STATUS_UNSUCCESSFUL;
  }

  ULONG propertyAddress = 0;
  status = WdfDeviceQueryProperty(Device, DevicePropertyAddress,
                                  sizeof(ULONG),    // BufferLength
                                  &propertyAddress, // PropertyBuffer
                                  &bytesRead        // ResultLength
  );
  if (!NT_SUCCESS(status) || bytesRead != sizeof(ULONG)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooEvtDevicePrepareHardware: Query DevicePropertyAddress "
               "failed: 0x%lx\n",
               status));
    return STATUS_UNSUCCESSFUL;
  }
  deviceContext->Slot = (propertyAddress >> 16) & 0xFFFF;
  deviceContext->Function = propertyAddress & 0xFFFF;

  for (ULONG i = 0; i < WdfCmResourceListGetCount(ResourcesTranslated); i++) {
    PCM_PARTIAL_RESOURCE_DESCRIPTOR resource =
        WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
    switch (resource->Type) {
    case CmResourceTypeMemory:
      KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
                 "voodoo_kmdf: BAR%lu MMIO: 0x%I64x, size: 0x%lx\n",
                 deviceContext->MemBarCount, resource->u.Memory.Start.QuadPart,
                 resource->u.Memory.Length));
      if (deviceContext->MemBarCount >= 2) {
        KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                   "VoodooEvtDevicePrepareHardware: Too many memory bars\n"));
        return STATUS_UNSUCCESSFUL;
      }
      deviceContext->MemBar[deviceContext->MemBarCount].PhysAddr =
          resource->u.Memory.Start;
      deviceContext->MemBar[deviceContext->MemBarCount].Length =
          resource->u.Memory.Length;
      deviceContext->MemBar[deviceContext->MemBarCount].VirtualAddr = NULL;
      deviceContext->MemBarCount++;
      break;

    case CmResourceTypePort:
      KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
                 "voodoo_kmdf: BAR2 I/O base: 0x%I64x, size: 0x%lx\n",
                 resource->u.Port.Start.QuadPart, resource->u.Port.Length));
      deviceContext->IoPhysAddr = resource->u.Port.Start;
      deviceContext->IoLength = resource->u.Port.Length;
      break;
    }
  }

  // Get the Vendor/Device ID from the PCI bus driver
  status = WdfFdoQueryForInterface(Device, &GUID_BUS_INTERFACE_STANDARD,
                                   (PINTERFACE)&deviceContext->PciBus,
                                   sizeof(BUS_INTERFACE_STANDARD),
                                   1, // Version 1
                                   NULL);
  if (!NT_SUCCESS(status)) {
    return status;
  }

  deviceContext->HasPciBus = TRUE;

  bytesRead = deviceContext->PciBus.GetBusData(
      deviceContext->PciBus.Context, PCI_WHICHSPACE_CONFIG, &pciConfig, 0,
      sizeof(PCI_COMMON_CONFIG));
  if (bytesRead != sizeof(PCI_COMMON_CONFIG)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooEvtDevicePrepareHardware: GetBusData failed: 0x%lx\n",
               bytesRead));
    return STATUS_UNSUCCESSFUL;
  }

  deviceContext->VendorId = pciConfig.VendorID;
  deviceContext->DeviceId = pciConfig.DeviceID;

  // Map the I/O port into virtual kernel memory.
  status = MapMemoryBars(deviceContext);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooEvtDevicePrepareHardware: MapMemoryBars failed: 0x%lx\n",
               status));
    // Unmap the memory bars that were mapped successfully.
    UnmapMemoryBars(deviceContext);
    return status;
  }

  // Boot the card from its PCI Expansion ROM if UEFI/BIOS did not POST it.
  VoodooBootFromRom(deviceContext, &pciConfig);

  return STATUS_SUCCESS;
}

// 4. Handle cleanup (called when the last handle to the file object is closed)
VOID VoodooEvtFileCleanup(_In_ WDFFILEOBJECT FileObject) {
  // Check if the cleanup is still owning the exclusive ownership of the video
  // card. This can happen if a game using Glide crashes.
  VOODOO_DEVICE_CONTEXT *deviceContext =
      GetVoodooDeviceContext(WdfFileObjectGetDevice(FileObject));
  if (deviceContext != NULL) {
    UINT32 generation = 0;
    BOOLEAN released = FALSE;
    WdfSpinLockAcquire(deviceContext->IoLock);
    if (deviceContext->ExclusiveOwner == FileObject) {
      deviceContext->ExclusiveOwner = NULL;
      deviceContext->ExclusiveGeneration++;
      generation = deviceContext->ExclusiveGeneration;
      released = TRUE;
    }
    WdfSpinLockRelease(deviceContext->IoLock);
    if (released) {
      // Notify waiting applications (usually the Windows IDD desktop driver)
      // that the device is available again.
      VoodooNotifyWatchers(deviceContext, 0, generation);
    }
  }

  FILE_OBJECT_CONTEXT *fileCtx = GetFileObjectContext(FileObject);
  if (fileCtx != NULL) {
    for (ULONG i = 0; i < 2; i++) {
      if (fileCtx->UserSpacePtr[i] != NULL) {
        MmUnmapLockedPages(fileCtx->UserSpacePtr[i],
                           fileCtx->MemoryDescriptorList[i]);
        fileCtx->UserSpacePtr[i] = NULL;
        IoFreeMdl(fileCtx->MemoryDescriptorList[i]);
        fileCtx->MemoryDescriptorList[i] = NULL;
      }
    }
  }
}

// 5. Handle close (called when all references to the file object are released)
VOID VoodooEvtFileClose(_In_ WDFFILEOBJECT FileObject) {
  UNREFERENCED_PARAMETER(FileObject);
  // Perform final per-handle resource teardown here
}

VOID VoodooEvtDeviceFileCreate(_In_ WDFDEVICE Device, _In_ WDFREQUEST Request,
                               _In_ WDFFILEOBJECT FileObject) {
  UNREFERENCED_PARAMETER(Device);

  // Access and initialize the per-handle context
  FILE_OBJECT_CONTEXT *fileCtx = GetFileObjectContext(FileObject);
  RtlZeroMemory(fileCtx, sizeof(FILE_OBJECT_CONTEXT));

  // You must complete the create request (or forward it down the stack)
  WdfRequestComplete(Request, STATUS_SUCCESS);
}

NTSTATUS
VoodooEvtDeviceReleaseHardware(_In_ WDFDEVICE Device,
                               _In_ WDFCMRESLIST ResourcesTranslated) {
  VOODOO_DEVICE_CONTEXT *deviceContext = NULL;

  UNREFERENCED_PARAMETER(ResourcesTranslated);

  deviceContext = GetVoodooDeviceContext(Device);
  if (deviceContext == NULL) {
    KdPrintEx(
        (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
         "VoodooEvtDeviceReleaseHardware: GetVoodooDeviceContext failed\n"));
    return STATUS_UNSUCCESSFUL;
  }

  // First, unmap all mappings from physical memory to kernel memory.
  UnmapMemoryBars(deviceContext);

  // Then, release the PCI bus interface.
  if (deviceContext->HasPciBus) {
    deviceContext->PciBus.InterfaceDereference(deviceContext->PciBus.Context);
    deviceContext->HasPciBus = FALSE;
  }

  return STATUS_SUCCESS;
}

/**
 * A small helper function to notify all watchers in user spacethat the
 * exclusive ownership has changed.
 * @param deviceContext The device context.
 * @param isExclusive Whether the card is exclusive (1 = Glide owns card, 0 =
 * IDD owns card)
 * @param generation The generation of the exclusive ownership.
 */
static VOID VoodooNotifyWatchers(_In_ VOODOO_DEVICE_CONTEXT *deviceContext,
                                 _In_ UINT32 isExclusive,
                                 _In_ UINT32 generation) {
  WDFREQUEST watchReq = NULL;
  while (NT_SUCCESS(WdfIoQueueRetrieveNextRequest(
      deviceContext->StateWatchQueue, &watchReq))) {
    PVOID outBuf = NULL;
    NTSTATUS st = WdfRequestRetrieveOutputBuffer(
        watchReq, sizeof(VOODOO_WATCH_EXCLUSIVE_RESPONSE), &outBuf, NULL);
    if (NT_SUCCESS(st) && outBuf != NULL) {
      VOODOO_WATCH_EXCLUSIVE_RESPONSE *resp =
          (VOODOO_WATCH_EXCLUSIVE_RESPONSE *)outBuf;
      resp->IsExclusive = isExclusive;
      resp->Generation = generation;
      WdfRequestCompleteWithInformation(
          watchReq, STATUS_SUCCESS, sizeof(VOODOO_WATCH_EXCLUSIVE_RESPONSE));
    } else {
      WdfRequestComplete(watchReq, st);
    }
  }
}

NTSTATUS
VoodooCreateQueue(_In_ WDFDEVICE Device) {
  WDF_IO_QUEUE_CONFIG queueConfig;
  WDFQUEUE queue;
  NTSTATUS status;

  WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queueConfig,
                                         WdfIoQueueDispatchSequential);

  // Register the IOCTL handler
  queueConfig.EvtIoDeviceControl = VoodooEvtIoDeviceControl;

  // Create the queue
  status =
      WdfIoQueueCreate(Device, &queueConfig, WDF_NO_OBJECT_ATTRIBUTES, &queue);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooCreateQueue: WdfIoQueueCreate failed: 0x%lx\n", status));
    return status;
  }

  // Retriebe the device context to store the Wdf IO queue (for exclusive
  // ownership watch requests).
  VOODOO_DEVICE_CONTEXT *deviceContext = GetVoodooDeviceContext(Device);
  if (deviceContext == NULL) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooEvtIoDeviceControl: GetVoodooDeviceContext failed\n"));
    return STATUS_UNSUCCESSFUL;
  }

  WDF_IO_QUEUE_CONFIG watchQueueConfig;
  WDF_IO_QUEUE_CONFIG_INIT(&watchQueueConfig, WdfIoQueueDispatchManual);
  status = WdfIoQueueCreate(Device, &watchQueueConfig, WDF_NO_OBJECT_ATTRIBUTES,
                            &deviceContext->StateWatchQueue);
  return status;
}

NTSTATUS VoodooCreateDisplayPdo(_In_ WDFDEVICE ParentDevice) {
  PWDFDEVICE_INIT pdoInit = WdfPdoInitAllocate(ParentDevice);
  if (pdoInit == NULL) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooCreateDisplayPdo: WdfPdoInitAllocate failed\n"));
    return STATUS_UNSUCCESSFUL;
  }

  WdfDeviceInitSetDeviceType(pdoInit, FILE_DEVICE_SCREEN);

  NTSTATUS status = WdfPdoInitAssignDeviceID(pdoInit, &VoodooIddDeviceId);
  if (!NT_SUCCESS(status)) {
    KdPrintEx(
        (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
         "VoodooCreateDisplayPdo: WdfPdoInitAssignDeviceID failed: 0x%x\n",
         status));
    WdfDeviceInitFree(pdoInit);
    return status;
  }
  status = WdfPdoInitAddHardwareID(pdoInit, &VoodooIddHardwareId);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooCreateDisplayPdo: WdfPdoInitAddHardwareID failed: 0x%x\n",
               status));
    WdfDeviceInitFree(pdoInit);
    return status;
  }
  status = WdfPdoInitAssignInstanceID(pdoInit, &VoodooIddInstanceId);
  if (!NT_SUCCESS(status)) {
    KdPrintEx(
        (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
         "VoodooCreateDisplayPdo: WdfPdoInitAssignInstanceID failed: 0x%x\n",
         status));
    WdfDeviceInitFree(pdoInit);
    return status;
  }
  status = WdfPdoInitAddDeviceText(pdoInit, &VoodooIddDeviceText,
                                   &VoodooIddDeviceLocation, 0x409);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooCreateDisplayPdo: WdfPdoInitAddDeviceText failed: 0x%x\n",
               status));
    WdfDeviceInitFree(pdoInit);
    return status;
  }
  WdfPdoInitSetDefaultLocale(pdoInit, 0x409);

  WDFDEVICE hChildDevice;
  status = WdfDeviceCreate(&pdoInit, WDF_NO_OBJECT_ATTRIBUTES, &hChildDevice);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooCreateDisplayPdo: WdfDeviceCreate failed: 0x%x\n",
               status));
    if (pdoInit != NULL) {
      WdfDeviceInitFree(pdoInit);
    }
    return status;
  }

  // Device was created successfully, next, set the PnP capabilities.
  WDF_DEVICE_PNP_CAPABILITIES capabilities;
  WDF_DEVICE_PNP_CAPABILITIES_INIT(&capabilities);
  capabilities.Removable = WdfFalse;
  capabilities.SurpriseRemovalOK = WdfTrue;
  capabilities.UniqueID = WdfFalse;
  WdfDeviceSetPnpCapabilities(hChildDevice, &capabilities);

  WDF_DEVICE_POWER_CAPABILITIES powerCaps;
  WDF_DEVICE_POWER_CAPABILITIES_INIT(&powerCaps);
  powerCaps.DeviceState[PowerSystemWorking] = PowerDeviceD0;
  powerCaps.DeviceState[PowerSystemSleeping1] = PowerDeviceD3;
  powerCaps.DeviceState[PowerSystemSleeping2] = PowerDeviceD3;
  powerCaps.DeviceState[PowerSystemSleeping3] = PowerDeviceD3;
  powerCaps.DeviceState[PowerSystemHibernate] = PowerDeviceD3;
  powerCaps.DeviceState[PowerSystemShutdown] = PowerDeviceD3;
  WdfDeviceSetPowerCapabilities(hChildDevice, &powerCaps);

  status = WdfFdoAddStaticChild(ParentDevice, hChildDevice);
  if (!NT_SUCCESS(status)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooCreateDisplayPdo: WdfFdoAddStaticChild failed: 0x%x\n",
               status));
    WdfObjectDelete(hChildDevice);
    return status;
  }

  return STATUS_SUCCESS;
}

VOID WritePort(PVOID port, ULONG value, ULONG length) {
  switch (length) {
  case 1:
    WRITE_PORT_UCHAR(port, (UCHAR)value);
    break;
  case 2:
    WRITE_PORT_USHORT(port, (USHORT)value);
    break;
  case 4:
    WRITE_PORT_ULONG(port, value);
    break;
  }
}

ULONG ReadPort(PVOID port, ULONG length) {
  switch (length) {
  case 1:
    return READ_PORT_UCHAR(port);
  case 2:
    return READ_PORT_USHORT(port);
  case 4:
    return READ_PORT_ULONG(port);
  }
}

VOID VoodooEvtIoDeviceControl(_In_ WDFQUEUE Queue, _In_ WDFREQUEST Request,
                              _In_ size_t OutputBufferLength,
                              _In_ size_t InputBufferLength,
                              _In_ ULONG IoControlCode) {
  UNREFERENCED_PARAMETER(OutputBufferLength);
  UNREFERENCED_PARAMETER(InputBufferLength);

  const WDFDEVICE device = WdfIoQueueGetDevice(Queue);
  if (device == NULL) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooEvtIoDeviceControl: GetDevice failed\n"));
    WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
    return;
  }

  VOODOO_DEVICE_CONTEXT *deviceContext = GetVoodooDeviceContext(device);
  if (deviceContext == NULL) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooEvtIoDeviceControl: GetVoodooDeviceContext failed\n"));
    WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
    return;
  }

  ULONG outputBufferSize = 0;
  switch (IoControlCode) {
  case IOCTL_VOODOO_GET_DEVICE_INFO: {
    outputBufferSize = sizeof(VOODOO_DEVICE_INFO);
    break;
  }
  case IOCTL_VOODOO_MAP_BAR: {
    outputBufferSize = sizeof(VOODOO_MAP_BAR_RESPONSE);
    break;
  }
  case IOCTL_VOODOO_PCI_CONFIG:
  case IOCTL_VOODOO_PORT_IO: {
    outputBufferSize = sizeof(VOODOO_IO_RESPONSE);
    break;
  }
  case IOCTL_VOODOO_ACQUIRE_EXCLUSIVE:
  case IOCTL_VOODOO_RELEASE_EXCLUSIVE: {
    // No response needed for these requests.
    outputBufferSize = 0;
    break;
  }
  case IOCTL_VOODOO_WATCH_EXCLUSIVE: {
    outputBufferSize = sizeof(VOODOO_WATCH_EXCLUSIVE_RESPONSE);
    break;
  }
  default:
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "VoodooEvtIoDeviceControl: Invalid IO device request: 0x%lx\n",
               IoControlCode));
    WdfRequestComplete(Request, STATUS_INVALID_DEVICE_REQUEST);
    return;
  }

  PVOID outputBuffer = NULL;
  NTSTATUS status = STATUS_SUCCESS;
  if (outputBufferSize > 0) {
    // Get an output buffer large enough to hold a the response structure.
    status = WdfRequestRetrieveOutputBuffer(Request, outputBufferSize,
                                            &outputBuffer, NULL);
    if (!NT_SUCCESS(status)) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtIoDeviceControl: RetrieveOutputBuffer failed: 0x%lx\n",
           status));
      WdfRequestComplete(Request, status);
      return;
    }
    if (outputBuffer == NULL) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtIoDeviceControl: RetrieveOutputBuffer returned NULL\n"));
      WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
      return;
    }
  }

  switch (IoControlCode) {
  case IOCTL_VOODOO_GET_DEVICE_INFO: {
    RtlZeroMemory(outputBuffer, sizeof(VOODOO_DEVICE_INFO));

    VOODOO_DEVICE_INFO *deviceInfo = (VOODOO_DEVICE_INFO *)outputBuffer;
    deviceInfo->VendorId = deviceContext->VendorId;
    deviceInfo->DeviceId = deviceContext->DeviceId;
    deviceInfo->Bus = deviceContext->Bus;
    deviceInfo->Slot = deviceContext->Slot;
    deviceInfo->Function = deviceContext->Function;
    deviceInfo->MemBarCount = deviceContext->MemBarCount;
    deviceInfo->IoPhysAddr = deviceContext->IoPhysAddr.QuadPart;
    deviceInfo->IoLength = deviceContext->IoLength;
    for (ULONG i = 0; i < deviceContext->MemBarCount; i++) {
      deviceInfo->MemBarPhysAddr[i] =
          deviceContext->MemBar[i].PhysAddr.QuadPart;
      deviceInfo->MemBarLength[i] = deviceContext->MemBar[i].Length;
    }

    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS,
                                      sizeof(VOODOO_DEVICE_INFO));
    break;
  }
  case IOCTL_VOODOO_MAP_BAR: {
    // Check which BAR is requested to be mapped (either MMIO or LFB)
    PVOID inputBuffer = NULL;
    status = WdfRequestRetrieveInputBuffer(
        Request, sizeof(VOODOO_MAP_BAR_REQUEST), &inputBuffer, NULL);
    if (!NT_SUCCESS(status)) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtIoDeviceControl: RetrieveInputBuffer failed: 0x%lx\n",
           status));
      WdfRequestComplete(Request, status);
      return;
    }
    if (inputBuffer == NULL) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtIoDeviceControl: RetrieveInputBuffer returned NULL\n"));
      WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
      return;
    }
    VOODOO_MAP_BAR_REQUEST *mapBarRequest =
        (VOODOO_MAP_BAR_REQUEST *)inputBuffer;
    // On Windows, Input and Output buffers share the same memory.
    // Therefore, we need to cache the bar index.
    const UINT32 barIndex = mapBarRequest->BarIndex;
    if (barIndex >= deviceContext->MemBarCount) {
      KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                 "VoodooEvtIoDeviceControl: Invalid bar index: 0x%lx\n",
                 barIndex));
      WdfRequestComplete(Request, STATUS_INVALID_PARAMETER);
      return;
    }

    // Get the file handle. We'll get the context from it, and store
    // the memory addresses in user address space there to pass them
    // to the user mode application.
    WDFFILEOBJECT fileObject = WdfRequestGetFileObject(Request);
    if (fileObject == NULL) {
      KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                 "VoodooEvtIoDeviceControl: GetFileObject failed\n"));
      WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
      return;
    }

    FILE_OBJECT_CONTEXT *fileCtx = GetFileObjectContext(fileObject);
    if (fileCtx == NULL) {
      KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                 "VoodooEvtIoDeviceControl: GetFileObjectContext failed\n"));
      WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
      return;
    }

    // Check if the BAR is already mapped. If yes, we return the address of the
    // previous mapping.
    if (fileCtx->MemoryDescriptorList[barIndex] == NULL) {
      // Wrap the virtual address for the Windows memory manager.
      PMDL memoryDescriptorList = IoAllocateMdl(
          deviceContext->MemBar[barIndex].VirtualAddr,
          deviceContext->MemBar[barIndex].Length, FALSE, FALSE, NULL);
      if (memoryDescriptorList == NULL) {
        KdPrintEx(
            (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
             "VoodooEvtIoDeviceControl: IoAllocateMdl failed for BAR%lu\n",
             barIndex));
        WdfRequestComplete(Request, STATUS_INSUFFICIENT_RESOURCES);
        return;
      }
      MmBuildMdlForNonPagedPool(memoryDescriptorList);
      fileCtx->MemoryDescriptorList[barIndex] = memoryDescriptorList;
    }

    if (fileCtx->UserSpacePtr[barIndex] == NULL) {
      // Determine the cache mode.
      MEMORY_CACHING_TYPE cacheMode;
      if (barIndex == 0) {
        // MMIO is not cached.
        cacheMode = MmNonCached;
      } else {
        // LFB uses bulk writes.
        cacheMode = MmWriteCombined;
      }
      PVOID userSpacePtr = NULL;
      __try {
        userSpacePtr = MmMapLockedPagesSpecifyCache(
            fileCtx->MemoryDescriptorList[barIndex], UserMode, cacheMode, NULL,
            FALSE, NormalPagePriority);
      } __except (EXCEPTION_EXECUTE_HANDLER) {
        KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                   "VoodooEvtIoDeviceControl: MmMapLockedPagesSpecifyCache "
                   "failed for BAR%lu\n",
                   barIndex));
        userSpacePtr = NULL;
      }
      if (userSpacePtr == NULL) {
        KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                   "VoodooEvtIoDeviceControl: MmMapLockedPagesSpecifyCache "
                   "failed for BAR%lu\n",
                   barIndex));
        IoFreeMdl(fileCtx->MemoryDescriptorList[barIndex]);
        fileCtx->MemoryDescriptorList[barIndex] = NULL;
        WdfRequestComplete(Request, STATUS_INSUFFICIENT_RESOURCES);
        return;
      }
      // Remember the addresses in the file handle context (for cleanup).
      fileCtx->UserSpacePtr[barIndex] = userSpacePtr;
    }

    // Put the addresses into the output buffer to return to the user mode
    // application.
    VOODOO_MAP_BAR_RESPONSE *outputResponse =
        (VOODOO_MAP_BAR_RESPONSE *)outputBuffer;
    outputResponse->UserAddress = (UINT64)fileCtx->UserSpacePtr[barIndex];
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS,
                                      sizeof(VOODOO_MAP_BAR_RESPONSE));
    break;
  }
  case IOCTL_VOODOO_PCI_CONFIG:
  case IOCTL_VOODOO_PORT_IO: {
    PVOID inputBuffer = NULL;
    status = WdfRequestRetrieveInputBuffer(Request, sizeof(VOODOO_IO_REQUEST),
                                           &inputBuffer, NULL);
    if (!NT_SUCCESS(status)) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtIoDeviceControl: RetrieveInputBuffer failed: 0x%lx\n",
           status));
      WdfRequestComplete(Request, status);
      return;
    }
    if (inputBuffer == NULL) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtIoDeviceControl: RetrieveInputBuffer returned NULL\n"));
      WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
      return;
    }
    // Make a copy, since input and output buffers share the same memory.`
    VOODOO_IO_REQUEST ioReadWriteRequest = *(VOODOO_IO_REQUEST *)inputBuffer;

    // Only allow 1, 2 or 4 byte reads.
    if (ioReadWriteRequest.Length != 1 && ioReadWriteRequest.Length != 2 &&
        ioReadWriteRequest.Length != 4) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtIoDeviceControl: Invalid PCI read/write length: %u\n",
           ioReadWriteRequest.Length));
      WdfRequestComplete(Request, STATUS_INVALID_PARAMETER);
      return;
    }

    if (ioReadWriteRequest.RequestType != IOCTRL_TYPE_READ &&
        ioReadWriteRequest.RequestType != IOCTRL_TYPE_WRITE) {
      WdfRequestComplete(Request, STATUS_INVALID_PARAMETER);
      return;
    }

    // Up to 8 functions (SLI slaves) can be addressed.
    if (ioReadWriteRequest.Function > 7) {
      WdfRequestComplete(Request, STATUS_INVALID_PARAMETER);
      return;
    }

    // Make sure we are not writing out of bounds of the buffer.
    const ULONG maxLen = (IoControlCode == IOCTL_VOODOO_PCI_CONFIG)
                             ? 256
                             : deviceContext->IoLength;
    if (ioReadWriteRequest.Length > maxLen ||
        ioReadWriteRequest.Offset > maxLen - ioReadWriteRequest.Length) {
      KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                 "VoodooEvtIoDeviceControl: Invalid PCI configuration request: "
                 "0x%lx\n",
                 ioReadWriteRequest.Offset));
      WdfRequestComplete(Request, STATUS_INVALID_PARAMETER);
      return;
    }

    // Make sure 2- and 4-byte I/O are aligned.
    if (ioReadWriteRequest.Offset & (ioReadWriteRequest.Length - 1)) {
      KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                 "VoodooEvtIoDeviceControl: Invalid PCI configuration request: "
                 "0x%lx\n",
                 ioReadWriteRequest.Offset));
      WdfRequestComplete(Request, STATUS_INVALID_PARAMETER);
      return;
    }

    if (IoControlCode == IOCTL_VOODOO_PCI_CONFIG) {
      // Read/Write to master.
      UINT32 value = 0;
      if (ioReadWriteRequest.Function == deviceContext->Function) {
        if (ioReadWriteRequest.RequestType == IOCTRL_TYPE_READ) {
          ULONG bytesRead = deviceContext->PciBus.GetBusData(
              deviceContext->PciBus.Context, PCI_WHICHSPACE_CONFIG, &value,
              ioReadWriteRequest.Offset, ioReadWriteRequest.Length);
          if (bytesRead != ioReadWriteRequest.Length) {
            KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                       "VoodooEvtIoDeviceControl: GetBusData failed: 0x%lx\n",
                       bytesRead));
            WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
            return;
          }

          VOODOO_IO_RESPONSE *outputResponse =
              (VOODOO_IO_RESPONSE *)outputBuffer;
          outputResponse->Value = (UINT32)value;
        } else if (ioReadWriteRequest.RequestType == IOCTRL_TYPE_WRITE) {

          // Disallow writes to the PCI configuration space.
          if (ioReadWriteRequest.Offset + ioReadWriteRequest.Length > 0x10 &&
              ioReadWriteRequest.Offset <= 0x27) {
            KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                       "VoodooEvtIoDeviceControl: Attempting to write to PCI "
                       "configuration space: 0x%lx\n",
                       ioReadWriteRequest.Offset));
            WdfRequestComplete(Request, STATUS_INVALID_PARAMETER);
            return;
          }
          ULONG bytesWritten = deviceContext->PciBus.SetBusData(
              deviceContext->PciBus.Context, PCI_WHICHSPACE_CONFIG,
              &ioReadWriteRequest.Value, ioReadWriteRequest.Offset,
              ioReadWriteRequest.Length);
          if (bytesWritten != ioReadWriteRequest.Length) {
            KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                       "VoodooEvtIoDeviceControl: SetBusData failed: 0x%lx\n",
                       bytesWritten));
            WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
            return;
          }
        }
      } else {
        // Writing to SLI slave chips. PciBus.Context is permanently tied to
        // Function 0, therefore in order to write to the slaves, we need to
        // write manually.

        // Lock concurrent driver access.
        WdfSpinLockAcquire(deviceContext->IoLock);

        // Select the target to read from (slot, bus, function, offset).
        ULONG configAddress = kPciEnable |
                              ((ioReadWriteRequest.Function & 0x7) << 8) |
                              ((deviceContext->Slot & 0x1F) << 11) |
                              ((deviceContext->Bus & 0xFF) << 16) |
                              (ioReadWriteRequest.Offset & 0xFC);
        WRITE_PORT_ULONG(kPciConfigAddressRegister, configAddress);

        // Do the actual read or write.
        PVOID port = kPciConfigDataRegister + (ioReadWriteRequest.Offset & 3);
        if (ioReadWriteRequest.RequestType == IOCTRL_TYPE_READ) {
          ULONG portValue = ReadPort(port, ioReadWriteRequest.Length);
          VOODOO_IO_RESPONSE *outputResponse =
              (VOODOO_IO_RESPONSE *)outputBuffer;
          outputResponse->Value = portValue;
        } else {
          WritePort(port, ioReadWriteRequest.Value, ioReadWriteRequest.Length);
        }
        WdfSpinLockRelease(deviceContext->IoLock);
      }
    } else {
      // handle a Port I/O request (reading from BAR2)
      PVOID port = (PVOID)(deviceContext->IoPhysAddr.QuadPart +
                           ioReadWriteRequest.Offset);

      if (ioReadWriteRequest.RequestType == IOCTRL_TYPE_READ) {
        // Read Port I/O Value.
        ULONG portValue = ReadPort(port, ioReadWriteRequest.Length);
        VOODOO_IO_RESPONSE *outputResponse = (VOODOO_IO_RESPONSE *)outputBuffer;
        outputResponse->Value = portValue;
      } else {
        // Write Port I/O Value.
        WritePort(port, ioReadWriteRequest.Value, ioReadWriteRequest.Length);
      }
    }

    // for writes, the information is useless.
    WdfRequestCompleteWithInformation(Request, STATUS_SUCCESS,
                                      sizeof(VOODOO_IO_RESPONSE));
    break;
  }
  case IOCTL_VOODOO_ACQUIRE_EXCLUSIVE: {
    // Called if an application (e.g. a Glide game) requests exclusive access to
    // the video card.
    WDFFILEOBJECT fileObject = WdfRequestGetFileObject(Request);
    if (fileObject == NULL) {
      WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
      return;
    }

    WdfSpinLockAcquire(deviceContext->IoLock);
    if (deviceContext->ExclusiveOwner != NULL &&
        deviceContext->ExclusiveOwner != fileObject) {
      WdfSpinLockRelease(deviceContext->IoLock);
      WdfRequestComplete(Request, STATUS_DEVICE_BUSY);
      return;
    }
    // The Glide app can own the card!
    deviceContext->ExclusiveOwner = fileObject;
    deviceContext->ExclusiveGeneration++;

    // Notify any waiting applications on the state change.
    UINT32 generation = deviceContext->ExclusiveGeneration;
    WdfSpinLockRelease(deviceContext->IoLock);
    VoodooNotifyWatchers(deviceContext, 1, generation);
    WdfRequestComplete(Request, STATUS_SUCCESS);
    break;
  }
  case IOCTL_VOODOO_RELEASE_EXCLUSIVE: {
    // Called if an application with exclusive ownership shuts down.
    WDFFILEOBJECT fileObject = WdfRequestGetFileObject(Request);
    if (fileObject == NULL) {
      WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
      return;
    }

    WdfSpinLockAcquire(deviceContext->IoLock);
    if (deviceContext->ExclusiveOwner != fileObject) {
      WdfSpinLockRelease(deviceContext->IoLock);
      WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
      return;
    }

    deviceContext->ExclusiveOwner = NULL;
    deviceContext->ExclusiveGeneration++;

    // Notify any waiting applications on the state change.
    UINT32 generation = deviceContext->ExclusiveGeneration;
    WdfSpinLockRelease(deviceContext->IoLock);
    VoodooNotifyWatchers(deviceContext, 0, generation);
    WdfRequestComplete(Request, STATUS_SUCCESS);
    break;
  }
  case IOCTL_VOODOO_WATCH_EXCLUSIVE: {
    // Called if an application wants to be notified when the exclusive
    // ownership changes.
    PVOID inputBuffer = NULL;
    status = WdfRequestRetrieveInputBuffer(
        Request, sizeof(VOODOO_WATCH_EXCLUSIVE_REQUEST), &inputBuffer, NULL);
    if (!NT_SUCCESS(status)) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtIoDeviceControl: RetrieveInputBuffer failed: 0x%lx\n",
           status));
      WdfRequestComplete(Request, status);
      return;
    }
    if (inputBuffer == NULL) {
      KdPrintEx(
          (DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
           "VoodooEvtIoDeviceControl: RetrieveInputBuffer returned NULL\n"));
      WdfRequestComplete(Request, STATUS_UNSUCCESSFUL);
      return;
    }

    VOODOO_WATCH_EXCLUSIVE_REQUEST *watchExclusiveRequest =
        (VOODOO_WATCH_EXCLUSIVE_REQUEST *)inputBuffer;

    WdfSpinLockAcquire(deviceContext->IoLock);
    if (watchExclusiveRequest->LastSeenGeneration !=
        deviceContext->ExclusiveGeneration) {
      VOODOO_WATCH_EXCLUSIVE_RESPONSE *resp =
          (VOODOO_WATCH_EXCLUSIVE_RESPONSE *)outputBuffer;
      resp->IsExclusive = (deviceContext->ExclusiveOwner != NULL) ? 1 : 0;
      resp->Generation = deviceContext->ExclusiveGeneration;
      WdfSpinLockRelease(deviceContext->IoLock);
      WdfRequestCompleteWithInformation(
          Request, STATUS_SUCCESS, sizeof(VOODOO_WATCH_EXCLUSIVE_RESPONSE));
      return;
    }
    status =
        WdfRequestForwardToIoQueue(Request, deviceContext->StateWatchQueue);
    if (!NT_SUCCESS(status)) {
      KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                 "VoodooEvtIoDeviceControl: ForwardToIoQueue failed: 0x%lx\n",
                 status));
      WdfSpinLockRelease(deviceContext->IoLock);
      WdfRequestComplete(Request, status);
      return;
    }
    WdfSpinLockRelease(deviceContext->IoLock);
    // The request is now owned by the queue, do not complete it here.
    break;
  }
  default:
    // Already covered above
    break;
  }
}
