

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <3dfx.h>
#include <windows.h>

#include <glidesys.h>
#define FX_DLL_DEFINITION
#include <fxdll.h>

#include <initguid.h>
#include <setupapi.h>

#include "fxpci.h"
#include "voodoo_ioctrl.h"

#define NUM_BARS 2

static HANDLE hDevice = INVALID_HANDLE_VALUE;
static VOODOO_DEVICE_INFO gDeviceInfo = {0};

/* -------------------------------------------------- */
/* Port IO subroutines - each layer has it's own      */

FxU32 pioRead(unsigned short port, unsigned char length) {
  if (hDevice == INVALID_HANDLE_VALUE) {
    return 0;
  }
  if (port < gDeviceInfo.IoPhysAddr ||
      port >= gDeviceInfo.IoPhysAddr + gDeviceInfo.IoLength) {
    return 0;
  }
  UINT8 offset = (UINT8)(port - gDeviceInfo.IoPhysAddr);
  VOODOO_IO_REQUEST inputData = {IOCTRL_TYPE_READ, offset, length};
  VOODOO_IO_RESPONSE outputData = {0};
  DWORD bytesReturned = 0;
  BOOL success = DeviceIoControl(hDevice, IOCTL_VOODOO_PORT_IO, &inputData,
                                 sizeof(inputData), &outputData,
                                 sizeof(outputData), &bytesReturned, NULL);
  if (!success || bytesReturned != sizeof(outputData)) {
    return 0;
  }

  return outputData.Value;
}

FX_ENTRY FxU8 FX_CALL pioInByte(unsigned short port) {
  return (FxU8)pioRead(port, 1);
}

FX_ENTRY FxU16 FX_CALL pioInWord(unsigned short port) {
  return (FxU16)pioRead(port, 2);
}

FX_ENTRY FxU32 FX_CALL pioInLong(unsigned short port) {
  return pioRead(port, 4);
}

FxBool pioWrite(unsigned short port, unsigned char length, FxU32 value) {
  if (hDevice == INVALID_HANDLE_VALUE) {
    return 0;
  }
  if (port < gDeviceInfo.IoPhysAddr ||
      port >= gDeviceInfo.IoPhysAddr + gDeviceInfo.IoLength) {
    return 0;
  }
  UINT8 offset = (UINT8)(port - gDeviceInfo.IoPhysAddr);

  VOODOO_IO_REQUEST inputData = {IOCTRL_TYPE_WRITE, offset, length, value};
  VOODOO_IO_RESPONSE outputData = {0};
  DWORD bytesReturned = 0;
  BOOL success = DeviceIoControl(hDevice, IOCTL_VOODOO_PORT_IO, &inputData,
                                 sizeof(inputData), &outputData,
                                 sizeof(outputData), &bytesReturned, NULL);
  if (!success) {
    return FXFALSE;
  }
  return FXTRUE;
}

FX_ENTRY FxBool FX_CALL pioOutByte(unsigned short port, FxU8 data) {
  return pioWrite(port, 1, (FxU32)data);
}

FX_ENTRY FxBool FX_CALL pioOutWord(unsigned short port, FxU16 data) {
  return pioWrite(port, 2, (FxU32)data);
}

FX_ENTRY FxBool FX_CALL pioOutLong(unsigned short port, FxU32 data) {
  return pioWrite(port, 4, data);
}

