#ifndef QRETRO_H
#define QRETRO_H

#include <atomic>

#include <QElapsedTimer>
#include <functional>

#include <QBackingStore>
#include <QMutex>
#include <QSemaphore>
#include <QWaitCondition>
#if QRETRO_HAVE_OPENGL
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLPaintDevice>
#endif
#include <QWindow>

#include "QRetro_global.h"
#include "libretro_core.h"
#include "QRetroAudio.h"
#include "QRetroAudioVideoEnable.h"
#include "QRetroCamera.h"
#include "QRetroDevicePower.h"
#include "QRetroDiskControl.h"
#include "QRetroDirectories.h"
#include "QRetroInput.h"
#include "QRetroLed.h"
#include "QRetroLocation.h"
#include "QRetroMicrophone.h"
#include "QRetroLog.h"
#include "QRetroMemory.h"
#include "QRetroMessage.h"
#include "QRetroMidi.h"
#include "QRetroProcAddress.h"
#include "QRetroConfig.h"
#include "QRetroOptions.h"
#include "QRetroSensors.h"
#include "QRetroUsername.h"
#include "QRetroVulkan.h"

/**
 * The size of the libretro enviroment callback enum.
 * Update this constant whenever a new libretro environment callback is added.
 */
#define RETRO_ENVIRONMENT_SIZE (RETRO_ENVIRONMENT_GET_NETPLAY_CLIENT_INDEX & 0xFF) + 1

/**
 * The renderer a QRetro reports as preferred and draws software cores with,
 * unless one is passed to the constructor: the most capable one built in.
 */
#if QRETRO_HAVE_VULKAN
#define QRETRO_DEFAULT_RENDERER RETRO_HW_CONTEXT_VULKAN
#else
#if QRETRO_HAVE_OPENGL
#define QRETRO_DEFAULT_RENDERER RETRO_HW_CONTEXT_OPENGL
#else
#define QRETRO_DEFAULT_RENDERER RETRO_HW_CONTEXT_NONE
#endif
#endif

