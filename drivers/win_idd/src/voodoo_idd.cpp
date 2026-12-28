/*
This module contains a IDD driver for 3dfx Voodoo graphics cards, for use in
Windows 10 or newer. It supplements the KMDF kernel driver by a user-space
graphics driver, responsible for 2D visualization. MSDN documentation on
indirect display drivers can be found at
https://msdn.microsoft.com/en-us/library/windows/hardware/mt761968(v=vs.85).aspx.
*/

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <string>

#include "voodoo_idd.h"
#include <initguid.h>

// #include "Driver.tmh"

using namespace std;
using namespace Microsoft::IndirectDisp;
using namespace Microsoft::WRL;

extern "C" DRIVER_INITIALIZE DriverEntry;

EVT_WDF_DRIVER_DEVICE_ADD VoodooIddEvtDeviceAdd;
EVT_WDF_DEVICE_D0_ENTRY VoodooIddEvtDeviceD0Entry;

EVT_IDD_CX_ADAPTER_INIT_FINISHED VoodooIddEvtAdapterInitFinished;
EVT_IDD_CX_ADAPTER_COMMIT_MODES VoodooIddEvtAdapterCommitModes;

EVT_IDD_CX_PARSE_MONITOR_DESCRIPTION VoodooIddEvtParseMonitorDescription;
EVT_IDD_CX_MONITOR_GET_DEFAULT_DESCRIPTION_MODES
VoodooIddEvtMonitorGetDefaultModes;
EVT_IDD_CX_MONITOR_QUERY_TARGET_MODES VoodooIddEvtMonitorQueryModes;

EVT_IDD_CX_MONITOR_ASSIGN_SWAPCHAIN VoodooIddEvtMonitorAssignSwapChain;
EVT_IDD_CX_MONITOR_UNASSIGN_SWAPCHAIN VoodooIddEvtMonitorUnassignSwapChain;


DEFINE_GUID(GUID_DEVINTERFACE_Voodoo, 0x112d25fc, 0x8230, 0x47b6, 0xa4, 0x3e, 0x28, 0x83, 0xa3, 0x0f, 0x29, 0x05);


namespace {
constexpr uint16_t kModeTable[][24] = {
#define H4 // unlocks the Voodoo4/5 high res entries, such as 1600x1200.
#include "modetabl.h"
#undef H4
    {0}};

constexpr uint8_t vgaattr[20] = {0, 0, 0, 0, 0, 0, 0,    0,    0,    0,
                                 0, 0, 0, 0, 0, 0, 0x01, 0x00, 0x0F, 0x00};

// BAR2 VGA I/O registers.
constexpr uint32_t kVgaMiscOutputRegister = 0xC2;
constexpr uint32_t kVgaCrtControlIndexRegister = 0xD4;
constexpr uint32_t kVgaAttrControllerRegister = 0xC0;
constexpr uint32_t kVgaSequencerIndexRegister = 0xC4;
constexpr uint32_t kVgaInputStatus1Register = 0xDA;

// Voodoo MM I/O registers.
constexpr uint32_t kRegVgaInit0 = 0x28;
constexpr uint32_t kRegPllCtrl0 = 0x40;
constexpr uint32_t kRegDacMode = 0x4C;
constexpr uint32_t kRegDacAddr = 0x50;
constexpr uint32_t kRegDacData = 0x54;
constexpr uint32_t kRegVidProcCfg = 0x5C;
constexpr uint32_t kRegVidScreenSize = 0x98;
constexpr uint32_t kRegVidOverlayStartCoords = 0x9C;
constexpr uint32_t kRegVidOverlayEndCoords = 0xA0;
constexpr uint32_t kRegVidDesktopStartAddr = 0xE4;
constexpr uint32_t kRegVidDesktopOverlayStride = 0xE8;

constexpr uint32_t kVideo2xModeEnabledFlag = 1u << 26;
constexpr uint32_t kHalfModeFlag = 1u << 4;

void VoodooLog(const char *fmt, ...) {
  char buf[512];
  va_list args;
  va_start(args, fmt);
  vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  OutputDebugStringA(buf);
}

/**
 * Finds the best video mode for the given width, height, and refresh rate.
 *
 * The width and height must match exactly, but for the refresh rate, the
 * closest match is returned.
 * @param width The width of the video mode.
 * @param height The height of the video mode.
 * @param refresh The refresh rate of the video mode.
 * @return The best video mode, or nullptr if no mode is found.
 */
const uint16_t *FindVideoMode(UINT width, UINT height, UINT refresh) {
  int32_t bestIndex = -1;
  uint32_t diff = UINT32_MAX;
  for (size_t i = 0; i < ARRAYSIZE(kModeTable); i++) {
    const uint16_t* mode = kModeTable[i];
    if (mode[0] == width && mode[1] == height) {
      uint32_t currentDiff = static_cast<uint32_t>(std::abs(static_cast<int>(mode[2]) - static_cast<int>(refresh)));
      if (currentDiff < diff) {
        diff = currentDiff;
        bestIndex = static_cast<int32_t>(i);
      }
    }
  }
  if (bestIndex != -1) {
    // return from index 3 (index 0, 1, 2 are width, height, refresh).
    return &kModeTable[bestIndex][3];
  }
  return nullptr;
}
} // namespace

struct IndirectDeviceContextWrapper {
  IndirectDeviceContext *pContext;

  void Cleanup() {
    delete pContext;
    pContext = nullptr;
  }
};

// This macro creates the methods for accessing an IndirectDeviceContextWrapper
// as a context for a WDF object
WDF_DECLARE_CONTEXT_TYPE(IndirectDeviceContextWrapper);

extern "C" BOOL WINAPI DllMain(_In_ HINSTANCE hInstance, _In_ UINT dwReason,
                               _In_opt_ LPVOID lpReserved) {
  UNREFERENCED_PARAMETER(hInstance);
  UNREFERENCED_PARAMETER(lpReserved);
  UNREFERENCED_PARAMETER(dwReason);

  return TRUE;
}

_Use_decl_annotations_ extern "C" NTSTATUS
DriverEntry(PDRIVER_OBJECT pDriverObject, PUNICODE_STRING pRegistryPath) {
  WDF_DRIVER_CONFIG Config;
  NTSTATUS Status;

  WDF_OBJECT_ATTRIBUTES Attributes;
  WDF_OBJECT_ATTRIBUTES_INIT(&Attributes);

  WDF_DRIVER_CONFIG_INIT(&Config, VoodooIddEvtDeviceAdd);

  Status = WdfDriverCreate(pDriverObject, pRegistryPath, &Attributes, &Config,
                           WDF_NO_HANDLE);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }

  return Status;
}

