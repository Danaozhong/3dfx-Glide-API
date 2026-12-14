#include <ntddk.h>
#include <wdf.h>
#include <initguid.h>
#include <wdmguid.h>

// Forward declarations
DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD VoodooEvtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE VoodooEvtDevicePrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE VoodooEvtDeviceReleaseHardware;

// Device interface GUID (randomly generated)
// {112d25fc-8230-47b6-a43e-2883a30f2905}
DEFINE_GUID(GUID_DEVINTERFACE_Voodoo,
    0x112d25fc,
    0x8230,
    0x47b6,
    0xa4, 0x3e, 0x28, 0x83, 0xa3, 0x0f, 0x29, 0x05
);


typedef struct _BAR_MEMORY {
    PHYSICAL_ADDRESS PhysAddr;
    ULONG Length;
    PVOID VirtualAddr;
} BAR_MEMORY;

typedef struct _VOODOO_DEVICE_CONTEXT {
    USHORT VendorId;
    USHORT DeviceId;
    BAR_MEMORY MemBar[2]; // BAR0 is MMIO, Bar1 is the LFB (local frame buffer)
    ULONG MemBarCount;
    PHYSICAL_ADDRESS IoPhysAddr; // BAR2 is the I/O base
    ULONG IoLength;
    BUS_INTERFACE_STANDARD PciBus;
    BOOLEAN HasPciBus;
} VOODOO_DEVICE_CONTEXT;

// Generate the GetVoodooDeviceContext() accessor function
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(VOODOO_DEVICE_CONTEXT, GetVoodooDeviceContext);
    

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT     DriverObject,
    _In_ PUNICODE_STRING    RegistryPath
)
{
    NTSTATUS status = { 0 };
    WDF_DRIVER_CONFIG config = { 0 };

    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, "voodoo_kmdf: DriverEntry\n"));


    // Initialize driver configuration and register the DeviceAdd callback
    WDF_DRIVER_CONFIG_INIT(&config, VoodooEvtDeviceAdd);

    // Create the framework driver object
    status = WdfDriverCreate(
        DriverObject,
        RegistryPath,
        WDF_NO_OBJECT_ATTRIBUTES,
        &config,
        WDF_NO_HANDLE
    );

    if (!NT_SUCCESS(status)) {
        KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "WdfDriverCreate failed: 0x%x\n", status));
    }

    return status;
}

NTSTATUS
VoodooEvtDeviceAdd(
    _In_    WDFDRIVER       Driver,
    _Inout_ PWDFDEVICE_INIT DeviceInit
)
{
    UNREFERENCED_PARAMETER(Driver);

    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, "voodoo_kmdf: EvtDeviceAdd\n"));

    WDF_PNPPOWER_EVENT_CALLBACKS callbacks;
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&callbacks);
    callbacks.EvtDevicePrepareHardware = &VoodooEvtDevicePrepareHardware;
    callbacks.EvtDeviceReleaseHardware = &VoodooEvtDeviceReleaseHardware;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &callbacks);

    // Initialize object attributes and associate DEVICE_CONTEXT with the device
    WDF_OBJECT_ATTRIBUTES deviceAttributes;
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&deviceAttributes, VOODOO_DEVICE_CONTEXT);


    // Create the framework device object
    WDFDEVICE hDevice = { 0 };
    NTSTATUS status = WdfDeviceCreate(&DeviceInit, &deviceAttributes, &hDevice);

    if (!NT_SUCCESS(status)) {
        KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "WdfDeviceCreate failed: 0x%x\n", status));
        return status;
    }

    // Register a device interface GUID via WdfDeviceCreateDeviceInterface (user-mode code will open this later).
    status = WdfDeviceCreateDeviceInterface(hDevice, &GUID_DEVINTERFACE_Voodoo, NULL);
    if (!NT_SUCCESS(status)) {
        KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "WdfDeviceCreateDeviceInterface failed: 0x%x\n", status));
        return status;
    }

    return status;
}