/* PUBLIC DATA  */
const PciRegister PCI_VENDOR_ID = {0x0, 2, READ_ONLY};
const PciRegister PCI_DEVICE_ID = {0x2, 2, READ_ONLY};
const PciRegister PCI_COMMAND = {0x4, 2, READ_WRITE};
const PciRegister PCI_STATUS = {0x6, 2, READ_WRITE};
const PciRegister PCI_REVISION_ID = {0x8, 1, READ_ONLY};
const PciRegister PCI_CLASS_CODE = {0x9, 3, READ_ONLY};
const PciRegister PCI_CACHE_LINE_SIZE = {0xC, 1, READ_WRITE};
const PciRegister PCI_LATENCY_TIMER = {0xD, 1, READ_WRITE};
const PciRegister PCI_HEADER_TYPE = {0xE, 1, READ_ONLY};
const PciRegister PCI_BIST = {0xF, 1, READ_WRITE};
const PciRegister PCI_BASE_ADDRESS_0 = {0x10, 4, READ_WRITE};
const PciRegister PCI_BASE_ADDRESS_1 = {0x14, 4, READ_WRITE};
const PciRegister PCI_IO_BASE_ADDRESS = {0x18, 4, READ_WRITE};
const PciRegister PCI_SUBVENDOR_ID = {0x2C, 4, READ_ONLY};
const PciRegister PCI_SUBSYSTEM_ID = {0x2E, 4, READ_ONLY};
const PciRegister PCI_ROM_BASE_ADDRESS = {0x30, 4, READ_WRITE};
const PciRegister PCI_CAP_PTR = {0x34, 4, READ_WRITE};
const PciRegister PCI_INTERRUPT_LINE = {0x3C, 1, READ_WRITE};
const PciRegister PCI_INTERRUPT_PIN = {0x3D, 1, READ_ONLY};
const PciRegister PCI_MIN_GNT = {0x3E, 1, READ_ONLY};
const PciRegister PCI_MAX_LAT = {0x3F, 1, READ_ONLY};
const PciRegister PCI_FAB_ID = {0x40, 1, READ_ONLY};
const PciRegister PCI_CONFIG_STATUS = {0x4C, 4, READ_WRITE};
const PciRegister PCI_CONFIG_SCRATCH = {0x50, 4, READ_WRITE};
const PciRegister PCI_AGP_CAP_ID = {0x54, 4, READ_ONLY};
const PciRegister PCI_AGP_STATUS = {0x58, 4, READ_ONLY};
const PciRegister PCI_AGP_CMD = {0x5C, 4, READ_WRITE};
const PciRegister PCI_ACPI_CAP_ID = {0x60, 4, READ_ONLY};
const PciRegister PCI_CNTRL_STATUS = {0x64, 4, READ_WRITE};

/* sst1 definitions left in for compatability */
const PciRegister PCI_SST1_INIT_ENABLE = {0x40, 4, READ_WRITE};
const PciRegister PCI_SST1_BUS_SNOOP_0 = {0x44, 4, READ_WRITE};
const PciRegister PCI_SST1_BUS_SNOOP_1 = {0x48, 4, READ_WRITE};
const PciRegister PCI_SST1_CFG_STATUS = {0x4C, 4, READ_WRITE};

/* PUBLIC FUNCTIONS */

FX_ENTRY const char *FX_CALL pciGetErrorString(void) {
  return "not implemented";
} /* pciGetErrorString */

