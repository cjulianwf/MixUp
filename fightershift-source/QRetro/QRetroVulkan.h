#ifndef QRETRO_VULKAN_H
#define QRETRO_VULKAN_H

#if QRETRO_HAVE_VULKAN

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif

#include <vector>

#include <QImage>
#include <QLibrary>
#include <QMutex>
#include <QSize>
#include <QSurface>
#include <QVulkanInstance>

#include <libretro.h>
#include "libretro_vulkan.h"

class QRetro;

/* Vulkan entry points QRetroVulkan uses, resolved at runtime from the loader so
 * nothing links against libvulkan. Global ones need no instance; instance ones
 * come from vkGetInstanceProcAddr, device ones from vkGetDeviceProcAddr. */
#define QRETRO_VK_GLOBAL_FUNCS(X)                                                                  \
  X(vkCreateInstance)                                                                              \
  X(vkEnumerateInstanceExtensionProperties)

#define QRETRO_VK_INSTANCE_FUNCS(X)                                                                \
  X(vkDestroyInstance)                                                                             \
  X(vkEnumeratePhysicalDevices)                                                                    \
  X(vkGetPhysicalDeviceProperties)                                                                 \
  X(vkGetPhysicalDeviceQueueFamilyProperties)                                                      \
  X(vkGetPhysicalDeviceMemoryProperties)                                                           \
  X(vkGetPhysicalDeviceFormatProperties)                                                           \
  X(vkGetPhysicalDeviceSurfaceSupportKHR)                                                          \
  X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)                                                     \
  X(vkGetPhysicalDeviceSurfaceFormatsKHR)                                                          \
  X(vkGetPhysicalDeviceSurfacePresentModesKHR)                                                     \
  X(vkEnumerateDeviceExtensionProperties)                                                          \
  X(vkCreateDevice)                                                                                \
  X(vkGetDeviceProcAddr)

#define QRETRO_VK_DEVICE_FUNCS(X)                                                                  \
  X(vkDestroyDevice)                                                                               \
  X(vkGetDeviceQueue)                                                                              \
  X(vkDeviceWaitIdle)                                                                              \
  X(vkCreateSwapchainKHR)                                                                          \
  X(vkDestroySwapchainKHR)                                                                         \
  X(vkGetSwapchainImagesKHR)                                                                       \
  X(vkAcquireNextImageKHR)                                                                         \
  X(vkQueuePresentKHR)                                                                             \
  X(vkQueueSubmit)                                                                                 \
  X(vkCreateCommandPool)                                                                           \
  X(vkDestroyCommandPool)                                                                          \
  X(vkResetCommandPool)                                                                            \
  X(vkAllocateCommandBuffers)                                                                      \
  X(vkBeginCommandBuffer)                                                                          \
  X(vkEndCommandBuffer)                                                                            \
  X(vkCmdPipelineBarrier)                                                                          \
  X(vkCmdBlitImage)                                                                                \
  X(vkCmdClearColorImage)                                                                          \
  X(vkCmdCopyImageToBuffer)                                                                        \
  X(vkCreateFence)                                                                                 \
  X(vkDestroyFence)                                                                                \
  X(vkWaitForFences)                                                                               \
  X(vkResetFences)                                                                                 \
  X(vkCreateSemaphore)                                                                             \
  X(vkDestroySemaphore)                                                                            \
  X(vkCreateBuffer)                                                                                \
  X(vkDestroyBuffer)                                                                               \
  X(vkGetBufferMemoryRequirements)                                                                 \
  X(vkAllocateMemory)                                                                              \
  X(vkFreeMemory)                                                                                  \
  X(vkBindBufferMemory)                                                                            \
  X(vkMapMemory)                                                                                   \
  X(vkUnmapMemory)                                                                                 \
  X(vkInvalidateMappedMemoryRanges)                                                                \
  X(vkFlushMappedMemoryRanges)                                                                     \
  X(vkCreateImage)                                                                                 \
  X(vkDestroyImage)                                                                                \
  X(vkGetImageMemoryRequirements)                                                                  \
  X(vkBindImageMemory)                                                                             \
  X(vkCmdCopyBufferToImage)

/**
 * The Vulkan side of a QRetro window: negotiates a context with the core
 * (RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE, v1 and v2),
 * hands the core a retro_hw_render_interface_vulkan, and presents the image
 * the core passes to set_image by blitting it into a swapchain on the window.
 *
 * It also serves software cores: presentSoftware() uploads a frame from system
 * memory into an image and presents it the same way.
 *
 * Threading: everything runs on the timing thread except attachWindow() and
 * detachWindow(), which touch the QWindow and so run on the GUI thread.
 */