#if QRETRO_HAVE_OPENGL
class QRETRO_EXPORT QRetro : public QWindow, protected QOpenGLFunctions
#else
class QRETRO_EXPORT QRetro : public QWindow
#endif
{
  Q_OBJECT

public:
  /// How the timing thread paces calls to retro_run.
  enum TimingMode
  {
    /// Sleep, then spin until the next frame is due.
    Waitloop = 0,

    /// Wait on the display's vertical sync.
    VSync,

    /// Run frames to keep the audio queue filled.
    AudioSync
  };

  /* Initializers and deconstructors */

  /**
   * @param format The renderer to report as preferred and to draw software
   * cores with: RETRO_HW_CONTEXT_NONE (raster), an OpenGL type, or
   * RETRO_HW_CONTEXT_VULKAN. Hardware cores still get whichever they request.
   */
  QRetro(QWindow *parent = nullptr, retro_hw_context_type format = QRETRO_DEFAULT_RENDERER);
  ~QRetro(void) override;

  /* Functions that return pointers to subclasses */

  QRetroAudio *audio(void) { return m_Audio; }
  QRetroAudioVideoEnable *audioVideoEnable(void) { return &m_AudioVideoEnable; }
  QRetroCamera *camera(void) { return &m_Camera; }
  retro_core_t *core(void) { return &m_Core; }
  QRetroDevicePower *devicePower(void) { return &m_DevicePower; }
  QRetroDiskControl *diskControl(void) { return m_DiskControl; }
  QRetroInput *input(void) { return &m_Input; }
  QRetroLed *led(void) { return &m_Led; }
  QRetroLog *log(void) { return &m_Log; }
  void pushCoreLog(retro_log_level level, const QString &message)
  {
    m_Log.push(level, message);
    /* A core that fails over and over sends thousands of errors a second. The
     * first ones say what is wrong; the rest are only counted, so they don't
     * pile up in the window's event queue. Dolphin's popups are errors too, but
     * Mix-Up counts and limits those itself. */
    if (level == RETRO_LOG_ERROR && !message.contains(QLatin1String("Suppressed popup")) &&
        ++m_CoreErrors > CORE_ERRORS_SHOWN)
      return;
    emit onCoreLog(level, message);
  }
  static constexpr unsigned CORE_ERRORS_SHOWN = 50;
  /// Errors the core has logged since resetCoreErrors(), shown or not
  unsigned coreErrors(void) const { return m_CoreErrors; }
  void resetCoreErrors(void) { m_CoreErrors = 0; }
  QRetroMessage *message(void) { return m_Message; }
  QRetroLocation *location(void) { return m_Location; }
  QRetroMicrophone *microphone(void) { return &m_Microphone; }
  QRetroMidi *midi(void) { return &m_Midi; }
  QRetroConfig *config(void);
  QRetroOptions *options(void) { return &m_Options; }
  QRetroDirectories *directories(void) { return &m_Directories; }
  QRetroProcAddress *procAddress(void) { return &m_ProcAddress; }
  QRetroSensors *sensors(void) { return &m_Sensors; }
  QRetroUsername *username(void) { return &m_Username; }
#if QRETRO_HAVE_VULKAN
  /// The Vulkan context, or NULL if the core has not asked for one.
  QRetroVulkan *vulkan(void) { return m_Vulkan; }

  /// Returns the Vulkan context, making it if needed. Used by the environment
  /// when the core requests RETRO_HW_CONTEXT_VULKAN.
  QRetroVulkan *vulkanRequest(void)
  {
    if (!m_Vulkan)
      m_Vulkan = new QRetroVulkan(this);
    return m_Vulkan;
  }
#endif

  /*
================================================================================
    Public functions (libretro)
================================================================================
*/
  bool loadCore(const char *path);
  bool loadContent(const char *path, const char *meta = nullptr);
  bool startCore(void);

  void unloadCore(void);

  /* Windows: really free the core's DLL when it is unloaded, and the memory it
   * leaves behind. Off, the DLL stays in memory until the program closes. Only
   * for cores that are known to end all their threads; set before loadCore(). */
  void setFreeLibraryOnUnload(bool enabled) { m_FreeLibraryOnUnload = enabled; }

  QPoint mouseDelta(void) { return m_MouseDelta; }
  QPoint mousePosition(void) { return m_MousePosition; }
  int mousewheelV(void) { return m_Mousewheel[0]; }
  int mousewheelH(void) { return m_Mousewheel[1]; }
  QPoint pointerPosition(void) { return m_PointerPosition; }
  bool pointerValid(void) { return m_PointerValid; }
  bool isActive(void) { return m_Active; }
  void updateMouse(void);
  /**
   * Sets up the window to draw with @p format, recreating the platform window
   * if its surface type has to change. RETRO_HW_CONTEXT_VULKAN draws software
   * frames through Vulkan. Refused while a core's hardware context is live.
   */
  bool initVideo(retro_hw_context_type format);

  /// Whether software frames are drawn through Vulkan; see initVideo.
  bool vulkanSoftware(void) const { return m_VulkanSoftware; }

  /**
   * Enables exclusive fullscreen: while the top-level window holding this one
   * is fullscreen, the X11 compositor is asked to unredirect it, so frames
   * flip straight to the display. Off by default; does nothing outside X11.
   * GUI thread only.
   */
  void setExclusiveFullscreen(bool enabled);
  bool exclusiveFullscreen(void) const { return m_ExclusiveFullscreen; }

  const char *contentPath(void) { return m_ContentPath.c_str(); }
  const char *corePath(void) { return m_CorePath.c_str(); }

  void setGeometry(const unsigned width, const unsigned height);
  void setAvInfo(const retro_system_av_info *info);

  void setIntegerScaling(bool on);
  void setBilinearFilter(bool on);

  /** Scales to @p ratio (w / h) rather than the one the core reports; 0 to stop.
   *  Reshapes only, so a ratio the source does not have will stretch it. */
  void setForcedAspectRatio(double ratio);
  double forcedAspectRatio(void) const { return m_ForcedAspectRatio; }

  /** Covers the window rather than fitting inside it, cropping the axis that
   *  overshoots. Keeps the ratio in use, and overrides integer scaling. */
  void setFillWindow(bool on);
  bool fillWindow(void) const { return m_FillWindow; }

  /** Draws only part of each frame, for a border a core left in the picture.
   *  Each edge a fraction of width or height, below 0.5; 0 to stop. */
  void setSourceCrop(double left, double top, double right, double bottom);
  void setVideoSize(unsigned width, unsigned height)
  {
    m_VideoWidth = width;
    m_VideoHeight = height;
  }

  /**
   * Returns the FBO for the core to write to.
   */
  long long unsigned glGetCurrentFramebuffer(void);

  /**
   * Returns the function pointer for a given OpenGL symbol.
   */
  void *glGetProcAddress(QThread *caller, const char *sym);

  /**
   * Returns the libretro pixel format last reported by the core via
   * RETRO_ENVIRONMENT_SET_PIXEL_FORMAT.
   * @return The retro_pixel_format, or RETRO_PIXEL_FORMAT_UNKNOWN if not set.
   */
  retro_pixel_format retroPixelFormat(void) { return m_RetroPixelFormat; }

  /**
   * Returns whether or not the core has set a pixel format via
   * RETRO_ENVIRONMENT_SET_PIXEL_FORMAT.
   * @return Whether or not the core has set a pixel format.
   */
  bool pixelFormatSet(void) { return m_PixelFormatSet; }

  /**
   * Sets the pixel format of the framebuffer, reported by the core via
   * RETRO_ENVIRONMENT_SET_PIXEL_FORMAT.
   * @warning This should only be called automatically by the core itself using
   * the RETRO_ENVIRONMENT_SET_PIXEL_FORMAT environment callback.
   */
  void setPixelFormat(retro_pixel_format format);
  void setPixelFormat(QImage::Format format);

  void setRotation(const unsigned degrees);

  /**
   * Requests a copy of the frame currently on screen, delivered on
   * frameGrabbed(). A software core answers before this returns; a
   * hardware-rendered one has to read its framebuffer back on the thread that
   * owns the GL context, so its image arrives after the next presented frame.
   */
  void grabFrame(void);

  /**
   * Returns whether or not the core reports to support starting without any
   * content, set by RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME.
   * @return Whether or not the core reports to support starting without content,
   * or a default of FALSE.
   */
  bool supportsNoGame(void) { return m_SupportsNoGame; }

  /**
   * Returns whether or not the core has set whether or not it supports starting
   * without content, via RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME.
   * @return Whether or not the core has set the no-game support flag.
   */
  bool supportsNoGameSet(void) { return m_SupportsNoGameSet; }

  /**
   * Sets whether or not the core reports to support starting without content.
   * @warning This should only be called automatically by the core itself using
   * the RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME environment callback.
   * @param supports Whether or not the core reports to support starting without content
   */
  void setSupportsNoGame(bool supports)
  {
    m_SupportsNoGame = supports;
    m_SupportsNoGameSet = true;
  }

  /// RetroArch: Returns the value of the save-state-in-background hint set by the core.
  bool raSaveStateInBackground(void) { return m_RaSaveStateInBackground; }

  /// RetroArch: Returns whether the core has set the save-state-in-background hint.
  bool raSaveStateInBackgroundSet(void) { return m_RaSaveStateInBackgroundSet; }

  /// RetroArch: Sets the save-state-in-background hint reported by the core via
  /// RETRO_ENVIRONMENT_SET_SAVE_STATE_IN_BACKGROUND.
  void setRaSaveStateInBackground(bool value)
  {
    m_RaSaveStateInBackground = value;
    m_RaSaveStateInBackgroundSet = true;
  }

  /// RetroArch: Returns whether the core has requested the clear-all-thread-waits callback.
  bool raClearAllThreadWaitsRequested(void) { return m_RaClearAllThreadWaitsRequested; }

  /// RetroArch: Marks that the core has requested the clear-all-thread-waits callback via
  /// RETRO_ENVIRONMENT_GET_CLEAR_ALL_THREAD_WAITS_CB.
  void setRaClearAllThreadWaitsRequested(void) { m_RaClearAllThreadWaitsRequested = true; }

  /// RetroArch: Returns the poll-type override hint set by the core.
  unsigned raPollTypeOverride(void) { return m_RaPollTypeOverride; }

  /// RetroArch: Returns whether the core has set the poll-type override hint.
  bool raPollTypeOverrideSet(void) { return m_RaPollTypeOverrideSet; }

  /// RetroArch: Sets the poll-type override hint reported by the core via
  /// RETRO_ENVIRONMENT_POLL_TYPE_OVERRIDE.
  void setRaPollTypeOverride(unsigned value)
  {
    m_RaPollTypeOverride = value;
    m_RaPollTypeOverrideSet = true;
  }

  /// RetroArch: Returns the save-state-disable-undo hint set by the core.
  bool raSaveStateDisableUndo(void) { return m_RaSaveStateDisableUndo; }

  /// RetroArch: Returns whether the core has set the save-state-disable-undo hint.
  bool raSaveStateDisableUndoSet(void) { return m_RaSaveStateDisableUndoSet; }

  /// RetroArch: Sets the save-state-disable-undo hint reported by the core via
  /// RETRO_ENVIRONMENT_SET_SAVE_STATE_DISABLE_UNDO.
  void setRaSaveStateDisableUndo(bool value)
  {
    m_RaSaveStateDisableUndo = value;
    m_RaSaveStateDisableUndoSet = true;
  }

  /**
   * Gets how many seconds the saving thread waits before autosaving SRAM
   * contents. If this value is 0, SRAM contents will not be autosaved.
   */
  unsigned getAutosaveInterval(void) { return m_AutosaveInterval; }

  /**
   * Sets the amount of time (in seconds) the "saving" thread waits before
   * flushing SRAM contents to the disk.
   * If this is set to 0, SRAM contents will not be autosaved.
   */
  void setAutosaveInterval(unsigned secs) { m_AutosaveInterval = secs; }

  bool supportsDuping(void) { return m_CanDupe; }
  void setSupportsDuping(bool supports) { m_CanDupe = supports; }

  bool fastForwarding(void) { return m_FastForwarding; }

  /**
   * Where the time of the frames run since the last call went, on average:
   * the core's own work (retro_run without presenting) and presenting the
   * picture, in milliseconds. Resets the averages.
   */
  void takeFrameTimes(double *runMs, double *presentMs, unsigned *frames)
  {
    const unsigned n = m_TimesFrames.exchange(0);
    const qint64 run = m_TimesRunNs.exchange(0);
    const qint64 present = m_TimesPresentNs.exchange(0);
    *frames = n;
    *runMs = n ? run / 1e6 / n : 0.0;
    *presentMs = n ? present / 1e6 / n : 0.0;
  }

  /* One frame that came late: more than HITCH_MS after the frame before it.
   * (24 ms in a 50 fps game.)
   * shaders / shaderMs: OpenGL programs the core built during that frame. */
  struct Hitch
  {
    qint64 endNs = 0;
    float gapMs = 0, runMs = 0, presentMs = 0, shaderMs = 0;
    unsigned shaders = 0;
  };
  static constexpr int HITCH_MS = 20;
  static constexpr int HITCH_KEEP = 12;
  /// The limit in use, in ms: HITCH_MS, or a fifth more than a frame of a slower game
  int hitchMs() { return m_Audio ? qMax<int>(HITCH_MS, static_cast<int>(1200.0 / m_Audio->coreFps())) : HITCH_MS; }
  struct Hitches
  {
    Hitch kept[HITCH_KEEP]; // the longest ones, in the order they happened
    unsigned count = 0;     // all of them, kept or not
    unsigned withShaders = 0;
    unsigned shaders = 0;   // programs built in all frames, late or not
    unsigned background = 0; // programs built by the core's own worker threads
    float longestMs = 0;
    qint64 nowNs = 0;       // the clock Hitch::endNs is on, at the call
  };
  /**
   * The late frames since the last call, at normal speed only. Call it from
   * the timing thread (frameBegin / frameEnd), which also fills it in.
   */
  Hitches takeHitches()
  {
    Hitches h = m_Hitches;
    h.nowNs = m_Stats.clock.nsecsElapsed();
    m_Hitches = Hitches();
    return h;
  }

  /* The time between new pictures as they were shown, in milliseconds */
  struct PictureTimes
  {
    unsigned count = 0;
    double averageMs = 0;
    double p5Ms = 0, p95Ms = 0; // 5 percent are shorter / 5 percent are longer
    double longestMs = 0;
  };
  /**
   * The times between new pictures since the last call, at normal speed only.
   * A picture the core repeats doesn't count as new. Call it from the timing
   * thread, which also fills it in.
   */
  PictureTimes takePictureTimes();
  void setFastForwarding(bool enabled);

  /**
   * How often the picture is shown while fast-forwarding, in Hz. 0 (the
   * default) shows it at the screen's refresh rate.
   */
  void setFastForwardPresentRate(double hz) { m_FastForwardPresentHz = hz; }

  float fastForwardingRatio(void) { return m_FastForwardRatio; }
  void setFastForwardingRatio(float ratio) { m_FastForwardRatio = ratio; }

  TimingMode timingMode(void) { return m_TimingMode; }
  void setTimingMode(TimingMode mode) { m_TimingMode = mode; }

  unsigned frames(void) { return m_Frames; }

  bool getOverscan(void) { return m_Overscan; }
  void setOverscan(bool overscan) { m_Overscan = overscan; }

  retro_hw_context_type getPreferredRenderer(void) { return m_PreferredRenderer; }
  void setPreferredRenderer(retro_hw_context_type hw) { m_PreferredRenderer = hw; }

  /**
   * Returns whether or not the core reports to support achievements, set by
   * RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS.
   * @return Whether or not the core reports to support achievements, or a default of FALSE.
   */
  bool supportsAchievements(void) { return m_SupportsAchievements; }

  /**
   * Returns whether or not the core has set whether or not it supports achievements,
   * set by RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS.
   * @return Whether or not the core has set whether or not it supports achievements
   */
  bool supportsAchievementsSet(void) { return m_SupportsAchievementsSet; }

  /**
   * Sets whether or not the core reports to support achievements, which is read by
   * RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS.
   * @warning This should only be called automatically by the core itself using the
   * RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS environment callback.
   * @param supports Whether or not the core reports to support achievements
   */
  void setSupportsAchievements(bool supports)
  {
    m_SupportsAchievements = supports;
    m_SupportsAchievementsSet = true;
  }

  /**
   * Returns the serialization quirk flags reported by the core via
   * RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS.
   * @return The serialization quirk bitmask, or 0 if not set.
   */
  uint64_t serializationQuirks(void) { return m_SerializationQuirks; }

  /**
   * Returns whether or not the core has set serialization quirks via
   * RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS.
   * @return Whether or not the core has set serialization quirks.
   */
  bool serializationQuirksSet(void) { return m_SerializationQuirksSet; }

  /**
   * Sets the serialization quirk flags reported by the core.
   * @warning This should only be called automatically by the core itself using
   * the RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS environment callback.
   * @param sq Pointer to the quirk bitmask; the pointed-to value is zeroed
   * after being read (per the libretro spec).
   */
  void setSerializationQuirks(uint64_t *sq)
  {
    m_SerializationQuirks = *sq;
    m_SerializationQuirksSet = true;
    *sq = 0;
  }

  QRetroMemory &memory(void) { return m_Memory; }

  /**
   * Mix-Up: asks the core again where its system RAM is and how big it is.
   * For cores that make their RAM after retro_load_game (LRPS2 on its CPU
   * thread) or can resize it. Call it on the timing thread, between frames.
   */
  void refreshMemoryData(void)
  {
    if (m_Core.retro_get_memory_data && m_Core.retro_get_memory_size)
      m_Memory.setMemoryData(m_Core.retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM),
        m_Core.retro_get_memory_size(RETRO_MEMORY_SYSTEM_RAM));
  }

  double targetRefreshRate(void) { return m_TargetRefreshRate; }

  bool getCurrentSoftwareFramebuffer(retro_framebuffer *);

  /*
  ------------------------------------------------------------------------------
    Gets/sets a language hint that the core can read via
    RETRO_ENVIRONMENT_GET_LANGUAGE. The core can only request to read this,
    not set it.
  ------------------------------------------------------------------------------
  */
  retro_language getLanguage(void) { return m_Language; }
  bool setLanguage(retro_language lng)
  {
    if (lng >= RETRO_LANGUAGE_LAST)
      return false;
    else
    {
      m_Language = lng;
      return true;
    }
  }

  /**
   * Returns whether or not the frontend is reporting to support a given
   * environment callback ID.
   * Will always return true unless "setEnvironmentCallbackSupported" is used to
   * manually unset it.
   */
  bool environmentCallbackSupported(unsigned id)
  {
    id &= 0xFF;
    if (id >= RETRO_ENVIRONMENT_SIZE)
      return false;
    else
      return m_SupportedEnvCallbacks[id];
  }

  /**
   * Sets whether or not the frontend will report to support a given environment
   * callback ID.
   * If set to false, the frontend will do nothing if this callback ID is
   * requested by the core.
   */
  void setEnvironmentCallbackSupported(unsigned id, bool supported)
  {
    id &= 0xFF;
    if (id < RETRO_ENVIRONMENT_SIZE)
      m_SupportedEnvCallbacks[id] = supported;
  }

  /**
   * Gets the minimum log level required for a core log message to not be
   * ignored. Accepted messages will be emitted through "onCoreLog".
   * By default, this is RETRO_LOG_ERROR.
   */
  retro_log_level getLogLevel(void) { return m_LogLevel; }

  /**
   * Sets the minimum log level required for a core log message to not be
   * ignored. Accepted messages will be emitted through "onCoreLog".
   */
  void setLogLevel(retro_log_level lvl) { m_LogLevel = lvl; }

  /**
   * Gets a number representing the relative performance requirement for the
   * current core/content, set by RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL.
   * Doesn't seem to be set by most cores.
   * @return The performance level, or a default of 0.
   */
  unsigned performanceLevel(void) { return m_PerformanceLevel; }

  /**
   * Returns whether or not the core has set a performance level using
   * RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL.
   * @return FALSE if the core has not set a performance level, otherwise TRUE.
   */
  bool performanceLevelSet(void) { return m_PerformanceLevelSet; }

  /**
   * Sets a hint to the frontend about the relative performance requirement
   * for the current core/content.
   * @warning This should only be called automatically by the core itself
   * using the RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL environment callback.
   * @param lvl The performance level
   */
  void setPerformanceLevel(const unsigned lvl)
  {
    m_PerformanceLevel = lvl;
    m_PerformanceLevelSet = true;
  }

  /**
   * Returns whether or not a custom handler for polling inputs has been
   * installed.
   */
  bool hasInputPollHandler(void) { return m_InputPollHandler != nullptr; }

  bool inputPrePolled(void) const { return m_InputPrePolled; }
  void clearInputPrePolled(void) { m_InputPrePolled = false; }

  /**
   * Installs a custom handler for polling inputs. The core will then call this
   * function during retro_run instead of using QRetro's built-in gamepad
   * handler.
   */
  bool installInputPollHandler(bool handler(void))
  {
    if (!handler)
      return false;
    m_InputPollHandler = handler;
    return true;
  }

  /**
   * Runs the installed custom handler for polling inputs and signals that the
   * core can proceed to the next frame if it succeeds.
   *
   * @return FALSE if a handler has not been installed. Otherwise, TRUE.
   * @todo This should be private.
   **/
  bool runInputPollHandler(void)
  {
    if (!hasInputPollHandler())
      return false;
    m_InputReady = m_InputPollHandler();
    return true;
  }

  /**
   * Removes the installed custom handler for polling inputs, allowing QRetro's
   * default handler to process inputs.
   *
   * @return FALSE if a handler has not been installed. Otherwise, TRUE.
   */
  bool uninstallInputPollHandler(void);

  bool hasInputStateHandler(void) { return m_InputStateHandler != nullptr; }
  bool installInputStateHandler(int16_t handler(unsigned, unsigned, unsigned, unsigned))
  {
    if (!handler)
      return false;
    m_InputStateHandler = handler;
    return true;
  }
  int16_t runInputStateHandler(unsigned port, unsigned device, unsigned index, unsigned id)
  {
    if (!hasInputStateHandler())
      return false;
    return m_InputStateHandler(port, device, index, id);
  }
  bool uninstallInputStateHandler(void);

  void setFastForwardingOverride(retro_fastforwarding_override *);

  void pause(void) { m_Paused = true; }
  void unpause(void)
  {
    QMutexLocker lock(&m_PendingMutex);

    m_Paused = false;
    m_PauseCondition.wakeAll();
  }

  bool savingEnabled(void) const { return m_SavingEnabled; }
  void setSavingEnabled(bool enabled) { m_SavingEnabled = enabled; }

  bool jitCapable(void) { return m_JitCapable; }
  void setJitCapable(bool capable) { m_JitCapable = capable; }

  size_t serializeSize(void);
  bool serialize(void *data, size_t size);
  /* The whole state, measured and written without a frame in between. A state
   * can grow while the game runs, and one that no longer fits what was measured
   * is cut off at the end without any error. False (and data empty) if that
   * can't be avoided or the core refuses. */
  bool serializeAll(QByteArray *data);
  /* pauseIfFailed: a core that fails partway may be left half changed, so don't
   * let it run one more frame; unload it (or unpause) afterwards */
  bool unserialize(const void *data, size_t size, bool pauseIfFailed = false);
  bool serializeToFile(const QString &path, bool zipped = false);
  bool unserializeFromFile(const QString &path, bool pauseIfFailed = false);

  bool stateLoad(void);
  bool stateSave(void);
  QString saveStatePath(void);
  void reset(void);
  void waitFrames(int count);
  void execOnTimingThread(std::function<void()> action);

  void cheatReset(void) { m_Core.retro_cheat_reset(); }
  void cheatSet(unsigned index, bool enabled, const char *code)
  {
    m_Core.retro_cheat_set(index, enabled, code);
  }

