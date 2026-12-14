#include <ntddk.h>
#include <wdf.h>
#include <initguid.h>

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

NTSTATUS
DriverEntry(
    _In_ PDRIVER_OBJECT     DriverObject,
    _In_ PUNICODE_STRING    RegistryPath
)
{
    NTSTATUS status;
    WDF_DRIVER_CONFIG config;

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

    NTSTATUS status;
    WDFDEVICE hDevice;

    KdPrintEx((DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, "voodoo_kmdf: EvtDeviceAdd\n"));

    WDF_PNPPOWER_EVENT_CALLBACKS callbacks;
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&callbacks);
    callbacks.EvtDevicePrepareHardware = &VoodooEvtDevicePrepareHardware;
    callbacks.EvtDeviceReleaseHardware = &VoodooEvtDeviceReleaseHardware;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &callbacks);

    // Create the framework device object
    status = WdfDeviceCreate(&DeviceInit, WDF_NO_OBJECT_ATTRIBUTES, &hDevice);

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
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(ResourcesRaw);

    /*
    Walk ResourcesTranslated with WdfCmResourceListGetCount / WdfCmResourceListGetDescriptor.
    Log each CmResourceTypeMemory (BAR0 MMIO, BAR1 LFB) and CmResourceTypePort (BAR2 I/O base) with KdPrint(("voodoo_kmdf: ...\n", ...)).
    */
    ULONG memory_bar_count = 0;

    for (ULONG i = 0; i < WdfCmResourceListGetCount(ResourcesTranslated); i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR resource = WdfCmResourceListGetDescriptor(ResourcesTranslated, i);
        switch (resource->Type) {
            case CmResourceTypeMemory:
                KdPrintEx((
                    DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, 
                    "voodoo_kmdf: BAR%lu MMIO: 0x%I64x, size: 0x%lx\n", 
                    memory_bar_count, 
                    resource->u.Memory.Start.QuadPart, 
                    resource->u.Memory.Length
                ));
                memory_bar_count++;
                break;
            case CmResourceTypePort:
                KdPrintEx((
                    DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, 
                    "voodoo_kmdf: BAR2 I/O base: 0x%I64x, size: 0x%lx\n", 
                    resource->u.Port.Start.QuadPart, 
                    resource->u.Port.Length
                ));
                break;
        }
    }

    return STATUS_SUCCESS;
}

NTSTATUS VoodooEvtDeviceReleaseHardware(
    WDFDEVICE Device,
    WDFCMRESLIST ResourcesTranslated
)
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    return STATUS_SUCCESS;

}