_Use_decl_annotations_ NTSTATUS
VoodooIddEvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT pDeviceInit) {

#if 0
    // Create the device interface
    status = WdfDeviceCreateDeviceInterface(
        device,
        &GUID_DEVINTERFACE_Voodoo,
        NULL
    );
    if (!NT_SUCCESS(status))
    {
        return status;
    }
#endif

  NTSTATUS Status = STATUS_SUCCESS;
  WDF_PNPPOWER_EVENT_CALLBACKS PnpPowerCallbacks;

  UNREFERENCED_PARAMETER(Driver);

  // Register for power callbacks - in this sample only power-on is needed
  WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&PnpPowerCallbacks);
  PnpPowerCallbacks.EvtDeviceD0Entry = VoodooIddEvtDeviceD0Entry;
  WdfDeviceInitSetPnpPowerEventCallbacks(pDeviceInit, &PnpPowerCallbacks);

  IDD_CX_CLIENT_CONFIG IddConfig;
  IDD_CX_CLIENT_CONFIG_INIT(&IddConfig);

  // If the driver wishes to handle custom IoDeviceControl requests, it's
  // necessary to use this callback since IddCx redirects IoDeviceControl
  // requests to an internal queue. This sample does not need this.
  // IddConfig.EvtIddCxDeviceIoControl = VoodooIddIoDeviceControl;

  IddConfig.EvtIddCxAdapterInitFinished = VoodooIddEvtAdapterInitFinished;

  IddConfig.EvtIddCxParseMonitorDescription =
      VoodooIddEvtParseMonitorDescription;
  IddConfig.EvtIddCxMonitorGetDefaultDescriptionModes =
      VoodooIddEvtMonitorGetDefaultModes;
  IddConfig.EvtIddCxMonitorQueryTargetModes = VoodooIddEvtMonitorQueryModes;
  IddConfig.EvtIddCxAdapterCommitModes = VoodooIddEvtAdapterCommitModes;
  IddConfig.EvtIddCxMonitorAssignSwapChain = VoodooIddEvtMonitorAssignSwapChain;
  IddConfig.EvtIddCxMonitorUnassignSwapChain =
      VoodooIddEvtMonitorUnassignSwapChain;

  Status = IddCxDeviceInitConfig(pDeviceInit, &IddConfig);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }

  WDF_OBJECT_ATTRIBUTES Attr;
  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attr, IndirectDeviceContextWrapper);
  Attr.EvtCleanupCallback = [](WDFOBJECT Object) {
    // Automatically cleanup the context when the WDF object is about to be
    // deleted
    auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(Object);
    if (pContext) {
      pContext->Cleanup();
    }
  };

  WDFDEVICE Device = nullptr;
  Status = WdfDeviceCreate(&pDeviceInit, &Attr, &Device);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }

  Status = IddCxDeviceInitialize(Device);

  // Create a new device context object and attach it to the WDF device object
  auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(Device);
  pContext->pContext = new IndirectDeviceContext(Device);

  return Status;
}

_Use_decl_annotations_ NTSTATUS VoodooIddEvtDeviceD0Entry(
    WDFDEVICE Device, WDF_POWER_DEVICE_STATE PreviousState) {
  UNREFERENCED_PARAMETER(PreviousState);
  auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(Device);
  if (pContext->pContext->OpenVoodooDevice() != CR_SUCCESS) {
    return STATUS_UNSUCCESSFUL;
  }

  pContext->pContext->InitAdapter();
  return STATUS_SUCCESS;

#if 0
    WDFIOTARGET ioTarget;
    WDF_IO_TARGET_OPEN_PARAMS openParams;

    // 1. Create the target object
    status = WdfIoTargetCreate(Device, WDF_NO_OBJECT_ATTRIBUTES, &ioTarget);

    // 2. Initialize open parameters with the symbolic link from CM_Get_Device_Interface_List
    DECLARE_UNICODE_STRING_SIZE(symbolicLink, 256);
    // (Populate symbolicLink with the result from CM_Get_Device_Interface_List)

    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(
        &openParams,
        &symbolicLink,
        GENERIC_READ | GENERIC_WRITE
    );

    // 3. Open the target
    status = WdfIoTargetOpen(ioTarget, &openParams);
#endif
#if 0
    UNREFERENCED_PARAMETER(PreviousState);

    // This function is called by WDF to start the device in the fully-on power state.

    auto* pContext = WdfObjectGet_IndirectDeviceContextWrapper(Device);
    pContext->pContext->InitAdapter();

    return STATUS_SUCCESS;
#endif
}

#if 1
#pragma region Direct3DDevice

Direct3DDevice::Direct3DDevice(LUID AdapterLuid) : AdapterLuid(AdapterLuid) {}

Direct3DDevice::Direct3DDevice() {}

HRESULT Direct3DDevice::Init() {
  // The DXGI factory could be cached, but if a new render adapter appears on
  // the system, a new factory needs to be created. If caching is desired, check
  // DxgiFactory->IsCurrent() each time and recreate the factory if !IsCurrent.
  HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&DxgiFactory));
  if (FAILED(hr)) {
    return hr;
  }

  // Find the specified render adapter
  hr = DxgiFactory->EnumAdapterByLuid(AdapterLuid, IID_PPV_ARGS(&Adapter));
  if (FAILED(hr)) {
    return hr;
  }

  // Create a D3D device using the render adapter. BGRA support is required by
  // the WHQL test suite.
  hr = D3D11CreateDevice(Adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                         D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                         D3D11_SDK_VERSION, &Device, nullptr, &DeviceContext);
  if (FAILED(hr)) {
    // If creating the D3D device failed, it's possible the render GPU was lost
    // (e.g. detachable GPU) or else the system is in a transient state.
    return hr;
  }

  return S_OK;
}

#pragma endregion

#pragma region SwapChainProcessor

SwapChainProcessor::SwapChainProcessor(IDDCX_SWAPCHAIN hSwapChain,
                                       shared_ptr<Direct3DDevice> Device,
                                       HANDLE NewFrameEvent, uint8_t *Lfb,
                                       uint32_t LfbSize)
    : m_hSwapChain(hSwapChain), m_Device(Device),
      m_hAvailableBufferEvent(NewFrameEvent), m_Lfb(Lfb), m_LfbSize(LfbSize) {
  m_hTerminateEvent.Attach(CreateEvent(nullptr, FALSE, FALSE, nullptr));

  // Immediately create and run the swap-chain processing thread, passing 'this'
  // as the thread parameter
  m_hThread.Attach(CreateThread(nullptr, 0, RunThread, this, 0, nullptr));
}

SwapChainProcessor::~SwapChainProcessor() {
  // Alert the swap-chain processing thread to terminate
  SetEvent(m_hTerminateEvent.Get());

  if (m_hThread.Get()) {
    // Wait for the thread to terminate
    WaitForSingleObject(m_hThread.Get(), INFINITE);
  }
}

DWORD CALLBACK SwapChainProcessor::RunThread(LPVOID Argument) {
  reinterpret_cast<SwapChainProcessor *>(Argument)->Run();
  return 0;
}

void SwapChainProcessor::Run() {
  // For improved performance, make use of the Multimedia Class Scheduler
  // Service, which will intelligently prioritize this thread for improved
  // throughput in high CPU-load scenarios.
  DWORD AvTask = 0;
  HANDLE AvTaskHandle = AvSetMmThreadCharacteristicsW(L"Distribution", &AvTask);

  RunCore();

  // Always delete the swap-chain object when swap-chain processing loop
  // terminates in order to kick the system to provide a new swap-chain if
  // necessary.
  WdfObjectDelete((WDFOBJECT)m_hSwapChain);
  m_hSwapChain = nullptr;

  AvRevertMmThreadCharacteristics(AvTaskHandle);
}

