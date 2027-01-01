/**
 * @file voodoo_rom.c
 * @brief PCI Expansion ROM reading and cold-boot initialization for Voodoo cards.
 */
#include "voodoo_rom.h"

#include "h3defs.h"
#include "hwcboot.h"

// PCI Configuration Space Offsets
#define PCI_COMMAND_OFFSET          0x04
#define PCI_BAR1_OFFSET             0x14
#define PCI_EXPANSION_ROM_OFFSET    0x30

// PCI Bit Masks
#define PCI_ROM_ADDRESS_MASK        0xFFFFF800UL
#define PCI_ROM_ENABLE_BIT          0x00000001UL

#define VOODOO_ROM_POOL_TAG 'mooV'
#define VOODOO_ROM_MIN_SIZE 512u
#define VOODOO_ROM_MAX_SIZE (1024u * 1024u)

/**
 * Reads the VGA BIOS using a workaround: temporarily borrow BAR1's physical
 * address window to map the Expansion ROM and copy it.
 *
 * Needed when Windows leaves the Expansion ROM BAR unassigned (0x0), which is
 * common on UEFI systems or when the Voodoo is a secondary display adapter:
 * 1) Save original Command, BAR1, and Expansion ROM BAR registers.
 * 2) Disable Memory Space & Bus Master decode, park BAR1 at 0, and point the
 *    Expansion ROM BAR at BAR1's physical address with the enable bit set.
 * 3) Re-enable Memory Space decode, MmMapIoSpace(), verify 0x55 0xAA, and copy.
 * 4) MmUnmapIoSpace() and restore Expansion ROM BAR, BAR1, and Command.
 */
static NTSTATUS
VoodooReadVgaBiosByBorrowingBar1(
    _In_ const BUS_INTERFACE_STANDARD *pciBus,
    _In_ ULONG romSize,
    _Out_writes_bytes_(romSize) PUCHAR romBuffer) {
  NTSTATUS status;
  USHORT origCommand = 0;
  ULONG origBar1 = 0;
  ULONG origRomBar = 0;
  ULONG bar1PhysAddr = 0;
  USHORT tempCommand = 0;
  ULONG zeroBar = 0;
  ULONG activeRomBar = 0;
  PHYSICAL_ADDRESS physAddr = {0};
  PVOID mappedRom = NULL;

  pciBus->GetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &origCommand,
                     PCI_COMMAND_OFFSET, sizeof(origCommand));
  pciBus->GetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &origBar1,
                     PCI_BAR1_OFFSET, sizeof(origBar1));
  pciBus->GetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &origRomBar,
                     PCI_EXPANSION_ROM_OFFSET, sizeof(origRomBar));

  bar1PhysAddr = origBar1 & ~0xFUL;
  if (bar1PhysAddr == 0) {
    return STATUS_DEVICE_CONFIGURATION_ERROR;
  }

  // Disable Memory Space & Bus Master decoding while manipulating BARs.
  tempCommand = origCommand & ~(PCI_ENABLE_MEMORY_SPACE | PCI_ENABLE_BUS_MASTER);
  pciBus->SetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &tempCommand,
                     PCI_COMMAND_OFFSET, sizeof(tempCommand));

  // Park BAR1 at 0 so it doesn't overlap the Expansion ROM decoder, then point
  // the Expansion ROM BAR at BAR1's physical address with bit 0 (enable) set.
  pciBus->SetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &zeroBar,
                     PCI_BAR1_OFFSET, sizeof(zeroBar));

  activeRomBar = (bar1PhysAddr & PCI_ROM_ADDRESS_MASK) | PCI_ROM_ENABLE_BIT;
  pciBus->SetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &activeRomBar,
                     PCI_EXPANSION_ROM_OFFSET, sizeof(activeRomBar));

  // Re-enable Memory Space decoding (keep Bus Master off).
  tempCommand = (origCommand & ~PCI_ENABLE_BUS_MASTER) | PCI_ENABLE_MEMORY_SPACE;
  pciBus->SetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &tempCommand,
                     PCI_COMMAND_OFFSET, sizeof(tempCommand));

  physAddr.QuadPart = (LONGLONG)bar1PhysAddr;
  mappedRom = MmMapIoSpace(physAddr, romSize, MmNonCached);
  if (mappedRom == NULL) {
    status = STATUS_INSUFFICIENT_RESOURCES;
    goto RestorePci;
  }

  // Verify standard PCI Option ROM signature (0x55, 0xAA).
  if (READ_REGISTER_USHORT((PUSHORT)mappedRom) != 0xAA55) {
    status = STATUS_INVALID_IMAGE_FORMAT;
    goto UnmapRom;
  }

  READ_REGISTER_BUFFER_UCHAR((PUCHAR)mappedRom, romBuffer, romSize);
  status = STATUS_SUCCESS;

