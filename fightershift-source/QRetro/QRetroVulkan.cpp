#include "QRetroVulkan.h"

#if QRETRO_HAVE_VULKAN

#include <algorithm>
#include <cmath>
#include <cstring>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QMutexLocker>
#include <QThread>
#if QRETRO_HAVE_OPENGL
#include <QOpenGLContext>
#endif

#include "QRetro.h"
#include "QRetroCommon.h"

/* Converts a VkResult into something worth logging */
static QString vk_result(VkResult res)
{
  return QString("VkResult %1").arg(static_cast<int>(res));
}

/* Clips one axis of a blit so the destination stays inside [0, limit],
 * moving the source edge by the same proportion. */
static void vk_clip_axis(double &s0, double &s1, double &d0, double &d1, double limit)
{
  const double scale = (d1 != d0) ? (s1 - s0) / (d1 - d0) : 0.0;

  if (d0 < 0.0)
  {
    s0 += (0.0 - d0) * scale;
    d0 = 0.0;
  }
  if (d1 > limit)
  {
    s1 -= (d1 - limit) * scale;
    d1 = limit;
  }
}

QRetroVulkan::QRetroVulkan(QRetro *retro)
  : m_Retro(retro)
{
}

QRetroVulkan::~QRetroVulkan(void)
{
  destroyDevice();
  /* The instance outlives the device only until the window lets go of its
   * surface; detachWindow() should already have run. */
  if (m_Instance && m_vkDestroyInstance && !m_WindowAttached)
  {
    m_vkDestroyInstance(m_Instance, nullptr);
    m_Instance = VK_NULL_HANDLE;
  }
}

void QRetroVulkan::log(retro_log_level level, const QString &msg) const
{
  m_Retro->pushCoreLog(level, QString("[Vulkan] %1").arg(msg));
}

bool QRetroVulkan::setNegotiationInterface(
  const retro_hw_render_context_negotiation_interface *iface)
{
  if (!iface || iface->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN)
    return false;

  m_Negotiation =
    reinterpret_cast<const retro_hw_render_context_negotiation_interface_vulkan *>(iface);
  log(RETRO_LOG_INFO,
    QString("Core provided negotiation interface v%1.").arg(m_Negotiation->interface_version));

  return true;
}

/*
================================================================================
  Context creation
================================================================================
*/

bool QRetroVulkan::loadLoader(void)
{
  if (m_GetInstanceProcAddr)
    return true;

#if defined(_WIN32)
  m_Loader.setFileName("vulkan-1");
#elif defined(__APPLE__)
  m_Loader.setFileName("libvulkan.1.dylib");
#else
  m_Loader.setFileNameAndVersion("vulkan", 1);
#endif

  if (!m_Loader.load())
  {
    log(
      RETRO_LOG_ERROR, QString("Could not load the Vulkan loader: %1").arg(m_Loader.errorString()));
    return false;
  }

  m_GetInstanceProcAddr =
    reinterpret_cast<PFN_vkGetInstanceProcAddr>(m_Loader.resolve("vkGetInstanceProcAddr"));
  if (!m_GetInstanceProcAddr)
  {
    log(RETRO_LOG_ERROR, "The Vulkan loader does not export vkGetInstanceProcAddr.");
    return false;
  }

#define QRETRO_VK_LOAD(name)                                                                       \
  m_##name = reinterpret_cast<PFN_##name>(m_GetInstanceProcAddr(VK_NULL_HANDLE, #name));
  QRETRO_VK_GLOBAL_FUNCS(QRETRO_VK_LOAD)
#undef QRETRO_VK_LOAD

  return m_vkCreateInstance && m_vkEnumerateInstanceExtensionProperties;
}

QStringList QRetroVulkan::requiredInstanceExtensions(void)
{
  QStringList wanted = { VK_KHR_SURFACE_EXTENSION_NAME };
  QStringList result;
  const QString platform = QGuiApplication::platformName();
  uint32_t count = 0;
  std::vector<VkExtensionProperties> props;

  /* The extension Qt's platform plugin calls to make a surface for the window */
  if (platform.startsWith("xcb"))
    wanted << "VK_KHR_xcb_surface";
  else if (platform.startsWith("wayland"))
    wanted << "VK_KHR_wayland_surface";
  else if (platform.startsWith("windows"))
    wanted << "VK_KHR_win32_surface";
  else if (platform.startsWith("cocoa"))
    wanted << "VK_EXT_metal_surface" << "VK_MVK_macos_surface";
  else if (platform.startsWith("android"))
    wanted << "VK_KHR_android_surface";

  /* MoltenVK only enumerates when portability is enabled */
  wanted << "VK_KHR_portability_enumeration";

  m_vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
  props.resize(count);
  m_vkEnumerateInstanceExtensionProperties(nullptr, &count, props.data());

  for (const auto &want : wanted)
    for (const auto &prop : props)
      if (want == prop.extensionName)
      {
        result << want;
        break;
      }

  return result;
}

VkInstance QRetroVulkan::createInstanceWithExtensions(const VkInstanceCreateInfo *info)
{
  VkInstanceCreateInfo ci = *info;
  std::vector<const char *> exts(
    info->ppEnabledExtensionNames, info->ppEnabledExtensionNames + info->enabledExtensionCount);
  const QStringList required = requiredInstanceExtensions();
  std::vector<QByteArray> storage;
  VkInstance instance = VK_NULL_HANDLE;
  VkResult res;

  storage.reserve(required.size());
  for (const auto &name : required)
  {
    bool present = false;

    for (auto ext : exts)
      if (name == ext)
        present = true;
    if (present)
      continue;
    storage.push_back(name.toUtf8());
    exts.push_back(storage.back().constData());
    if (name == "VK_KHR_portability_enumeration")
      ci.flags |= 0x00000001; /* VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR */
  }

  ci.enabledExtensionCount = static_cast<uint32_t>(exts.size());
  ci.ppEnabledExtensionNames = exts.data();

  res = m_vkCreateInstance(&ci, nullptr, &instance);
  if (res != VK_SUCCESS)
  {
    log(RETRO_LOG_ERROR, QString("vkCreateInstance failed (%1).").arg(vk_result(res)));
    return VK_NULL_HANDLE;
  }

  return instance;
}

VkInstance QRetroVulkan::createInstanceWrapper(void *opaque, const VkInstanceCreateInfo *info)
{
  auto vk = static_cast<QRetroVulkan *>(opaque);

  return (vk && info) ? vk->createInstanceWithExtensions(info) : VK_NULL_HANDLE;
}

