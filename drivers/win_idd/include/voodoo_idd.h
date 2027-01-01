#ifndef VOODOO_IDD_H
#define VOODOO_IDD_H

// clang-format off
#define NOMINMAX
#include <windows.h>
#include <bugcodes.h>
#include <wudfwdm.h>
#include <wdf.h>
#include <iddcx.h>
#include <dxgi1_5.h>
#include <d3d11_2.h>
#include <avrt.h>
#include <wrl.h>
#include <cfgmgr32.h>
// clang-format on

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "voodoo_ioctrl.h"

namespace Microsoft {
namespace WRL {
namespace Wrappers {
// Adds a wrapper for thread handles to the existing set of WRL handle wrapper
// classes
typedef HandleT<HandleTraits::HANDLENullTraits> Thread;
} // namespace Wrappers
} // namespace WRL
} // namespace Microsoft

namespace VoodooIdd {

/// <summary>
/// Manages the creation and lifetime of a Direct3D render device.
/// </summary>
struct Direct3DDevice {
  Direct3DDevice(LUID AdapterLuid);
  Direct3DDevice();
  HRESULT Init();

  LUID AdapterLuid;
  Microsoft::WRL::ComPtr<IDXGIFactory5> DxgiFactory;
  Microsoft::WRL::ComPtr<IDXGIAdapter1> Adapter;
  Microsoft::WRL::ComPtr<ID3D11Device> Device;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> DeviceContext;
};

// forward declaration of the IndirectDeviceContext class
class IndirectDeviceContext;

/// <summary>
/// Manages a thread that consumes buffers from an indirect display swap-chain
/// object.
/// </summary>
class SwapChainProcessor {
public:
  /// <summary>
  /// Initializes a new instance of the SwapChainProcessor class.
  /// </summary>
  /// <param name="hSwapChain">The swap chain object to process.</param>
  /// <param name="Device">The Direct3D device to use.</param>
  /// <param name="NewFrameEvent">The event to signal when a new frame is
  /// available.</param> <param name="Lfb">The Voodoo's Local Frame Buffer
  /// (LFB).</param> <param name="LfbSize">The size of the LFB.</param>
  SwapChainProcessor(IDDCX_SWAPCHAIN hSwapChain,
                     std::shared_ptr<Direct3DDevice> Device,
                     HANDLE NewFrameEvent,
                     IndirectDeviceContext *deviceContext);
  ~SwapChainProcessor();

private:
  static DWORD CALLBACK RunThread(LPVOID Argument);

  void Run();
  void RunCore();

  IDDCX_SWAPCHAIN m_hSwapChain;
  std::shared_ptr<Direct3DDevice> m_Device{nullptr};
  HANDLE m_hAvailableBufferEvent{INVALID_HANDLE_VALUE};

  // To copy the window content from the video RAM to CPU memory.
  Microsoft::WRL::ComPtr<ID3D11Texture2D> m_StagingTex{nullptr};
  uint32_t m_StagingWidth{0};
  uint32_t m_StagingHeight{0};

  /// The pointer to the IndirectDeviceContext object.
  IndirectDeviceContext *m_DeviceContext{nullptr};

  /// The thread handle for the swap chain processor.
  Microsoft::WRL::Wrappers::Thread m_hThread{};

  /// The event handle for the terminate event.
  Microsoft::WRL::Wrappers::Event m_hTerminateEvent{};
};

/// <summary>
/// Provides a sample implementation of an indirect display driver.
/// </summary>
class IndirectDeviceContext {
public:
  IndirectDeviceContext(_In_ WDFDEVICE WdfDevice);
  virtual ~IndirectDeviceContext();

  void InitAdapter();
  void FinishInit();

  CONFIGRET OpenVoodooDevice();
  void CloseVoodooDevice();

  /// Writes a 32-bit value to a BAR0 MM I/O register.
  void WriteReg32(uint32_t offset, uint32_t value);

  /// Reads a 32-bit value from a BAR0 MM I/O register.
  uint32_t ReadReg32(uint32_t offset);

  /// Writes a value to a BAR2 I/O port (legacy VGA I/O).
  void WriteIoPort(uint32_t offset, uint32_t val, uint32_t len);

