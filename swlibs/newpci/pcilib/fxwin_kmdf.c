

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

#define MAX_NUM_DEVICES 16
#define NUM_BARS 2

/// A handle of a single 3dfx Voodoo device (i.e. a single chip).
typedef struct _VOODOO_DEVICE {
  /// The Windows handle of the device.
  HANDLE hDevice;

  /// The device information.
  VOODOO_DEVICE_INFO gDeviceInfo;

  /// The mapped memory bars.
  uintptr_t mappedBars[NUM_BARS];
} VOODOO_DEVICE;

static DWORD gNumDevices = 0;

// We support up to 8 chips on a single board.

static VOODOO_DEVICE gDevices[MAX_NUM_DEVICES] = {0};

/* -------------------------------------------------- */
/* Port IO subroutines - each layer has it's own      */

FxU32 pioRead(unsigned short port, unsigned char length) {
  for (ULONG index = 0; index < gNumDevices; index++) {
    if (port >= gDevices[index].gDeviceInfo.IoPhysAddr &&
        port < gDevices[index].gDeviceInfo.IoPhysAddr +
                   gDevices[index].gDeviceInfo.IoLength) {

      UINT8 offset = (UINT8)(port - gDevices[index].gDeviceInfo.IoPhysAddr);
      VOODOO_IO_REQUEST inputData = {
          .RequestType = IOCTRL_TYPE_READ,
          .Function = 0,
          .Offset = offset,
          .Length = length,
      };
      VOODOO_IO_RESPONSE outputData = {0};
      DWORD bytesReturned = 0;
      BOOL success =
          DeviceIoControl(gDevices[index].hDevice, IOCTL_VOODOO_PORT_IO,
                          &inputData, sizeof(inputData), &outputData,
                          sizeof(outputData), &bytesReturned, NULL);
      if (!success || bytesReturned != sizeof(outputData)) {
        return 0;
      }

      return outputData.Value;
    }
  }
  return 0;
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
  // SLI slaves have I/O decode disabled (lin_mode.c:327). BAR2 Port I/O is
  // always on the Master. That loop is for multiple Voodoo cards in one system
  // (each card has its own BAR2 range)
  for (ULONG index = 0; index < gNumDevices; index++) {
    if (port >= gDevices[index].gDeviceInfo.IoPhysAddr &&
        port < gDevices[index].gDeviceInfo.IoPhysAddr +
                   gDevices[index].gDeviceInfo.IoLength) {

      UINT8 offset = (UINT8)(port - gDevices[index].gDeviceInfo.IoPhysAddr);
      VOODOO_IO_REQUEST inputData = {
          .RequestType = IOCTRL_TYPE_WRITE,
          .Function =
              0, // Function is always 0, because the write goes to the master.
          .Offset = offset,
          .Length = length,
          .Value = value,
      };
      VOODOO_IO_RESPONSE outputData = {0};
      DWORD bytesReturned = 0;
      BOOL success =
          DeviceIoControl(gDevices[index].hDevice, IOCTL_VOODOO_PORT_IO,
                          &inputData, sizeof(inputData), &outputData,
                          sizeof(outputData), &bytesReturned, NULL);
      if (!success) {
        return FXFALSE;
      }
      return FXTRUE;
    }
  }
  // No chip provides the address, the request is invalid.
  return FXFALSE;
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

/* Helper functions */

void DestroyDevice() {  
  for (int index = 0; index < MAX_NUM_DEVICES; index++) {
    if (gDevices[index].hDevice != INVALID_HANDLE_VALUE &&
        gDevices[index].hDevice != NULL) {

        // Release exclusive access to the device.
        DWORD bytesReturned = 0;
        BOOL success = DeviceIoControl(
            gDevices[index].hDevice, IOCTL_VOODOO_RELEASE_EXCLUSIVE,
            NULL, 0, NULL, 0, &bytesReturned, NULL);
    
        if (!success) {
          // There's nothing else we can do about it, the kernel driver will cleanup anyway after
          // our task ends.
          printf("Device %d: Failed to release exclusive access. Error: %lu\n", index, GetLastError());
        }

      CloseHandle(gDevices[index].hDevice);
    }
    memset(&gDevices[index], 0, sizeof(gDevices[index]));
  }
  gNumDevices = 0;
}

void decodeDeviceNumber(FxU32 device_number, FxU32 *bus, FxU16 *slot,
                        FxU16 *func) {
  if (bus != NULL) {
    *bus = (device_number >> 5UL) & 0xFFUL;
  }
  if (slot != NULL) {
    *slot = (device_number & 0x1FUL);
  }

  // Function is 0..7, used for the slave chips in SLI mode.
  if (func != NULL) {
    *func = (device_number >> 13UL) & 0x7UL;
  }
}

FxU32 encodeDeviceNumber(FxU32 bus, FxU16 slot, FxU16 func) {
  return (bus << 5UL) | (slot & 0x1FUL) | (func << 13UL);
}

VOODOO_DEVICE *getDeviceByDeviceNumber(FxU32 device_number) {
  // Glide encodes bus/slot/function in the device number using bit shifting.
  FxU32 bus = 0;
  FxU16 slot = 0;
  FxU16 func = 0;
  decodeDeviceNumber(device_number, &bus, &slot, &func);

  // First try to find the device by the exact bus/slot/function.
  for (int index = 0; index < gNumDevices; index++) {
    if (gDevices[index].gDeviceInfo.Bus == bus &&
        gDevices[index].gDeviceInfo.Slot == slot &&
        gDevices[index].gDeviceInfo.Function == func) {
      return &gDevices[index];
    }
  }
  // If not found (e.g. a hidden SLI slave, try using func == 0).
  for (int index = 0; index < gNumDevices; index++) {
    if (gDevices[index].gDeviceInfo.Bus == bus &&
        gDevices[index].gDeviceInfo.Slot == slot &&
        gDevices[index].gDeviceInfo.Function == 0) {
      return &gDevices[index];
    }
  }
  return NULL;
}

/* Actual PCI functions*/

FX_EXPORT FxBool FX_CSTYLE pciOpen(void) {
  // Check if the devices were already opened.
  if (gNumDevices > 0) {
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

  DWORD index = 0;
  for (; index < MAX_NUM_DEVICES; ++index) {
    if (!SetupDiEnumDeviceInterfaces(hDevInfo, NULL, &GUID_DEVINTERFACE_Voodoo,
                                     index, &interfaceData)) {
      DWORD err = GetLastError();
      if (err != ERROR_NO_MORE_ITEMS) {
        printf("SetupDiEnumDeviceInterfaces failed: %lu\n", err);
        SetupDiDestroyDeviceInfoList(hDevInfo);
        DestroyDevice();
        return FXFALSE;
      } else {
        printf("No more devices found. Error: %lu\n", err);
        break;
      }
    }

    // 3. Query the required buffer size for the device path
    DWORD requiredSize = 0;
    SetupDiGetDeviceInterfaceDetailW(hDevInfo, &interfaceData, NULL, 0,
                                     &requiredSize, NULL);

    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || requiredSize == 0) {
      printf("Failed to get device interface detail. Error: %lu\n",
             GetLastError());
      SetupDiDestroyDeviceInfoList(hDevInfo);
      DestroyDevice();
      return FXFALSE;
    }

    // 4. Allocate the variable-length buffer and retrieve the path
    PSP_DEVICE_INTERFACE_DETAIL_DATA_W detailData = malloc(requiredSize);
    if (detailData == NULL) {
      printf("Failed to allocate memory for device interface detail data. "
             "Error: %lu\n",
             GetLastError());
      SetupDiDestroyDeviceInfoList(hDevInfo);
      DestroyDevice();
      return FXFALSE;
    }
    detailData->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

    if (!SetupDiGetDeviceInterfaceDetailW(hDevInfo, &interfaceData, detailData,
                                          requiredSize, NULL, NULL)) {
      printf("Failed to get device interface detail. Error: %lu\n",
             GetLastError());
      free(detailData);
      SetupDiDestroyDeviceInfoList(hDevInfo);
      DestroyDevice();
      return FXFALSE;
    }

    // Open the device.
    wprintf(L"Found device: [%lu] %ls\n", index, detailData->DevicePath);
    HANDLE hDevice = CreateFileW(
        detailData->DevicePath,
        GENERIC_READ | GENERIC_WRITE, // Must match CTL_CODE access flags
        FILE_SHARE_READ | FILE_SHARE_WRITE, 
        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

    free(detailData);

    if (hDevice == INVALID_HANDLE_VALUE) {
      printf("Failed to open device. Error: %lu\n", GetLastError());
      SetupDiDestroyDeviceInfoList(hDevInfo);
      DestroyDevice();
      return FXFALSE;
    }
    gDevices[index].hDevice = hDevice;

    // Get the device information.
    DWORD bytesReturned = 0;
    BOOL success = DeviceIoControl(
        gDevices[index].hDevice, IOCTL_VOODOO_GET_DEVICE_INFO,
        NULL,                                // Input buffer
        0,                                   // Input buffer size
        &gDevices[index].gDeviceInfo,        // Output buffer
        sizeof(gDevices[index].gDeviceInfo), // Output buffer size
        &bytesReturned, NULL);

    if (!success) {
      printf("Failed to get device info. Error: %lu\n", GetLastError());
      SetupDiDestroyDeviceInfoList(hDevInfo);
      DestroyDevice();
      return FXFALSE;
    }

    if (bytesReturned != sizeof(gDevices[index].gDeviceInfo)) {
      printf("Failed to get device info. Invalid size: %lu\n", bytesReturned);
      SetupDiDestroyDeviceInfoList(hDevInfo);
      DestroyDevice();
      return FXFALSE;
    }

    // Aquire exclusive access to the device. Access control is done by the KMDF driver.
    bytesReturned = 0;
    success = DeviceIoControl(
        gDevices[index].hDevice, IOCTL_VOODOO_ACQUIRE_EXCLUSIVE,
        NULL, 0, NULL, 0, &bytesReturned, NULL);

    if (!success) {
      // This happens if another Glide application is already running.
      printf("Failed to acquire exclusive access. Error: %lu\n", GetLastError());
      SetupDiDestroyDeviceInfoList(hDevInfo);
      DestroyDevice();
      return FXFALSE;
    }

    gNumDevices = index + 1;
  }

  SetupDiDestroyDeviceInfoList(hDevInfo);
  if (gNumDevices == 0) {
    return FXFALSE;
  }

  return FXTRUE;
} /* pciOpen */

FX_EXPORT FxBool FX_CSTYLE pciClose(void) {
  DestroyDevice();
  return FXTRUE;
}

FX_EXPORT FxBool FX_CSTYLE pciDeviceExists(FxU32 device_number) {
  VOODOO_DEVICE *device = getDeviceByDeviceNumber(device_number);
  return (device != NULL) ? FXTRUE : FXFALSE;
} /* pciDeviceExists */

FX_EXPORT FxBool FX_CSTYLE pciGetConfigData(PciRegister reg,
                                            FxU32 device_bus_func_number,
                                            FxU32 *data) {

  VOODOO_DEVICE *device = getDeviceByDeviceNumber(device_bus_func_number);
  if (device == NULL) {
    return FXFALSE;
  }

  USHORT func = 0;
  decodeDeviceNumber(device_bus_func_number, NULL, NULL, &func);
  VOODOO_IO_REQUEST inputData = {
      .RequestType = IOCTRL_TYPE_READ,
      .Function = (UINT8)func,
      .Offset = reg.regAddress,
      .Length = reg.sizeInBytes,
  };
  VOODOO_IO_RESPONSE outputData = {0};
  DWORD bytesReturned = 0;

  BOOL success = DeviceIoControl(device->hDevice, IOCTL_VOODOO_PCI_CONFIG,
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

  USHORT func = 0;
  decodeDeviceNumber(device_bus_func_number, NULL, NULL, &func);

  VOODOO_IO_REQUEST inputData = {
      .RequestType = IOCTRL_TYPE_WRITE,
      .Function = (UINT8)func,
      .Offset = reg.regAddress,
      .Length = reg.sizeInBytes,
      .Value = *data,
  };
  VOODOO_IO_RESPONSE dummyOutputData = {0};
  DWORD bytesReturned = 0;

  VOODOO_DEVICE *device = getDeviceByDeviceNumber(device_bus_func_number);
  if (device == NULL) {
    return FXFALSE;
  }

  BOOL success = DeviceIoControl(device->hDevice, IOCTL_VOODOO_PCI_CONFIG,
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
  if (!pciOpen()) {
    return FXFALSE;
  }

  ULONG foundDevices = 0;

  for (ULONG index = 0; index < gNumDevices; index++) {
    // Ignore all slave chips. Our goal is to find the board, not every single
    // VSA-100. hwcQueryDevices() probes all slave functions 1..N-1.
    if (gDevices[index].gDeviceInfo.VendorId == vendorID &&
        (gDevices[index].gDeviceInfo.DeviceId == deviceID ||
         deviceID == 0xFFFF) &&
        gDevices[index].gDeviceInfo.Function == 0) {
      if (foundDevices == cardNum) {
        *devNum = encodeDeviceNumber(gDevices[index].gDeviceInfo.Bus,
                                     gDevices[index].gDeviceInfo.Slot, 0);
        return FXTRUE;
      }
      foundDevices += 1;
    }
  }

  return FXFALSE;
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

  /* 4) map the physical memory to virtual memory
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
                                                     FxU32 bus_number,
                                                     FxU32 physical_addr,
                                                     FxU32 *length) {
  (void)bus_number;
  for (ULONG index = 0; index < gNumDevices; index++) {
    for (int barIndex = 0; barIndex < gDevices[index].gDeviceInfo.MemBarCount;
         barIndex++) {
      UINT64 barStart = gDevices[index].gDeviceInfo.MemBarPhysAddr[barIndex];
      UINT64 barLen = gDevices[index].gDeviceInfo.MemBarLength[barIndex];
      /*
      Windows PnP gives the Master (Func 0) one 64 MB BAR0 covering [0xE0000000,
      0xE4000000). mapSlavePhysical() then assigns:

      Chip 0 (Master): 0xE0000000 (first 32 MB)
      Chip 1 (Slave): 0xE2000000 (0xE0000000 + 32 MB)

      Hence for SLI we need to range-check to find the master chip that contains
      the region for our slave chip.

      For single chip a range check is not needed and you could simply do:
      gDevices[index].gDeviceInfo.MemBarPhysAddr[barIndex] != physical_addr
      */
      if (physical_addr < barStart || physical_addr - barStart >= barLen) {
        continue;
      }

      if (gDevices[index].mappedBars[barIndex] == 0) {
        VOODOO_MAP_BAR_REQUEST inputData = {barIndex};
        VOODOO_MAP_BAR_RESPONSE outputData = {0};
        DWORD bytesReturned = 0;

        BOOL success =
            DeviceIoControl(gDevices[index].hDevice, IOCTL_VOODOO_MAP_BAR,
                            &inputData, sizeof(inputData), &outputData,
                            sizeof(outputData), &bytesReturned, NULL);

        if (!success) {
          printf("Failed to map physical to linear. Error: %lu\n",
                 GetLastError());
          return FXFALSE;
        }

        if (bytesReturned != sizeof(outputData)) {
          printf("Failed to map physical to linear. Invalid size: %lu\n",
                 bytesReturned);
          return FXFALSE;
        }

        gDevices[index].mappedBars[barIndex] =
            (uintptr_t)outputData.UserAddress;
      }

      *length = (FxU32)(barLen - (physical_addr - barStart));
      *linear_addr = gDevices[index].mappedBars[barIndex] +
                     (uintptr_t)(physical_addr - barStart);
      return FXTRUE;
    }
  }
  return FXFALSE;
}

FX_EXPORT void FX_CSTYLE pciUnmapPhysical(uintptr_t linear_addr, FxU32 length) {
  // Unmapping happens automatically in `VoodooEvtFileCleanup()` in
  // `pciClose()`.
  (void)linear_addr;
  (void)length;
}