class QRetroVulkan
{
public:
  explicit QRetroVulkan(QRetro *retro);
  ~QRetroVulkan(void);

  /** The highest negotiation interface version understood here. */
  static constexpr unsigned negotiationVersion(void)
  {
    return RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN_VERSION;
  }

  /** Stores the core's negotiation interface; called from the environment. */
  bool setNegotiationInterface(const retro_hw_render_context_negotiation_interface *iface);

  /**
   * Creates the instance, moves the window onto a Vulkan surface, creates the
   * device and swapchain. Called on the timing thread after retro_load_game and
   * before context_reset. On failure, everything made so far is left for
   * destroyDevice() and detachWindow() to free.
   */
  bool createContext(void);

  /** Whether createContext() succeeded and the device has not been destroyed. */
  bool active(void) const { return m_Device != VK_NULL_HANDLE; }

  /** The interface returned by RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE. */
  const retro_hw_render_interface_vulkan *renderInterface(void) const
  {
    return active() ? &m_Interface : nullptr;
  }

  /** Waits for the current sync index to be free; call before retro_run. */
  void beginFrame(void);

  /**
   * Handles a video refresh: submits the core's work and, when the window can
   * show it, blits the frame into the next swapchain image and presents it.
   * @param data RETRO_HW_FRAME_BUFFER_VALID for a new frame, NULL for a dupe.
   * @param grab Also read the presented image back and return it in @p grabbed.
   * @return Whether an image was presented, which paced the caller to vsync.
   */
  bool present(const void *data, unsigned width, unsigned height, bool grab, QImage *grabbed);

  /**
   * Handles a video refresh from a core rendering in system memory: uploads
   * the frame and presents it like present() does.
   * @param data The frame, or NULL for a dupe of the last one.
   */
  bool presentSoftware(const void *data, unsigned width, unsigned height, unsigned pitch,
    QImage::Format format, bool grab, QImage *grabbed);

  /** Blocks until the GPU is idle; call before the core's context_destroy. */
  void waitIdle(void);

  /**
   * Frees the device, the swapchain and everything made with them, after
   * calling the core's destroy_device. Safe to call more than once.
   */
  void destroyDevice(void);

  /**
   * Returns the window to the surface type it had before attachWindow() and
   * destroys the instance. GUI thread only, after destroyDevice().
   * @param recreate Recreate the platform window (and show it if it was shown).
   */
  void detachWindow(bool recreate);

private:
  struct Slot
  {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    bool submitted = false;

    /* Staging for software frames, mapped for as long as it lives */
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory staging_memory = VK_NULL_HANDLE;
    VkDeviceSize staging_size = 0;
    void *staging_map = nullptr;
    bool staging_coherent = true;
  };

  /** Frames that can be in flight at once; get_sync_index_mask reports these. */
  static constexpr unsigned SlotCount = 2;

  bool loadLoader(void);
  bool createInstance(void);
  bool attachWindow(void);
  VkPhysicalDevice choosePhysicalDevice(uint32_t *family);
  bool createDevice(void);
  bool createDefaultDevice(VkPhysicalDevice gpu, uint32_t family);
  bool createFrameResources(void);
  bool createSwapchain(const QSize &size);
  void destroySwapchain(void);
  uint32_t findMemoryType(uint32_t bits, VkMemoryPropertyFlags flags);
  bool ensureUpload(Slot &slot, unsigned width, unsigned height);
  void destroyUpload(void);
  void waitSlot(Slot &slot);
  VkPresentModeKHR desiredPresentMode(void) const;
  void log(retro_log_level level, const QString &msg) const;

  QStringList requiredInstanceExtensions(void);
  VkInstance createInstanceWithExtensions(const VkInstanceCreateInfo *info);
  VkDevice createDeviceWithExtensions(VkPhysicalDevice gpu, const VkDeviceCreateInfo *info);