  /// Reads a value from a BAR2 I/O port (legacy VGA I/O).
  uint32_t ReadIoPort(uint32_t offset, uint32_t len);

  /**
   * Programs the Voodoo timing registers (CRTC, SEQ, ATTR, pllCtrl0, dacMode).
   * @param xRes The width of the video mode.
   * @param yRes The height of the video mode.
   * @param refresh The refresh rate of the video mode.
   * @return STATUS_SUCCESS if the video mode was set successfully, otherwise an
   * error code.
   */
  NTSTATUS SetVideoMode(uint32_t xRes, uint32_t yRes, uint32_t refresh);

  void DisableVideoOutput();

  void CreateMonitor(uint32_t index);

  void AssignSwapChain(IDDCX_SWAPCHAIN SwapChain, LUID RenderAdapter,
                       HANDLE NewFrameEvent);
  void UnassignSwapChain();

  bool IsInitialized() const { return m_Adapter != nullptr; }

  // For handling exclusive ownership of the video card (e.g. Glide games)

  /// Check if the IDD driver is paused due to another application owning the
  /// hardware.
  bool IsExclusivePaused() const {
    return m_ExclusivePaused.load(std::memory_order_acquire);
  }

  /// Check if the consume counter needs to be restored.
  bool ConsumeNeedsRestore() {
    return m_NeedsRestore.exchange(false, std::memory_order_acq_rel);
  }

  /// Restore the video mode (resolution, refresh rate) after re-owning the
  /// hardware.
  void RequestVideoModeRestore() {
    m_NeedsRestore.store(true, std::memory_order_release);
  }
  void RestoreVideoMode();

  /// Get the frame buffer pointer.
  uint8_t *GetLfb() const { return m_Lfb; }

  /// Get the frame buffer size.
  uint64_t GetLfbSize() const { return m_DeviceInfo.MemBarLength[1]; }


  /// Waits for the 2D engine to be idle.
  void WaitFor2DIdle();

  /// Copies a 2D rectangle in the frame buffer using hardware acceleration.
  void BitBlt2D(
    int32_t srcX, 
    int32_t srcY, 
    int32_t dstX, 
    int32_t dstY, 
    int32_t width, 
    int32_t height, 
    uint32_t screenWidth, 
    uint32_t screenHeight);

  bool IsNapalm() const;

protected:
  /// The hardware handle to the Voodoo device.
  HANDLE m_hVoodoo{INVALID_HANDLE_VALUE};

  /// The device information.
  VOODOO_DEVICE_INFO m_DeviceInfo{};

  /// The pointer to the MM I/O registers mapped to user space.
  volatile uint32_t *m_Mmio{nullptr};

  /// The frame buffer memory mapped to user space.
  uint8_t *m_Lfb{nullptr};

  WDFDEVICE m_WdfDevice{nullptr};
  IDDCX_ADAPTER m_Adapter{nullptr};
  IDDCX_MONITOR m_Monitor{nullptr};

  std::unique_ptr<SwapChainProcessor> m_ProcessingThread;

  /// A watcher thread to monitor the exclusive ownership of the video card.
  static DWORD CALLBACK WatchThreadProc(LPVOID Argument);
  void RunWatchLoop();

  /// A separate handle for I/O requests to the kernel driver. This one is
  /// blocking (queued), so in order to not lock other I/O requests, we use
  /// a separate watch handle.
  HANDLE m_hWatch{INVALID_HANDLE_VALUE};

  /// The thread watching for a change of exclusive ownership.
  Microsoft::WRL::Wrappers::Thread m_hWatchThread{};

  std::atomic<bool> m_WatchStop{false};
  std::atomic<bool> m_ExclusivePaused{false};
  std::atomic<bool> m_NeedsRestore{false};

  /// The active video mode. Remembered to be able to restore it after a game
  /// stops.
  uint32_t m_ActiveWidth{0};
  uint32_t m_ActiveHeight{0};
  uint32_t m_ActiveRefresh{0};

public:
  static const DISPLAYCONFIG_VIDEO_SIGNAL_INFO s_KnownMonitorModes[];
  static const BYTE s_KnownMonitorEdid[];
};
} // namespace VoodooIdd

#endif