bool QRetroVulkan::createInstance(void)
{
  const VkApplicationInfo *app = nullptr;

  m_DefaultAppInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  m_DefaultAppInfo.pApplicationName = "QRetro";
  m_DefaultAppInfo.pEngineName = "QRetro";
  m_DefaultAppInfo.apiVersion = VK_API_VERSION_1_0;

  if (m_Negotiation && m_Negotiation->get_application_info)
    app = m_Negotiation->get_application_info();
  if (!app)
    app = &m_DefaultAppInfo;

  /* v2: the core creates the instance itself, through our wrapper */
  if (m_Negotiation && m_Negotiation->interface_version >= 2 && m_Negotiation->create_instance)
  {
    m_Instance =
      m_Negotiation->create_instance(m_GetInstanceProcAddr, app, createInstanceWrapper, this);
    if (m_Instance)
      m_CoreCreatedInstance = true;
    else
      log(RETRO_LOG_WARN, "Core's create_instance failed; creating a default instance.");
  }

  if (!m_Instance)
  {
    VkInstanceCreateInfo ci = {};

    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = app;
    m_Instance = createInstanceWithExtensions(&ci);
  }

  if (!m_Instance)
    return false;

#define QRETRO_VK_LOAD(name)                                                                       \
  m_##name = reinterpret_cast<PFN_##name>(m_GetInstanceProcAddr(m_Instance, #name));               \
  if (!m_##name)                                                                                   \
  {                                                                                                \
    log(RETRO_LOG_ERROR, "Missing instance function " #name ".");                                  \
    return false;                                                                                  \
  }
  QRETRO_VK_INSTANCE_FUNCS(QRETRO_VK_LOAD)
#undef QRETRO_VK_LOAD

  return true;
}

bool QRetroVulkan::attachWindow(void)
{
  QRetro *w = m_Retro;
  bool was_visible = w->isVisible();

  Q_ASSERT(QThread::currentThread() == qApp->thread());

  /* Adopt our instance so Qt makes the window's surface from it */
  m_QtInstance.setVkInstance(m_Instance);
  if (!m_QtInstance.create())
  {
    log(RETRO_LOG_ERROR, QString("QVulkanInstance could not adopt the instance (%1).")
                           .arg(vk_result(m_QtInstance.errorCode())));
    return false;
  }

  /* A platform window's surface type is fixed when it is created, so the
   * window is recreated as a Vulkan one. */
  m_PrevSurfaceType = w->surfaceType();
  if (w->handle())
  {
#if QRETRO_HAVE_OPENGL
    if (w->m_OpenGlContext && QOpenGLContext::currentContext() == w->m_OpenGlContext)
      w->m_OpenGlContext->doneCurrent();
#endif
    w->destroy();
  }
  w->setSurfaceType(QSurface::VulkanSurface);
  w->setVulkanInstance(&m_QtInstance);
  w->create();
  if (was_visible)
    w->setVisible(true);
  m_WindowAttached = true;

  m_Surface = QVulkanInstance::surfaceForWindow(w);
  if (!m_Surface)
  {
    log(RETRO_LOG_ERROR, "Qt could not create a Vulkan surface for the window.");
    return false;
  }

  return true;
}

void QRetroVulkan::detachWindow(bool recreate)
{
  QRetro *w = m_Retro;

  Q_ASSERT(QThread::currentThread() == qApp->thread());

  if (m_WindowAttached)
  {
    bool was_visible = w->isVisible();

    /* Destroying the platform window also destroys the surface Qt made */
    w->destroy();
    w->setVulkanInstance(nullptr);
    w->setSurfaceType(m_PrevSurfaceType);
    m_Surface = VK_NULL_HANDLE;
    m_WindowAttached = false;

    if (recreate)
    {
      w->create();
      if (was_visible)
        w->setVisible(true);
    }
  }

  /* Adopted instances are not destroyed by QVulkanInstance */
  if (m_QtInstance.isValid())
    m_QtInstance.destroy();
  if (m_Instance && m_vkDestroyInstance)
    m_vkDestroyInstance(m_Instance, nullptr);
  m_Instance = VK_NULL_HANDLE;
  m_CoreCreatedInstance = false;
}

VkPhysicalDevice QRetroVulkan::choosePhysicalDevice(uint32_t *family)
{
  uint32_t count = 0;
  std::vector<VkPhysicalDevice> gpus;
  VkPhysicalDevice best = VK_NULL_HANDLE;
  int best_score = -1;

  m_vkEnumeratePhysicalDevices(m_Instance, &count, nullptr);
  gpus.resize(count);
  m_vkEnumeratePhysicalDevices(m_Instance, &count, gpus.data());

  for (auto gpu : gpus)
  {
    VkPhysicalDeviceProperties props;
    uint32_t qcount = 0;
    std::vector<VkQueueFamilyProperties> queues;
    int score;

    m_vkGetPhysicalDeviceProperties(gpu, &props);
    m_vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qcount, nullptr);
    queues.resize(qcount);
    m_vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qcount, queues.data());

    switch (props.deviceType)
    {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
      score = 3;
      break;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
      score = 2;
      break;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
      score = 1;
      break;
    default:
      score = 0;
    }

    /* Needs one family doing graphics, compute and presenting to our window */
    for (uint32_t i = 0; i < qcount; i++)
    {
      const VkQueueFlags need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
      VkBool32 can_present = VK_FALSE;

      if ((queues[i].queueFlags & need) != need)
        continue;
      m_vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, m_Surface, &can_present);
      if (!can_present)
        continue;
      if (score > best_score)
      {
        best = gpu;
        best_score = score;
        *family = i;
      }
      break;
    }
  }

  if (best)
  {
    VkPhysicalDeviceProperties props;

    m_vkGetPhysicalDeviceProperties(best, &props);
    log(RETRO_LOG_INFO, QString("Using GPU \"%1\".").arg(props.deviceName));
  }

  return best;
}

