/*
This module contains a IDD driver for 3dfx Voodoo graphics cards, for use in
Windows 10 or newer. It supplements the KMDF kernel driver by a user-space
graphics driver, responsible for 2D visualization. MSDN documentation on
indirect display drivers can be found at
https://msdn.microsoft.com/en-us/library/windows/hardware/mt761968(v=vs.85).aspx.
*/

#include <algorithm>
#include <string>

// clang-format off
#include "voodoo_idd.h"
#include <initguid.h>
#include "voodoo_guid.h"
// clang-format on

// #include "Driver.tmh"

using namespace std;
using namespace VoodooIdd;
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
constexpr uint32_t kVgaWakeupRegister = 0xC3;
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
constexpr uint32_t kRegVidPixelBufThold = 0x88;
constexpr uint32_t kRegVidScreenSize = 0x98;
constexpr uint32_t kRegVidOverlayStartCoords = 0x9C;
constexpr uint32_t kRegVidOverlayEndCoords = 0xA0;
constexpr uint32_t kRegVidDesktopStartAddr = 0xE4;
constexpr uint32_t kRegVidDesktopOverlayStride = 0xE8;
constexpr uint32_t kRegLfbMemoryConfig = 0x0C; // SstIORegs::lfbMemoryConfig
constexpr uint32_t kRegCmdFifo0BaseSize =
    0x080024; // SST_CMDAGP_OFFSET + cmdFifo0.baseSize

// 2D engine registers (SstGRegs) start at BAR0 + 0x100000
constexpr uint32_t kReg2dStatus      = 0x100000;
constexpr uint32_t kReg2dClip0Min    = 0x100008;
constexpr uint32_t kReg2dClip0Max    = 0x10000C;
constexpr uint32_t kReg2dDstBaseAddr = 0x100010;
constexpr uint32_t kReg2dDstFormat   = 0x100014;
constexpr uint32_t kReg2dSrcBaseAddr = 0x100034;
constexpr uint32_t kReg2dCommandEx   = 0x100038;
constexpr uint32_t kReg2dSrcFormat   = 0x100054;
constexpr uint32_t kReg2dSrcXY       = 0x10005C;
constexpr uint32_t kReg2dDstSize     = 0x100068;
constexpr uint32_t kReg2dDstXY       = 0x10006C;
constexpr uint32_t kReg2dCommand     = 0x100070;

/// Register values for the 2D Status Register (0x100000).
namespace Status2d {
constexpr uint32_t PciFifoFreeMask = 0x1Fu; // SST_PCIFIFO_FREE
constexpr uint32_t Busy = 1u << 9;          // SST_BUSY
constexpr uint32_t GuiBusy = 1u << 10;      // SST_GUI_BUSY
} // namespace Status2d

/// Register values for the 2D Source / Destination Format Registers (0x100054 / 0x100014).
namespace Format2d {
constexpr uint32_t LinearStrideMask = 0x3FFFu; // SSTG_SRC/DST_LINEAR_STRIDE
constexpr uint32_t PixFmt32Bpp = 5u << 16;     // SSTG_PIXFMT_32BPP
} // namespace Format2d

/// Register values for the 2D Command Register (0x100070).
namespace Command2d {
constexpr uint32_t Blt = 1u;               // SSTG_BLT
constexpr uint32_t Go = 1u << 8;           // SSTG_GO
constexpr uint32_t XDir = 1u << 14;        // SSTG_XDIR (right-to-left)
constexpr uint32_t YDir = 1u << 15;        // SSTG_YDIR (bottom-to-top)
constexpr uint32_t RopSrcCopy = 0xCCu << 24; // SSTG_ROP_SRCCOPY
} // namespace Command2d

constexpr uint32_t kNumVirtualDisplays = 1;