void SwapChainProcessor::RunCore() {
  // Get the DXGI device interface
  ComPtr<IDXGIDevice> DxgiDevice;
  HRESULT hr = m_Device->Device.As(&DxgiDevice);
  if (FAILED(hr)) {
    return;
  }

  IDARG_IN_SWAPCHAINSETDEVICE SetDevice = {};
  SetDevice.pDevice = DxgiDevice.Get();

  hr = IddCxSwapChainSetDevice(m_hSwapChain, &SetDevice);
  if (FAILED(hr)) {
    return;
  }

  // Acquire and release buffers in a loop
  for (;;) {
    ComPtr<IDXGIResource> AcquiredBuffer;

    // Ask for the next buffer from the producer
    IDARG_OUT_RELEASEANDACQUIREBUFFER Buffer = {};
    hr = IddCxSwapChainReleaseAndAcquireBuffer(m_hSwapChain, &Buffer);

    // AcquireBuffer immediately returns STATUS_PENDING if no buffer is yet
    // available
    if (hr == E_PENDING) {
      // We must wait for a new buffer
      HANDLE WaitHandles[] = {m_hAvailableBufferEvent, m_hTerminateEvent.Get()};
      DWORD WaitResult = WaitForMultipleObjects(ARRAYSIZE(WaitHandles),
                                                WaitHandles, FALSE, 16);
      if (WaitResult == WAIT_OBJECT_0 || WaitResult == WAIT_TIMEOUT) {
        // We have a new buffer, so try the AcquireBuffer again
        continue;
      } else if (WaitResult == WAIT_OBJECT_0 + 1) {
        // We need to terminate
        break;
      } else {
        // The wait was cancelled or something unexpected happened
        hr = HRESULT_FROM_WIN32(WaitResult);
        break;
      }
    } else if (SUCCEEDED(hr)) {
      AcquiredBuffer.Attach(Buffer.MetaData.pSurface);

      // ==============================
      // TODO: Process the frame here
      //
      // This is the most performance-critical section of code in an IddCx
      // driver. It's important that whatever is done with the acquired surface
      // be finished as quickly as possible. This operation could be:
      //  * a GPU copy to another buffer surface for later processing (such as a
      //  staging surface for mapping to CPU memory)
      //  * a GPU encode operation
      //  * a GPU VPBlt to another surface
      //  * a GPU custom compute shader encode operation
      // ==============================

      ComPtr<ID3D11Texture2D> acquiredTex;
      hr = AcquiredBuffer.As(&acquiredTex);
      if (FAILED(hr)) {
        break;
      }

      D3D11_TEXTURE2D_DESC srcDesc{};
      acquiredTex->GetDesc(&srcDesc);

      // Create the full texture only once.
      bool fullCopy = (!m_StagingTex || m_StagingWidth != srcDesc.Width ||
                       m_StagingHeight != srcDesc.Height);

      if (fullCopy) {
        // Create a temporary texture that is accesible by the CPU.
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = srcDesc.Width;
        desc.Height = srcDesc.Height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = srcDesc.Format;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;

        hr = m_Device->Device->CreateTexture2D(&desc, nullptr,
                                               m_StagingTex.GetAddressOf());
        if (FAILED(hr)) {
          break;
        }
        m_StagingWidth = srcDesc.Width;
        m_StagingHeight = srcDesc.Height;
      }

      // A lambda to copy either a full screen or a dirty region into the LFB.
      auto copyRect = [this](UINT32 xOffset, UINT32 yOffset, UINT32 rectWidth,
                             UINT32 rectHeight, UINT32 screenWidth,
                             UINT32 screenHeight, UINT32 srcRowPitch,
                             const uint8_t *srcData) {
        // Copy row-by-row into m_Lfb.
        // This is necessary because `mapped` may have padding bytes at the end
        // of each row.
        if (!m_Lfb) {
          return;
        }
        const UINT32 rowBytes = screenWidth * 4;
        const UINT32 rowRectBytes = rectWidth * 4;

        for (UINT y = 0; y < rectHeight; y++) {
          UINT32 dstOffset = (yOffset + y) * rowBytes + xOffset * 4;
          if (dstOffset + rowRectBytes <= m_LfbSize) {
            const uint8_t *row =
                srcData + (yOffset + y) * srcRowPitch + xOffset * 4;
            memcpy(m_Lfb + dstOffset, row, rowRectBytes);
          }
        }
      };

      // check if a full screen copy is needed (e.g. the entire screen has
      // changed).
      if (fullCopy || Buffer.MetaData.DirtyRectCount == 0 ||
          Buffer.MetaData.MoveRegionCount > 0) {
        // Copy the entire frame over the PCI bus (slow!)
        // TODO: The 2D performance can be optimized by using the moved region,
        // and process them using the BitBLT function of the Voodoo 2D engine.

        m_Device->DeviceContext->CopyResource(m_StagingTex.Get(),
                                              acquiredTex.Get());

        D3D11_MAPPED_SUBRESOURCE mapped;
        hr = m_Device->DeviceContext->Map(m_StagingTex.Get(), 0, D3D11_MAP_READ,
                                          0, &mapped);
        if (FAILED(hr)) {
          AcquiredBuffer.Reset();
          break;
        }
        copyRect(0, 0, srcDesc.Width, srcDesc.Height, srcDesc.Width,
                 srcDesc.Height, mapped.RowPitch,
                 static_cast<const uint8_t *>(mapped.pData));
        m_Device->DeviceContext->Unmap(m_StagingTex.Get(), 0);
      } else if (Buffer.MetaData.DirtyRectCount > 0) {
        // Only update the dirty regions
        std::vector<RECT> dirtyRects(Buffer.MetaData.DirtyRectCount);
        IDARG_IN_GETDIRTYRECTS inDirty = {};
        inDirty.DirtyRectInCount = Buffer.MetaData.DirtyRectCount;
        inDirty.pDirtyRects = dirtyRects.data();
        IDARG_OUT_GETDIRTYRECTS outDirty = {};
        hr = IddCxSwapChainGetDirtyRects(m_hSwapChain, &inDirty, &outDirty);
        if (FAILED(hr)) {
          AcquiredBuffer.Reset();
          break;
        }
        for (RECT &r : dirtyRects) {
          // clamp to screen boundaries
          r.left = std::max(0L, r.left);
          r.top = std::max(0L, r.top);
          r.right = std::min(static_cast<LONG>(srcDesc.Width), r.right);
          r.bottom = std::min(static_cast<LONG>(srcDesc.Height), r.bottom);

          // skip empty rects
          if (r.right <= r.left || r.bottom <= r.top) {
            continue;
          }

          // Define which part of the source texture to copy.
          D3D11_BOX srcBox{
              static_cast<UINT>(r.left),  static_cast<UINT>(r.top),    0,
              static_cast<UINT>(r.right), static_cast<UINT>(r.bottom), 1};
          m_Device->DeviceContext->CopySubresourceRegion(
              m_StagingTex.Get(), 0, r.left, r.top, 0, acquiredTex.Get(), 0,
              &srcBox);
        }

        // Map the texture, and then copy the dirty rects over the PCI bus into
        // the LFB.
        D3D11_MAPPED_SUBRESOURCE mapped{};
        hr = m_Device->DeviceContext->Map(m_StagingTex.Get(), 0, D3D11_MAP_READ,
                                          0, &mapped);
        if (FAILED(hr)) {
          AcquiredBuffer.Reset();
          break;
        }
        for (const RECT &r : dirtyRects) {
          if (r.right <= r.left || r.bottom <= r.top) {
            continue;
          }
          copyRect(r.left, r.top, r.right - r.left, r.bottom - r.top,
                   srcDesc.Width, srcDesc.Height, mapped.RowPitch,
                   static_cast<const uint8_t *>(mapped.pData));
        }
        m_Device->DeviceContext->Unmap(m_StagingTex.Get(), 0);
      }
      AcquiredBuffer.Reset();

      hr = IddCxSwapChainFinishedProcessingFrame(m_hSwapChain);
      if (FAILED(hr)) {
        break;
      }

      // ==============================
      // TODO: Report frame statistics once the asynchronous encode/send work is
      // completed
      //
      // Drivers should report information about sub-frame timings, like encode
      // time, send time, etc.
      // ==============================
      // IddCxSwapChainReportFrameStatistics(m_hSwapChain, ...);
    } else {
      // The swap-chain was likely abandoned (e.g. DXGI_ERROR_ACCESS_LOST), so
      // exit the processing loop
      break;
    }
  }
}