UnmapRom:
  if (mappedRom != NULL) {
    MmUnmapIoSpace(mappedRom, romSize);
  }

RestorePci:
  // Always restore original Expansion ROM BAR, BAR1, and Command register.
  tempCommand = origCommand & ~(PCI_ENABLE_MEMORY_SPACE | PCI_ENABLE_BUS_MASTER);
  pciBus->SetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &tempCommand,
                     PCI_COMMAND_OFFSET, sizeof(tempCommand));

  pciBus->SetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &origRomBar,
                     PCI_EXPANSION_ROM_OFFSET, sizeof(origRomBar));
  pciBus->SetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &origBar1,
                     PCI_BAR1_OFFSET, sizeof(origBar1));
  pciBus->SetBusData(pciBus->Context, PCI_WHICHSPACE_CONFIG, &origCommand,
                     PCI_COMMAND_OFFSET, sizeof(origCommand));

  return status;
}

VOID VoodooBootFromRom(_In_ VOODOO_DEVICE_CONTEXT *deviceContext,
                       _In_ const PCI_COMMON_CONFIG *pciConfig) {
  const ULONG romBarOffset =
      FIELD_OFFSET(PCI_COMMON_CONFIG, u.type0.ROMBaseAddress);
  ULONG origRomBar = pciConfig->u.type0.ROMBaseAddress;
  ULONG probeVal = PCI_ROM_ADDRESS_MASK;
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

  romSize = (~(romMask & PCI_ROM_ADDRESS_MASK)) + 1u;
  romPhysAddr = origRomBar & PCI_ROM_ADDRESS_MASK;

  KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
             "voodoo_kmdf: Expansion ROM BAR=0x%08lx mask=0x%08lx size=0x%lx\n",
             origRomBar, romMask, romSize));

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

  if (romPhysAddr == 0) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
               "voodoo_kmdf: Expansion ROM BAR not assigned by Windows (0x0); "
               "borrowing BAR1 to read Expansion ROM...\n"));

    NTSTATUS status = VoodooReadVgaBiosByBorrowingBar1(&deviceContext->PciBus,
                                                       romSize, romBuf);
    if (!NT_SUCCESS(status)) {
      KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
                 "voodoo_kmdf: Failed to manually map Expansion ROM: 0x%08lx\n",
                 status));
      ExFreePoolWithTag(romBuf, VOODOO_ROM_POOL_TAG);
      return;
    }
  } else {
    // Windows assigned the Expansion ROM BAR; temporarily enable decode & copy.
    enableRom = romPhysAddr | PCI_ROM_ENABLE_BIT;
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
                 "voodoo_kmdf: MmMapIoSpace failed for Expansion ROM at "
                 "0x%08lx\n",
                 romPhysAddr));
      ExFreePoolWithTag(romBuf, VOODOO_ROM_POOL_TAG);
      return;
    }
  }

  isNapalm = (deviceContext->DeviceId == 0x0009 ||
              deviceContext->DeviceId == 0x000B)
                 ? FXTRUE
                 : FXFALSE;

  // Parse the BIOS OEM configuration table.
  hwcBiosCfg cfg = {0};
  if (!hwcBiosParseCfg(romBuf, romSize, isNapalm, &cfg)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL,
               "voodoo_kmdf: Failed to parse BIOS data\n"));
    ExFreePoolWithTag(romBuf, VOODOO_ROM_POOL_TAG);
    return;
  }

  // Log the BIOS configuration.
  KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
             "voodoo_kmdf: BIOS configuration: pciInit0=0x%08lx, "
             "miscInit0=0x%08lx, miscInit1=0x%08lx, dramInit0=0x%08lx, "
             "dramInit1=0x%08lx, agpInit0=0x%08lx, pllCtrl1=0x%08lx, "
             "pllCtrl2=0x%08lx, sgramMode=0x%08lx, hasTmuGbeInit=%d, "
             "tmuGbeInit=0x%08lx\n",
             cfg.pciInit0, cfg.miscInit0, cfg.miscInit1, cfg.dramInit0,
             cfg.dramInit1, cfg.agpInit0, cfg.pllCtrl1, cfg.pllCtrl2,
             cfg.sgramMode, cfg.hasTmuGbeInit, cfg.tmuGbeInit));

  FxU32 clkKHz = hwcBiosPllToKHz(cfg.pllCtrl1);
  KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
             "voodoo_kmdf: Clocking rate: %lu.%03lu MHz (%lu kHz)\n",
             (ULONG)(clkKHz / 1000), (ULONG)(clkKHz % 1000), (ULONG)clkKHz));

  FxU32 tRRD = (cfg.dramInit0 & SST_SGRAM_RRD) >> SST_SGRAM_RRD_SHIFT;
  FxU32 tRCD = (cfg.dramInit0 & SST_SGRAM_RCD) >> SST_SGRAM_RCD_SHIFT;
  FxU32 tRP = (cfg.dramInit0 & SST_SGRAM_RP) >> SST_SGRAM_RP_SHIFT;
  FxU32 tRAS = (cfg.dramInit0 & SST_SGRAM_RAS) >> SST_SGRAM_RAS_SHIFT;
  FxU32 tRC = (cfg.dramInit0 & SST_SGRAM_RC) >> SST_SGRAM_RC_SHIFT;
  FxU32 CAS = (cfg.dramInit0 & SST_SGRAM_CAS) >> SST_SGRAM_CAS_SHIFT;
  KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
             "voodoo_kmdf: Memory timings: tRRD=%lu, tRCD=%lu, tRP=%lu, "
             "tRAS=%lu, tRC=%lu, CAS=%lu\n",
             tRRD, tRCD, tRP, tRAS, tRC, CAS));

  // If available, log the VPD (Vital Product Data) fields.
  hwcBiosVpd vpd = {0};
  if (hwcBiosParseVpd(romBuf, romSize, &vpd)) {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
               "voodoo_kmdf: BIOS VPD [%s] PN=%s EC=%s SN=%s RL=%s\n",
               vpd.id, vpd.partNumber, vpd.engChange, vpd.serialNumber,
               vpd.releaseLevel));
  }

  // Ensure PCI I/O and Memory Space decoding are enabled. On UEFI systems where
  // the VGA BIOS did not POST the card, Windows can leave PCI_COMMAND == 0x0000,
  // causing all BAR0 MMIO and BAR2 I/O accesses to be ignored (reads return ~0).
  {
    USHORT pciCommand = 0;
    deviceContext->PciBus.GetBusData(deviceContext->PciBus.Context,
                                     PCI_WHICHSPACE_CONFIG, &pciCommand,
                                     PCI_COMMAND_OFFSET, sizeof(pciCommand));
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
               "voodoo_kmdf: PCI_COMMAND before boot = 0x%04x\n", pciCommand));
    if ((pciCommand & (PCI_ENABLE_IO_SPACE | PCI_ENABLE_MEMORY_SPACE)) !=
        (PCI_ENABLE_IO_SPACE | PCI_ENABLE_MEMORY_SPACE)) {
      USHORT newCommand =
          pciCommand | PCI_ENABLE_IO_SPACE | PCI_ENABLE_MEMORY_SPACE;
      deviceContext->PciBus.SetBusData(deviceContext->PciBus.Context,
                                       PCI_WHICHSPACE_CONFIG, &newCommand,
                                       PCI_COMMAND_OFFSET, sizeof(newCommand));
      KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
                 "voodoo_kmdf: Enabled PCI I/O + Memory decode (PCI_COMMAND: "
                 "0x%04x -> 0x%04x)\n",
                 pciCommand, newCommand));
    }
  }

  SstIORegs *io = (SstIORegs *)deviceContext->MemBar[0].VirtualAddr;
  if (hwcBootNeeded(io, &cfg)) {
    hwcBootWithCfg(io, &cfg);
    // Wake up the VGA subsystem via BAR2 + 0xC3 (legacy 0x3C3, selected by
    // SST_WAKEUP_3C3 in vgaInit0). hwcBootWithCfg only takes MMIO BAR0, so
    // without this write all VGA I/O port writes (CRTC/SEQ/ATTR/MISC) are
    // ignored until Glide calls h3InitVga().
    if (deviceContext->IoPhysAddr.QuadPart != 0 &&
        deviceContext->IoLength > 0xC3) {
      WRITE_PORT_UCHAR(
          (PUCHAR)(ULONG_PTR)(deviceContext->IoPhysAddr.QuadPart + 0xC3),
          0x01);
    }
    // Program the video pixel buffer low-watermark threshold (0x20820 =
    // 32 | 32<<6 | 32<<12, matching Glide's hwcInitVideo). At reset this is 0,
    // which prevents the display FIFO from fetching pixels from VRAM.
    io->vidPixelBufThold = (32u | (32u << 6) | (32u << 12));
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
               "voodoo_kmdf: Booted card (dev 0x%04x) using BIOS ROM "
               "configuration.\n",
               deviceContext->DeviceId));
    VoodooDumpIoRegs(deviceContext, "AFTER_BOOT");
  } else {
    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
               "voodoo_kmdf: Booting the card is not needed\n"));
  }

  ExFreePoolWithTag(romBuf, VOODOO_ROM_POOL_TAG);
}