/// Register values for the Video Processor Configuration Register (0x5C).
namespace VidProcCfg {
constexpr uint32_t VideoProcessorOn = 1u;
constexpr uint32_t X11CursorMode = 1u << 1;
constexpr uint32_t UseAlphabitIn1555ColorMode = 1u << 2;
constexpr uint32_t HalfModeEnabled = 1u << 4;
constexpr uint32_t ChromaKeyEnabled = 1u << 5;
constexpr uint32_t ChromaKeyResultInversion = 1u << 6;
constexpr uint32_t DesktopSurfaceEnabled = 1u << 7;
constexpr uint32_t OverlaySurfaceEnabled = 1u << 8;
constexpr uint32_t VideoInDataOverlayEnabled = 1u << 9;
constexpr uint32_t DesktopClutBypassEnabled = 1u << 10;
constexpr uint32_t OverlayClutBypassEnabled = 1u << 11;
constexpr uint32_t DesktopClutSelect = 1u << 12;
constexpr uint32_t OverlayClutSelect = 1u << 13;
constexpr uint32_t OverlayHorizontalScalingEnabled = 1u << 14;
constexpr uint32_t OverlayVerticalScalingEnabled = 1u << 15;
// 00: point sampling, 01: 2x2 dither, 10: 4x4 dither, 11: bilinear scaling
constexpr uint32_t OverlayFilterModeBits = 0b11 << 16;
// 000: 8 bit palettized
// 001: RGB565
// 010: RGB24 packed
// 011: RGB32
// 100: RGB1555 undithered
constexpr uint32_t DesktopPixelFormat8Bit = 0b000 << 18;
constexpr uint32_t DesktopPixelFormat565 = 0b001 << 18;
constexpr uint32_t DesktopPixelFormat24Bit = 0b010 << 18;
constexpr uint32_t DesktopPixelFormat32Bit = 0b011 << 18;
constexpr uint32_t DesktopPixelFormat1555 = 0b100 << 18;
constexpr uint32_t DesktopTileSpaceEnabled = 1u << 24;
constexpr uint32_t OverlayTileSpaceEnabled = 1u << 25;
constexpr uint32_t Video2xModeEnabled = 1u << 26;
constexpr uint32_t HardwareCursorEnabled = 1u << 27;
constexpr uint32_t DisableMemoryOptimizationForDesktopRequests = 1u << 28;
constexpr uint32_t DisableMemoryOptimizationForOverlayRequests = 1u << 29;
constexpr uint32_t BackendDeinterlacingForVideoOverlay = 1u << 31;
} // namespace VidProcCfg

namespace LfbMemoryConfig {

constexpr uint32_t kTileBeginPageShift = 0;
constexpr uint32_t kTileBeginPage = (0x1FFFu << kTileBeginPageShift) | (0x3u << 23);
constexpr uint32_t kLinearLfbNapalm = kTileBeginPage;            // 0x01801FFF (128 MB)
constexpr uint32_t kLinearLfbVoodoo3 = kTileBeginPage & 0x1FFFu; // 0x00001FFF (32 MB)

} // namespace LfbMemoryConfig