#pragma endregion
#endif
#pragma region IndirectDeviceContext

const UINT64 MHZ = 1000000;
const UINT64 KHZ = 1000;

constexpr DISPLAYCONFIG_VIDEO_SIGNAL_INFO dispinfo(UINT32 h, UINT32 v) {
  const UINT32 clock_rate = 60 * (v + 4) * (v + 4) + 1000;
  return {
      clock_rate,          // pixel clock rate [Hz]
      {clock_rate, v + 4}, // fractional horizontal refresh rate [Hz]
      {clock_rate, (v + 4) * (v + 4)}, // fractional vertical refresh rate [Hz]
      {h, v},         // (horizontal, vertical) active pixel resolution
      {h + 4, v + 4}, // (horizontal, vertical) total pixel resolution
      {{255, 0}},     // video standard and vsync divider
      DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE};
}
// A list of modes exposed by the sample monitor EDID - FOR SAMPLE PURPOSES ONLY
const DISPLAYCONFIG_VIDEO_SIGNAL_INFO
    IndirectDeviceContext::s_KnownMonitorModes[] = {
        dispinfo(1024, 768),  /* GR_RESOLUTION_1024x768, preferred mode */
        dispinfo(640, 480),   /* GR_RESOLUTION_640x480 */
        dispinfo(800, 600),   /* GR_RESOLUTION_800x600 */
        dispinfo(960, 720),   /* GR_RESOLUTION_960x720 */
        dispinfo(856, 480),   /* GR_RESOLUTION_856x480 */
        dispinfo(512, 256),   /* GR_RESOLUTION_512x256 */
        dispinfo(1280, 1024), /* GR_RESOLUTION_1280x1024 */
        dispinfo(1600, 1200), /* GR_RESOLUTION_1600x1200 */
        dispinfo(1152, 864),  /* GR_RESOLUTION_1152x864 */
        dispinfo(1280, 960),  /* GR_RESOLUTION_1280x960 */
        dispinfo(1600, 1024), /* GR_RESOLUTION_1600x1024 */
        dispinfo(1792, 1344), /* GR_RESOLUTION_1792x1344 */
        dispinfo(1856, 1392), /* GR_RESOLUTION_1856x1392 */
        dispinfo(1920, 1440), /* GR_RESOLUTION_1920x1440 */
        dispinfo(2048, 1536), /* GR_RESOLUTION_2048x1536 */
        dispinfo(1280, 720),  /* GR_RESOLUTION_1280x720 */
        dispinfo(960, 600),   /* GR_RESOLUTION_960x600 */
        dispinfo(1064, 600),  /* GR_RESOLUTION_1064x600 */
        dispinfo(1144, 480),  /* GR_RESOLUTION_1144x480 */
        dispinfo(1400, 600)   /* GR_RESOLUTION_1400x600 */
};

// This is a sample monitor EDID - FOR SAMPLE PURPOSES ONLY
const BYTE IndirectDeviceContext::s_KnownMonitorEdid[] = {
    /*  0x00,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0x00,0x79,0x5E,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xA6,0x01,0x03,0x80,0x28,
      0x1E,0x78,0x0A,0xEE,0x91,0xA3,0x54,0x4C,0x99,0x26,0x0F,0x50,0x54,0x20,0x00,0x00,0x01,0x01,0x01,0x01,0x01,0x01,
      0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0x01,0xA0,0x0F,0x20,0x00,0x31,0x58,0x1C,0x20,0x28,0x80,0x14,0x00,
      0x90,0x2C,0x11,0x00,0x00,0x1E,0x00,0x00,0x00,0x10,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
      0x00,0x00,0x00,0x00,0x00,0x10,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
      0x00,0x10,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x6E
    */

    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x31, 0xD8, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x05, 0x16, 0x01, 0x03, 0x6D, 0x32, 0x1C, 0x78,
    0xEA, 0x5E, 0xC0, 0xA4, 0x59, 0x4A, 0x98, 0x25, 0x20, 0x50, 0x54, 0x00,
    0x00, 0x00, 0xD1, 0xC0, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38,
    0x2D, 0x40, 0x58, 0x2C, 0x45, 0x00, 0xF4, 0x19, 0x11, 0x00, 0x00, 0x1E,
    0x00, 0x00, 0x00, 0xFF, 0x00, 0x4C, 0x69, 0x6E, 0x75, 0x78, 0x20, 0x23,
    0x30, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xFD, 0x00, 0x3B,
    0x3D, 0x42, 0x44, 0x0F, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
    0x00, 0x00, 0x00, 0xFC, 0x00, 0x4C, 0x69, 0x6E, 0x75, 0x78, 0x20, 0x46,
    0x48, 0x44, 0x0A, 0x20, 0x20, 0x20, 0x00, 0x05

};

IndirectDeviceContext::IndirectDeviceContext(_In_ WDFDEVICE WdfDevice)
    : m_WdfDevice(WdfDevice), m_hVoodoo(INVALID_HANDLE_VALUE), m_Mmio(nullptr),
      m_Lfb(nullptr), m_DeviceInfo({}) {}

IndirectDeviceContext::~IndirectDeviceContext() {
  CloseVoodooDevice();
}

#define NUM_VIRTUAL_DISPLAYS 1