FX_ENTRY FxU32 FX_CALL pciGetErrorCode(void) {
  // Not implemented
  return 0;
} /* pciGetErrorCode */
` FX_EXPORT FxBool FX_CSTYLE pciOpen(void) {
  // Check if the device is already open.
  if (hDevice != INVALID_HANDLE_VALUE) {
    return FXTRUE;
  }

  HDEVINFO hDevInfo =
      SetupDiGetClassDevsW(&GUID_DEVINTERFACE_Voodoo, NULL, NULL,
                           DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
  if (hDevInfo == INVALID_HANDLE_VALUE) {
    printf("Failed to get device info. Error: %lu\n", GetLastError());
    return FXFALSE;
  }

  // 2. Enumerate each device interface
  SP_DEVICE_INTERFACE_DATA interfaceData = {0};
  interfaceData.cbSize = sizeof(SP_DEVICE_INTERFACE_DATA);

  for (DWORD index = 0;; ++index) {
    if (!SetupDiEnumDeviceInterfaces(hDevInfo, NULL, &GUID_DEVINTERFACE_Voodoo,
                                     index, &interfaceData)) {
      DWORD err = GetLastError();
      if (err != ERROR_NO_MORE_ITEMS) {
        printf("SetupDiEnumDeviceInterfaces failed: %lu\n", err);

      } else {
        printf("No more devices found. Error: %lu\n", err);
      }
      SetupDiDestroyDeviceInfoList(hDevInfo);
      return FXFALSE;
    }

    // 3. Query the required buffer size for the device path
    DWORD requiredSize = 0;
    SetupDiGetDeviceInterfaceDetailW(hDevInfo, &interfaceData, NULL, 0,
                                     &requiredSize, NULL);

    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || requiredSize == 0) {
      printf("Failed to get device interface detail. Error: %lu\n",
             GetLastError());
      SetupDiDestroyDeviceInfoList(hDevInfo);
      return FXFALSE;
    }

    // 4. Allocate the variable-length buffer and retrieve the path
    PSP_DEVICE_INTERFACE_DETAIL_DATA_W detailData = malloc(requiredSize);
    if (detailData == NULL) {
      printf("Failed to allocate memory for device interface detail data. "
             "Error: %lu\n",
             GetLastError());
      SetupDiDestroyDeviceInfoList(hDevInfo);
      return FXFALSE;
    }
    detailData->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

    if (!SetupDiGetDeviceInterfaceDetailW(hDevInfo, &interfaceData, detailData,
                                          requiredSize, NULL, NULL)) {
      printf("Failed to get device interface detail. Error: %lu\n",
             GetLastError());
      free(detailData);
      SetupDiDestroyDeviceInfoList(hDevInfo);
      return FXFALSE;
    }

    wprintf(L"Found device: [%lu] %ls\n", index, detailData->DevicePath);

    hDevice = CreateFileW(detailData->DevicePath,
                          GENERIC_READ |
                              GENERIC_WRITE, // Must match CTL_CODE access flags
                          0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

    SetupDiDestroyDeviceInfoList(hDevInfo);
    free(detailData);

    if (hDevice == INVALID_HANDLE_VALUE) {
      printf("Failed to open device. Error: %lu\n", GetLastError());
      return FXFALSE;
    }
    return FXTRUE;
  }
  return FXFALSE;
} /* pciOpen */

FX_EXPORT FxBool FX_CSTYLE pciClose(void) {
  if (hDevice != INVALID_HANDLE_VALUE) {
    CloseHandle(hDevice);
  }
  hDevice = INVALID_HANDLE_VALUE;
  return FXTRUE;
}

FX_EXPORT FxBool FX_CSTYLE pciDeviceExists(FxU32 device_number) {
  return (hDevice != INVALID_HANDLE_VALUE && device_number == 0) ? FXTRUE
                                                                 : FXFALSE;
} /* pciDeviceExists */

FX_EXPORT FxBool FX_CSTYLE pciGetConfigData(PciRegister reg,
                                            FxU32 device_bus_func_number,
                                            FxU32 *data) {

  VOODOO_IO_REQUEST inputData = {IOCTRL_TYPE_READ, reg.regAddress,
                                 reg.sizeInBytes};
  VOODOO_IO_RESPONSE outputData = {0};
  DWORD bytesReturned = 0;

  BOOL success = DeviceIoControl(hDevice, IOCTL_VOODOO_PCI_CONFIG,
                                 &inputData,         // Input buffer
                                 sizeof(inputData),  // Input buffer size
                                 &outputData,        // Output buffer
                                 sizeof(outputData), // Output buffer size
                                 &bytesReturned, NULL);

  if (!success) {
    printf("Failed to get config data. Error: %lu\n", GetLastError());
    return FXFALSE;
  }

  if (bytesReturned != sizeof(outputData)) {
    printf("Failed to get config data. Invalid size: %lu\n", bytesReturned);
    return FXFALSE;
  }

  *data = outputData.Value;
  return FXTRUE;
} /* pciGetConfigData */

FX_EXPORT FxBool FX_CSTYLE pciSetConfigData(PciRegister reg,
                                            FxU32 device_bus_func_number,
                                            FxU32 *data) {
  VOODOO_IO_REQUEST inputData = {IOCTRL_TYPE_WRITE, reg.regAddress,
                                 reg.sizeInBytes, *data};
  VOODOO_IO_RESPONSE dummyOutputData = {0};
  DWORD bytesReturned = 0;

  BOOL success = DeviceIoControl(hDevice, IOCTL_VOODOO_PCI_CONFIG,
                                 &inputData,              // Input buffer
                                 sizeof(inputData),       // Input buffer size
                                 &dummyOutputData,        // Output buffer
                                 sizeof(dummyOutputData), // Output buffer size
                                 &bytesReturned, NULL);

  if (!success) {
    printf("Failed to set config data. Error: %lu\n", GetLastError());
    return FXFALSE;
  }
  return FXTRUE;
} /* pciSetConfigData */

FX_EXPORT FxBool FX_CSTYLE pciFindCardMulti(FxU32 vendorID, FxU32 deviceID,
                                            FxU32 *devNum, FxU32 cardNum) {
  // FxU32 deviceNumber;

  DWORD bytesReturned = 0;

  if (cardNum > 0) {
    return FXFALSE;
  }

  if (!pciOpen()) {
    return FXFALSE;
  }
  BOOL success = DeviceIoControl(hDevice, IOCTL_VOODOO_GET_DEVICE_INFO,
                                 NULL,                // Input buffer
                                 0,                   // Input buffer size
                                 &gDeviceInfo,        // Output buffer
                                 sizeof(gDeviceInfo), // Output buffer size
                                 &bytesReturned, NULL);

  if (!success) {
    printf("Failed to get device info. Error: %lu\n", GetLastError());
    memset(&gDeviceInfo, 0, sizeof(gDeviceInfo));
    return FXFALSE;
  }

  if (bytesReturned != sizeof(gDeviceInfo)) {
    printf("Failed to get device info. Invalid size: %lu\n", bytesReturned);
    memset(&gDeviceInfo, 0, sizeof(gDeviceInfo));
    return FXFALSE;
  }

  if (gDeviceInfo.VendorId != vendorID ||
      (gDeviceInfo.DeviceId != deviceID && deviceID != 0xFFFF)) {
    printf(
        "Failed to get device info. Invalid vendor or device ID: %04X:%04X\n",
        gDeviceInfo.VendorId, gDeviceInfo.DeviceId);
    memset(&gDeviceInfo, 0, sizeof(gDeviceInfo));
    return FXFALSE;
  }

  // We don't use device number, hard code to 0
  *devNum = 0;
  return FXTRUE;
} /* pciFindCardMulti */

/*----------------------------------------------------------------------
  find and map a PCI card into virtual memory using the following 4
  steps:
      1) open the PCI device and scan it for devices
      2) scan the existing devices for a vendorId, deviceId, cardNum match
      3) find the current physcial address of the card
      4) map the physical memory to virtual memory
      ----------------------------------------------------------------------*/
FX_EXPORT FxU32 *FX_CSTYLE pciMapCardMulti(FxU32 vendorID, FxU32 deviceID,
                                           FxI32 length, FxU32 *devNum,
                                           FxU32 cardNum, FxU32 addressNum) {
  FxU32 physAddress;
  uintptr_t virtAddress = 0;

  if (addressNum >= NUM_BARS)
    return NULL;

  PciRegister barReg =
      (addressNum == 0) ? PCI_BASE_ADDRESS_0 : PCI_BASE_ADDRESS_1;

  /* 1) open the PCI device and scan it for devices
   * 2) scan the existing devices for a match
   */
  if (!pciFindCardMulti(vendorID, deviceID, devNum, cardNum))
    return NULL;

  /* 3) find the current physcial address of the card */
  pciGetConfigData(barReg, *devNum, &physAddress);
  if (length <= 0)
    return (FxU32 *)(long)length;

  /* Mask the memory type information bits off.
   *   [0]: Memory type indicator (0 memory/1 i/o)
   *  [12]: Type
   *    00: 32 bits wide and mapable anywhere
   *    01: 32 bits wide, mapped < 1meg
   *    10: 64 bits wide and mappable anywhere
   *    11: reserved
   *   [3]: Prefetcable
   */
  physAddress &= ~0xF;

#if 0 
   /* 4) have we mapped this device before? */
   virtAddress = find_mapped_address(*devNum, addressNum);
   if (virtAddress == 0x00UL) {
#endif
  /* 5) map the physical memory to virtual memory
   *
   * NB: Some systems (notably nt) require a bus # in addition to the
   * physical address in order to map a device. pciMapPhysicalToLinear
   * has an implicit bus0 which works most of the time, but fails
   * across pci bridges and to agp devices. Anyway, recall that the
   * deviceNumber is a tuple w/ the following internal structure:
   *
   *   device_number[0:4]   = slot
   *   device_number[5:12]  = bus
   *   device_number[13:15] = function
   */
  if (!pciMapPhysicalDeviceToLinear(&virtAddress, ((*devNum >> 5UL) & 0xFFUL),
                                    physAddress, (FxU32 *)&length)) {

    virtAddress = 0x00UL;
  }
  // set_mapped_address(*devNum, addressNum, virtAddress);
  //}

  return (FxU32 *)virtAddress;
} /* pciMapCardMulti */

FX_EXPORT FxU32 *FX_CSTYLE pciMapCard(FxU32 vendorID, FxU32 deviceID,
                                      FxI32 length, FxU32 *devNum,
                                      FxU32 addressNum) {
  return pciMapCardMulti(vendorID, deviceID, length, devNum, 0, addressNum);
} /* pciMapCard */

FX_EXPORT FxBool FX_CSTYLE pciMapPhysicalToLinear(uintptr_t *linear_addr,
                                                  FxU32 physical_addr,
                                                  FxU32 *length) {
  return pciMapPhysicalDeviceToLinear(linear_addr, 0x00UL, physical_addr,
                                      length);
} /* pciMapPhysicalToLinear */

FX_ENTRY FxBool FX_CALL pciMapPhysicalDeviceToLinear(uintptr_t *linear_addr,
                                                     FxU32 busNumber,
                                                     FxU32 physical_addr,
                                                     FxU32 *length) {
  for (int barIndex = 0; barIndex < gDeviceInfo.MemBarCount; barIndex++) {
    if (gDeviceInfo.MemBarPhysAddr[barIndex] != physical_addr) {
      continue;
    }

    VOODOO_MAP_BAR_REQUEST inputData = {barIndex};
    VOODOO_MAP_BAR_RESPONSE outputData = {0};
    DWORD bytesReturned = 0;

    BOOL success = DeviceIoControl(hDevice, IOCTL_VOODOO_MAP_BAR, &inputData,
                                   sizeof(inputData), &outputData,
                                   sizeof(outputData), &bytesReturned, NULL);

    if (!success) {
      printf("Failed to map physical to linear. Error: %lu\n", GetLastError());
      return FXFALSE;
    }

    if (bytesReturned != sizeof(outputData)) {
      printf("Failed to map physical to linear. Invalid size: %lu\n",
             bytesReturned);
      return FXFALSE;
    }

    *linear_addr = (uintptr_t)outputData.UserAddress;
    *length = gDeviceInfo.MemBarLength[barIndex];
    return FXTRUE;
  }

  return FXFALSE;
}

FX_EXPORT void FX_CSTYLE pciUnmapPhysical(uintptr_t linear_addr, FxU32 length) {
  // Unmapping happens automatically in `VoodooEvtFileCleanup()` in
  // `pciClose()`.
  (void)linear_addr;
  (void)length;
}