/// Register values for vidPixelBufThold (0x88), matching h3defs.h.
/// Each field is a 6-bit (0..63) low-watermark threshold for the display FIFOs.
namespace VidPixelBufThold {
constexpr uint32_t kPrimaryLowWatermarkShift = 0;
constexpr uint32_t kSecond0LowWatermarkShift = 6;
constexpr uint32_t kSecond1LowWatermarkShift = 12;
constexpr uint32_t kDefaultWatermark = 32u;
constexpr uint32_t kDefault =
    (kDefaultWatermark << kPrimaryLowWatermarkShift) |
    (kDefaultWatermark << kSecond0LowWatermarkShift) |
    (kDefaultWatermark << kSecond1LowWatermarkShift);
} // namespace VidPixelBufThold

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
const uint16_t *FindVideoMode(uint32_t width, uint32_t height,
                              uint32_t refresh) {
  int32_t bestIndex = -1;
  uint32_t diff = UINT32_MAX;
  for (size_t i = 0; i < ARRAYSIZE(kModeTable); i++) {
    const uint16_t *mode = kModeTable[i];
    if (mode[0] == width && mode[1] == height) {
      uint32_t currentDiff = static_cast<uint32_t>(
          std::abs(static_cast<int>(mode[2]) - static_cast<int>(refresh)));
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
  NTSTATUS status;

  WDF_OBJECT_ATTRIBUTES Attributes;
  WDF_OBJECT_ATTRIBUTES_INIT(&Attributes);

  WDF_DRIVER_CONFIG_INIT(&Config, VoodooIddEvtDeviceAdd);

  status = WdfDriverCreate(pDriverObject, pRegistryPath, &Attributes, &Config,
                           WDF_NO_HANDLE);
  if (!NT_SUCCESS(status)) {
    return status;
  }

  return status;
}

_Use_decl_annotations_ NTSTATUS
VoodooIddEvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT pDeviceInit) {
  NTSTATUS status = STATUS_SUCCESS;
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

  status = IddCxDeviceInitConfig(pDeviceInit, &IddConfig);
  if (!NT_SUCCESS(status)) {
    return status;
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
  status = WdfDeviceCreate(&pDeviceInit, &Attr, &Device);
  if (!NT_SUCCESS(status)) {
    return status;
  }

  status = IddCxDeviceInitialize(Device);
  if (!NT_SUCCESS(status)) {
    return status;
  }

  // Create a new device context object and attach it to the WDF device object
  auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(Device);
  pContext->pContext = new IndirectDeviceContext(Device);

  return status;
}

_Use_decl_annotations_ NTSTATUS VoodooIddEvtDeviceD0Entry(
    WDFDEVICE Device, WDF_POWER_DEVICE_STATE PreviousState) {
  UNREFERENCED_PARAMETER(PreviousState);

  auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(Device);
  // Do not reinitialize the adapter when resuming from sleep/hibernate/Fast
  // Startup, but do restore the hardware video mode and trigger a full LFB
  // refresh since the card lost power while in S3/S4.
  if (!pContext->pContext->IsInitialized()) {
    if (pContext->pContext->OpenVoodooDevice() != CR_SUCCESS) {
      return STATUS_UNSUCCESSFUL;
    }
    pContext->pContext->InitAdapter();
  } else {
    pContext->pContext->RestoreVideoMode();
    pContext->pContext->RequestVideoModeRestore();
  }
  return STATUS_SUCCESS;
}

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
                                       HANDLE NewFrameEvent,
                                       IndirectDeviceContext *deviceContext)
    : m_hSwapChain(hSwapChain), m_Device(Device),
      m_hAvailableBufferEvent(NewFrameEvent), m_DeviceContext(deviceContext) {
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

  if (AvTaskHandle != nullptr) {
    AvRevertMmThreadCharacteristics(AvTaskHandle);
  }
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

      if (m_DeviceContext->IsExclusivePaused()) {
        // Pretend we processed the frame, but don't actually touch the VRAM.
        AcquiredBuffer.Reset();
        hr = IddCxSwapChainFinishedProcessingFrame(m_hSwapChain);
        if (FAILED(hr)) {
          break;
        }
        continue;
      }

      // Check if the video resolution needs to be restored.
      bool restored = m_DeviceContext->ConsumeNeedsRestore();
      if (restored) {
        m_DeviceContext->RestoreVideoMode();
      }

      // ==============================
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
      bool needToCreateTexture = !m_StagingTex ||
                                 m_StagingWidth != srcDesc.Width ||
                                 m_StagingHeight != srcDesc.Height;
      bool needFullCopy = restored || needToCreateTexture;

      if (needToCreateTexture) {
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
                             UINT32 srcRowPitch, const uint8_t *srcData) {
        // Copy row-by-row into m_Lfb.
        // This is necessary because `mapped` may have padding bytes at the end
        // of each row.
        uint8_t *lfb = m_DeviceContext->GetLfb();
        if (lfb == nullptr) {
          return;
        }
        const UINT32 rowBytes = screenWidth * 4;
        const UINT32 rowRectBytes = rectWidth * 4;

        for (uint32_t y = 0; y < rectHeight; y++) {
          uint64_t dstOffset =
              static_cast<uint64_t>(yOffset + y) * rowBytes + xOffset * 4;
          if (dstOffset + rowRectBytes <= m_DeviceContext->GetLfbSize()) {
            const uint8_t *row =
                srcData + (yOffset + y) * srcRowPitch + xOffset * 4;
            memcpy(lfb + dstOffset, row, rowRectBytes);
          }
        }
      };

      // check if a full screen copy is needed (e.g. the entire screen has
      // changed).
      if (needFullCopy || (Buffer.MetaData.DirtyRectCount == 0 && Buffer.MetaData.MoveRegionCount == 0)) {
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
                 mapped.RowPitch, static_cast<const uint8_t *>(mapped.pData));
        m_Device->DeviceContext->Unmap(m_StagingTex.Get(), 0);
      } else {
        // Only update the regions that have changed, these are:
        // 1. moved regions
        // 2. dirty regions
        if (Buffer.MetaData.MoveRegionCount > 0) {
          // For moved regions, we use the hardware accelerated BitBlt2D function
          // to reduce the data transfer on the PCI bus.
          std::vector<IDDCX_MOVEREGION> outMove(Buffer.MetaData.MoveRegionCount);
          IDARG_IN_GETMOVEREGIONS inArgs = {};
          inArgs.MoveRegionInCount = Buffer.MetaData.MoveRegionCount;
          inArgs.pMoveRegions = outMove.data();
          IDARG_OUT_GETMOVEREGIONS outArgs = {};
          hr = IddCxSwapChainGetMoveRegions(m_hSwapChain, &inArgs, &outArgs);
          if (FAILED(hr)) {
            AcquiredBuffer.Reset();
            break;
          }
          for (const IDDCX_MOVEREGION &r : outMove) {
            m_DeviceContext->BitBlt2D(
              r.SourcePoint.x, 
              r.SourcePoint.y, 
              r.DestRect.left, r.DestRect.top, 
              r.DestRect.right - r.DestRect.left, r.DestRect.bottom - r.DestRect.top,
              srcDesc.Width, srcDesc.Height
            );
          }
          m_DeviceContext->WaitFor2DIdle();
        }
        if (Buffer.MetaData.DirtyRectCount > 0) {
          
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
                    srcDesc.Width, mapped.RowPitch,
                    static_cast<const uint8_t *>(mapped.pData));
          }
          m_Device->DeviceContext->Unmap(m_StagingTex.Get(), 0);
        }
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
#pragma region IndirectDeviceContext