void IndirectDeviceContext::InitAdapter() {
  // ==============================
  // TODO: Update the below diagnostic information in accordance with the target
  // hardware. The strings and version numbers are used for telemetry and may be
  // displayed to the user in some situations.
  //
  // This is also where static per-adapter capabilities are determined.
  // ==============================

  IDDCX_ADAPTER_CAPS AdapterCaps = {};
  AdapterCaps.Size = sizeof(AdapterCaps);

  // Declare basic feature support for the adapter (required)
  AdapterCaps.MaxMonitorsSupported = NUM_VIRTUAL_DISPLAYS;
  AdapterCaps.EndPointDiagnostics.Size =
      sizeof(AdapterCaps.EndPointDiagnostics);
  AdapterCaps.EndPointDiagnostics.GammaSupport =
      IDDCX_FEATURE_IMPLEMENTATION_NONE;
  AdapterCaps.EndPointDiagnostics.TransmissionType =
      IDDCX_TRANSMISSION_TYPE_WIRED_OTHER;

  // Declare your device strings for telemetry (required)
  AdapterCaps.EndPointDiagnostics.pEndPointFriendlyName = L"VoodooIdd Device";
  AdapterCaps.EndPointDiagnostics.pEndPointManufacturerName = L"Microsoft";
  AdapterCaps.EndPointDiagnostics.pEndPointModelName = L"VoodooIdd Model";

  // Declare your hardware and firmware versions (required)
  IDDCX_ENDPOINT_VERSION Version = {};
  Version.Size = sizeof(Version);
  Version.MajorVer = 1;
  AdapterCaps.EndPointDiagnostics.pFirmwareVersion = &Version;
  AdapterCaps.EndPointDiagnostics.pHardwareVersion = &Version;

  // Initialize a WDF context that can store a pointer to the device context
  // object
  WDF_OBJECT_ATTRIBUTES Attr;
  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attr, IndirectDeviceContextWrapper);

  IDARG_IN_ADAPTER_INIT AdapterInit = {};
  AdapterInit.WdfDevice = m_WdfDevice;
  AdapterInit.pCaps = &AdapterCaps;
  AdapterInit.ObjectAttributes = &Attr;

  // Start the initialization of the adapter, which will trigger the
  // AdapterFinishInit callback later
  IDARG_OUT_ADAPTER_INIT AdapterInitOut;
  NTSTATUS Status = IddCxAdapterInitAsync(&AdapterInit, &AdapterInitOut);

  if (NT_SUCCESS(Status)) {
    // Store a reference to the WDF adapter handle
    m_Adapter = AdapterInitOut.AdapterObject;

    // Store the device context object into the WDF object context
    auto *pContext =
        WdfObjectGet_IndirectDeviceContextWrapper(AdapterInitOut.AdapterObject);
    pContext->pContext = this;
  }
}

void IndirectDeviceContext::FinishInit() {
  for (unsigned int i = 0; i < NUM_VIRTUAL_DISPLAYS; i++) {
    CreateMonitor(i);
  }
}

CONFIGRET IndirectDeviceContext::OpenVoodooDevice() {

  ULONG length = 0;
  CONFIGRET result = CM_Get_Device_Interface_List_SizeW(
      &length, const_cast<LPGUID>(&GUID_DEVINTERFACE_Voodoo), nullptr,
      CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
  if (result != CR_SUCCESS) {
    return result;
  }
  if (length <= 1) {
    return CR_NO_SUCH_DEVNODE;
  }

  std::wstring devicePath(length, L'\0');
  result = CM_Get_Device_Interface_ListW(
      const_cast<LPGUID>(&GUID_DEVINTERFACE_Voodoo), nullptr, devicePath.data(),
      length, 0);
  if (result != CR_SUCCESS) {
    return result;
  }

  m_hVoodoo = CreateFileW(devicePath.c_str(), GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (m_hVoodoo == INVALID_HANDLE_VALUE) {
    return CR_FAILURE;
  }

  // Querty the device info and map BAR0 / BAR1.
  if (!DeviceIoControl(m_hVoodoo, IOCTL_VOODOO_GET_DEVICE_INFO, nullptr, 0,
                       &m_DeviceInfo, sizeof(m_DeviceInfo), &length, nullptr) ||
      length != sizeof(m_DeviceInfo)) {
    CloseVoodooDevice();
    return CR_FAILURE;
  }

  VOODOO_MAP_BAR_REQUEST MapBarRequest{};
  MapBarRequest.BarIndex = 0;
  VOODOO_MAP_BAR_RESPONSE MapBarResponse{};
  if (!DeviceIoControl(m_hVoodoo, IOCTL_VOODOO_MAP_BAR, &MapBarRequest,
                       sizeof(MapBarRequest), &MapBarResponse,
                       sizeof(MapBarResponse), &length, nullptr) ||
      length != sizeof(MapBarResponse)) {
    CloseVoodooDevice();
    return CR_FAILURE;
  }
  m_Mmio = reinterpret_cast<volatile uint32_t *>(
      static_cast<uintptr_t>(MapBarResponse.UserAddress));

  // Map & query BAR1, the LFB.
  MapBarRequest.BarIndex = 1;
  if (!DeviceIoControl(m_hVoodoo, IOCTL_VOODOO_MAP_BAR, &MapBarRequest,
                       sizeof(MapBarRequest), &MapBarResponse,
                       sizeof(MapBarResponse), &length, nullptr) ||
      length != sizeof(MapBarResponse)) {
    CloseVoodooDevice();
    return CR_FAILURE;
  }
  m_Lfb = reinterpret_cast<uint8_t *>(
      static_cast<uintptr_t>(MapBarResponse.UserAddress));
  return CR_SUCCESS;
}
void IndirectDeviceContext::CloseVoodooDevice() {
  m_ProcessingThread.reset();
  if (m_hVoodoo != INVALID_HANDLE_VALUE) {
    CloseHandle(m_hVoodoo);
    m_hVoodoo = INVALID_HANDLE_VALUE;
  }
  m_Mmio = nullptr;
  m_Lfb = nullptr;
}

void IndirectDeviceContext::WriteReg32(uint32_t offset, uint32_t value) {
  m_Mmio[offset / 4] = value;
}

uint32_t IndirectDeviceContext::ReadReg32(uint32_t offset) {
  return m_Mmio[offset / 4];
}

void IndirectDeviceContext::WriteIoPort(uint32_t offset, uint32_t val,
                                        uint32_t len) {
  VOODOO_IO_REQUEST WriteIoRequest{
      .RequestType = IOCTRL_TYPE_WRITE,
      .Function = 0,
      .Offset = static_cast<UINT8>(offset),
      .Length = static_cast<UINT8>(len),
      .Value = val,
  };
  VOODOO_IO_RESPONSE DummyResponse{};
  DWORD length = 0;
  if (!DeviceIoControl(m_hVoodoo, IOCTL_VOODOO_PORT_IO, &WriteIoRequest,
                       sizeof(WriteIoRequest), &DummyResponse,
                       sizeof(DummyResponse), &length, nullptr)) {
    VoodooLog("voodoo_idd: WriteIoPort(0x%02X, 0x%04X, len=%u) FAILED err=%lu\n",
              offset, val, len, GetLastError());
  }
}

uint32_t IndirectDeviceContext::ReadIoPort(uint32_t offset, uint32_t len) {
  VOODOO_IO_REQUEST ReadIoRequest{
      .RequestType = IOCTRL_TYPE_READ,
      .Function = 0,
      .Offset = static_cast<UINT8>(offset),
      .Length = static_cast<UINT8>(len),
  };
  VOODOO_IO_RESPONSE ReadIoResponse{};
  DWORD length = 0;
  if (!DeviceIoControl(m_hVoodoo, IOCTL_VOODOO_PORT_IO, &ReadIoRequest,
                       sizeof(ReadIoRequest), &ReadIoResponse,
                       sizeof(ReadIoResponse), &length, nullptr)) {
    VoodooLog("voodoo_idd: ReadIoPort(0x%02X, len=%u) FAILED err=%lu\n", offset,
              len, GetLastError());
  }
  return ReadIoResponse.Value;
}

NTSTATUS IndirectDeviceContext::SetVideoMode(UINT xRes, UINT yRes,
                                             UINT refresh) {
  uint16_t i, j = 0;
  uint8_t garbage;
  const uint16_t *rs = FindVideoMode(xRes, yRes, refresh);
  uint32_t vidProcCfg;
#ifndef H3VDD
  uint32_t scanlinedouble;
#endif
  VoodooLog("voodoo_idd: SetVideoMode(%u x %u @ %u Hz) mmio=%p lfb=%p rs=%p\n",
            xRes, yRes, refresh, static_cast<const volatile void *>(m_Mmio),
            static_cast<const void *>(m_Lfb), static_cast<const void *>(rs));

  // No resolution/refresh rate found.
  if (rs == nullptr) {
    VoodooLog("voodoo_idd: SetVideoMode: mode not found in kModeTable\n");
    return STATUS_INVALID_PARAMETER;
  }
  if (!m_Mmio) {
    VoodooLog("voodoo_idd: SetVideoMode: m_Mmio is null\n");
    return STATUS_UNSUCCESSFUL;
  }

  // Ensure VGA is enabled and 3dfx extended CRTC registers (0x1A/0x1B) are
  // accessible before programming CRTC timings.
  WriteReg32(kRegVgaInit0, (ReadReg32(kRegVgaInit0) & ~1u) | (1u << 6));

#ifndef H3VDD
  scanlinedouble = (yRes != /* vDispEnd */ ((((rs[15] << 8) & 0x400) |
                                             ((rs[7] << 3) & 0x200) |
                                             ((rs[7] << 7) & 0x100) | rs[11]) +
                                            1));
#endif

  //
  // MISC REGISTERS
  // This register gets programmed first since the Mono/ Color
  // selection needs to be made.
  //
  // Sync polarities
  // Also force the programmable clock to be used with bits 3&2
  //

  WriteIoPort(kVgaMiscOutputRegister, rs[16] | 1u, 1);

  //
  // CRTC REGISTERS
  // First Unlock CRTC, then program them
  //

  // Mystical VGA Magic
  // Program the horizontal VGA display timings.
  // Unlock the registers.
  WriteIoPort(kVgaCrtControlIndexRegister, 0x11, 2);

  // Set horizontal timings.
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[0] << 8) | 0x00, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[1] << 8) | 0x01, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[2] << 8) | 0x02, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[3] << 8) | 0x03, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[4] << 8) | 0x04, 2);