NTSTATUS VoodooEvtDevicePrepareHardware(
    WDFDEVICE Device,
    WDFCMRESLIST ResourcesRaw,
    WDFCMRESLIST ResourcesTranslated
)
{
    VOODOO_DEVICE_CONTEXT* deviceContext = NULL;
    NTSTATUS status = { 0 };
    PCI_COMMON_CONFIG pciConfig = { 0 };
    ULONG bytesRead;

    UNREFERENCED_PARAMETER(ResourcesRaw);

    /*
    Walk ResourcesTranslated with WdfCmResourceListGetCount / WdfCmResourceListGetDescriptor.
    Log each CmResourceTypeMemory (BAR0 MMIO, BAR1 LFB) and CmResourceTypePort (BAR2 I/O base) with KdPrint(("voodoo_kmdf: ...\n", ...)).
    */
    deviceContext = GetVoodooDeviceContext(Device);
    if (deviceContext == NULL) {
        KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "VoodooEvtDevicePrepareHardware: GetVoodooDeviceContext failed\n"));
        return STATUS_UNSUCCESSFUL;
    }

    deviceContext->MemBarCount = 0;
    deviceContext->IoPhysAddr.QuadPart = 0;
    deviceContext->IoLength = 0;
    RtlZeroMemory(&deviceContext->PciBus, sizeof(deviceContext->PciBus));
    deviceContext->HasPciBus = FALSE;

    for (ULONG i = 0; i < WdfCmResourceListGetCount(ResourcesTranslated); i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR resource = WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
        switch (resource->Type) {
            case CmResourceTypeMemory:
                KdPrintEx((
                    DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, 
                    "voodoo_kmdf: BAR%lu MMIO: 0x%I64x, size: 0x%lx\n", 
                    deviceContext->MemBarCount, 
                    resource->u.Memory.Start.QuadPart, 
                    resource->u.Memory.Length
                ));
                if (deviceContext->MemBarCount >= 2) {
                    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "VoodooEvtDevicePrepareHardware: Too many memory bars\n"));
                    return STATUS_UNSUCCESSFUL;
                }
                deviceContext->MemBar[deviceContext->MemBarCount].PhysAddr = resource->u.Memory.Start;
                deviceContext->MemBar[deviceContext->MemBarCount].Length = resource->u.Memory.Length;
                deviceContext->MemBar[deviceContext->MemBarCount].VirtualAddr = NULL;
                deviceContext->MemBarCount++;
                break;
            case CmResourceTypePort:
                KdPrintEx((
                    DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, 
                    "voodoo_kmdf: BAR2 I/O base: 0x%I64x, size: 0x%lx\n", 
                    resource->u.Port.Start.QuadPart, 
                    resource->u.Port.Length
                ));
                deviceContext->IoPhysAddr = resource->u.Port.Start;
                deviceContext->IoLength = resource->u.Port.Length;
                break;
        }
    }


    // Get the Vendor/Device ID from the PCI bus driver.
    status = WdfFdoQueryForInterface(
        Device,
        &GUID_BUS_INTERFACE_STANDARD,
        (PINTERFACE)&deviceContext->PciBus,
        sizeof(BUS_INTERFACE_STANDARD),
        1,      // Version 1
        NULL
    );

    if (!NT_SUCCESS(status)) {
        return status;
    }
    deviceContext->HasPciBus = TRUE;
    bytesRead = deviceContext->PciBus.GetBusData(
        deviceContext->PciBus.Context,
        PCI_WHICHSPACE_CONFIG,
        &pciConfig,
        0,
        sizeof(PCI_COMMON_CONFIG)
    );
    if (bytesRead != sizeof(PCI_COMMON_CONFIG)) {
        KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "VoodooEvtDevicePrepareHardware: GetBusData failed: 0x%lx\n", bytesRead));
        return STATUS_UNSUCCESSFUL;
    }

    deviceContext->VendorId = pciConfig.VendorID;
    deviceContext->DeviceId = pciConfig.DeviceID;

    return STATUS_SUCCESS;
}

NTSTATUS VoodooEvtDeviceReleaseHardware(
    WDFDEVICE Device,
    WDFCMRESLIST ResourcesTranslated
)
{
    VOODOO_DEVICE_CONTEXT* deviceContext = NULL;
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    deviceContext = GetVoodooDeviceContext(Device);
    if (deviceContext == NULL) {
        KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "VoodooEvtDeviceReleaseHardware: GetVoodooDeviceContext failed\n"));
        return STATUS_UNSUCCESSFUL;
    }

    if (deviceContext->HasPciBus) {
        deviceContext->PciBus.InterfaceDereference(deviceContext->PciBus.Context);
        deviceContext->HasPciBus = FALSE;
    }

    return STATUS_SUCCESS;

}