constexpr DISPLAYCONFIG_VIDEO_SIGNAL_INFO CreateDisplayInfo(uint32_t h,
                                                            uint32_t v) {
  const uint64_t clockRate =
      60 * (static_cast<UINT64>(h) + 4) * (static_cast<UINT64>(v) + 4) + 1000;
  return {clockRate, // pixel clock rate [Hz]
          {static_cast<uint32_t>(clockRate),
           h + 4}, // fractional horizontal refresh rate [Hz]
          {static_cast<uint32_t>(clockRate),
           (h + 4) * (v + 4)}, // fractional vertical refresh rate [Hz]
          {h, v},              // (horizontal, vertical) active pixel resolution
          {h + 4, v + 4},      // (horizontal, vertical) total pixel resolution
          {{255, 0}},          // video standard and vsync divider
          DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE};
}
// A list of modes exposed by the monitor.
const DISPLAYCONFIG_VIDEO_SIGNAL_INFO
    IndirectDeviceContext::s_KnownMonitorModes[] = {
        CreateDisplayInfo(1024,
                          768), /* GR_RESOLUTION_1024x768, preferred mode */
        CreateDisplayInfo(640, 480),   /* GR_RESOLUTION_640x480 */
        CreateDisplayInfo(800, 600),   /* GR_RESOLUTION_800x600 */
        CreateDisplayInfo(1280, 1024), /* GR_RESOLUTION_1280x1024 */
        CreateDisplayInfo(1600, 1200), /* GR_RESOLUTION_1600x1200 */
        CreateDisplayInfo(1152, 864),  /* GR_RESOLUTION_1152x864 */
        CreateDisplayInfo(1280, 960),  /* GR_RESOLUTION_1280x960 */
        CreateDisplayInfo(1600, 1024), /* GR_RESOLUTION_1600x1024 */
        CreateDisplayInfo(1792, 1344), /* GR_RESOLUTION_1792x1344 */
        CreateDisplayInfo(1856, 1392), /* GR_RESOLUTION_1856x1392 */
        CreateDisplayInfo(1920, 1080), /* GR_RESOLUTION_1920x1080 */
        CreateDisplayInfo(1920, 1200), /* GR_RESOLUTION_1920x1200 */
        CreateDisplayInfo(1920, 1440), /* GR_RESOLUTION_1920x1440 */
        CreateDisplayInfo(2048, 1536), /* GR_RESOLUTION_2048x1536 */
};

// This is a sample monitor EDID, taken from the Windows driver sample.
const BYTE IndirectDeviceContext::s_KnownMonitorEdid[] = {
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

IndirectDeviceContext::~IndirectDeviceContext() { CloseVoodooDevice(); }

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
  AdapterCaps.MaxMonitorsSupported = kNumVirtualDisplays;
  AdapterCaps.EndPointDiagnostics.Size =
      sizeof(AdapterCaps.EndPointDiagnostics);
  AdapterCaps.EndPointDiagnostics.GammaSupport =
      IDDCX_FEATURE_IMPLEMENTATION_NONE;
  AdapterCaps.EndPointDiagnostics.TransmissionType =
      IDDCX_TRANSMISSION_TYPE_WIRED_OTHER;

  // Declare your device strings for telemetry (required)
  AdapterCaps.EndPointDiagnostics.pEndPointFriendlyName = L"3dfx Voodoo IDD";
  AdapterCaps.EndPointDiagnostics.pEndPointManufacturerName =
      L"3dfx Interactive, Inc.";
  AdapterCaps.EndPointDiagnostics.pEndPointModelName = L"3dfx Voodoo IDD";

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
  NTSTATUS status = IddCxAdapterInitAsync(&AdapterInit, &AdapterInitOut);

  if (NT_SUCCESS(status)) {
    // Store a reference to the WDF adapter handle
    m_Adapter = AdapterInitOut.AdapterObject;

    // Store the device context object into the WDF object context
    auto *pContext =
        WdfObjectGet_IndirectDeviceContextWrapper(AdapterInitOut.AdapterObject);
    pContext->pContext = this;
  }
}

void IndirectDeviceContext::FinishInit() {
  for (unsigned int i = 0; i < kNumVirtualDisplays; i++) {
    CreateMonitor(i);
  }
}