VkDevice QRetroVulkan::createDeviceWithExtensions(
  VkPhysicalDevice gpu, const VkDeviceCreateInfo *info)
{
  VkDeviceCreateInfo ci = *info;
  std::vector<const char *> exts(
    info->ppEnabledExtensionNames, info->ppEnabledExtensionNames + info->enabledExtensionCount);
  VkDevice device = VK_NULL_HANDLE;
  VkResult res;
  bool has_swapchain = false;

  for (auto ext : exts)
    if (!strcmp(ext, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
      has_swapchain = true;
  if (!has_swapchain)
    exts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);

  ci.enabledExtensionCount = static_cast<uint32_t>(exts.size());
  ci.ppEnabledExtensionNames = exts.data();

  res = m_vkCreateDevice(gpu, &ci, nullptr, &device);
  if (res != VK_SUCCESS)
  {
    log(RETRO_LOG_ERROR, QString("vkCreateDevice failed (%1).").arg(vk_result(res)));
    return VK_NULL_HANDLE;
  }

  return device;
}

VkDevice QRetroVulkan::createDeviceWrapper(
  VkPhysicalDevice gpu, void *opaque, const VkDeviceCreateInfo *info)
{
  auto vk = static_cast<QRetroVulkan *>(opaque);

  return (vk && info) ? vk->createDeviceWithExtensions(gpu, info) : VK_NULL_HANDLE;
}

bool QRetroVulkan::createDefaultDevice(VkPhysicalDevice gpu, uint32_t family)
{
  const float priority = 1.0f;
  VkDeviceQueueCreateInfo qci = {};
  VkDeviceCreateInfo ci = {};

  qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  qci.queueFamilyIndex = family;
  qci.queueCount = 1;
  qci.pQueuePriorities = &priority;

  ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  ci.queueCreateInfoCount = 1;
  ci.pQueueCreateInfos = &qci;

  m_Device = createDeviceWithExtensions(gpu, &ci);
  if (!m_Device)
    return false;

  m_Gpu = gpu;
  m_QueueFamily = family;
  m_PresentFamily = family;

  return true;
}

bool QRetroVulkan::createDevice(void)
{
  retro_vulkan_context ctx = {};
  uint32_t family = 0;
  VkPhysicalDevice gpu = choosePhysicalDevice(&family);
  bool from_core = false;

  if (!gpu)
  {
    log(RETRO_LOG_ERROR, "No GPU can render and present to this window.");
    return false;
  }

  /* v2: create_device2 on our GPU, then on any GPU the core prefers */
  if (m_Negotiation && m_Negotiation->interface_version >= 2 && m_Negotiation->create_device2)
  {
    from_core = m_Negotiation->create_device2(
      &ctx, m_Instance, gpu, m_Surface, m_GetInstanceProcAddr, createDeviceWrapper, this);
    if (!from_core)
    {
      log(RETRO_LOG_WARN, "Core rejected the chosen GPU; letting it pick one.");
      ctx = {};
      from_core = m_Negotiation->create_device2(&ctx, m_Instance, VK_NULL_HANDLE, m_Surface,
        m_GetInstanceProcAddr, createDeviceWrapper, this);
    }
  }
  /* v1 */
  else if (m_Negotiation && m_Negotiation->create_device)
  {
    const char *exts[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkPhysicalDeviceFeatures features = {};

    from_core = m_Negotiation->create_device(
      &ctx, m_Instance, gpu, m_Surface, m_GetInstanceProcAddr, exts, 1, nullptr, 0, &features);
  }

  if (from_core)
  {
    m_CoreCreatedDevice = true;
    m_Gpu = ctx.gpu;
    m_Device = ctx.device;
    m_Queue = ctx.queue;
    m_QueueFamily = ctx.queue_family_index;
    m_PresentQueue = ctx.presentation_queue ? ctx.presentation_queue : ctx.queue;
    m_PresentFamily =
      ctx.presentation_queue ? ctx.presentation_queue_family_index : ctx.queue_family_index;
  }
  else
  {
    if (m_Negotiation && (m_Negotiation->create_device || (m_Negotiation->interface_version >= 2 &&
                                                            m_Negotiation->create_device2)))
      log(RETRO_LOG_WARN, "Core could not create a device; creating a default one.");
    if (!createDefaultDevice(gpu, family))
      return false;
  }

#define QRETRO_VK_LOAD(name)                                                                       \
  m_##name = reinterpret_cast<PFN_##name>(m_vkGetDeviceProcAddr(m_Device, #name));                 \
  if (!m_##name)                                                                                   \
  {                                                                                                \
    log(RETRO_LOG_ERROR, "Missing device function " #name ".");                                    \
    return false;                                                                                  \
  }
  QRETRO_VK_DEVICE_FUNCS(QRETRO_VK_LOAD)
#undef QRETRO_VK_LOAD

  if (!from_core)
  {
    m_vkGetDeviceQueue(m_Device, m_QueueFamily, 0, &m_Queue);
    m_PresentQueue = m_Queue;
  }

  return true;
}

bool QRetroVulkan::createFrameResources(void)
{
  for (auto &slot : m_Slots)
  {
    VkCommandPoolCreateInfo pci = {};
    VkCommandBufferAllocateInfo ai = {};
    VkFenceCreateInfo fci = {};
    VkSemaphoreCreateInfo sci = {};

    pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pci.queueFamilyIndex = m_QueueFamily;
    if (m_vkCreateCommandPool(m_Device, &pci, nullptr, &slot.pool) != VK_SUCCESS)
      return false;

    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = slot.pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (m_vkAllocateCommandBuffers(m_Device, &ai, &slot.cmd) != VK_SUCCESS)
      return false;

    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (m_vkCreateFence(m_Device, &fci, nullptr, &slot.fence) != VK_SUCCESS)
      return false;

    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    if (m_vkCreateSemaphore(m_Device, &sci, nullptr, &slot.acquired) != VK_SUCCESS)
      return false;

    slot.submitted = false;
  }
  m_SlotIndex = 0;

  return true;
}

bool QRetroVulkan::createContext(void)
{
  bool ok = true;

  if (!loadLoader() || !createInstance())
    return false;

  /* The window belongs to the GUI thread */
  if (!m_Retro->runOnGuiThread([this, &ok]() { ok = attachWindow(); }))
    ok = false;
  if (!ok || !createDevice() || !createFrameResources())
    return false;

  createSwapchain(m_Retro->deviceSize());

  m_Interface.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
  m_Interface.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
  m_Interface.handle = this;
  m_Interface.instance = m_Instance;
  m_Interface.gpu = m_Gpu;
  m_Interface.device = m_Device;
  m_Interface.get_device_proc_addr = m_vkGetDeviceProcAddr;
  m_Interface.get_instance_proc_addr = m_GetInstanceProcAddr;
  m_Interface.queue = m_Queue;
  m_Interface.queue_index = m_QueueFamily;
  m_Interface.set_image = ifSetImage;
  m_Interface.get_sync_index = ifGetSyncIndex;
  m_Interface.get_sync_index_mask = ifGetSyncIndexMask;
  m_Interface.set_command_buffers = ifSetCommandBuffers;
  m_Interface.wait_sync_index = ifWaitSyncIndex;
  m_Interface.lock_queue = ifLockQueue;
  m_Interface.unlock_queue = ifUnlockQueue;
  m_Interface.set_signal_semaphore = ifSetSignalSemaphore;

  return true;
}

/*
================================================================================
  Swapchain
================================================================================
*/

VkPresentModeKHR QRetroVulkan::desiredPresentMode(void) const
{
  return (m_Retro->m_FastForwarding || m_Retro->m_TimingMode != QRetro::VSync)
           ? VK_PRESENT_MODE_IMMEDIATE_KHR
           : VK_PRESENT_MODE_FIFO_KHR;
}

bool QRetroVulkan::createSwapchain(const QSize &size)
{
  VkSurfaceCapabilitiesKHR caps;
  uint32_t count = 0;
  std::vector<VkSurfaceFormatKHR> formats;
  std::vector<VkPresentModeKHR> modes;
  VkSurfaceFormatKHR format;
  VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
  VkExtent2D extent;
  VkSwapchainCreateInfoKHR ci = {};
  VkFormatProperties fprops;
  VkSwapchainKHR old = m_Swapchain;
  uint32_t families[2] = { m_QueueFamily, m_PresentFamily };

  if (!m_Surface)
    return false;

  /* Remember what was asked for, so a surface that picks its own extent or
   * lacks an unthrottled mode doesn't cause a rebuild every frame */
  m_SwapchainRequest = size;
  m_SwapchainVsync = desiredPresentMode() == VK_PRESENT_MODE_FIFO_KHR;
  m_SwapchainLowLatency = m_Retro->m_LowLatency;

  /* Recreation needs the old images out of use */
  if (old)
    m_vkDeviceWaitIdle(m_Device);

  m_vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_Gpu, m_Surface, &caps);

  /* Wayland leaves the extent to us; everywhere else the surface dictates it */
  if (caps.currentExtent.width != 0xFFFFFFFF)
    extent = caps.currentExtent;
  else
    extent = { static_cast<uint32_t>(qMax(size.width(), 0)),
      static_cast<uint32_t>(qMax(size.height(), 0)) };
  extent.width = qBound(caps.minImageExtent.width, extent.width, caps.maxImageExtent.width);
  extent.height = qBound(caps.minImageExtent.height, extent.height, caps.maxImageExtent.height);

  if (extent.width == 0 || extent.height == 0)
  {
    /* Minimized: nothing to present to until the window comes back */
    destroySwapchain();
    return false;
  }

  m_vkGetPhysicalDeviceSurfaceFormatsKHR(m_Gpu, m_Surface, &count, nullptr);
  formats.resize(count);
  m_vkGetPhysicalDeviceSurfaceFormatsKHR(m_Gpu, m_Surface, &count, formats.data());
  if (formats.empty())
    return false;

  /* Prefer a plain UNORM format, which a blit copies to without conversion */
  format = formats[0];
  if (format.format == VK_FORMAT_UNDEFINED)
    format.format = VK_FORMAT_B8G8R8A8_UNORM;
  for (const auto &f : formats)
    if (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM)
    {
      format = f;
      break;
    }

  m_vkGetPhysicalDeviceSurfacePresentModesKHR(m_Gpu, m_Surface, &count, nullptr);
  modes.resize(count);
  m_vkGetPhysicalDeviceSurfacePresentModesKHR(m_Gpu, m_Surface, &count, modes.data());
  if (desiredPresentMode() != VK_PRESENT_MODE_FIFO_KHR)
  {
    /* Unthrottled: mailbox avoids tearing, immediate is the fallback */
    for (auto m : modes)
      if (m == VK_PRESENT_MODE_MAILBOX_KHR)
        mode = m;
    if (mode == VK_PRESENT_MODE_FIFO_KHR)
      for (auto m : modes)
        if (m == VK_PRESENT_MODE_IMMEDIATE_KHR)
          mode = m;
  }

  ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
  ci.surface = m_Surface;
  /* FIFO paces the emulator by blocking in acquire, so every extra image is
   * another frame the core runs ahead of the display: low latency keeps it at
   * the minimum. Otherwise, and in unthrottled modes, one spare image lets a
   * frame queue up to cover a slow one, or keeps the core off the display. */
  ci.minImageCount = qMax(caps.minImageCount, 2u);
  if (mode != VK_PRESENT_MODE_FIFO_KHR || !m_SwapchainLowLatency)
  {
    ci.minImageCount++;
    /* A maximum of 0 means there is none */
    if (caps.maxImageCount)
      ci.minImageCount = qMin(ci.minImageCount, caps.maxImageCount);
  }
  ci.imageFormat = format.format;
  ci.imageColorSpace = format.colorSpace;
  ci.imageExtent = extent;
  ci.imageArrayLayers = 1;
  ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  if (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
    ci.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  if (m_QueueFamily != m_PresentFamily)
  {
    ci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
    ci.queueFamilyIndexCount = 2;
    ci.pQueueFamilyIndices = families;
  }
  else
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  ci.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                      ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                      : caps.currentTransform;
  ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  if (!(caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR))
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
  ci.presentMode = mode;
  ci.clipped = VK_TRUE;
  ci.oldSwapchain = old;

  if (m_vkCreateSwapchainKHR(m_Device, &ci, nullptr, &m_Swapchain) != VK_SUCCESS)
  {
    log(RETRO_LOG_ERROR, "Could not create a swapchain.");
    m_Swapchain = old;
    destroySwapchain();
    return false;
  }

  /* The new swapchain is made; drop the old one and its per-image objects */
  if (old)
  {
    VkSwapchainKHR made = m_Swapchain;

    m_Swapchain = old;
    destroySwapchain();
    m_Swapchain = made;
  }

  m_SwapchainFormat = format.format;
  m_SwapchainExtent = extent;
  m_PresentMode = mode;
  m_SwapchainDirty = false;
  m_SwapchainCanRead = (ci.imageUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;

  m_vkGetPhysicalDeviceFormatProperties(m_Gpu, m_SwapchainFormat, &fprops);
  m_SwapchainCanBlit = (fprops.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) != 0;
  if (!m_SwapchainCanBlit)
    log(RETRO_LOG_ERROR, "The swapchain format cannot be blitted to; frames will be black.");

  m_vkGetSwapchainImagesKHR(m_Device, m_Swapchain, &count, nullptr);
  m_SwapchainImages.resize(count);
  m_vkGetSwapchainImagesKHR(m_Device, m_Swapchain, &count, m_SwapchainImages.data());

  m_RenderDone.resize(count, VK_NULL_HANDLE);
  for (auto &sem : m_RenderDone)
  {
    VkSemaphoreCreateInfo sci = {};

    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    m_vkCreateSemaphore(m_Device, &sci, nullptr, &sem);
  }

  return true;
}

void QRetroVulkan::destroySwapchain(void)
{
  for (auto sem : m_RenderDone)
    if (sem)
      m_vkDestroySemaphore(m_Device, sem, nullptr);
  m_RenderDone.clear();
  m_SwapchainImages.clear();

  if (m_Swapchain)
    m_vkDestroySwapchainKHR(m_Device, m_Swapchain, nullptr);
  m_Swapchain = VK_NULL_HANDLE;
  m_SwapchainExtent = { 0, 0 };
}

/*
================================================================================
  Frames
================================================================================
*/

void QRetroVulkan::waitSlot(Slot &slot)
{
  if (slot.submitted)
  {
    m_vkWaitForFences(m_Device, 1, &slot.fence, VK_TRUE, UINT64_MAX);
    slot.submitted = false;
  }
}

void QRetroVulkan::beginFrame(void)
{
  if (!active())
    return;

  /* Low latency waits for every slot, not just the one about to be reused, so
   * the GPU has finished the last frame before the core polls input for the
   * next one. Otherwise frames overlap, which covers a slow one but adds a
   * frame of input lag. */
  if (m_Retro->m_LowLatency)
    for (auto &slot : m_Slots)
      waitSlot(slot);
  else
    waitSlot(m_Slots[m_SlotIndex]);
}

void QRetroVulkan::waitIdle(void)
{
  if (active())
  {
    QMutexLocker lock(&m_QueueMutex);
    m_vkDeviceWaitIdle(m_Device);
  }
}

bool QRetroVulkan::present(
  const void *data, unsigned width, unsigned height, bool grab, QImage *grabbed)
{
  Slot &slot = m_Slots[m_SlotIndex];
  const bool new_frame = data == RETRO_HW_FRAME_BUFFER_VALID && m_ImageSet;
  const QSize want = m_Retro->deviceSize();
  bool draw = false;
  bool acquired = false;
  bool presented = false;
  uint32_t image_index = 0;
  VkCommandBufferBeginInfo bi = {};
  VkBuffer grab_buffer = VK_NULL_HANDLE;
  VkDeviceMemory grab_memory = VK_NULL_HANDLE;
  VkImageSubresourceRange src_range = {};
  uint32_t src_family = VK_QUEUE_FAMILY_IGNORED;
  bool transfer_ownership = false;
  std::vector<VkCommandBuffer> cmds;
  std::vector<VkSemaphore> waits;
  std::vector<VkPipelineStageFlags> wait_stages;
  std::vector<VkSemaphore> signal_sems;
  VkSubmitInfo si = {};
  VkResult res;

  if (!active())
    return false;

  waitSlot(slot);

  if (new_frame)
  {
    m_LastImage = m_Image;
    m_LastQueueFamily = m_ImageQueueFamily;
    if (width && height)
    {
      m_LastWidth = width;
      m_LastHeight = height;
    }
    m_HaveLastImage = true;
  }

  /* A dupe can only redraw an image that never changes queue families, since
   * the core has already taken back ownership of it. */
  src_family = m_LastQueueFamily;
  transfer_ownership = src_family != VK_QUEUE_FAMILY_IGNORED && src_family != m_QueueFamily;
  draw = m_HaveLastImage && (new_frame || !transfer_ownership) && m_LastWidth && m_LastHeight;

  /* A dupe that can't be redrawn leaves the last presented frame on screen */
  if (data != RETRO_HW_FRAME_BUFFER_VALID && !draw && m_CoreCommands.empty() && !m_SignalSemaphore)
    return false;

  /* Keep the swapchain matched to the window and the vsync setting */
  if (m_Retro->isExposed() && !want.isEmpty() &&
      (!m_Swapchain || m_SwapchainDirty || want != m_SwapchainRequest ||
        m_SwapchainVsync != (desiredPresentMode() == VK_PRESENT_MODE_FIFO_KHR) ||
        m_SwapchainLowLatency != m_Retro->m_LowLatency.load()))
    createSwapchain(want);

  if (m_Swapchain && m_Retro->isExposed())
  {
    res = m_vkAcquireNextImageKHR(
      m_Device, m_Swapchain, UINT64_MAX, slot.acquired, VK_NULL_HANDLE, &image_index);
    if (res == VK_SUCCESS || res == VK_SUBOPTIMAL_KHR)
      acquired = true;
    if (res != VK_SUCCESS)
      m_SwapchainDirty = true;
  }

  m_vkResetCommandPool(m_Device, slot.pool, 0);
  bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  m_vkBeginCommandBuffer(slot.cmd, &bi);

  /* A software frame is copied from staging first, ending in the layout
   * set_image declared for it, so it is drawn like any core image after */
  if (m_UploadPending)
  {
    VkImageMemoryBarrier b = {};
    VkBufferImageCopy copy = {};

    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = m_UploadImage;
    b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    m_vkCmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
      0, 0, nullptr, 0, nullptr, 1, &b);

    copy.bufferRowLength = m_UploadCopy.width;
    copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    copy.imageExtent = { m_UploadCopy.width, m_UploadCopy.height, 1 };
    m_vkCmdCopyBufferToImage(
      slot.cmd, slot.staging, m_UploadImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    m_vkCmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
      0, 0, nullptr, 0, nullptr, 1, &b);
    m_UploadPending = false;
  }

  /* Take the core's image for reading */
  src_range = m_LastImage.create_info.subresourceRange;
  if (draw)
  {
    VkImageMemoryBarrier b = {};

    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = transfer_ownership ? 0 : VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.oldLayout = m_LastImage.image_layout;
    b.newLayout = (m_LastImage.image_layout == VK_IMAGE_LAYOUT_GENERAL)
                    ? VK_IMAGE_LAYOUT_GENERAL
                    : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.srcQueueFamilyIndex =
      (transfer_ownership && new_frame) ? src_family : VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex =
      (transfer_ownership && new_frame) ? m_QueueFamily : VK_QUEUE_FAMILY_IGNORED;
    b.image = m_LastImage.create_info.image;
    b.subresourceRange = src_range;
    m_vkCmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
      VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
  }

  if (acquired)
  {
    VkImage target = m_SwapchainImages[image_index];
    VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkClearColorValue black = {};
    VkImageMemoryBarrier b = {};

    /* Clear to black, which also forms the borders */
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = target;
    b.subresourceRange = range;
    m_vkCmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
      0, 0, nullptr, 0, nullptr, 1, &b);
    black.float32[3] = 1.0f;
    m_vkCmdClearColorImage(
      slot.cmd, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);

    if (draw && m_SwapchainCanBlit)
    {
      const QRect crop =
        m_Retro->sourceCropRect(static_cast<int>(m_LastWidth), static_cast<int>(m_LastHeight));
      const QRect dst = m_Retro->m_DeviceRect;
      double sx0 = crop.left(), sx1 = crop.left() + crop.width();
      double sy0 = crop.top(), sy1 = crop.top() + crop.height();
      double dx0 = dst.left(), dx1 = dst.left() + dst.width();
      double dy0 = dst.top(), dy1 = dst.top() + dst.height();

      /* Filling the window pushes part of the frame off it; blits can't go there */
      vk_clip_axis(sx0, sx1, dx0, dx1, m_SwapchainExtent.width);
      vk_clip_axis(sy0, sy1, dy0, dy1, m_SwapchainExtent.height);

      if (dx1 > dx0 && dy1 > dy0 && sx1 > sx0 && sy1 > sy0)
      {
        VkImageBlit blit = {};
        VkFilter filter = m_Retro->m_BilinearFilter ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;

        blit.srcSubresource = { src_range.aspectMask, src_range.baseMipLevel,
          src_range.baseArrayLayer, 1 };
        blit.srcOffsets[0] = { static_cast<int32_t>(lround(sx0)), static_cast<int32_t>(lround(sy0)),
          0 };
        blit.srcOffsets[1] = { static_cast<int32_t>(lround(sx1)), static_cast<int32_t>(lround(sy1)),
          1 };
        blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        blit.dstOffsets[0] = { static_cast<int32_t>(lround(dx0)), static_cast<int32_t>(lround(dy0)),
          0 };
        blit.dstOffsets[1] = { static_cast<int32_t>(lround(dx1)), static_cast<int32_t>(lround(dy1)),
          1 };

        m_vkCmdBlitImage(slot.cmd, m_LastImage.create_info.image,
          (m_LastImage.image_layout == VK_IMAGE_LAYOUT_GENERAL)
            ? VK_IMAGE_LAYOUT_GENERAL
            : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
          target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, filter);
      }
    }

    /* Copy the finished image out for grabFrame() */
    if (grab && m_SwapchainCanRead)
    {
      VkBufferCreateInfo bci = {};
      VkMemoryRequirements req;
      VkPhysicalDeviceMemoryProperties mem;
      VkMemoryAllocateInfo mai = {};
      VkBufferImageCopy copy = {};
      VkBufferMemoryBarrier bb = {};

      bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
      bci.size = static_cast<VkDeviceSize>(m_SwapchainExtent.width) * m_SwapchainExtent.height * 4;
      bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
      bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
      m_vkCreateBuffer(m_Device, &bci, nullptr, &grab_buffer);
      m_vkGetBufferMemoryRequirements(m_Device, grab_buffer, &req);
      m_vkGetPhysicalDeviceMemoryProperties(m_Gpu, &mem);

      mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
      mai.allocationSize = req.size;
      mai.memoryTypeIndex = UINT32_MAX;
      for (uint32_t i = 0; i < mem.memoryTypeCount; i++)
        if ((req.memoryTypeBits & (1u << i)) &&
            (mem.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))
        {
          mai.memoryTypeIndex = i;
          break;
        }

      if (mai.memoryTypeIndex != UINT32_MAX &&
          m_vkAllocateMemory(m_Device, &mai, nullptr, &grab_memory) == VK_SUCCESS)
      {
        m_vkBindBufferMemory(m_Device, grab_buffer, grab_memory, 0);

        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        m_vkCmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
          VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);

        copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        copy.imageExtent = { m_SwapchainExtent.width, m_SwapchainExtent.height, 1 };
        m_vkCmdCopyImageToBuffer(
          slot.cmd, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, grab_buffer, 1, &copy);

        bb.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        bb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        bb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        bb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        bb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        bb.buffer = grab_buffer;
        bb.size = VK_WHOLE_SIZE;
        m_vkCmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
          0, 0, nullptr, 1, &bb, 0, nullptr);

        /* The transition to present below starts from here instead */
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      }
      else
      {
        m_vkDestroyBuffer(m_Device, grab_buffer, nullptr);
        grab_buffer = VK_NULL_HANDLE;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      }
    }
    else
      b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;

    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    b.dstAccessMask = 0;
    b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    m_vkCmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
      VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
  }

  /* Give the core's image back in the layout and queue family it came in */
  if (draw)
  {
    VkImageMemoryBarrier b = {};

    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    b.dstAccessMask = 0;
    b.oldLayout = (m_LastImage.image_layout == VK_IMAGE_LAYOUT_GENERAL)
                    ? VK_IMAGE_LAYOUT_GENERAL
                    : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    b.newLayout = m_LastImage.image_layout;
    b.srcQueueFamilyIndex =
      (transfer_ownership && new_frame) ? m_QueueFamily : VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex =
      (transfer_ownership && new_frame) ? src_family : VK_QUEUE_FAMILY_IGNORED;
    b.image = m_LastImage.create_info.image;
    b.subresourceRange = src_range;
    m_vkCmdPipelineBarrier(slot.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
      VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
  }

  m_vkEndCommandBuffer(slot.cmd);

  /* The core's command buffers run first, and replace its semaphores */
  cmds = m_CoreCommands;
  cmds.push_back(slot.cmd);
  if (acquired)
  {
    waits.push_back(slot.acquired);
    wait_stages.push_back(VK_PIPELINE_STAGE_TRANSFER_BIT);
    signal_sems.push_back(m_RenderDone[image_index]);
  }
  if (new_frame && m_CoreCommands.empty())
    for (auto sem : m_WaitSemaphores)
    {
      waits.push_back(sem);
      wait_stages.push_back(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    }
  if (m_SignalSemaphore)
    signal_sems.push_back(m_SignalSemaphore);

  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.waitSemaphoreCount = static_cast<uint32_t>(waits.size());
  si.pWaitSemaphores = waits.data();
  si.pWaitDstStageMask = wait_stages.data();
  si.commandBufferCount = static_cast<uint32_t>(cmds.size());
  si.pCommandBuffers = cmds.data();
  si.signalSemaphoreCount = static_cast<uint32_t>(signal_sems.size());
  si.pSignalSemaphores = signal_sems.data();

  m_vkResetFences(m_Device, 1, &slot.fence);
  {
    QMutexLocker lock(&m_QueueMutex);

    res = m_vkQueueSubmit(m_Queue, 1, &si, slot.fence);
    if (res == VK_SUCCESS)
      slot.submitted = true;
    else
      log(RETRO_LOG_ERROR, QString("vkQueueSubmit failed (%1).").arg(vk_result(res)));

    if (acquired && slot.submitted)
    {
      VkPresentInfoKHR pi = {};

      pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
      pi.waitSemaphoreCount = 1;
      pi.pWaitSemaphores = &m_RenderDone[image_index];
      pi.swapchainCount = 1;
      pi.pSwapchains = &m_Swapchain;
      pi.pImageIndices = &image_index;

#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
      m_QtInstance.presentAboutToBeQueued(m_Retro);
#endif
      res = m_vkQueuePresentKHR(m_PresentQueue, &pi);
      m_QtInstance.presentQueued(m_Retro);

      if (res == VK_SUCCESS || res == VK_SUBOPTIMAL_KHR)
        presented = true;
      if (res != VK_SUCCESS)
        m_SwapchainDirty = true;
    }
  }

  /* Read the grabbed frame back once the GPU is done with it */
  if (grab_buffer)
  {
    void *mapped = nullptr;

    waitSlot(slot);
    if (grabbed && m_vkMapMemory(m_Device, grab_memory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS)
    {
      VkMappedMemoryRange range = {};
      const bool bgra = m_SwapchainFormat == VK_FORMAT_B8G8R8A8_UNORM ||
                        m_SwapchainFormat == VK_FORMAT_B8G8R8A8_SRGB;

      range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
      range.memory = grab_memory;
      range.size = VK_WHOLE_SIZE;
      m_vkInvalidateMappedMemoryRanges(m_Device, 1, &range);

      *grabbed =
        QImage(static_cast<const uchar *>(mapped), static_cast<int>(m_SwapchainExtent.width),
          static_cast<int>(m_SwapchainExtent.height), static_cast<int>(m_SwapchainExtent.width * 4),
          bgra ? QImage::Format_RGB32 : QImage::Format_RGBX8888)
          .copy();
      grabbed->setDevicePixelRatio(m_Retro->m_DevicePixelRatio);
      m_vkUnmapMemory(m_Device, grab_memory);
    }
    m_vkDestroyBuffer(m_Device, grab_buffer, nullptr);
    m_vkFreeMemory(m_Device, grab_memory, nullptr);
  }

  /* Everything the core handed over was consumed by this refresh */
  m_ImageSet = false;
  m_WaitSemaphores.clear();
  m_CoreCommands.clear();
  m_SignalSemaphore = VK_NULL_HANDLE;
  m_SlotIndex = (m_SlotIndex + 1) % SlotCount;

  return presented;
}

uint32_t QRetroVulkan::findMemoryType(uint32_t bits, VkMemoryPropertyFlags flags)
{
  VkPhysicalDeviceMemoryProperties mem;

  m_vkGetPhysicalDeviceMemoryProperties(m_Gpu, &mem);
  for (uint32_t i = 0; i < mem.memoryTypeCount; i++)
    if ((bits & (1u << i)) && (mem.memoryTypes[i].propertyFlags & flags) == flags)
      return i;

  return UINT32_MAX;
}

bool QRetroVulkan::ensureUpload(Slot &slot, unsigned width, unsigned height)
{
  const VkDeviceSize need = static_cast<VkDeviceSize>(width) * height * 4;
  VkMemoryRequirements req;
  VkMemoryAllocateInfo mai = {};

  /* The image only grows, so a core switching resolutions settles quickly */
  if (!m_UploadImage || width > m_UploadExtent.width || height > m_UploadExtent.height)
  {
    VkImageCreateInfo ici = {};

    waitIdle();
    destroyUpload();

    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = VK_FORMAT_B8G8R8A8_UNORM;
    ici.extent = { qMax(width, m_UploadExtent.width), qMax(height, m_UploadExtent.height), 1 };
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (m_vkCreateImage(m_Device, &ici, nullptr, &m_UploadImage) != VK_SUCCESS)
      return false;

    m_vkGetImageMemoryRequirements(m_Device, m_UploadImage, &req);
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX)
      mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, 0);
    if (m_vkAllocateMemory(m_Device, &mai, nullptr, &m_UploadMemory) != VK_SUCCESS)
    {
      destroyUpload();
      return false;
    }
    m_vkBindImageMemory(m_Device, m_UploadImage, m_UploadMemory, 0);
    m_UploadExtent = { ici.extent.width, ici.extent.height };

    /* A dupe must not reach back to the image just freed */
    m_HaveLastImage = false;
  }

  if (slot.staging_size < need)
  {
    if (slot.staging)
    {
      m_vkDestroyBuffer(m_Device, slot.staging, nullptr);
      m_vkFreeMemory(m_Device, slot.staging_memory, nullptr);
      slot.staging = VK_NULL_HANDLE;
      slot.staging_memory = VK_NULL_HANDLE;
      slot.staging_map = nullptr;
      slot.staging_size = 0;
    }

    VkBufferCreateInfo bci = {};

    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = need;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (m_vkCreateBuffer(m_Device, &bci, nullptr, &slot.staging) != VK_SUCCESS)
      return false;

    m_vkGetBufferMemoryRequirements(m_Device, slot.staging, &req);
    mai = {};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    slot.staging_coherent = mai.memoryTypeIndex != UINT32_MAX;
    if (!slot.staging_coherent)
      mai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        m_vkAllocateMemory(m_Device, &mai, nullptr, &slot.staging_memory) != VK_SUCCESS)
    {
      m_vkDestroyBuffer(m_Device, slot.staging, nullptr);
      slot.staging = VK_NULL_HANDLE;
      return false;
    }
    m_vkBindBufferMemory(m_Device, slot.staging, slot.staging_memory, 0);
    m_vkMapMemory(m_Device, slot.staging_memory, 0, VK_WHOLE_SIZE, 0, &slot.staging_map);
    slot.staging_size = need;
  }

  return true;
}

void QRetroVulkan::destroyUpload(void)
{
  if (m_UploadImage)
    m_vkDestroyImage(m_Device, m_UploadImage, nullptr);
  if (m_UploadMemory)
    m_vkFreeMemory(m_Device, m_UploadMemory, nullptr);
  m_UploadImage = VK_NULL_HANDLE;
  m_UploadMemory = VK_NULL_HANDLE;
  m_UploadExtent = { 0, 0 };
  m_UploadPending = false;
}

bool QRetroVulkan::presentSoftware(const void *data, unsigned width, unsigned height,
  unsigned pitch, QImage::Format format, bool grab, QImage *grabbed)
{
  Slot &slot = m_Slots[m_SlotIndex];
  QImage frame;
  const uchar *bits;
  qsizetype stride;

  if (!active())
    return false;

  /* A dupe redraws the last upload, which stays in its image */
  if (!data || !width || !height)
    return present(nullptr, 0, 0, grab, grabbed);

  /* The staging buffer of this sync index may still be read by the GPU */
  waitSlot(slot);
  if (!ensureUpload(slot, width, height))
  {
    log(RETRO_LOG_ERROR, "Could not allocate memory to upload a software frame.");
    return false;
  }

  /* Everything is uploaded as XRGB8888, which maps onto B8G8R8A8 */
  frame = QImage(static_cast<const uchar *>(data), static_cast<int>(width),
    static_cast<int>(height), static_cast<qsizetype>(pitch), format);
  if (format != QImage::Format_RGB32)
    frame = frame.convertToFormat(QImage::Format_RGB32);
  bits = frame.constBits();
  stride = frame.bytesPerLine();

  for (unsigned y = 0; y < height; y++)
    memcpy(static_cast<uchar *>(slot.staging_map) + static_cast<size_t>(y) * width * 4,
      bits + y * stride, static_cast<size_t>(width) * 4);

  if (!slot.staging_coherent)
  {
    VkMappedMemoryRange range = {};

    range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    range.memory = slot.staging_memory;
    range.size = VK_WHOLE_SIZE;
    m_vkFlushMappedMemoryRanges(m_Device, 1, &range);
  }

  /* Hand our image over as if the core had called set_image with it */
  m_UploadPending = true;
  m_UploadCopy = { width, height };
  m_Image = {};
  m_Image.image_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  m_Image.create_info.image = m_UploadImage;
  m_Image.create_info.format = VK_FORMAT_B8G8R8A8_UNORM;
  m_Image.create_info.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
  m_ImageSet = true;
  m_ImageQueueFamily = VK_QUEUE_FAMILY_IGNORED;

  return present(RETRO_HW_FRAME_BUFFER_VALID, width, height, grab, grabbed);
}

/*
================================================================================
  Teardown
================================================================================
*/

void QRetroVulkan::destroyDevice(void)
{
  if (m_Device)
  {
    waitIdle();

    for (auto &slot : m_Slots)
    {
      if (slot.acquired)
        m_vkDestroySemaphore(m_Device, slot.acquired, nullptr);
      if (slot.fence)
        m_vkDestroyFence(m_Device, slot.fence, nullptr);
      if (slot.pool)
        m_vkDestroyCommandPool(m_Device, slot.pool, nullptr);
      if (slot.staging)
        m_vkDestroyBuffer(m_Device, slot.staging, nullptr);
      if (slot.staging_memory)
        m_vkFreeMemory(m_Device, slot.staging_memory, nullptr);
      slot = Slot();
    }
    destroySwapchain();
    destroyUpload();
  }

  /* The core frees what it made alongside the device (and v2 instance) */
  if ((m_CoreCreatedDevice || m_CoreCreatedInstance) && m_Negotiation &&
      m_Negotiation->destroy_device)
    m_Negotiation->destroy_device();
  m_CoreCreatedDevice = false;

  if (m_Device && m_vkDestroyDevice)
    m_vkDestroyDevice(m_Device, nullptr);
  m_Device = VK_NULL_HANDLE;
  m_Queue = VK_NULL_HANDLE;
  m_PresentQueue = VK_NULL_HANDLE;
  m_Interface = {};
  m_ImageSet = false;
  m_HaveLastImage = false;
  m_WaitSemaphores.clear();
  m_CoreCommands.clear();
  m_SignalSemaphore = VK_NULL_HANDLE;
}

/*
================================================================================
  retro_hw_render_interface_vulkan callbacks
================================================================================
*/

void QRetroVulkan::ifSetImage(void *handle, const retro_vulkan_image *image,
  uint32_t num_semaphores, const VkSemaphore *semaphores, uint32_t src_queue_family)
{
  auto vk = static_cast<QRetroVulkan *>(handle);

  if (!vk || !image)
    return;

  /* Only the image handle and range are used, so a shallow copy is enough */
  vk->m_Image = *image;
  vk->m_Image.create_info.pNext = nullptr;
  vk->m_ImageSet = true;
  vk->m_ImageQueueFamily = src_queue_family;
  vk->m_WaitSemaphores.assign(semaphores, semaphores + (semaphores ? num_semaphores : 0));
}

uint32_t QRetroVulkan::ifGetSyncIndex(void *handle)
{
  auto vk = static_cast<QRetroVulkan *>(handle);

  return vk ? vk->m_SlotIndex : 0;
}

uint32_t QRetroVulkan::ifGetSyncIndexMask(void *handle)
{
  Q_UNUSED(handle)
  return (1u << SlotCount) - 1;
}

void QRetroVulkan::ifSetCommandBuffers(void *handle, uint32_t num_cmd, const VkCommandBuffer *cmd)
{
  auto vk = static_cast<QRetroVulkan *>(handle);

  if (vk && cmd)
    vk->m_CoreCommands.insert(vk->m_CoreCommands.end(), cmd, cmd + num_cmd);
}

void QRetroVulkan::ifWaitSyncIndex(void *handle)
{
  auto vk = static_cast<QRetroVulkan *>(handle);

  if (vk && vk->active())
    vk->waitSlot(vk->m_Slots[vk->m_SlotIndex]);
}

void QRetroVulkan::ifLockQueue(void *handle)
{
  auto vk = static_cast<QRetroVulkan *>(handle);

  if (vk)
    vk->m_QueueMutex.lock();
}

void QRetroVulkan::ifUnlockQueue(void *handle)
{
  auto vk = static_cast<QRetroVulkan *>(handle);

  if (vk)
    vk->m_QueueMutex.unlock();
}

void QRetroVulkan::ifSetSignalSemaphore(void *handle, VkSemaphore semaphore)
{
  auto vk = static_cast<QRetroVulkan *>(handle);

  if (vk)
    vk->m_SignalSemaphore = semaphore;
}

#endif