#ifdef H3_A0
  //
  // The problem with 800x600 is due to a
  // synthesis bug (which A1 does not have)
  //
  if (rs[14] & 0x80) {
    WriteIoPort(0xd4, ((rs[5] & 0xe0) << 8) | 0x05, 2);
  } else {
    WriteIoPort(kVgaCrtControlIndexRegister, (rs[5] << 8) | 0x05, 2);
  }
#else  // #ifdef H3_A0
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[5] << 8) | 0x05, 2);
#endif // #ifdef H3_A0

  WriteIoPort(kVgaCrtControlIndexRegister, (rs[6] << 8) | 0x06, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[7] << 8) | 0x07, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[8] << 8) | 0x09, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[9] << 8) | 0x10, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[10] << 8) | 0x11, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[11] << 8) | 0x12, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[12] << 8) | 0x15, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[13] << 8) | 0x16, 2);
#ifdef H3_A0
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[14] << 8) | 0x101a, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[15] << 8) | 0x101b, 2);
#else  // #ifdef H3_A0
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[14] << 8) | 0x1a, 2);
  WriteIoPort(kVgaCrtControlIndexRegister, (rs[15] << 8) | 0x1b, 2);
#endif // #ifdef H3_A0

  //
  // Enable Sync Outputs
  //
  WriteIoPort(kVgaCrtControlIndexRegister, (0x80 << 8) | 0x17, 2);

  //
  // VIDCLK (32 bit access only!)
  // Set the Video Clock to the correct frequency
  //

  WriteReg32(kRegPllCtrl0, (rs[19] << 8) | rs[18]);

  //
  // dacMode (32 bit access only!)
  // (sets up 1x mode or 2x mode)
  //
  WriteReg32(kRegDacMode, rs[20]);

  //
  // the 1x / 2x bit must also be set in vidProcConfig to properly
  // enable 1x / 2x mode
  //
  vidProcCfg = ReadReg32(kRegVidProcCfg);
  vidProcCfg &= ~(kVideo2xModeEnabledFlag | kHalfModeFlag);
  if (rs[20])
    vidProcCfg |= kVideo2xModeEnabledFlag;
  if (scanlinedouble)
    vidProcCfg |= kHalfModeFlag;
  WriteReg32(kRegVidProcCfg, vidProcCfg);

  //
  // SEQ REGISTERS
  // set run mode in the sequencer (not reset)
  //
  // make sure bit 5 == 0 (i.e., screen on)
  //
  WriteIoPort(kVgaSequencerIndexRegister, ((rs[17] & static_cast<uint16_t>(~(1u << 5))) << 8) | 0x1, 2);
  WriteIoPort(kVgaSequencerIndexRegister, (0x3 << 8) | 0x0, 2);

  //
  // turn off VGA's screen refresh, as this function only sets extended
  // video modes, and the VGA screen refresh eats up performance
  // (10% difference in screen to screen blits!).   This code is not in
  // the perl, but should stay here unless specifically decided otherwise
  //
  WriteReg32(kRegVgaInit0, ReadReg32(kRegVgaInit0) | (1u << 12));

  //
  // Make sure attribute index register is initialized
  //
  garbage = ReadIoPort(kVgaInputStatus1Register, 1); // return value not used

  for (i = 0; i <= 19; i++) {
    WriteIoPort(kVgaAttrControllerRegister, i, 1);
    WriteIoPort(kVgaAttrControllerRegister, vgaattr[i], 1);
  }

  WriteIoPort(kVgaAttrControllerRegister, 0x34, 1);

  WriteIoPort(kVgaInputStatus1Register, 0, 1);

  //
  // Initialize VIDEO res & proc mode info...
  //

  if (scanlinedouble)
    WriteReg32(kRegVidScreenSize, (yRes << 13) | (xRes & 0xfff));
  else {
    if (2048 == xRes)
      WriteReg32(kRegVidScreenSize, (yRes << 12) | ((xRes - 2) & 0xfff));
    else
      WriteReg32(kRegVidScreenSize, (yRes << 12) | (xRes & 0xfff));
  }

  WriteReg32(kRegVidOverlayStartCoords, 0);

  // I think "xFixRes" is obsolete since we're not supporting 1800
  // modes (only 1792 or 1808), so I won't use it here.   -KMW
  //
  WriteReg32(kRegVidOverlayEndCoords,
             (((yRes - 1) << 12) | ((xRes - 1) & 0xfff)));
  //
  // Load CLUTs with an inverted ramp (undo inversion with new hardware!)
  //
  // Put in another routines.
  //
  for (i = 0; i <= 0x1ff; i++) {
    WriteReg32(kRegDacAddr, i); // assumes CLUT Invert Address,
    // miscInit1[0], is set
    ReadReg32(kRegDacAddr);
    j = i & 0xff;
#ifdef H3_A0
    WriteReg32(kRegDacData, ~((j << 16) | (j << 8) | j));
#else  // #ifdef H3_A0
    WriteReg32(kRegDacData, (j << 16) | (j << 8) | j);
#endif // #ifdef H3_A0
    ReadReg32(kRegDacData);
  }

  WriteReg32(kRegVidDesktopStartAddr, 0);
  WriteReg32(kRegVidDesktopOverlayStride, xRes * 4);
  WriteReg32(kRegVidProcCfg, (1u << 0) | (1u << 7) | (1u << 10) | (3u << 18) |
                                 (rs[20] ? (1u << 26) : 0));

  VoodooLog(
      "voodoo_idd: SetVideoMode done: vgaInit0=0x%08X pllCtrl0=0x%08X "
      "dacMode=0x%08X vidProcCfg=0x%08X vidScreenSize=0x%08X "
      "desktopAddr=0x%08X desktopStride=0x%08X\n",
      ReadReg32(kRegVgaInit0), ReadReg32(kRegPllCtrl0), ReadReg32(kRegDacMode),
      ReadReg32(kRegVidProcCfg), ReadReg32(kRegVidScreenSize),
      ReadReg32(kRegVidDesktopStartAddr),
      ReadReg32(kRegVidDesktopOverlayStride));

  return STATUS_SUCCESS; /* success! */
}