CONFIGRET IndirectDeviceContext::OpenVoodooDevice() {
  OutputDebugStringA("voodoo_idd: OpenVoodooDevice enter\n");

  ULONG length = 0;
  CONFIGRET result = CM_Get_Device_Interface_List_SizeW(
      &length, const_cast<LPGUID>(&GUID_DEVINTERFACE_Voodoo), nullptr,
      CM_GET_DEVICE_INTERFACE_LIST_PRESENT);
  if (result != CR_SUCCESS) {
    OutputDebugStringA("voodoo_idd: CM_Get_Device_Interface_List_SizeW failed\n");
    return result;
  }
  if (length <= 1) {
    OutputDebugStringA("voodoo_idd: GUID_DEVINTERFACE_Voodoo not found\n");
    return CR_NO_SUCH_DEVNODE;
  }

  std::wstring devicePath(length, L'\0');
  result = CM_Get_Device_Interface_ListW(
      const_cast<LPGUID>(&GUID_DEVINTERFACE_Voodoo), nullptr, devicePath.data(),
      length, 0);
  if (result != CR_SUCCESS) {
    OutputDebugStringA("voodoo_idd: CM_Get_Device_Interface_ListW failed\n");
    return result;
  }

  m_hVoodoo = CreateFileW(devicePath.c_str(), GENERIC_READ | GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (m_hVoodoo == INVALID_HANDLE_VALUE) {
    OutputDebugStringA("voodoo_idd: CreateFileW failed\n");
    return CR_FAILURE;
  }

  // Query the device info and map BAR0 / BAR1.
  if (!DeviceIoControl(m_hVoodoo, IOCTL_VOODOO_GET_DEVICE_INFO, nullptr, 0,
                       &m_DeviceInfo, sizeof(m_DeviceInfo), &length, nullptr) ||
      length != sizeof(m_DeviceInfo)) {
    OutputDebugStringA("voodoo_idd: IOCTL_VOODOO_GET_DEVICE_INFO failed\n");
    CloseVoodooDevice();
    return CR_FAILURE;
  }

  VOODOO_MAP_BAR_REQUEST mapBarRequest{};
  mapBarRequest.BarIndex = 0;
  VOODOO_MAP_BAR_RESPONSE mapBarResponse{};
  if (!DeviceIoControl(m_hVoodoo, IOCTL_VOODOO_MAP_BAR, &mapBarRequest,
                       sizeof(mapBarRequest), &mapBarResponse,
                       sizeof(mapBarResponse), &length, nullptr) ||
      length != sizeof(mapBarResponse)) {
    OutputDebugStringA("voodoo_idd: IOCTL_VOODOO_MAP_BAR(0) failed\n");
    CloseVoodooDevice();
    return CR_FAILURE;
  }
  m_Mmio = reinterpret_cast<volatile uint32_t *>(
      static_cast<uintptr_t>(mapBarResponse.UserAddress));

  // Map & query BAR1, the LFB.
  mapBarRequest.BarIndex = 1;
  if (!DeviceIoControl(m_hVoodoo, IOCTL_VOODOO_MAP_BAR, &mapBarRequest,
                       sizeof(mapBarRequest), &mapBarResponse,
                       sizeof(mapBarResponse), &length, nullptr) ||
      length != sizeof(mapBarResponse)) {
    OutputDebugStringA("voodoo_idd: IOCTL_VOODOO_MAP_BAR(1) failed\n");
    CloseVoodooDevice();
    return CR_FAILURE;
  }
  m_Lfb = reinterpret_cast<uint8_t *>(
      static_cast<uintptr_t>(mapBarResponse.UserAddress));

  // Open a second handle for the watcher thread (to check if other apps own the
  // card).
  m_hWatch = CreateFileW(devicePath.c_str(), GENERIC_READ | GENERIC_WRITE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (m_hWatch == INVALID_HANDLE_VALUE) {
    OutputDebugStringA("voodoo_idd: CreateFileW(watch) failed\n");
    CloseVoodooDevice();
    return CR_FAILURE;
  }

  OutputDebugStringA("voodoo_idd: OpenVoodooDevice succeeded\n");

  m_WatchStop = false;
  m_ExclusivePaused = false;
  m_NeedsRestore = false;
  m_hWatchThread.Attach(
      CreateThread(nullptr, 0, WatchThreadProc, this, 0, nullptr));
  return CR_SUCCESS;
}
void IndirectDeviceContext::CloseVoodooDevice() {
  m_ProcessingThread.reset();

  // First stop the watcher thread that monitors exclusive ownership of the
  // card.
  m_WatchStop.store(true, std::memory_order_release);
  if (m_hWatch != INVALID_HANDLE_VALUE) {
    // Cancel ongoing I/O requests so that the watcher thread becomes active.
    CancelIoEx(m_hWatch, nullptr);

    if (m_hWatchThread.IsValid()) {
      WaitForSingleObject(m_hWatchThread.Get(), INFINITE);
      m_hWatchThread.Close();
    }
    CloseHandle(m_hWatch);
    m_hWatch = INVALID_HANDLE_VALUE;
  }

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
  DeviceIoControl(m_hVoodoo, IOCTL_VOODOO_PORT_IO, &WriteIoRequest,
                  sizeof(WriteIoRequest), &DummyResponse, sizeof(DummyResponse),
                  &length, nullptr);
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
  DeviceIoControl(m_hVoodoo, IOCTL_VOODOO_PORT_IO, &ReadIoRequest,
                  sizeof(ReadIoRequest), &ReadIoResponse,
                  sizeof(ReadIoResponse), &length, nullptr);
  return ReadIoResponse.Value;
}

NTSTATUS IndirectDeviceContext::SetVideoMode(uint32_t xRes, uint32_t yRes,
                                             uint32_t refresh) {
  // Store the video mode in case we need to restore it later.
  m_ActiveWidth = xRes;
  m_ActiveHeight = yRes;
  m_ActiveRefresh = refresh;

  if (IsExclusivePaused()) {
    // Wait until we have ownership again before changing the resolution.
    m_NeedsRestore.store(true, std::memory_order_release);
    return STATUS_SUCCESS;
  }

  const uint16_t *rs = FindVideoMode(xRes, yRes, refresh);

#ifndef H3VDD
  uint32_t scanlinedouble;
#endif
  // No resolution/refresh rate found.
  if (rs == nullptr) {
    return STATUS_INVALID_PARAMETER;
  }
  if (!m_Mmio) {
    return STATUS_UNSUCCESSFUL;
  }

  if (IsNapalm()) {
    WriteReg32(kRegLfbMemoryConfig, LfbMemoryConfig::kLinearLfbNapalm);
  } else {
    WriteReg32(kRegLfbMemoryConfig, LfbMemoryConfig::kLinearLfbVoodoo3);
  }

  // Make sure VGA timing is enabled & SST_VGA0_EXTENSIONS are enabled.
  WriteReg32(kRegVgaInit0, (ReadReg32(kRegVgaInit0) & ~1u) | (1u << 6));

  // Wake up the VGA subsystem (0x3C3) so subsequent VGA I/O writes take effect
  // on a cold-booted card whose VGA BIOS never ran.
  WriteIoPort(kVgaWakeupRegister, 0x01, 1);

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
  // SEQ REGISTERS
  // set run mode in the sequencer (not reset)
  //
  // make sure bit 5 == 0 (i.e., screen on)
  //
  WriteIoPort(kVgaSequencerIndexRegister,
              ((rs[17] & static_cast<uint16_t>(~(1u << 5))) << 8) | 0x1, 2);
  WriteIoPort(kVgaSequencerIndexRegister, (0x3 << 8) | 0x0, 2);

  //
  // turn off VGA's screen refresh, as this function only sets extended
  // video modes, and the VGA screen refresh eats up performance
  // (10% difference in screen to screen blits!).
  //
  WriteReg32(kRegVgaInit0, ReadReg32(kRegVgaInit0) | (1u << 12));

  //
  // Make sure attribute index register is initialized
  //
  (void)ReadIoPort(kVgaInputStatus1Register, 1); // return value not used

  for (uint32_t i = 0; i <= 19; i++) {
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
  for (uint16_t i = 0; i <= 0x1ff; i++) {
    WriteReg32(kRegDacAddr, i); // assumes CLUT Invert Address,
    // miscInit1[0], is set
    ReadReg32(kRegDacAddr);
    uint16_t j = i & 0xff;
#ifdef H3_A0
    WriteReg32(kRegDacData, ~((j << 16) | (j << 8) | j));
#else  // #ifdef H3_A0
    WriteReg32(kRegDacData, (j << 16) | (j << 8) | j);
#endif // #ifdef H3_A0
    ReadReg32(kRegDacData);
  }

  WriteReg32(kRegVidDesktopStartAddr, 0);
  WriteReg32(kRegVidDesktopOverlayStride, xRes * 4);
  WriteReg32(kRegVidPixelBufThold, VidPixelBufThold::kDefault);

  uint32_t vidProcCfg =
      VidProcCfg::VideoProcessorOn |         // Turn VGA out on
      VidProcCfg::DesktopSurfaceEnabled |    // Desktop mode
      VidProcCfg::DesktopClutBypassEnabled | // Bypass the CLUT
      VidProcCfg::DesktopPixelFormat32Bit;   // 32-bit RGB

  if (rs[20]) {
    vidProcCfg |= VidProcCfg::Video2xModeEnabled;
  }
  if (scanlinedouble) {
    vidProcCfg |= VidProcCfg::HalfModeEnabled;
  }
  WriteReg32(kRegVidProcCfg, vidProcCfg);

  return STATUS_SUCCESS; /* success! */
}

void IndirectDeviceContext::DisableVideoOutput() {
  if (IsExclusivePaused()) {
    return;
  }

  // Disable the desktop surface.
  WriteReg32(kRegVidProcCfg,
             ReadReg32(kRegVidProcCfg) & ~VidProcCfg::DesktopSurfaceEnabled);
}

void IndirectDeviceContext::CreateMonitor(uint32_t index) {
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

  // Create a container ID
  CoCreateGuid(&MonitorInfo.MonitorContainerId);

  IDARG_IN_MONITORCREATE MonitorCreate = {};
  MonitorCreate.ObjectAttributes = &Attr;
  MonitorCreate.pMonitorInfo = &MonitorInfo;

  // Create a monitor object with the specified monitor descriptor
  IDARG_OUT_MONITORCREATE MonitorCreateOut;
  NTSTATUS status =
      IddCxMonitorCreate(m_Adapter, &MonitorCreate, &MonitorCreateOut);
  if (NT_SUCCESS(status)) {
    m_Monitor = MonitorCreateOut.MonitorObject;

    // Associate the monitor with this device context
    auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(
        MonitorCreateOut.MonitorObject);
    pContext->pContext = this;

    // Tell the OS that the monitor has been plugged in
    IDARG_OUT_MONITORARRIVAL ArrivalOut;
    status = IddCxMonitorArrival(m_Monitor, &ArrivalOut);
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
    m_ProcessingThread = std::make_unique<SwapChainProcessor>(
        SwapChain, Device, NewFrameEvent, this);
  }
}

void IndirectDeviceContext::UnassignSwapChain() {
  // Stop processing the last swap-chain
  m_ProcessingThread.reset();
}

void IndirectDeviceContext::RestoreVideoMode() {
  if (m_ActiveWidth == 0 || m_ActiveHeight == 0 || m_ActiveRefresh == 0) {
    return;
  }
  // Clean up Glide's 3D/tiled state (in case a game crashed without
  // hwcRestoreVideo)
  WriteReg32(kRegCmdFifo0BaseSize, 0);
  SetVideoMode(m_ActiveWidth, m_ActiveHeight, m_ActiveRefresh);
}

void IndirectDeviceContext::WaitFor2DIdle() {
  uint32_t safetyCounter = 1000000;
  while (ReadReg32(kReg2dStatus) & (Status2d::Busy | Status2d::GuiBusy)) {
    YieldProcessor();
    safetyCounter--;
    if (safetyCounter == 0) {
      break;
    }
  }
}

void IndirectDeviceContext::BitBlt2D(
  int32_t srcX, 
  int32_t srcY, 
  int32_t dstX, 
  int32_t dstY, 
  int32_t width, 
  int32_t height, 
  uint32_t screenWidth, 
  uint32_t screenHeight) {

    if (m_Mmio == nullptr || width <= 0 || height <= 0) {
      return;
    }

    // Flush write-combined LFB writes first so taht all previous memcpy
    // to m_Lfb have arrived in VRAM.
    MemoryBarrier();

    // Wait for the 2D engine to be idle.
    WaitFor2DIdle();

    uint32_t dirFlags = 0;
    if (dstY > srcY) {
      // moving down, so start copying from the bottom.
      dirFlags |= Command2d::YDir;
      srcY += height - 1;
      dstY += height - 1;
    }
    if (dstX > srcX) {
      // moving right, so start copying from the right.
      dirFlags |= Command2d::XDir;
      srcX += width - 1;
      dstX += width - 1;
    }

    const uint32_t format = Format2d::PixFmt32Bpp | ((screenWidth * 4) & Format2d::LinearStrideMask);
    // Clip at the screen boundaries.
    WriteReg32(kReg2dClip0Min,    0);
    WriteReg32(kReg2dClip0Max,    (screenHeight << 16) | screenWidth);

    WriteReg32(kReg2dCommandEx,   0);
    WriteReg32(kReg2dSrcBaseAddr, 0);
    WriteReg32(kReg2dDstBaseAddr, 0);
    WriteReg32(kReg2dSrcFormat,   format);
    WriteReg32(kReg2dDstFormat,   format);
    WriteReg32(kReg2dSrcXY,       ((static_cast<uint32_t>(srcY) & 0x1FFFu) << 16) |
                                  (static_cast<uint32_t>(srcX) & 0x1FFFu));
    WriteReg32(kReg2dDstXY,       ((static_cast<uint32_t>(dstY) & 0x1FFFu) << 16) |
                                  (static_cast<uint32_t>(dstX) & 0x1FFFu));
    WriteReg32(kReg2dDstSize,     ((static_cast<uint32_t>(height) & 0x1FFFu) << 16) |
                                  (static_cast<uint32_t>(width) & 0x1FFFu));
    WriteReg32(kReg2dCommand,     Command2d::RopSrcCopy | dirFlags | Command2d::Blt | Command2d::Go);
}


bool IndirectDeviceContext::IsNapalm() const {
  return m_DeviceInfo.DeviceId == 0x0009 || m_DeviceInfo.DeviceId == 0x000B;
}

DWORD CALLBACK IndirectDeviceContext::WatchThreadProc(LPVOID Argument) {
  reinterpret_cast<IndirectDeviceContext *>(Argument)->RunWatchLoop();
  return 0;
}

void IndirectDeviceContext::RunWatchLoop() {
  UINT32 lastSeenGen = UINT32_MAX; // Force immediate initial state query
  while (!m_WatchStop.load(std::memory_order_acquire)) {
    VOODOO_WATCH_EXCLUSIVE_REQUEST req{.LastSeenGeneration = lastSeenGen};
    VOODOO_WATCH_EXCLUSIVE_RESPONSE resp{};
    DWORD bytesReturned = 0;

    BOOL ok = DeviceIoControl(m_hWatch, IOCTL_VOODOO_WATCH_EXCLUSIVE, &req,
                              sizeof(req), &resp, sizeof(resp), &bytesReturned,
                              nullptr);
    if (!ok || bytesReturned != sizeof(resp)) {
      break; // Canceled by CloseVoodooDevice() or device removed
    }

    lastSeenGen = resp.Generation;
    if (resp.IsExclusive) {
      // An other app owns the card, so we need to pause drawing the 2D desktop.
      m_ExclusivePaused.store(true, std::memory_order_release);
    } else {
      // The other app has released the card, so we can resume drawing the 2D
      // desktop.
      bool wasPaused =
          m_ExclusivePaused.exchange(false, std::memory_order_acq_rel);
      if (wasPaused) {
        m_NeedsRestore.store(true, std::memory_order_release);
      }
    }
  }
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
  auto *pContext = WdfObjectGet_IndirectDeviceContextWrapper(AdapterObject);
  for (uint32_t i = 0; i < pInArgs->PathCount; ++i) {
    const IDDCX_PATH &path = pInArgs->pPaths[i];
    if (path.Flags & IDDCX_PATH_FLAGS_ACTIVE) {
      auto &sig = path.TargetVideoSignalInfo;
      auto width = sig.activeSize.cx;
      auto height = sig.activeSize.cy;
      auto refresh = 60;

      if ((sig.vSyncFreq.Denominator != 0)) {
        refresh = sig.vSyncFreq.Numerator / sig.vSyncFreq.Denominator;
      }
      pContext->pContext->SetVideoMode(width, height, refresh);
    } else {
      pContext->pContext->DisableVideoOutput();
    }
  }
  return STATUS_SUCCESS;
}

_Use_decl_annotations_ NTSTATUS VoodooIddEvtParseMonitorDescription(
    const IDARG_IN_PARSEMONITORDESCRIPTION *pInArgs,
    IDARG_OUT_PARSEMONITORDESCRIPTION *pOutArgs) {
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
    for (DWORD modeIndex = 0;
         modeIndex < ARRAYSIZE(IndirectDeviceContext::s_KnownMonitorModes);
         modeIndex++) {
      pInArgs->pMonitorModes[modeIndex].Size = sizeof(IDDCX_MONITOR_MODE);
      pInArgs->pMonitorModes[modeIndex].Origin =
          IDDCX_MONITOR_MODE_ORIGIN_MONITORDESCRIPTOR;
      pInArgs->pMonitorModes[modeIndex].MonitorVideoSignalInfo =
          IndirectDeviceContext::s_KnownMonitorModes[modeIndex];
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

  return STATUS_NOT_IMPLEMENTED;
}

/// <summary>
/// Creates a target mode from the fundamental mode attributes.
/// </summary>
void CreateTargetMode(DISPLAYCONFIG_VIDEO_SIGNAL_INFO &Mode, uint32_t Width,
                      uint32_t Height, uint32_t VSync) {
  Mode.totalSize.cx = Mode.activeSize.cx = Width;
  Mode.totalSize.cy = Mode.activeSize.cy = Height;
  Mode.AdditionalSignalInfo.vSyncFreqDivider = 1;
  Mode.AdditionalSignalInfo.videoStandard = 255;
  Mode.vSyncFreq.Numerator = VSync;
  Mode.vSyncFreq.Denominator = Mode.hSyncFreq.Denominator = 1;
  Mode.hSyncFreq.Numerator = VSync * Height;
  Mode.scanLineOrdering = DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE;
  Mode.pixelRate = static_cast<UINT64>(VSync) * static_cast<UINT64>(Width) *
                   static_cast<UINT64>(Height);
}

void CreateTargetMode(IDDCX_TARGET_MODE &Mode, uint32_t Width, uint32_t Height,
                      uint32_t VSync) {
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

  if (pInArgs->TargetModeBufferInputCount == 0) {
    return STATUS_SUCCESS;
  }

  if (pInArgs->TargetModeBufferInputCount < TargetModes.size()) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  std::copy(TargetModes.begin(), TargetModes.end(), pInArgs->pTargetModes);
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