signals:
  void onCoreLog(int level, const QString msg);
  void onCoreMessage(QRetroMessageEntry entry);
  void onCoreStart(void);
  void frameBegin(void);
  void frameEnd(void);
  void onSave(void);
  void onStateLoaded(void);
  void onVideoRefresh(const void *ptr, unsigned width, unsigned height, unsigned bytes_per_line);

  /// A frame asked for with grabFrame(), copied into system memory. Emitted from
  /// the timing thread for a hardware-rendered core.
  void frameGrabbed(QImage image);

public slots:
  void setImagePtr(const void *ptr, unsigned width, unsigned height, unsigned bytes_per_line);

protected:
  bool event(QEvent *event) override;
  void exposeEvent(QExposeEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void keyReleaseEvent(QKeyEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  void wheelEvent(QWheelEvent *event) override;

private:
  friend class QRetroConfig;
#if QRETRO_HAVE_VULKAN
  friend class QRetroVulkan;
#endif

  QString stateFilePath(void);

#if QRETRO_HAVE_OPENGL
  void glInitCoreContext(QThread *thread);

  /// Reads the GL back buffer into system memory. Only valid on the thread whose
  /// context is current, and only before the buffers are swapped.
  QImage readbackFrame(void);
#endif

  /// The core's frame laid out the way the window shows it: scaled into m_Rect
  /// on black. Copies, since m_Image usually just points at core memory.
  QImage composedFrame(void);

  /// Replaces m_Image; safe to call from any thread.
  void setImage(QImage image);

  /// A black image of the given size in the current pixel format.
  QImage blankImage(const QSize &size) const;

  /// Builds the audio object for a core sample rate, carrying mute across.
  void createAudio(double sample_rate);

  QRetroAudio *m_Audio = nullptr;
  QRetroAudioVideoEnable m_AudioVideoEnable;
  QRetroCamera m_Camera;
  QRetroDevicePower m_DevicePower;
  QRetroDiskControl *m_DiskControl;
  QRetroDirectories m_Directories;
  QRetroInput m_Input;
  QRetroInputBackend *m_InputBackend = nullptr;
  QRetroLed m_Led;
  QRetroLog m_Log;
  QRetroMemory m_Memory;
  QRetroMessage *m_Message = nullptr;
  QRetroLocation *m_Location = nullptr;
  QRetroMicrophone m_Microphone;
  QRetroMidi m_Midi;
  QRetroConfig *m_Config = nullptr;
  QRetroOptions m_Options;
  QRetroProcAddress m_ProcAddress;
  QRetroSensors m_Sensors;
  QRetroUsername m_Username;

  retro_core_t m_Core;

  bool m_JitCapable = true;
  bool m_Overscan = true;

  /// Whether or not the core is running
  std::atomic<bool> m_Active{ false };

  /// Number of seconds to wait before flushing save RAM to disk
  unsigned m_AutosaveInterval = 5;

  /// Skip this number of new autosaves flushing to disk
  unsigned m_AutosaveSkip = 0;

  /// Whether or not the core reports to duplicate frames
  bool m_CanDupe = true;

  /// Directory of the currently loaded content
  std::string m_ContentPath;

  /// Directory of the currently loaded core
  std::string m_CorePath;

  /// Whether or not the frontend is fast-forwarding
  bool m_FastForwarding = false;

  /// The maximum amount the frontend will fast-forward
  float m_FastForwardRatio = 0.0;
  std::atomic<double> m_FastForwardPresentHz{ 0.0 };

  std::atomic<TimingMode> m_TimingMode{ VSync };

  /// Number of calls to retro_run completed
  std::atomic<unsigned long> m_Frames{ 0 };

  /// Set by the timing thread after retro_load_game succeeds, before retro_run.
  /// The saving thread waits on this before touching core memory.
  std::atomic<bool> m_SramReady{ false };

  /// Set by the saving thread once the initial save file has been written into
  /// the core's SAVE_RAM (or once it has determined there is nothing to restore
  /// / given up). The timing thread holds at the end of the restore window until
  /// this latches, so startup contention can't let the emulation blow past the
  /// window before the copy lands.
  std::atomic<bool> m_SramApplied{ false };

  /// Whether or not input has been received between calls to retro_run
  bool m_InputReady = false;

  /// The preferred language reported by the frontend
  retro_language m_Language = RETRO_LANGUAGE_ENGLISH;

  /// The platform-specific handle to the libretro dynamic library
  QRETRO_LIBRARY_T m_Library = nullptr;

  /// Temp path of the core copy that was dlopen'd. On Linux it is unlinked right
  /// after loading (the mapping keeps it alive); on Windows it is deleted via the
  /// handle below when the library unloads.
  QString m_CoreTempPath;

  bool m_FreeLibraryOnUnload = false;
#ifdef _WIN32
  /// A FILE_FLAG_DELETE_ON_CLOSE handle held open for the Windows temp copy, so
  /// the file is removed once the library unloads or the process exits.
  HANDLE m_CoreDeleteHandle = INVALID_HANDLE_VALUE;
#endif

  /// The minimum log level for messages to be emitted as signals
  retro_log_level m_LogLevel = RETRO_LOG_DEBUG;

  /// The x and y values of how much mouse has moved since last input poll
  QPoint m_MouseDelta;

  /// The previous mouse position, used to calculate delta
  QPoint m_MousePosition;

  /// Vertical and horizontal mouse wheel deltas since last input poll
  int m_Mousewheel[2] = {};

  /// Whether the user has paused the frontend. Will halt calls to retro_run
  std::atomic<bool> m_Paused{ false };

  /// Whether battery-save load/autosave runs (see setSavingEnabled).
  bool m_SavingEnabled = true;

  /// The performance level reported by the core using
  /// RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL
  unsigned m_PerformanceLevel = 0;

  /// Whether or not the core has set a performance level using
  /// RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL
  bool m_PerformanceLevelSet = false;

  /// The position of the pointer in content screen space
  QPoint m_PointerPosition;

  /// Whether or not the pointer was in the content screenspace on last poll
  bool m_PointerValid;

  /// The preferred renderer reported by the frontend
  retro_hw_context_type m_PreferredRenderer = QRETRO_DEFAULT_RENDERER;

  /// The libretro pixel format last reported by the core
  /// @see RETRO_ENVIRONMENT_SET_PIXEL_FORMAT
  retro_pixel_format m_RetroPixelFormat = RETRO_PIXEL_FORMAT_UNKNOWN;

  /// Whether or not the core has set a pixel format
  bool m_PixelFormatSet = false;

  /// RetroArch: Hint whether serialization should run in the background
  /// @see `RETRO_ENVIRONMENT_SET_SAVE_STATE_IN_BACKGROUND`
  bool m_RaSaveStateInBackground = false;

  /// Whether or not the core has set `m_RaSaveStateInBackground`
  /// @see `RETRO_ENVIRONMENT_SET_SAVE_STATE_IN_BACKGROUND`
  bool m_RaSaveStateInBackgroundSet = false;

  /// RetroArch: Whether or not the core has requested this callback
  /// @see `RETRO_ENVIRONMENT_GET_CLEAR_ALL_THREAD_WAITS_CB`
  bool m_RaClearAllThreadWaitsRequested = false;

  /// RetroArch: Hint which input poll type to use
  /// @see `RETRO_ENVIRONMENT_POLL_TYPE_OVERRIDE`
  unsigned m_RaPollTypeOverride = 0;

  /// Whether or not the core has set `m_RaPollTypeOverride`
  /// @see `RETRO_ENVIRONMENT_POLL_TYPE_OVERRIDE`
  bool m_RaPollTypeOverrideSet = false;

  /// RetroArch: Hint that RetroArch should disable the save/load undo feature
  /// @see `RETRO_ENVIRONMENT_SET_SAVE_STATE_DISABLE_UNDO`
  bool m_RaSaveStateDisableUndo = false;

  /// Whether or not the core has set `m_RaSaveStateDisableUndo`
  /// @see `RETRO_ENVIRONMENT_SET_SAVE_STATE_DISABLE_UNDO`
  bool m_RaSaveStateDisableUndoSet = false;

  /// The reported serialization quirk flags of the core
  /// @see RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS
  uint64_t m_SerializationQuirks = 0;

  /// Whether or not the core has set serialization quirks
  bool m_SerializationQuirksSet = false;

  /// A pointer to a framebuffer the frontend manages, rather than the core.
  /// @see RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER
  unsigned char *m_SoftwareFramebuffer = nullptr;

  /// Whether or not the frontend reports to support each environment callback
  bool m_SupportedEnvCallbacks[RETRO_ENVIRONMENT_SIZE] = { true };

  /// Whether or not the core reports to support achievements
  bool m_SupportsAchievements = false;

  /// Whether or not the core has set whether or not it supports achievements
  bool m_SupportsAchievementsSet = false;

  /// Whether or not the core reports to support starting with no content
  /// @see RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME
  bool m_SupportsNoGame = false;

  /// Whether or not the core has set the no-game support flag
  bool m_SupportsNoGameSet = false;

  double m_TargetRefreshRate = 60.0;
  QMutex m_PendingMutex;
  std::function<void()> m_PendingAction;
  QWaitCondition m_PendingDone;
  QWaitCondition m_PauseCondition;
  QSemaphore m_FramePresented;

  /* Frame pacing on the timing thread: frames whose core run took longer than
   * a refresh are logged with where the time went, since with low latency
   * on nothing is queued to cover them. */
  struct FrameStats
  {
    QElapsedTimer clock;
    qint64 runStartNs = 0;
    qint64 presentNs = 0;
    qint64 gpuWaitNs = 0;
    qint64 lastPresentNs = 0;
    qint64 windowStartNs = 0;
    unsigned windowSlow = 0;
    qint64 slowWindowStartNs = 0;
    unsigned slowInWindow = 0;
    bool loggedRefresh = false;
  };
  FrameStats m_Stats;
  Hitches m_Hitches;         // timing thread only
  qint64 m_LastFrameEndNs = 0; // 0: the next frame has nothing to compare with

  /* For takePictureTimes(), timing thread only: how many intervals there were of
   * each length, in tenths of a millisecond; the last one also holds longer ones */
  static constexpr int PICTURE_STEPS = 1000;
  unsigned m_PictureSteps[PICTURE_STEPS] = {};
  unsigned m_PictureCount = 0;
  qint64 m_PictureSumNs = 0;
  qint64 m_PictureLongestNs = 0;
  qint64 m_LastPictureNs = 0; // 0: the next picture has nothing to compare with
  /// A picture was just shown; fresh is false when the core repeated the last one
  void pictureShown(bool fresh);
  std::atomic<unsigned> m_TimesFrames{ 0 };
  std::atomic<qint64> m_TimesRunNs{ 0 };
  std::atomic<qint64> m_TimesPresentNs{ 0 };

  /// The refresh rate the system reports for the window's screen, or 0.
  std::atomic<double> m_ScreenRefreshRate{ 0.0 };

  /**
   * Vulkan starts each session queuing no frame ahead of the display and
   * waiting out each frame's GPU work before the next, for the freshest
   * input. A core that keeps overrunning the refresh can't be kept smooth
   * like that, so frameFinished() turns this off for the rest of the session
   * and a frame is queued to cover the slow ones.
   */
  std::atomic<bool> m_LowLatency{ true };

  /// Checks the frame just run against the refresh; timing thread only.
  void frameFinished(void);

  /**
   * Requests exclusive fullscreen for the top-level window holding this one
   * while it is enabled and that window is fullscreen, and withdraws it as
   * soon as either stops. GUI thread only; does nothing outside X11.
   */
  void updateExclusiveFullscreen(void);

  bool applyExclusiveFullscreen(WId window, bool exclusive);
  bool m_ExclusiveFullscreen = false;
  WId m_ExclusiveFullscreenWindow = 0;
  bool m_ExclusiveFullscreenActive = false;

  QThread *m_ThreadSaving;
  QThread *m_ThreadTiming;

  /* General video parameters */
  QImage m_Image;
  QMutex m_ImageMutex;
  QRect m_BaseRect;
  QRect m_Rect;
  QRect m_DeviceRect;
  double m_DevicePixelRatio = 1.0;
  unsigned m_VideoWidth = 0;
  unsigned m_VideoHeight = 0;

  /** @todo Configurable state size */
  unsigned char *m_QuickSave = nullptr;
  size_t m_QuickSaveSize = 0;
  std::atomic<unsigned> m_CoreErrors{ 0 };

  QImage::Format m_PixelFormat = QImage::Format_RGB555;

  bool m_AudioEnabled = true;
  bool m_BilinearFilter = true;
  bool m_IntegerScaling = false;
  unsigned m_Rotation = 0;
  double m_ScalingFactor = 1.0;
  bool m_UseAspectRatio = true;
  /* Overrides the core's reported ratio when > 0; see setForcedAspectRatio. */
  double m_ForcedAspectRatio = 0.0;
  /* Cover the window rather than fit inside it; see setFillWindow. */
  bool m_FillWindow = false;
  /* Fraction trimmed off each edge (left, top, right, bottom). */
  double m_SourceCrop[4] = { 0.0, 0.0, 0.0, 0.0 };

  /* What is left of an sw x sh frame after m_SourceCrop. */
  QRect sourceCropRect(int sw, int sh) const;

  /* Software surface */
  QBackingStore *m_BackingStore = nullptr;

  /* OpenGL surface */
#if QRETRO_HAVE_OPENGL
  QOpenGLContext *m_OpenGlContext = nullptr;
  QOpenGLContext *m_OpenGlContextCore = nullptr;
  QOpenGLPaintDevice *m_OpenGlDevice = nullptr;
  QOpenGLFramebufferObject *m_OpenGlFbo = nullptr;
  QOpenGLFramebufferObject *m_OpenGlFboIntermediate = nullptr;
  bool m_FboRequested = false;
  using SwapIntervalFn = int (*)(int);
  SwapIntervalFn m_pfnSwapInterval = nullptr;
  bool m_SwapIntervalFetched = false;
#endif
#if QRETRO_HAVE_VULKAN
  QRetroVulkan *m_Vulkan = nullptr;

  /// Whether the last Vulkan refresh presented, so FIFO already paced the frame.
  bool m_VulkanPresented = false;

  /// Tears down the Vulkan context; GUI thread, after the timing thread ended.
  void vulkanDestroy(void);
#endif
  /// Whether software frames are drawn through Vulkan rather than QPainter.
  bool m_VulkanSoftware = false;

  /**
   * Runs @p fn on the GUI thread and waits for it. From another thread, gives
   * up (returning false, with @p fn never run) if the core is unloaded while
   * waiting, since unloadCore() blocks the GUI thread on the timing thread.
   */
  bool runOnGuiThread(const std::function<void()> &fn);

  /// Set while the window handles its close event, so teardown doesn't bring it back.
  bool m_Closing = false;

  /// Set by grabFrame(), cleared once the timing thread has read the frame back.
  std::atomic<bool> m_GrabRequested{ false };

  bool m_ImageDrawing = false;
  bool m_ImageRendering = false;
  /* Set to true when input has been pre-polled right after vsync.
   * core_input_poll skips its re-poll when this flag is set so the
   * vsync-fresh state is used without any additional delay. */
  bool m_InputPrePolled = false;

  bool (*m_InputPollHandler)(void) = nullptr;
  int16_t (*m_InputStateHandler)(unsigned, unsigned, unsigned, unsigned) = nullptr;

  bool inputReady(void) { return hasInputPollHandler() ? m_InputReady : true; }
  QSize deviceSize(void) const { return size() * m_DevicePixelRatio; }
  void refreshScaling(void);
  void setupPainter(QPainter *painter, const QRect &rect);
  void updateScaling(void);

  /* The functions that get spun off into their own threads, defined above */
private slots:
  void saving(void);
  void timing(void);
};

#endif