void IndirectDeviceContext::DisableVideoOutput() {
  VoodooLog("voodoo_idd: DisableVideoOutput called\n");
  WriteReg32(kRegVidProcCfg, ReadReg32(kRegVidProcCfg) & ~(1u << 7));
}

void IndirectDeviceContext::CreateMonitor(unsigned int index) {
  // ==============================
  // TODO: In a real driver, the EDID should be retrieved dynamically from a
  // connected physical monitor. The EDID provided here is purely for
  // demonstration, as it describes only 640x480 @ 60 Hz and 800x600 @ 60 Hz.
  // Monitor manufacturers are required to correctly fill in physical monitor
  // attributes in order to allow the OS to optimize settings like viewing
  // distance and scale factor. Manufacturers should also use a unique serial
  // number every single device to ensure the OS can tell the monitors apart.
  // ==============================

  WDF_OBJECT_ATTRIBUTES Attr;
  WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attr, IndirectDeviceContextWrapper);

  IDDCX_MONITOR_INFO MonitorInfo = {};
  MonitorInfo.Size = sizeof(MonitorInfo);
  MonitorInfo.MonitorType = DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HD15;
  MonitorInfo.ConnectorIndex = index;
  MonitorInfo.MonitorDescription.Size = sizeof(MonitorInfo.MonitorDescription);
  MonitorInfo.MonitorDescription.Type = IDDCX_MONITOR_DESCRIPTION_TYPE_EDID;
  MonitorInfo.MonitorDescription.DataSize = sizeof(s_KnownMonitorEdid);
  MonitorInfo.MonitorDescription.pData = const_cast<BYTE *>(s_KnownMonitorEdid);

  // ==============================
  // TODO: The monitor's container ID should be distinct from "this" device's
  // container ID if the monitor is not permanently attached to the display
  // adapter device object. The container ID is typically made unique for each
  // monitor and can be used to associate the monitor with other devices, like
  // audio or input devices. In this sample we generate a random container ID
  // GUID, but it's best practice to choose a stable container ID for a unique
  // monitor or to use "this" device's container ID for a permanent/integrated
  // monitor.
  // ==============================

  // Create a container ID
  CoCreateGuid(&MonitorInfo.MonitorContainerId);

  IDARG_IN_MONITORCREATE MonitorCreate = {};
  MonitorCreate.ObjectAttributes = &Attr;
  MonitorCreate.pMonitorInfo = &MonitorInfo;

  // Create a monitor object with the specified monitor descriptor
  IDARG_OUT_MONITORCREATE MonitorCreateOut;
  NTSTATUS Status =
      IddCxMonitorCreate(m_Adapter, &MonitorCreate, &MonitorCreateOut);
  if (NT_SUCCESS(Status)) {
    m_Monitor = MonitorCreateOut.MonitorObject;

    // Associate the monitor with this device context
    auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(
        MonitorCreateOut.MonitorObject);
    pContext->pContext = this;

    // Tell the OS that the monitor has been plugged in
    IDARG_OUT_MONITORARRIVAL ArrivalOut;
    Status = IddCxMonitorArrival(m_Monitor, &ArrivalOut);
  }
}

void IndirectDeviceContext::AssignSwapChain(IDDCX_SWAPCHAIN SwapChain,
                                            LUID RenderAdapter,
                                            HANDLE NewFrameEvent) {
  m_ProcessingThread.reset();

  auto Device = make_shared<Direct3DDevice>(RenderAdapter);
  if (FAILED(Device->Init())) {
    // It's important to delete the swap-chain if D3D initialization fails, so
    // that the OS knows to generate a new swap-chain and try again.
    WdfObjectDelete(SwapChain);
  } else {
    // Create a new swap-chain processing thread
    m_ProcessingThread.reset(new SwapChainProcessor(
        SwapChain, Device, NewFrameEvent, m_Lfb, m_DeviceInfo.MemBarLength[1]));
  }
}

void IndirectDeviceContext::UnassignSwapChain() {
  // Stop processing the last swap-chain
  m_ProcessingThread.reset();
}

#pragma endregion

#pragma region DDI Callbacks

_Use_decl_annotations_ NTSTATUS
VoodooIddEvtAdapterInitFinished(IDDCX_ADAPTER AdapterObject,
                                const IDARG_IN_ADAPTER_INIT_FINISHED *pInArgs) {
  // This is called when the OS has finished setting up the adapter for use by
  // the IddCx driver. It's now possible to report attached monitors.

  auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(AdapterObject);
  if (NT_SUCCESS(pInArgs->AdapterInitStatus)) {
    pContext->pContext->FinishInit();
  }

  return STATUS_SUCCESS;
}

_Use_decl_annotations_ NTSTATUS VoodooIddEvtAdapterCommitModes(
    IDDCX_ADAPTER AdapterObject, const IDARG_IN_COMMITMODES *pInArgs) {
  // For the sample, do nothing when modes are picked - the swap-chain is taken
  // care of by IddCx

  // ==============================
  // TODO: In a real driver, this function would be used to reconfigure the
  // device to commit the new modes. Loop through pInArgs->pPaths and look for
  // IDDCX_PATH_FLAGS_ACTIVE. Any path not active is inactive (e.g. the monitor
  // should be turned off).
  // ==============================
  auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(AdapterObject);
  VoodooLog("voodoo_idd: CommitModes PathCount=%u\n", pInArgs->PathCount);
  for (UINT i = 0; i < pInArgs->PathCount; ++i) {
    const IDDCX_PATH &path = pInArgs->pPaths[i];
    if (path.Flags & IDDCX_PATH_FLAGS_ACTIVE) {
      auto &sig = path.TargetVideoSignalInfo;
      auto width = sig.activeSize.cx;
      auto height = sig.activeSize.cy;
      auto refresh = 60;

      if ((sig.vSyncFreq.Denominator != 0)) {
        refresh = sig.vSyncFreq.Numerator / sig.vSyncFreq.Denominator;
      }
      VoodooLog(
          "voodoo_idd: CommitModes path[%u] ACTIVE flags=0x%X %ux%u "
          "vSync=%u/%u -> %uHz\n",
          i, path.Flags, width, height, sig.vSyncFreq.Numerator,
          sig.vSyncFreq.Denominator, refresh);
      pContext->pContext->SetVideoMode(width, height, refresh);
    } else {
      VoodooLog("voodoo_idd: CommitModes path[%u] INACTIVE flags=0x%X\n", i,
                path.Flags);
      pContext->pContext->DisableVideoOutput();
    }
  }
  return STATUS_SUCCESS;
}