VOID VoodooDumpIoRegs(_In_ const VOODOO_DEVICE_CONTEXT *deviceContext,
                      _In_ const char *tag) {
  if (deviceContext->MemBarCount < 1 ||
      deviceContext->MemBar[0].VirtualAddr == NULL) {
    return;
  }

  USHORT pciCmd = 0;
  if (deviceContext->HasPciBus) {
    deviceContext->PciBus.GetBusData(deviceContext->PciBus.Context,
                                     PCI_WHICHSPACE_CONFIG, &pciCmd,
                                     PCI_COMMAND_OFFSET, sizeof(pciCmd));
  }

  UCHAR vgaWakeup = 0xFF;
  if (deviceContext->IoPhysAddr.QuadPart != 0 &&
      deviceContext->IoLength > 0xC3) {
    vgaWakeup = READ_PORT_UCHAR(
        (PUCHAR)(ULONG_PTR)(deviceContext->IoPhysAddr.QuadPart + 0xC3));
  }

  const SstIORegs *io = (const SstIORegs *)deviceContext->MemBar[0].VirtualAddr;
  KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
             "voodoo_kmdf: [%s] pciCmd=0x%04x wake3c3=0x%02x pciInit0=0x%08lx "
             "lfbMemCfg=0x%08lx miscInit0=0x%08lx miscInit1=0x%08lx "
             "dramInit0=0x%08lx dramInit1=0x%08lx vgaInit0=0x%08lx "
             "vgaInit1=0x%08lx\n",
             tag, pciCmd, vgaWakeup, io->pciInit0, io->lfbMemoryConfig,
             io->miscInit0, io->miscInit1, io->dramInit0, io->dramInit1,
             io->vgaInit0, io->vgaInit1));
  KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL,
             "voodoo_kmdf: [%s] pllCtrl0=0x%08lx pllCtrl1=0x%08lx "
             "pllCtrl2=0x%08lx dacMode=0x%08lx vidProcCfg=0x%08lx "
             "vidSerPar=0x%08lx vidPixThold=0x%08lx vidScrSize=0x%08lx "
             "vidDeskAddr=0x%08lx vidStride=0x%08lx\n",
             tag, io->pllCtrl0, io->pllCtrl1, io->pllCtrl2, io->dacMode,
             io->vidProcCfg, io->vidSerialParallelPort, io->vidPixelBufThold,
             io->vidScreenSize, io->vidDesktopStartAddr,
             io->vidDesktopOverlayStride));
}