  /* Callbacks handed to the core */
  static VkInstance createInstanceWrapper(void *opaque, const VkInstanceCreateInfo *info);
  static VkDevice createDeviceWrapper(
    VkPhysicalDevice gpu, void *opaque, const VkDeviceCreateInfo *info);
  static void ifSetImage(void *handle, const retro_vulkan_image *image, uint32_t num_semaphores,
    const VkSemaphore *semaphores, uint32_t src_queue_family);
  static uint32_t ifGetSyncIndex(void *handle);
  static uint32_t ifGetSyncIndexMask(void *handle);
  static void ifSetCommandBuffers(void *handle, uint32_t num_cmd, const VkCommandBuffer *cmd);
  static void ifWaitSyncIndex(void *handle);
  static void ifLockQueue(void *handle);
  static void ifUnlockQueue(void *handle);
  static void ifSetSignalSemaphore(void *handle, VkSemaphore semaphore);

  QRetro *m_Retro;

  /* Loader and function pointers */
  QLibrary m_Loader;
  PFN_vkGetInstanceProcAddr m_GetInstanceProcAddr = nullptr;
#define QRETRO_VK_DECLARE(name) PFN_##name m_##name = nullptr;
  QRETRO_VK_GLOBAL_FUNCS(QRETRO_VK_DECLARE)
  QRETRO_VK_INSTANCE_FUNCS(QRETRO_VK_DECLARE)
  QRETRO_VK_DEVICE_FUNCS(QRETRO_VK_DECLARE)
#undef QRETRO_VK_DECLARE

  /* Negotiation */
  const retro_hw_render_context_negotiation_interface_vulkan *m_Negotiation = nullptr;
  bool m_CoreCreatedInstance = false;
  bool m_CoreCreatedDevice = false;
  VkApplicationInfo m_DefaultAppInfo = {};

  /* Context */
  VkInstance m_Instance = VK_NULL_HANDLE;
  QVulkanInstance m_QtInstance;
  VkSurfaceKHR m_Surface = VK_NULL_HANDLE;
  VkPhysicalDevice m_Gpu = VK_NULL_HANDLE;
  VkDevice m_Device = VK_NULL_HANDLE;
  VkQueue m_Queue = VK_NULL_HANDLE;
  uint32_t m_QueueFamily = 0;
  VkQueue m_PresentQueue = VK_NULL_HANDLE;
  uint32_t m_PresentFamily = 0;
  QMutex m_QueueMutex;
  retro_hw_render_interface_vulkan m_Interface = {};

  /* Window state saved by attachWindow() */
  bool m_WindowAttached = false;
  QSurface::SurfaceType m_PrevSurfaceType = QSurface::RasterSurface;

  /* Swapchain */
  VkSwapchainKHR m_Swapchain = VK_NULL_HANDLE;
  VkFormat m_SwapchainFormat = VK_FORMAT_UNDEFINED;
  VkExtent2D m_SwapchainExtent = { 0, 0 };
  VkPresentModeKHR m_PresentMode = VK_PRESENT_MODE_FIFO_KHR;
  bool m_SwapchainCanBlit = false;
  bool m_SwapchainCanRead = false;
  bool m_SwapchainDirty = false;
  QSize m_SwapchainRequest;
  bool m_SwapchainVsync = true;
  bool m_SwapchainLowLatency = true;
  std::vector<VkImage> m_SwapchainImages;
  std::vector<VkSemaphore> m_RenderDone;

  /* Per-frame state */
  Slot m_Slots[SlotCount];
  unsigned m_SlotIndex = 0;

  /* What the core handed over since the last video refresh */
  retro_vulkan_image m_Image = {};
  bool m_ImageSet = false;
  uint32_t m_ImageQueueFamily = VK_QUEUE_FAMILY_IGNORED;
  std::vector<VkSemaphore> m_WaitSemaphores;
  std::vector<VkCommandBuffer> m_CoreCommands;
  VkSemaphore m_SignalSemaphore = VK_NULL_HANDLE;

  /* Software frames: the image they are uploaded into, and the copy pending
   * for the next present() to record */
  VkImage m_UploadImage = VK_NULL_HANDLE;
  VkDeviceMemory m_UploadMemory = VK_NULL_HANDLE;
  VkExtent2D m_UploadExtent = { 0, 0 };
  bool m_UploadPending = false;
  VkExtent2D m_UploadCopy = { 0, 0 };

  /* The last presented image, kept to redraw dupes */
  retro_vulkan_image m_LastImage = {};
  bool m_HaveLastImage = false;
  uint32_t m_LastQueueFamily = VK_QUEUE_FAMILY_IGNORED;
  unsigned m_LastWidth = 0;
  unsigned m_LastHeight = 0;
};

#endif

#endif