_Use_decl_annotations_ NTSTATUS VoodooIddEvtParseMonitorDescription(
    const IDARG_IN_PARSEMONITORDESCRIPTION *pInArgs,
    IDARG_OUT_PARSEMONITORDESCRIPTION *pOutArgs) {
  // ==============================
  // TODO: In a real driver, this function would be called to generate monitor
  // modes for an EDID by parsing it. In this sample driver, we hard-code the
  // EDID, so this function can generate known modes.
  // ==============================

  pOutArgs->MonitorModeBufferOutputCount =
      ARRAYSIZE(IndirectDeviceContext::s_KnownMonitorModes);

  if (pInArgs->MonitorModeBufferInputCount <
      ARRAYSIZE(IndirectDeviceContext::s_KnownMonitorModes)) {
    // Return success if there was no buffer, since the caller was only asking
    // for a count of modes
    return (pInArgs->MonitorModeBufferInputCount > 0) ? STATUS_BUFFER_TOO_SMALL
                                                      : STATUS_SUCCESS;
  } else {
    // Copy the known modes to the output buffer
    for (DWORD ModeIndex = 0;
         ModeIndex < ARRAYSIZE(IndirectDeviceContext::s_KnownMonitorModes);
         ModeIndex++) {
      pInArgs->pMonitorModes[ModeIndex].Size = sizeof(IDDCX_MONITOR_MODE);
      pInArgs->pMonitorModes[ModeIndex].Origin =
          IDDCX_MONITOR_MODE_ORIGIN_MONITORDESCRIPTOR;
      pInArgs->pMonitorModes[ModeIndex].MonitorVideoSignalInfo =
          IndirectDeviceContext::s_KnownMonitorModes[ModeIndex];
    }

    // Set the preferred mode as represented in the EDID
    pOutArgs->PreferredMonitorModeIdx = 0;

    return STATUS_SUCCESS;
  }
}

_Use_decl_annotations_ NTSTATUS VoodooIddEvtMonitorGetDefaultModes(
    IDDCX_MONITOR MonitorObject,
    const IDARG_IN_GETDEFAULTDESCRIPTIONMODES *pInArgs,
    IDARG_OUT_GETDEFAULTDESCRIPTIONMODES *pOutArgs) {
  UNREFERENCED_PARAMETER(MonitorObject);
  UNREFERENCED_PARAMETER(pInArgs);
  UNREFERENCED_PARAMETER(pOutArgs);

  // Should never be called since we create a single monitor with a known EDID
  // in this sample driver.

  // ==============================
  // TODO: In a real driver, this function would be called to generate monitor
  // modes for a monitor with no EDID. Drivers should report modes that are
  // guaranteed to be supported by the transport protocol and by nearly all
  // monitors (such 640x480, 800x600, or 1024x768). If the driver has access to
  // monitor modes from a descriptor other than an EDID, those modes would also
  // be reported here.
  // ==============================

  return STATUS_NOT_IMPLEMENTED;
}

/// <summary>
/// Creates a target mode from the fundamental mode attributes.
/// </summary>
void CreateTargetMode(DISPLAYCONFIG_VIDEO_SIGNAL_INFO &Mode, UINT Width,
                      UINT Height, UINT VSync) {
  Mode.totalSize.cx = Mode.activeSize.cx = Width;
  Mode.totalSize.cy = Mode.activeSize.cy = Height;
  Mode.AdditionalSignalInfo.vSyncFreqDivider = 1;
  Mode.AdditionalSignalInfo.videoStandard = 255;
  Mode.vSyncFreq.Numerator = VSync;
  Mode.vSyncFreq.Denominator = Mode.hSyncFreq.Denominator = 1;
  Mode.hSyncFreq.Numerator = VSync * Height;
  Mode.scanLineOrdering = DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE;
  Mode.pixelRate = VSync * Width * Height;
}

void CreateTargetMode(IDDCX_TARGET_MODE &Mode, UINT Width, UINT Height,
                      UINT VSync) {
  Mode.Size = sizeof(Mode);
  CreateTargetMode(Mode.TargetVideoSignalInfo.targetVideoSignalInfo, Width,
                   Height, VSync);
}

_Use_decl_annotations_ NTSTATUS VoodooIddEvtMonitorQueryModes(
    IDDCX_MONITOR MonitorObject, const IDARG_IN_QUERYTARGETMODES *pInArgs,
    IDARG_OUT_QUERYTARGETMODES *pOutArgs) {
  UNREFERENCED_PARAMETER(MonitorObject);

  std::vector<IDDCX_TARGET_MODE> TargetModes;

  // Create a set of modes supported for frame processing and scan-out. These
  // are typically not based on the monitor's descriptor and instead are based
  // on the static processing capability of the device. The OS will report the
  // available set of modes for a given output as the intersection of monitor
  // modes with target modes.
  TargetModes.reserve(ARRAYSIZE(IndirectDeviceContext::s_KnownMonitorModes));
  for (size_t i = 0; i < ARRAYSIZE(IndirectDeviceContext::s_KnownMonitorModes);
       ++i) {
    IDDCX_TARGET_MODE mode{};
    CreateTargetMode(
        mode, IndirectDeviceContext::s_KnownMonitorModes[i].activeSize.cx,
        IndirectDeviceContext::s_KnownMonitorModes[i].activeSize.cy, 60);
    TargetModes.push_back(mode);
  }

  pOutArgs->TargetModeBufferOutputCount = static_cast<UINT>(TargetModes.size());

  if (pInArgs->TargetModeBufferInputCount >= TargetModes.size()) {
    std::copy(TargetModes.begin(), TargetModes.end(), pInArgs->pTargetModes);
  }

  return STATUS_SUCCESS;
}

_Use_decl_annotations_ NTSTATUS VoodooIddEvtMonitorAssignSwapChain(
    IDDCX_MONITOR MonitorObject, const IDARG_IN_SETSWAPCHAIN *pInArgs) {
  auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(MonitorObject);
  pContext->pContext->AssignSwapChain(pInArgs->hSwapChain,
                                      pInArgs->RenderAdapterLuid,
                                      pInArgs->hNextSurfaceAvailable);
  return STATUS_SUCCESS;
}

_Use_decl_annotations_ NTSTATUS
VoodooIddEvtMonitorUnassignSwapChain(IDDCX_MONITOR MonitorObject) {
  auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(MonitorObject);
  pContext->pContext->UnassignSwapChain();
  return STATUS_SUCCESS;
}

#pragma endregion