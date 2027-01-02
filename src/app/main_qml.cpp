#include "Detector/PrimeMonitor.hpp"
#include "PrimeHistoryModel.hpp"
#include "Detector/PrimeProfile.hpp"
#include "Detector/Ft8PrimeRetry.hpp"
#include <cstring>
// main_qml.cpp - QML entry point for Decodium3

#include <QApplication>
#include "src/services/DxCalendarCache.h"
#include "src/app/QmlRootCleanup.h"
#include "src/app/AppImageQmlSnapshot.hpp"
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDateTime>
#include <QEvent>
#include <QMetaType>
#include <QStyleFactory>
#include <QFont>
#include <QFontDatabase>
#include <QIcon>
#include <QIODevice>
#include <QJsonDocument>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlPropertyMap>
namespace decodium::ft8_coherent { unsigned coolerActivity (); }
#if DECODIUM_HAS_RTTY
#include "DecoRttyHost.h"
#endif
#if DECODIUM_HAS_SSTV
#include <QImage>
#include <QQuickImageProvider>
#include "src/sstv/models/SstvShareController.h"
#if defined(Q_OS_MACOS) || defined(Q_OS_LINUX) || defined(Q_OS_WIN)
#include "SstvShareLabSession.h"
#endif
#endif
#include <QJsonObject>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QQuickGraphicsConfiguration>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTimer>
#include <QPointer>
#include <QThread>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QLibraryInfo>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSettings>
#include <cmath>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QStringList>
#include <QSysInfo>
#include <QLockFile>
#include <QList>
#include <QLocale>
#include <QWindow>
#if defined(Q_OS_LINUX) && QT_CONFIG(vulkan)
#include <QVulkanFunctions>
#include <QVulkanInstance>
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <cstdio>
#include <clocale>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

static bool hasCommandLineSwitchAny(int argc, char* argv[], const char* name)
{
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == QLatin1String(name))
            return true;
    }
    return false;
}

static bool hasCommandLineOptionAny(int argc, char* argv[], const char* name)
{
    const QString option=QString::fromLatin1(name);
    for (int i=1;i<argc;++i) {
        const QString arg=QString::fromLocal8Bit(argv[i]);
        if (arg==option || arg.startsWith(option+QLatin1Char('='))) return true;
    }
    return false;
}

static QString portableResetSafeGraphicsNextLaunchKey()
{
    return QStringLiteral("Graphics/ResetSafeGraphicsNextLaunch");
}

static bool portableResetSafeGraphicsRequestedInSettings()
{
    QSettings settings {QSettings::IniFormat, QSettings::UserScope,
                        QStringLiteral("Decodium"), QStringLiteral("Decodium3")};
    return settings.value(portableResetSafeGraphicsNextLaunchKey(), false).toBool();
}

static void clearPortableResetSafeGraphicsRequest()
{
    QSettings settings {QSettings::IniFormat, QSettings::UserScope,
                        QStringLiteral("Decodium"), QStringLiteral("Decodium3")};
    settings.remove(portableResetSafeGraphicsNextLaunchKey());
    settings.sync();
}

static void clearPortableGraphicsFallbackSettings()
{
    QSettings settings {QSettings::IniFormat, QSettings::UserScope,
                        QStringLiteral("Decodium"), QStringLiteral("Decodium3")};
    settings.remove(QStringLiteral("Graphics/PersistentD3D11FallbackAfterD3D12Failure"));
    settings.remove(QStringLiteral("Graphics/PersistentD3D11FallbackReason"));
    settings.remove(QStringLiteral("Graphics/PersistentD3D11FallbackUtc"));
    settings.remove(QStringLiteral("Graphics/PersistentFallbackMode"));
    settings.sync();
}

static void clearPortableGraphicsPipelineCaches()
{
    QString const cachePath = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cachePath.isEmpty())
        return;
    QDir cacheDir(cachePath);
    QStringList const cacheFiles = cacheDir.entryList(
        QStringList {
            QStringLiteral("qsg_pipeline_cache.bin"),
            QStringLiteral("qsg_pipeline_cache_main_*.bin"),
            QStringLiteral("qsg_pipeline_cache_v2_*")
        }, QDir::Files);
    for (const QString& file : cacheFiles)
        cacheDir.remove(file);
}

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "ClipboardUpdateGate.hpp"

// Hybrid-GPU laptops inspect these exports before Qt creates its Direct3D
// device. They request the discrete adapter while preserving an explicit
// per-app choice made in Windows Graphics settings.
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 0x00000001;
__declspec(dllexport) DWORD AmdPowerXpressRequestHighPerformance = 0x00000001;
}
#endif

#include "DecodiumBridge.h"
#include "RemoteRadioLink.h"
#include "JttyController.h"
#include "CwController.h"
#include "MultiCwController.h"
#include "PacketController.h"
#include "SsbController.h"
#include "FreeDvRadeController.h"
#include "VoiceKeyer.h"
#include "SpeechToText.h"
#include "AssistantChat.h"
#include "PackManager.h"
#include "RotorModule.h"
#include "DecodiumDiagnostics.h"
#include "DecodiumDxCluster.h"
#include "SotaSpotTracker.h"
#include "DecodiumLogging.hpp"
#include "DecodiumStorageMigration.hpp"
#include "DecodiumLabStorage.hpp"
#include "DecodiumSettingsPool.h"
#include "DecodiumUpdater.hpp"
#include "DecodiumTray.hpp"
#include "DecodiumNews.hpp"
#include "GraphicsPipelineCache.hpp"
#include "LinuxGraphicsSafety.hpp"
#include "DecodiumCommunityReport.hpp"
#include "MapIntelligenceService.h"
#include "controllers/FT2LinkQmlAdapter.hpp"
#include "L10nLoader.hpp"
#include "MetaDataRegistry.hpp"
#include "Radio.hpp"
#include "Configuration.hpp"
#include "WFPalette.hpp"
#include "models/FrequencyList.hpp"
#include "models/StationList.hpp"
#include "models/IARURegions.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "DecodeSequenceCounter.h"
#include "Transceiver/TransceiverFactory.hpp"
#include "WaterfallItem.hpp"
#include "PanadapterItem.hpp"
#include "WorldMapItem.hpp"
#include "WorldMapGpuItem.hpp"
#include "Detector/FftCompat.hpp"
#include "Detector/FT4DecodeWorker.hpp"
#include "Detector/FT8DecodeWorker.hpp"
#include "lib/init_random_seed.h"
#if DECODIUM_HAS_SSTV
#include "src/sstv/image/SstvImageFrame.h"
#include "src/sstv/integration/SstvStudioController.h"
#include "src/sstv/models/SstvThumbnailProvider.h"
#endif
#if DECODIUM_HAS_HAMDRM
#include "src/sstv/digital/HamDrmController.h"
#include "src/sstv/digital/HamDrmBsrCodec.h"
#endif

static void L(const char* msg) {
    QString logPath = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                      + "/decodium-start.log";
    FILE* f = fopen(logPath.toLocal8Bit().constData(), "a");
    if (f) { fputs(msg, f); fputc('\n', f); fclose(f); }
    std::fprintf(stderr, "%s\n", msg);
    DIAG_INFO(QString::fromLocal8Bit(msg));
}

static bool startupProfileEnabled()
{
    static bool const enabled = qEnvironmentVariableIntValue("DECODIUM_STARTUP_PROFILE") > 0;
    return enabled;
}

static void startupProfileLog(const QString& message)
{
    if (startupProfileEnabled()) {
        qInfo().noquote() << "[STARTUP-PROFILE]" << message;
    }
}

static QString firstInstalledFontFamily(QStringList const& candidates)
{
    QStringList families = QFontDatabase::families();
    families.removeDuplicates();
    for (QString const& candidate : candidates) {
        QString const clean = candidate.trimmed();
        if (clean.isEmpty()) {
            continue;
        }
        for (QString const& family : families) {
            if (family.compare(clean, Qt::CaseInsensitive) == 0) {
                return family;
            }
        }
    }

    QString const systemFamily = QFontDatabase::systemFont(QFontDatabase::GeneralFont).family().trimmed();
    if (!systemFamily.isEmpty()
        && systemFamily.compare(QStringLiteral("MS Shell Dlg 2"), Qt::CaseInsensitive) != 0
        && systemFamily.compare(QStringLiteral("MS Shell Dlg"), Qt::CaseInsensitive) != 0) {
        return systemFamily;
    }
    return families.isEmpty() ? QString{} : families.first();
}

#if DECODIUM_HAS_SSTV
// Qt Quick owns this provider through QQmlEngine.  ForceAsynchronousImageLoading
// guarantees that the coherent native RGB snapshot is copied into QImage away
// from the GUI thread.  DecodiumBridge is intentionally constructed before the
// engine and destroyed after it, so this non-owning pointer remains valid while
// an asynchronous image request can exist.
class DecodiumSstvImageProvider final : public QQuickImageProvider
{
public:
    explicit DecodiumSstvImageProvider(const DecodiumBridge* bridge)
        : QQuickImageProvider(QQuickImageProvider::Image,
                              QQuickImageProvider::ForceAsynchronousImageLoading)
        , m_bridge(bridge)
    {
    }

    QImage requestImage(const QString& id,
                        QSize* size,
                        const QSize& requestedSize) override
    {
        Q_UNUSED(requestedSize)

        if (size) {
            *size = {};
        }
        if (id.startsWith(QStringLiteral("tx-source/"))
            || id.startsWith(QStringLiteral("tx-prepared/"))
            || id.startsWith(QStringLiteral("tx-loopback/"))) {
            const bool prepared
                = id.startsWith(QStringLiteral("tx-prepared/"));
            const bool loopback
                = id.startsWith(QStringLiteral("tx-loopback/"));
            std::shared_ptr<const QImage> studioImage;
            if (m_bridge) {
                if (loopback) {
                    const auto* const studio = qobject_cast<
                        const decodium::sstv::SstvStudioController*>(
                            m_bridge->sstvStudio());
                    studioImage = studio ? studio->loopbackSnapshot()
                                         : std::shared_ptr<const QImage> {};
                } else {
                    studioImage = prepared
                        ? m_bridge->sstvTxPreparedImageSnapshot()
                        : m_bridge->sstvTxSourceImageSnapshot();
                }
            }
            if (!studioImage || studioImage->isNull()) {
                return {};
            }
            if (size) {
                *size = studioImage->size();
            }
            // QImage is implicitly shared.  The provider returns an immutable
            // snapshot without a deep copy; detach can only occur in a later
            // consumer that explicitly writes its local value.
            return *studioImage;
        }

        const auto snapshot = m_bridge
            ? m_bridge->sstvRxImageSnapshot()
            : std::shared_ptr<const decodium::sstv::SstvImageSnapshot> {};
        if (!snapshot || snapshot->width == 0U || snapshot->height == 0U
            || snapshot->width > decodium::sstv::SstvImageFrame::kMaximumDimension
            || snapshot->height > decodium::sstv::SstvImageFrame::kMaximumDimension) {
            return {};
        }

        const std::size_t width = snapshot->width;
        const std::size_t height = snapshot->height;
        if (width > decodium::sstv::SstvImageFrame::kMaximumPixels / height
            || snapshot->pixels.size() != width * height) {
            return {};
        }

        QImage image(static_cast<int>(snapshot->width),
                     static_cast<int>(snapshot->height),
                     QImage::Format_RGB888);
        if (image.isNull()) {
            return {};
        }
        // QImage rows may include alignment padding.  Initialise the complete
        // allocation before filling RGB pixels so the render upload never
        // observes indeterminate padding bytes.
        image.fill(Qt::black);

        for (std::size_t y = 0U; y < height; ++y) {
            uchar* destination = image.scanLine(static_cast<int>(y));
            const decodium::sstv::SstvRgbPixel* source =
                snapshot->pixels.data() + (y * width);
            for (std::size_t x = 0U; x < width; ++x) {
                destination[(x * 3U) + 0U] = source[x].red;
                destination[(x * 3U) + 1U] = source[x].green;
                destination[(x * 3U) + 2U] = source[x].blue;
            }
        }
        if (size) {
            *size = image.size();
        }
        return image;
    }

private:
    const DecodiumBridge* const m_bridge;
};
#endif

static std::atomic_bool g_shuttingDown {false};
#ifdef Q_OS_LINUX
static std::unique_ptr<decodium::linux_graphics::DeviceLossRecovery> g_linuxGraphicsRecovery;
#endif

// The render-thread QSG timings can tell us that the scene graph is waiting
// for the GUI thread, but not which GUI event occupied that thread.  Time the
// actual QApplication dispatch so a field log can name the receiver of a
// blocking timer, queued invocation, or update request.  This is deliberately
// limited to the application thread: worker-thread events are unrelated to
// event-loop responsiveness and would only add noise to the diagnostic log.
static const char* mainThreadEventTypeName(QEvent::Type type)
{
    // QQmlTimer posts a private/custom event instead of QEvent::Timer.
    if (type == QEvent::Type(QEvent::User + 1)) {
        return "QQmlTimer";
    }
    switch (type) {
    case QEvent::Timer: return "Timer";
    case QEvent::MetaCall: return "MetaCall";
    case QEvent::UpdateRequest: return "UpdateRequest";
    case QEvent::UpdateLater: return "UpdateLater";
    case QEvent::Polish: return "Polish";
    case QEvent::PolishRequest: return "PolishRequest";
    case QEvent::LayoutRequest: return "LayoutRequest";
    case QEvent::DeferredDelete: return "DeferredDelete";
    case QEvent::ChildAdded: return "ChildAdded";
    case QEvent::ChildRemoved: return "ChildRemoved";
    default: return "Other";
    }
}

class DecodiumApplication final : public QApplication
{
public:
    using QApplication::QApplication;

    bool notify(QObject* receiver, QEvent* event) override
    {
        if (!receiver || !event || QThread::currentThread() != thread()) {
            return QApplication::notify(receiver, event);
        }

        constexpr qint64 kSlowMainDispatchMs = 90;
        QString const receiverClass = QString::fromLatin1(receiver->metaObject()->className());
        QString const receiverName = receiver->objectName();
        QEvent::Type const eventType = event->type();
        // Capture timer identity before dispatch: a single-shot callback can
        // destroy its receiver or parent. Do not dereference it for diagnostics
        // after QApplication::notify returns.
        auto* dispatchTimer = eventType == QEvent::Timer ? qobject_cast<QTimer*>(receiver) : nullptr;
        int const timerIntervalMs = dispatchTimer ? dispatchTimer->interval() : -1;
        QString const timerOwner = dispatchTimer && dispatchTimer->parent()
            ? QString::fromLatin1(dispatchTimer->parent()->metaObject()->className()) : QString();
        // QML properties produce subclasses such as QQmlTimer_QML_242.
        // Checking the exact class name loses their source location.
        QPointer<QObject> const qmlReceiver(receiver->inherits("QQmlTimer") ? receiver : nullptr);
        QElapsedTimer timer;
        timer.start();
        bool const handled = QApplication::notify(receiver, event);
        qint64 const elapsedMs = timer.elapsed();
        if (elapsedMs >= kSlowMainDispatchMs) {
            QString qmlSource;
            if (qmlReceiver) {
                if (QQmlContext* context = qmlContext(qmlReceiver.data())) {
                    qmlSource = context->baseUrl().toString();
                }
            }
            qWarning().noquote()
                << "[MAINDISPATCH] slow_event"
                << "elapsed_ms=" << elapsedMs
                << "event=" << mainThreadEventTypeName(eventType)
                << "event_type=" << static_cast<int>(eventType)
                << "receiver=" << receiverClass
                << "object=" << (receiverName.isEmpty() ? QStringLiteral("<unnamed>") : receiverName)
                << "qml_source=" << (qmlSource.isEmpty() ? QStringLiteral("<unknown>") : qmlSource)
                << "timer_interval_ms=" << timerIntervalMs
                << "timer_owner=" << (timerOwner.isEmpty() ? QStringLiteral("<unknown>") : timerOwner);
        }
        return handled;
    }
};

#ifdef Q_OS_WIN
static std::atomic_bool g_windowsD3d12DeviceFailed {false};
#endif

static void writeStartupLogLine(const QByteArray& logPath, const QByteArray& msg)
{
    FILE* f = fopen(logPath.constData(), "a");
    if (f) {
        fputs(msg.constData(), f);
        fputc('\n', f);
        fclose(f);
    }
    std::fprintf(stderr, "%s\n", msg.constData());
}

static void logEnvVar(const char* name)
{
    QByteArray line(name);
    line += "=";
    if (qEnvironmentVariableIsSet(name)) {
        line += qgetenv(name);
    } else {
        line += "<unset>";
    }
    L(line.constData());
}

static const char* qsgGraphicsApiName(QSGRendererInterface::GraphicsApi api)
{
    switch (api) {
    case QSGRendererInterface::Unknown: return "Unknown";
    case QSGRendererInterface::Software: return "Software";
    case QSGRendererInterface::OpenVG: return "OpenVG";
    case QSGRendererInterface::OpenGL: return "OpenGL";
    case QSGRendererInterface::Direct3D11: return "Direct3D11";
    case QSGRendererInterface::Vulkan: return "Vulkan";
    case QSGRendererInterface::Metal: return "Metal";
    case QSGRendererInterface::Null: return "Null";
#if QT_VERSION >= QT_VERSION_CHECK(6, 11, 0)
    case QSGRendererInterface::Direct3D12: return "Direct3D12";
#endif
    default: return "Unrecognized";
    }
}

static QQuickWindow* firstQuickWindow(QQmlApplicationEngine& engine)
{
    for (QObject* root : engine.rootObjects()) {
        if (auto* quickWindow = qobject_cast<QQuickWindow*>(root)) {
            return quickWindow;
        }
        for (QObject* child : root->findChildren<QObject*>()) {
            if (auto* quickWindow = qobject_cast<QQuickWindow*>(child)) {
                return quickWindow;
            }
        }
    }
    return nullptr;
}

static void logQtQuickGraphicsApi(QQuickWindow* window, const char* context)
{
    QByteArray line("Qt Quick graphics API");
    if (context && *context) {
        line += " (";
        line += context;
        line += ")";
    }
    line += ": ";
    if (!window || !window->rendererInterface()) {
        line += "<no QQuickWindow>";
        L(line.constData());
        return;
    }

    QSGRendererInterface::GraphicsApi const api = window->rendererInterface()->graphicsApi();
    line += qsgGraphicsApiName(api);
    if (QSGRendererInterface::isApiRhiBased(api)) {
        line += " / RHI";
    }
    L(line.constData());
}

static void logFirstQuickWindowGraphicsApi(QQmlApplicationEngine& engine, const char* context)
{
    logQtQuickGraphicsApi(firstQuickWindow(engine), context);
}

#if defined(Q_OS_LINUX) && QT_CONFIG(vulkan)
struct LinuxVulkanGpuCandidate
{
    uint32_t index = 0;
    QByteArray name;
    quint32 vendorId = 0;
    QByteArray cacheDeviceKey;
    VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    quint64 localMemoryBytes = 0;
    uint32_t apiVersion = 0;
    bool hasGraphicsComputePresentQueue = false;
    bool hasSwapchain = false;

    bool integrated() const { return type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU; }

    bool eligible() const
    {
        return type != VK_PHYSICAL_DEVICE_TYPE_CPU
            && hasGraphicsComputePresentQueue
            && hasSwapchain;
    }
};

static const char* linuxVulkanDeviceTypeName(VkPhysicalDeviceType type)
{
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "dedicated";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrated";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtual";
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return "software";
    case VK_PHYSICAL_DEVICE_TYPE_OTHER: return "other";
    default: return "unknown";
    }
}

static int linuxVulkanDevicePriority(VkPhysicalDeviceType type)
{
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 400;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 300;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 200;
    case VK_PHYSICAL_DEVICE_TYPE_OTHER: return 100;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return 0;
    default: return 0;
    }
}

static quint64 linuxVulkanLocalMemoryBytes(QVulkanFunctions* functions,
                                           VkPhysicalDevice physicalDevice)
{
    VkPhysicalDeviceMemoryProperties memoryProperties {};
    functions->vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memoryProperties);
    quint64 bytes = 0;
    for (uint32_t i = 0; i < memoryProperties.memoryHeapCount; ++i) {
        if (memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            bytes += memoryProperties.memoryHeaps[i].size;
    }
    return bytes;
}

static bool linuxVulkanHasSwapchain(QVulkanFunctions* functions,
                                    VkPhysicalDevice physicalDevice)
{
    uint32_t extensionCount = 0;
    if (functions->vkEnumerateDeviceExtensionProperties(
            physicalDevice, nullptr, &extensionCount, nullptr) != VK_SUCCESS
        || extensionCount == 0) {
        return false;
    }

    std::vector<VkExtensionProperties> extensions(extensionCount);
    if (functions->vkEnumerateDeviceExtensionProperties(
            physicalDevice, nullptr, &extensionCount, extensions.data()) != VK_SUCCESS) {
        return false;
    }
    return std::any_of(extensions.cbegin(), extensions.cend(), [](VkExtensionProperties const& extension) {
        return std::strcmp(extension.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0;
    });
}

static bool linuxVulkanHasGraphicsComputePresentQueue(QVulkanInstance& instance,
                                                       QVulkanFunctions* functions,
                                                       VkPhysicalDevice physicalDevice,
                                                       QWindow* probeWindow)
{
    uint32_t queueCount = 0;
    functions->vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueCount, nullptr);
    if (queueCount == 0)
        return false;

    std::vector<VkQueueFamilyProperties> queues(queueCount);
    functions->vkGetPhysicalDeviceQueueFamilyProperties(
        physicalDevice, &queueCount, queues.data());
    for (uint32_t i = 0; i < queueCount; ++i) {
        VkQueueFlags const required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        if ((queues[i].queueFlags & required) == required
            && instance.supportsPresent(physicalDevice, i, probeWindow)) {
            return true;
        }
    }
    return false;
}

static void configureLinuxVulkanGpuSelection()
{
    QByteArray const backend = qgetenv("QSG_RHI_BACKEND").trimmed().toLower();
    QByteArray const quickBackend = qgetenv("QT_QUICK_BACKEND").trimmed().toLower();
    bool const explicitVulkan = backend == QByteArrayLiteral("vulkan");

    if (qEnvironmentVariableIntValue("DECODIUM_DISABLE_LINUX_GPU_AUTOSELECT") != 0) {
        L("[GPUSEL] Linux GPU auto-selection disabled by environment");
        return;
    }
    if (qEnvironmentVariableIsSet("QT_VK_PHYSICAL_DEVICE_INDEX")) {
        L((QByteArray("[GPUSEL] Vulkan physical device index supplied by environment: ")
           + qgetenv("QT_VK_PHYSICAL_DEVICE_INDEX")).constData());
        return;
    }
    if (!quickBackend.isEmpty() || !qgetenv("QMLSCENE_DEVICE").trimmed().isEmpty()
        || (!backend.isEmpty() && !explicitVulkan)) {
        L("[GPUSEL] Linux Vulkan GPU auto-selection skipped: another graphics backend was requested");
        return;
    }

    QVulkanInstance instance;
    if (!instance.create()) {
        L((QByteArray("[GPUSEL] Vulkan probe unavailable; preserving Qt Linux fallback, error=")
           + QByteArray::number(instance.errorCode())).constData());
        return;
    }
    QVulkanFunctions* functions = instance.functions();
    if (!functions) {
        L("[GPUSEL] Vulkan probe has no instance functions; preserving Qt Linux fallback");
        return;
    }

    uint32_t physicalDeviceCount = 0;
    if (functions->vkEnumeratePhysicalDevices(
            instance.vkInstance(), &physicalDeviceCount, nullptr) != VK_SUCCESS
        || physicalDeviceCount == 0) {
        L("[GPUSEL] No Vulkan physical device found; preserving Qt Linux fallback");
        return;
    }

    std::vector<VkPhysicalDevice> physicalDevices(physicalDeviceCount);
    if (functions->vkEnumeratePhysicalDevices(
            instance.vkInstance(), &physicalDeviceCount, physicalDevices.data()) != VK_SUCCESS) {
        L("[GPUSEL] Vulkan device enumeration failed; preserving Qt Linux fallback");
        return;
    }

    QWindow probeWindow;
    probeWindow.setSurfaceType(QSurface::VulkanSurface);
    probeWindow.setVulkanInstance(&instance);
    probeWindow.create();

    std::vector<LinuxVulkanGpuCandidate> candidates;
    candidates.reserve(physicalDeviceCount);
    bool sawDedicatedDevice = false;
    for (uint32_t i = 0; i < physicalDeviceCount; ++i) {
        VkPhysicalDeviceProperties properties {};
        functions->vkGetPhysicalDeviceProperties(physicalDevices[i], &properties);

        LinuxVulkanGpuCandidate candidate;
        candidate.index = i;
        candidate.name = QByteArray(properties.deviceName);
        candidate.vendorId = properties.vendorID;
        candidate.cacheDeviceKey = QByteArray::number(properties.vendorID, 16) + '_'
            + QByteArray::number(properties.deviceID, 16) + '_'
            + QByteArray::number(properties.driverVersion) + '_'
            + QByteArray(reinterpret_cast<const char*>(properties.pipelineCacheUUID), VK_UUID_SIZE).toHex();
        candidate.type = properties.deviceType;
        candidate.apiVersion = properties.apiVersion;
        candidate.localMemoryBytes = linuxVulkanLocalMemoryBytes(functions, physicalDevices[i]);
        candidate.hasSwapchain = linuxVulkanHasSwapchain(functions, physicalDevices[i]);
        candidate.hasGraphicsComputePresentQueue =
            linuxVulkanHasGraphicsComputePresentQueue(
                instance, functions, physicalDevices[i], &probeWindow);
        sawDedicatedDevice = sawDedicatedDevice
            || candidate.type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;

        QByteArray message("[GPUSEL] Vulkan device");
        message += " index=" + QByteArray::number(candidate.index);
        message += " name=" + candidate.name;
        message += " type=" + QByteArray(linuxVulkanDeviceTypeName(candidate.type));
        message += " api=" + QByteArray::number(VK_VERSION_MAJOR(candidate.apiVersion));
        message += "." + QByteArray::number(VK_VERSION_MINOR(candidate.apiVersion));
        message += "." + QByteArray::number(VK_VERSION_PATCH(candidate.apiVersion));
        message += " local_mem_mib=" + QByteArray::number(candidate.localMemoryBytes / (1024 * 1024));
        message += " graphics_compute_present="
            + QByteArray::number(candidate.hasGraphicsComputePresentQueue ? 1 : 0);
        message += " swapchain=" + QByteArray::number(candidate.hasSwapchain ? 1 : 0);
        message += " eligible=" + QByteArray::number(candidate.eligible() ? 1 : 0);
        L(message.constData());
        candidates.push_back(std::move(candidate));
    }

    auto betterCandidate = [](LinuxVulkanGpuCandidate const& left,
                              LinuxVulkanGpuCandidate const& right) {
        if (left.eligible() != right.eligible())
            return !left.eligible();
        int const leftPriority = linuxVulkanDevicePriority(left.type);
        int const rightPriority = linuxVulkanDevicePriority(right.type);
        if (leftPriority != rightPriority)
            return leftPriority < rightPriority;
        return left.localMemoryBytes < right.localMemoryBytes;
    };
    auto best = std::max_element(candidates.cbegin(), candidates.cend(), betterCandidate);
    if (best == candidates.cend() || !best->eligible()) {
        L("[GPUSEL] No eligible hardware Vulkan device; preserving Qt Linux fallback");
        return;
    }

    auto const* selectedDevice = decodium::linux_graphics::automaticAlternativeForNvk(
        candidates, &*best, explicitVulkan);
    if (!selectedDevice) {
        decodium::linux_graphics::useSoftwareRendering();
        L("[GPUSEL] Automatic NVK selection avoided: no eligible Intel alternative; using Qt software rendering");
        return;
    }
    bool const avoidedNvk = selectedDevice != &*best;
    if (avoidedNvk)
        L("[GPUSEL] Automatic NVK selection avoided: using eligible Intel integrated GPU (issue #101)");

    // Do not force Vulkan on ordinary single/iGPU Linux systems. Hybrid systems
    // switch to Vulkan so Qt can address the dedicated adapter explicitly. If a
    // dedicated adapter was enumerated but did not qualify, the sorted choice is
    // the integrated hardware fallback. An explicit Vulkan request always gets
    // the best eligible hardware device.
    bool const bestIsDedicated = selectedDevice->type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    if (!explicitVulkan && !bestIsDedicated && !sawDedicatedDevice) {
        L("[GPUSEL] No dedicated Vulkan GPU found; preserving Qt automatic integrated-GPU path");
        return;
    }

    qputenv("QT_VK_PHYSICAL_DEVICE_INDEX", QByteArray::number(selectedDevice->index));
    if (backend.isEmpty())
        qputenv("QSG_RHI_BACKEND", "vulkan");
    QCoreApplication::instance()->setProperty("decodiumVulkanCacheDeviceKey", selectedDevice->cacheDeviceKey);

    QByteArray selected("[GPUSEL] Selected Linux GPU");
    selected += " index=" + QByteArray::number(selectedDevice->index);
    selected += " name=" + selectedDevice->name;
    selected += " type=" + QByteArray(linuxVulkanDeviceTypeName(selectedDevice->type));
    selected += avoidedNvk ? " policy=nvk_intel_fallback"
        : (bestIsDedicated ? " policy=prefer_dedicated" : " policy=integrated_fallback");
    selected += " backend=vulkan";
    L(selected.constData());
}
#elif defined(Q_OS_LINUX)
static void configureLinuxVulkanGpuSelection()
{
    L("[GPUSEL] This Qt build has no Vulkan support; preserving Qt Linux fallback");
}
#endif

#ifdef Q_OS_WIN
// The event-loop watchdog can only report a stall after it has ended. This
// thread looks at the main thread WHILE it is stuck and records which module
// holds it and whether Windows is running a modal move, resize or menu loop.
class MainThreadStallRecorder final : public QThread
{
public:
    explicit MainThreadStallRecorder(QObject* parent)
        : QThread(parent)
        , m_mainThreadId(GetCurrentThreadId())
        , m_mainThread(OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, m_mainThreadId))
    {
        m_clock.start();
        setObjectName(QStringLiteral("decodiumStallRecorder"));
    }

    ~MainThreadStallRecorder() override
    {
        requestInterruption();
        wait();
        if (m_mainThread)
            CloseHandle(m_mainThread);
    }

    void beat() { m_lastBeatMs.store(m_clock.elapsed(), std::memory_order_relaxed); }

protected:
    void run() override
    {
        qint64 reportedBeat = -1;
        qint64 lastReportMs = -kMinReportGapMs;
        while (!isInterruptionRequested()) {
            msleep(200);
            qint64 const beatMs = m_lastBeatMs.load(std::memory_order_relaxed);
            qint64 const nowMs = m_clock.elapsed();
            DWORD const clipboard = GetClipboardSequenceNumber();
            if (clipboard != m_clipboard) {
                m_clipboard = clipboard;
                m_clipboardChangeMs = nowMs;
            }
            if (beatMs < 0 || beatMs == reportedBeat || nowMs - beatMs < kStallMs
                || nowMs - lastReportMs < kMinReportGapMs)
                continue;
            reportedBeat = beatMs;
            lastReportMs = nowMs;
            // A change just before the stall points at the clipboard.
            report(nowMs - beatMs, m_clipboardChangeMs >= beatMs - 1000);
        }
    }

private:
    static constexpr qint64 kStallMs = 1000;
    static constexpr qint64 kMinReportGapMs = 10000;

    void report(qint64 stalledMs, bool clipboardChanged)
    {
        GUITHREADINFO gui {};
        gui.cbSize = sizeof(gui);
        bool const haveGui = GetGUIThreadInfo(m_mainThreadId, &gui) != FALSE;

        // Nothing may allocate or log while the main thread is suspended: it
        // could be holding the heap or the logger lock.
        DWORD64 address = 0;
        if (m_mainThread && SuspendThread(m_mainThread) != static_cast<DWORD>(-1)) {
            CONTEXT context {};
            context.ContextFlags = CONTEXT_CONTROL;
            if (GetThreadContext(m_mainThread, &context)) {
#if defined(_M_X64) || defined(__x86_64__)
                address = context.Rip;
#elif defined(_M_ARM64) || defined(__aarch64__)
                address = context.Pc;
#endif
            }
            ResumeThread(m_mainThread);
        }

        QString where = QStringLiteral("unknown");
        HMODULE module = nullptr;
        if (address
            && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                                      | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                  reinterpret_cast<LPCWSTR>(static_cast<quintptr>(address)), &module)) {
            wchar_t path[MAX_PATH] {};
            DWORD const length = GetModuleFileNameW(module, path, MAX_PATH);
            where = QFileInfo(QString::fromWCharArray(path, static_cast<int>(length))).fileName()
                + QStringLiteral("+0x")
                + QString::number(static_cast<quintptr>(address) - reinterpret_cast<quintptr>(module), 16);
        }
        qInfo().noquote()
            << "[MAINSTALL] main thread still blocked"
            << "ms=" << stalledMs
            << "at=" << where
            << "clipboard_changed=" << (clipboardChanged ? 1 : 0)
            << "move_size=" << (haveGui && (gui.flags & GUI_INMOVESIZE) ? 1 : 0)
            << "menu=" << (haveGui && (gui.flags & (GUI_INMENUMODE | GUI_SYSTEMMENUMODE | GUI_POPUPMENUMODE)) ? 1 : 0);
    }

    DWORD const m_mainThreadId;
    HANDLE const m_mainThread;
    QElapsedTimer m_clock;
    std::atomic<qint64> m_lastBeatMs {-1};
    DWORD m_clipboard {GetClipboardSequenceNumber()};
    qint64 m_clipboardChangeMs {-1000000};
};
#endif

static void installMainThreadWatchdog(QObject* parent, DecodiumBridge* bridge)
{
    constexpr int kIntervalMs = 25;
    constexpr qint64 kStallThresholdMs = 90;
    constexpr qint64 kAdaptiveStartupGraceMs = 15000;

    auto* timer = new QTimer(parent);
    timer->setObjectName(QStringLiteral("decodiumMainThreadWatchdog"));
    timer->setTimerType(Qt::PreciseTimer);
    timer->setInterval(kIntervalMs);

    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    auto lastNs = std::make_shared<qint64>(clock->nsecsElapsed());
    auto stallCount = std::make_shared<int>(0);
    auto metricLastLogMs = std::make_shared<qint64>(clock->elapsed());
    auto metricSamples = std::make_shared<int>(0);
    auto metricAccumMs = std::make_shared<qint64>(0);
    auto metricMaxMs = std::make_shared<qint64>(0);
    auto lastRenderEpoch = std::make_shared<quint64>(
        bridge ? bridge->mainWindowRenderEpoch() : 0);

    QObject::connect(timer, &QTimer::timeout, parent,
                     [clock,
                      lastNs,
                      stallCount,
                      metricLastLogMs,
                      metricSamples,
                      metricAccumMs,
                      metricMaxMs,
                      lastRenderEpoch,
                      bridge]() {
        qint64 const nowNs = clock->nsecsElapsed();
        qint64 const nowMs = clock->elapsed();
        if (bridge) {
            quint64 const renderEpoch = bridge->mainWindowRenderEpoch();
            if (!bridge->mainWindowRenderActive()
                || renderEpoch != *lastRenderEpoch) {
                // Minimising a native window can suspend this timer. Ignore
                // the elapsed interval on either side of the corresponding
                // QML visibility event rather than treating it as a real UI
                // stall and throttling the panadapter for several seconds.
                *lastRenderEpoch = renderEpoch;
                *lastNs = nowNs;
                return;
            }
        }
        qint64 const deltaMs = (nowNs - *lastNs) / 1000000;
        *lastNs = nowNs;
        if (deltaMs < kStallThresholdMs)
            return;

        if (bridge && nowMs >= kAdaptiveStartupGraceMs) {
            bridge->noteMainThreadMicroStall(deltaMs);
        }

        ++(*stallCount);
        ++(*metricSamples);
        *metricAccumMs += deltaMs;
        *metricMaxMs = qMax(*metricMaxMs, deltaMs);

        if (nowMs - *metricLastLogMs < 10000)
            return;

        qInfo().noquote()
            << "[MAINWATCH] event_loop_stalls"
            << "samples=" << *metricSamples
            << "avg_ms=" << (*metricSamples > 0 ? *metricAccumMs / *metricSamples : 0)
            << "max_ms=" << *metricMaxMs
            << "threshold_ms=" << kStallThresholdMs
            << "stalls_total=" << *stallCount
            << "monitoring=" << (bridge && bridge->monitoring() ? 1 : 0)
            << "tx=" << (bridge && bridge->transmitting() ? 1 : 0)
            << "tune=" << (bridge && bridge->tuning() ? 1 : 0)
            << "spectrum_visible=" << (bridge && bridge->spectrumVisible() ? 1 : 0)
            << "fps_cap=" << (bridge ? bridge->spectrumFpsCap() : -1);
        *metricLastLogMs = nowMs;
        *metricSamples = 0;
        *metricAccumMs = 0;
        *metricMaxMs = 0;
    });

#ifdef Q_OS_WIN
    auto* recorder = new MainThreadStallRecorder(parent);
    QObject::connect(timer, &QTimer::timeout, recorder, [recorder]() { recorder->beat(); });
    recorder->start(QThread::LowPriority);
#endif

    timer->start();
    qInfo().noquote()
        << "[MAINWATCH] event loop watchdog active"
        << "interval_ms=" << kIntervalMs
        << "threshold_ms=" << kStallThresholdMs
        << "adaptive_grace_ms=" << kAdaptiveStartupGraceMs;
}

#ifdef Q_OS_WIN
static bool hasCommandLineSwitch(int argc, char* argv[], const char* name)
{
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == QLatin1String(name))
            return true;
    }
    return false;
}

static QString slowQmlStartupFlagPath()
{
    return QDir {QStandardPaths::writableLocation(QStandardPaths::TempLocation)}
        .absoluteFilePath(QStringLiteral("decodium-slow-qml-startup.flag"));
}

static QString graphicsStartupPendingFlagPath()
{
    return QDir {QStandardPaths::writableLocation(QStandardPaths::TempLocation)}
        .absoluteFilePath(QStringLiteral("decodium-gpu-startup-pending.flag"));
}

static QString graphicsRuntimeCrashFlagPath()
{
    return QDir {QStandardPaths::writableLocation(QStandardPaths::TempLocation)}
        .absoluteFilePath(QStringLiteral("decodium-gpu-runtime-crash.flag"));
}

static QString persistentD3d11FallbackKey()
{
    return QStringLiteral("Graphics/PersistentD3D11FallbackAfterD3D12Failure");
}

static QString persistentD3d11FallbackReasonKey()
{
    return QStringLiteral("Graphics/PersistentD3D11FallbackReason");
}

static QString persistentD3d11FallbackUtcKey()
{
    return QStringLiteral("Graphics/PersistentD3D11FallbackUtc");
}

static QString persistentGraphicsFallbackModeKey()
{
    return QStringLiteral("Graphics/PersistentFallbackMode");
}

static QString resetSafeGraphicsNextLaunchKey()
{
    return QStringLiteral("Graphics/ResetSafeGraphicsNextLaunch");
}

static bool resetSafeGraphicsRequestedInSettings()
{
    QSettings settings {QSettings::IniFormat, QSettings::UserScope,
                        QStringLiteral("Decodium"), QStringLiteral("Decodium3")};
    return settings.value(resetSafeGraphicsNextLaunchKey(), false).toBool();
}

static void clearResetSafeGraphicsRequest()
{
    QSettings settings {QSettings::IniFormat, QSettings::UserScope,
                        QStringLiteral("Decodium"), QStringLiteral("Decodium3")};
    settings.remove(resetSafeGraphicsNextLaunchKey());
    settings.sync();
}

static void writePersistentD3d11Fallback(const QString& reason)
{
    QSettings settings {QSettings::IniFormat, QSettings::UserScope,
                        QString::fromLatin1(DecodiumStorageMigration::organizationName()),
                        QStringLiteral("Decodium")};
    settings.setValue(persistentD3d11FallbackKey(), true);
    settings.setValue(persistentD3d11FallbackReasonKey(), reason);
    settings.setValue(persistentD3d11FallbackUtcKey(),
                      QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    settings.setValue(persistentGraphicsFallbackModeKey(), QStringLiteral("d3d11"));
    settings.sync();
}

static QByteArray persistentGraphicsFallbackMode()
{
    QSettings settings {QSettings::IniFormat, QSettings::UserScope,
                        QString::fromLatin1(DecodiumStorageMigration::organizationName()),
                        QStringLiteral("Decodium")};
    QByteArray mode = settings.value(persistentGraphicsFallbackModeKey()).toByteArray().trimmed().toLower();
    if (mode.isEmpty() && settings.value(persistentD3d11FallbackKey(), false).toBool())
        mode = QByteArrayLiteral("d3d11");
    if (mode != QByteArrayLiteral("d3d11")
        && mode != QByteArrayLiteral("warp")
        && mode != QByteArrayLiteral("software")) {
        mode.clear();
    }
    return mode;
}

static void writePersistentGraphicsFallback(const QByteArray& mode, const QString& reason)
{
    QSettings settings {QSettings::IniFormat, QSettings::UserScope,
                        QString::fromLatin1(DecodiumStorageMigration::organizationName()),
                        QStringLiteral("Decodium")};
    settings.setValue(persistentGraphicsFallbackModeKey(), QString::fromLatin1(mode));
    settings.setValue(persistentD3d11FallbackKey(), mode == QByteArrayLiteral("d3d11"));
    settings.setValue(persistentD3d11FallbackReasonKey(), reason);
    settings.setValue(persistentD3d11FallbackUtcKey(),
                      QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    settings.sync();
}

static void clearPersistentD3d11Fallback()
{
    QSettings settings {QSettings::IniFormat, QSettings::UserScope,
                        QString::fromLatin1(DecodiumStorageMigration::organizationName()),
                        QStringLiteral("Decodium")};
    settings.remove(persistentD3d11FallbackKey());
    settings.remove(persistentD3d11FallbackReasonKey());
    settings.remove(persistentD3d11FallbackUtcKey());
    settings.remove(persistentGraphicsFallbackModeKey());
    settings.sync();
}

static QString startupLogPath()
{
    return QDir {QStandardPaths::writableLocation(QStandardPaths::TempLocation)}
        .absoluteFilePath(QStringLiteral("decodium-start.log"));
}

static QDateTime startupLogTimestamp(const QString& line)
{
    static QRegularExpression const timestampPattern {
        QStringLiteral(R"(^\[(\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3})\])")
    };
    auto const match = timestampPattern.match(line);
    if (!match.hasMatch()) {
        return {};
    }
    QDateTime ts = QDateTime::fromString(match.captured(1),
                                         QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    if (ts.isValid()) {
        ts.setTimeSpec(Qt::LocalTime);
    }
    return ts;
}

static bool previousStartupLogShowsSlowQml()
{
    QFile file {startupLogPath()};
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }

    qint64 constexpr maxBytesToInspect = 2LL * 1024LL * 1024LL;
    if (file.size() > maxBytesToInspect) {
        file.seek(file.size() - maxBytesToInspect);
    }
    QString recent = QString::fromLocal8Bit(file.readAll());
    // Inspect only the previous launch. main() has already logged a fresh
    // "main() START" for this process, so older watchdog lines must not keep
    // Windows trapped in safe graphics forever.
    QString const startMarker = QStringLiteral("main() START");
    int const currentStart = recent.lastIndexOf(startMarker);
    if (currentStart > 0) {
        int const previousStart = recent.lastIndexOf(startMarker, currentStart - 1);
        recent = previousStart >= 0
            ? recent.mid(previousStart, currentStart - previousStart)
            : recent.left(currentStart);
    }
    if (recent.contains(QRegularExpression(QStringLiteral(
            R"(QML LOAD WATCHDOG: .* still running after ([6-9]\d|[1-9]\d{2,}) s)")))) {
        return true;
    }
    if (recent.contains(QRegularExpression(QStringLiteral(
            R"(BootLoader watchdog: Main\.qml still loading after ([1-9]\d+) s)")))) {
        return true;
    }

    QRegularExpression const qmlLoadedMs {
        QStringLiteral(R"(Main\.qml (?:loaded OK|created as top-level window).* in ([1-9]\d{4,}) ms)")
    };
    auto it = qmlLoadedMs.globalMatch(recent);
    while (it.hasNext()) {
        auto const match = it.next();
        if (match.captured(1).toLongLong() >= 30000) {
            return true;
        }
    }

    QDateTime mainLoadStarted;
    for (QString const& line : recent.split(QLatin1Char('\n'))) {
        QDateTime const ts = startupLogTimestamp(line);
        if (!ts.isValid()) {
            continue;
        }
        if (line.contains(QStringLiteral("BootLoader: starting Main.qml load"))) {
            mainLoadStarted = ts;
            continue;
        }
        if (!mainLoadStarted.isValid()) {
            continue;
        }
        bool const mainReady =
            line.contains(QStringLiteral("Main.qml startup +0 ms"))
            || line.contains(QStringLiteral("Main.qml Component.onCompleted"))
            || line.contains(QStringLiteral("BootLoader: Loader status = 1 ready"))
            || line.contains(QStringLiteral("BootLoader: Main.qml loaded OK"))
            || line.contains(QStringLiteral("BootLoader: Main.qml created as top-level window"));
        if (mainReady && mainLoadStarted.msecsTo(ts) >= 30000) {
            return true;
        }
    }

    return recent.contains(QStringLiteral("Main.qml async load watchdog wrote safe graphics marker"));
}

static void writeSlowQmlStartupFlag(const QByteArray& flagPath, const QByteArray& reason)
{
    QFile flagFile {QString::fromLocal8Bit(flagPath)};
    if (!flagFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return;

    flagFile.write(reason);
    flagFile.write("\n");
}

static QByteArray readSmallTextFile(const QString& path, qint64 maxBytes = 4096)
{
    QFile file {path};
    if (!file.open(QIODevice::ReadOnly))
        return {};

    return file.read(maxBytes);
}

static QByteArray graphicsStartupFlagBackend(const QString& path)
{
    QByteArray const content = readSmallTextFile(path).trimmed().toLower();
    for (QByteArray const& line : content.split('\n')) {
        QByteArray trimmed = line.trimmed();
        if (trimmed.startsWith("backend="))
            return trimmed.mid(int(sizeof("backend=") - 1)).trimmed();
    }
    return {};
}

static void writeWindowsGraphicsStartupFlag(const QString& flagPath,
                                            const QByteArray& backend,
                                            const QByteArray& reason)
{
    QFile flagFile {flagPath};
    if (!flagFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return;

    if (!backend.isEmpty()) {
        flagFile.write("backend=");
        flagFile.write(backend);
        flagFile.write("\n");
    }
    flagFile.write("reason=");
    flagFile.write(reason);
    flagFile.write("\n");
}

static bool runWindowsGraphicsStartupSupervisor(int argc, char* argv[], int *exitCode)
{
    if (hasCommandLineSwitch(argc, argv, "--decodium-graphics-worker")
        || hasCommandLineSwitch(argc, argv, "--help")
        || hasCommandLineSwitch(argc, argv, "-h")
        || hasCommandLineSwitch(argc, argv, "--version")) {
        return false;
    }

    QString const markerPath = graphicsStartupPendingFlagPath();
    bool const commandLineResetRequested =
        hasCommandLineSwitch(argc, argv, "--reset-safe-graphics");
    bool const settingsResetRequested = resetSafeGraphicsRequestedInSettings();
    if (commandLineResetRequested || settingsResetRequested)
        QFile::remove(markerPath);
    std::wstring baseCommandLine = GetCommandLineW();
    if (settingsResetRequested && !commandLineResetRequested)
        baseCommandLine += L" --reset-safe-graphics";
    constexpr int kMaxAttempts = 4;

    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        std::wstring commandLine = baseCommandLine;
        commandLine += L" --decodium-graphics-worker";
        if (attempt > 0)
            commandLine += L" --decodium-graphics-recovery";
        std::vector<wchar_t> mutableCommandLine(commandLine.begin(), commandLine.end());
        mutableCommandLine.push_back(L'\0');

        STARTUPINFOW startupInfo {};
        startupInfo.cb = sizeof(startupInfo);
        PROCESS_INFORMATION processInfo {};
        BOOL const created = CreateProcessW(nullptr,
                                            mutableCommandLine.data(),
                                            nullptr,
                                            nullptr,
                                            TRUE,
                                            0,
                                            nullptr,
                                            nullptr,
                                            &startupInfo,
                                            &processInfo);
        if (!created) {
            L((QByteArray("Windows graphics supervisor could not launch worker, error=")
               + QByteArray::number(GetLastError())).constData());
            return false;
        }

        CloseHandle(processInfo.hThread);
        bool markerObserved = QFile::exists(markerPath);
        for (;;) {
            DWORD const waitResult = WaitForSingleObject(processInfo.hProcess, 250);
            bool const markerExists = QFile::exists(markerPath);
            markerObserved = markerObserved || markerExists;

            if (waitResult == WAIT_OBJECT_0) {
                DWORD workerExitCode = 1;
                GetExitCodeProcess(processInfo.hProcess, &workerExitCode);
                CloseHandle(processInfo.hProcess);

                QByteArray const failedBackend = markerExists
                    ? graphicsStartupFlagBackend(markerPath)
                    : QByteArray {};
                bool const canRetry = workerExitCode != 0
                    && markerExists
                    && failedBackend != QByteArrayLiteral("software")
                    && attempt + 1 < kMaxAttempts;
                if (canRetry) {
                    L((QByteArray("Windows graphics startup failed with backend=")
                       + failedBackend
                       + "; supervisor is retrying the next fallback").constData());
                    break;
                }

                if (workerExitCode != 0
                    && markerExists
                    && failedBackend == QByteArrayLiteral("software")) {
                    MessageBoxW(nullptr,
                                L"Decodium could not initialize even the Qt software renderer. "
                                L"Please reinstall Decodium and send decodium-start.log to support.",
                                L"Decodium - Graphics startup error",
                                MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
                }
                *exitCode = static_cast<int>(workerExitCode);
                return true;
            }

            if (waitResult == WAIT_FAILED) {
                CloseHandle(processInfo.hProcess);
                L((QByteArray("Windows graphics supervisor wait failed, error=")
                   + QByteArray::number(GetLastError())).constData());
                return false;
            }

            if (markerObserved && !markerExists) {
                CloseHandle(processInfo.hProcess);
                *exitCode = 0;
                return true;
            }
        }
    }

    *exitCode = -1;
    return true;
}

static void removeFileIfExists(const QString& path)
{
    if (QFile::exists(path))
        QFile::remove(path);
}

static QString sanitizedCacheComponent(QString value)
{
    value.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]+")), QStringLiteral("_"));
    value = value.trimmed();
    return value.isEmpty() ? QStringLiteral("default") : value;
}

static QByteArray windowsQmlContentFingerprint(QString *qmlRootPath = nullptr)
{
    QElapsedTimer profileTimer;
    const bool profile = startupProfileEnabled();
    if (profile)
        profileTimer.start();
    quint64 bytesRead = 0;
    QString const qmlRoot = QDir(QCoreApplication::applicationDirPath())
        .absoluteFilePath(QStringLiteral("qml"));
    if (qmlRootPath)
        *qmlRootPath = qmlRoot;

    QDir const rootDir {qmlRoot};
    if (!rootDir.exists())
        return QCryptographicHash::hash(
            QByteArrayLiteral("missing-qml-root\n") + qmlRoot.toUtf8(),
            QCryptographicHash::Sha256).toHex().left(16);

    QStringList qmlFiles;
    QDirIterator iterator(
        qmlRoot,
        QStringList {
            QStringLiteral("*.qml"),
            QStringLiteral("*.js"),
            QStringLiteral("*.mjs"),
            QStringLiteral("qmldir"),
            QStringLiteral("*.qmltypes")
        },
        QDir::Files | QDir::Readable,
        QDirIterator::Subdirectories);
    while (iterator.hasNext())
        qmlFiles.push_back(iterator.next());

    std::sort(qmlFiles.begin(), qmlFiles.end(),
              [&rootDir](const QString& lhs, const QString& rhs) {
                  return rootDir.relativeFilePath(lhs)
                      .compare(rootDir.relativeFilePath(rhs), Qt::CaseSensitive) < 0;
              });

    QCryptographicHash hash {QCryptographicHash::Sha256};
    for (const QString& filePath : qmlFiles) {
        QString relativePath = rootDir.relativeFilePath(filePath);
        relativePath.replace('\\', '/');
        hash.addData(relativePath.toUtf8());
        hash.addData(QByteArrayLiteral("\n"));

        QFile file {filePath};
        if (!file.open(QIODevice::ReadOnly)) {
            hash.addData(QByteArrayLiteral("<unreadable>\n"));
            continue;
        }
        while (!file.atEnd()) {
            QByteArray const chunk = file.read(64 * 1024);
            bytesRead += static_cast<quint64>(chunk.size());
            hash.addData(chunk);
        }
        hash.addData(QByteArrayLiteral("\n"));
    }
    if (profile) {
        startupProfileLog(QStringLiteral("qml_fingerprint_ms=%1 files=%2 bytes=%3")
            .arg(profileTimer.elapsed()).arg(qmlFiles.size()).arg(bytesRead));
    }
    return hash.result().toHex().left(16);
}

static QString windowsQmlDiskCachePath(const QString& configName,
                                       QByteArray *qmlFingerprint = nullptr,
                                       QString *qmlRootPath = nullptr)
{
    QString basePath = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (basePath.isEmpty()) {
        basePath = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    }

    QByteArray const contentFingerprint = windowsQmlContentFingerprint(qmlRootPath);
    if (qmlFingerprint)
        *qmlFingerprint = contentFingerprint;

    QByteArray cacheSeed;
    cacheSeed += QDir::cleanPath(QCoreApplication::applicationDirPath()).toUtf8();
    cacheSeed += '\n';
    cacheSeed += QByteArray(FORK_RELEASE_VERSION);
    cacheSeed += '\n';
    cacheSeed += qVersion();
    cacheSeed += '\n';
    cacheSeed += QSysInfo::buildAbi().toUtf8();
    cacheSeed += '\n';
    cacheSeed += contentFingerprint;
    if (!configName.isEmpty()) {
        cacheSeed += '\n';
        cacheSeed += configName.toUtf8();
    }

    QString const installHash = QString::fromLatin1(
        QCryptographicHash::hash(cacheSeed, QCryptographicHash::Sha256).toHex().left(16));
    QString const versionComponent = sanitizedCacheComponent(QStringLiteral(FORK_RELEASE_VERSION));
    return QDir {basePath}.absoluteFilePath(
        QStringLiteral("qmlcache/%1/%2").arg(versionComponent, installHash));
}

static void configureWindowsQmlDiskCache(const QString& configName)
{
    if (qEnvironmentVariableIsSet("DECODIUM_DISABLE_QML_CACHE")
        || qEnvironmentVariableIsSet("QML_DISABLE_DISK_CACHE")) {
        return;
    }

    if (qEnvironmentVariableIsSet("QML_DISK_CACHE_PATH")) {
        QByteArray msg("QML disk cache path from environment: ");
        msg += qgetenv("QML_DISK_CACHE_PATH");
        L(msg.constData());
        return;
    }

    QByteArray qmlFingerprint;
    QString qmlRootPath;
    QString const cachePath = windowsQmlDiskCachePath(
        configName, &qmlFingerprint, &qmlRootPath);
    if (!QDir().mkpath(cachePath)) {
        L(("QML disk cache path could not be created: " + cachePath.toLocal8Bit()).constData());
        return;
    }

    qputenv("QML_DISK_CACHE_PATH", QDir::toNativeSeparators(cachePath).toLocal8Bit());
    L(("QML content fingerprint: " + qmlFingerprint
       + " root=" + QDir::toNativeSeparators(qmlRootPath).toLocal8Bit()).constData());
    L(("QML disk cache path isolated: " + cachePath.toLocal8Bit()).constData());
}
#endif

#ifdef Q_OS_WIN
static QString g_windowsIconFilePath;
static HICON g_windowsIconSmall {nullptr};
static HICON g_windowsIconBig {nullptr};
#endif

static QIcon loadDecodiumApplicationIcon()
{
#ifdef Q_OS_WIN
    QStringList const candidates {
        QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("decodium.ico")),
        QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("icons/windows-icons/decodium.ico"))
    };
    for (QString const& candidate : candidates) {
        if (!QFileInfo::exists(candidate))
            continue;
        QIcon icon(candidate);
        if (!icon.isNull()) {
            g_windowsIconFilePath = candidate;
            return icon;
        }
    }
#endif

    return QIcon(QStringLiteral(":/icon_128x128.png"));
}

#ifdef Q_OS_WIN
static HICON loadWindowsIconFromFile(int width, int height)
{
    if (g_windowsIconFilePath.isEmpty())
        return nullptr;

    return static_cast<HICON>(LoadImageW(nullptr,
                                         reinterpret_cast<LPCWSTR>(g_windowsIconFilePath.utf16()),
                                         IMAGE_ICON,
                                         width,
                                         height,
                                         LR_LOADFROMFILE));
}

static void applyApplicationIconToTopLevelWindows(QIcon const& icon)
{
    if (icon.isNull())
        return;

    for (QWindow *window : QGuiApplication::topLevelWindows()) {
        if (!window)
            continue;

        window->setIcon(icon);

        HWND hwnd = reinterpret_cast<HWND>(window->winId());
        if (!hwnd)
            continue;

        if (!g_windowsIconSmall) {
            g_windowsIconSmall = loadWindowsIconFromFile(GetSystemMetrics(SM_CXSMICON),
                                                         GetSystemMetrics(SM_CYSMICON));
        }
        if (!g_windowsIconBig) {
            g_windowsIconBig = loadWindowsIconFromFile(GetSystemMetrics(SM_CXICON),
                                                       GetSystemMetrics(SM_CYICON));
        }
        if (g_windowsIconSmall) {
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(g_windowsIconSmall));
        }
        if (g_windowsIconBig) {
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(g_windowsIconBig));
        }
    }
}

static void setWindowsAppUserModelId()
{
    using SetAppIdFn = HRESULT (WINAPI *)(PCWSTR);
    HMODULE shell32 = LoadLibraryW(L"shell32.dll");
    if (!shell32)
        return;

    FARPROC proc = GetProcAddress(shell32, "SetCurrentProcessExplicitAppUserModelID");
    if (proc) {
        SetAppIdFn setAppId = nullptr;
        static_assert(sizeof(setAppId) == sizeof(proc),
                      "Unexpected function pointer size");
        std::memcpy(&setAppId, &proc, sizeof(setAppId));
        setAppId(L"IU8LMC.Decodium4");
    }

    FreeLibrary(shell32);
}

static void scheduleWindowsTaskbarIconRefresh(QObject *context, QIcon const& icon)
{
    if (!context || icon.isNull())
        return;

    QObject::connect(qGuiApp, &QGuiApplication::focusWindowChanged, context,
                     [icon] (QWindow *) {
                         applyApplicationIconToTopLevelWindows(icon);
                     });

    for (int delayMs : {0, 250, 750, 1500, 3000, 5000, 10000, 30000, 60000}) {
        QTimer::singleShot(delayMs, context, [icon] {
            applyApplicationIconToTopLevelWindows(icon);
        });
    }
}
#endif

static bool isIgnorableShutdownQmlMessage(const QString& msg)
{
    return msg.contains(".qml:");
}

static void logQmlWarnings(const QList<QQmlError>& warnings)
{
    for (const QQmlError& warning : warnings) {
        const QString warningText = warning.toString();
        if (g_shuttingDown.load(std::memory_order_relaxed)
            && isIgnorableShutdownQmlMessage(warningText)) {
            continue;
        }
        L(warningText.toLocal8Bit().constData());
    }
}

static void qtMsgHandler(QtMsgType, const QMessageLogContext&, const QString& msg) {
    if (msg.contains("Main window closing - shutting down application")) {
        g_shuttingDown.store(true, std::memory_order_relaxed);
    }
#ifdef Q_OS_LINUX
    if (g_linuxGraphicsRecovery && g_linuxGraphicsRecovery->record(msg)) {
        L(g_linuxGraphicsRecovery->persisted()
              ? "[GPU-RECOVERY] Graphics device loss recorded; next automatic launch will use software rendering"
              : "[GPU-RECOVERY] WARNING: could not persist graphics device-loss recovery marker");
        if (auto* application = QCoreApplication::instance()) {
            // Never switch graphics APIs, stop CAT or destroy QML windows
            // inside a render-thread message callback. Exit on the GUI thread.
            QMetaObject::invokeMethod(application, [] {
                L("[GPU-RECOVERY] Requesting orderly shutdown after graphics device loss; no automatic restart");
                QCoreApplication::exit(1);
            }, Qt::QueuedConnection);
        }
    }
#endif
#ifdef Q_OS_WIN
    if (msg.startsWith(QStringLiteral("DirectWrite: CreateFontFaceFromHDC() failed"))
        && msg.contains(QStringLiteral("MS Sans Serif"), Qt::CaseInsensitive)) {
        return;
    }
    if (msg.contains(QStringLiteral("Failed to create D3D12 device"), Qt::CaseInsensitive)
        || (msg.contains(QStringLiteral("D3D12"), Qt::CaseInsensitive)
            && msg.contains(QStringLiteral("0x887a0004"), Qt::CaseInsensitive))) {
        bool const firstFailure = !g_windowsD3d12DeviceFailed.exchange(true, std::memory_order_relaxed);
        if (firstFailure) {
            QString const reason =
                QStringLiteral("D3D12 device creation failed; use persistent D3D11 hardware fallback");
            writeWindowsGraphicsStartupFlag(graphicsStartupPendingFlagPath(),
                                            QByteArrayLiteral("d3d12"),
                                            reason.toLocal8Bit());
            writePersistentD3d11Fallback(reason);
            L("Windows D3D12 device failure persisted; automatic launches will use D3D11 hardware renderer");
        }
    }
#endif
    // Performance telemetry can originate from the GUI or scene-graph render
    // thread. Keep it off the synchronous startup-file/stderr path: L() opens
    // and closes a file for every line, which can itself create the stall the
    // telemetry is measuring on Windows. The diagnostic writer is ordered and
    // asynchronous, so these records remain available for support analysis.
    if (msg.startsWith(QStringLiteral("[PANMETRIC]"))
        || msg.startsWith(QStringLiteral("[MAINWATCH]"))
        || msg.startsWith(QStringLiteral("[MAINDISPATCH]"))
        || msg.startsWith(QStringLiteral("[GPUDBG] Panadapter waterfall GPU persistent upload"))) {
        DIAG_INFO(msg);
        return;
    }
    if (g_shuttingDown.load(std::memory_order_relaxed) && isIgnorableShutdownQmlMessage(msg))
        return;
    if (msg.startsWith(QStringLiteral("[TX-TL]"))
        || msg.startsWith(QStringLiteral("TX legacy bridge payload"))
        || msg.startsWith(QStringLiteral("TX mac PCM payload"))) {
        DIAG_INFO(msg);
        return;
    }
    L(msg.toLocal8Bit().constData());
}

static void registerLegacySettingsStreamTypes()
{
    qRegisterMetaType<FrequencyList_v2_101::Item>("Item_v2_101");
    qRegisterMetaType<FrequencyList_v2_101::FrequencyItems>("FrequencyItems_v2_101");
    qRegisterMetaType<FrequencyList_v2::Item>("Item_v2");
    qRegisterMetaType<FrequencyList_v2::FrequencyItems>("FrequencyItems_v2");
    qRegisterMetaType<FrequencyList::Item>("Item");
    qRegisterMetaType<FrequencyList::FrequencyItems>("FrequencyItems");
    qRegisterMetaType<Configuration::DataMode>("Configuration::DataMode");
    qRegisterMetaType<Configuration::Type2MsgGen>("Configuration::Type2MsgGen");
    qRegisterMetaType<StationList::Station>("Station");
    qRegisterMetaType<StationList::Stations>("Stations");
    qRegisterMetaType<TransceiverFactory::DataBits>("TransceiverFactory::DataBits");
    qRegisterMetaType<TransceiverFactory::StopBits>("TransceiverFactory::StopBits");
    qRegisterMetaType<TransceiverFactory::Handshake>("TransceiverFactory::Handshake");
    qRegisterMetaType<TransceiverFactory::PTTMethod>("TransceiverFactory::PTTMethod");
    qRegisterMetaType<TransceiverFactory::TXAudioSource>("TransceiverFactory::TXAudioSource");
    qRegisterMetaType<TransceiverFactory::SplitMode>("TransceiverFactory::SplitMode");
    qRegisterMetaType<WFPalette::Colours>("Colours");
    qRegisterMetaType<IARURegions::Region>("IARURegions::Region");
    qRegisterMetaType<DecodeHighlightingModel::HighlightInfo>("HighlightInfo");
    qRegisterMetaType<DecodeHighlightingModel::HighlightItems>("HighlightItems");
    qRegisterMetaType<QVector<short>>("QVector<short>");
    qRegisterMetaType<QVector<float>>("QVector<float>");
}

static bool ensureLegacySqliteDatabase()
{
    QDir writeableDataDir {QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)};
    if (!writeableDataDir.mkpath(QStringLiteral("."))) {
        L(("SQLite setup failed: cannot create data directory "
           + writeableDataDir.absolutePath().toLocal8Bit()).constData());
        return false;
    }

    if (!QSqlDatabase::drivers().contains(QStringLiteral("QSQLITE"))) {
        L("SQLite setup failed: QSQLITE driver missing");
        return false;
    }

    QSqlDatabase db;
    if (QSqlDatabase::contains(QSqlDatabase::defaultConnection)) {
        db = QSqlDatabase::database(QSqlDatabase::defaultConnection);
    } else {
        db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));
    }

    QString const dbPath = writeableDataDir.absoluteFilePath(QStringLiteral("db.sqlite"));
    if (db.databaseName().isEmpty() || db.databaseName() != dbPath) {
        if (db.isOpen()) {
            db.close();
        }
        db.setDatabaseName(dbPath);
    }

    if (!db.isOpen() && !db.open()) {
        L(("SQLite setup failed: " + db.lastError().text().toLocal8Bit()).constData());
        return false;
    }

    auto applyPragma = [&db](char const* pragma) {
        QSqlQuery query = db.exec(QString::fromLatin1(pragma));
        if (query.lastError().isValid()) {
            L(("SQLite pragma failed: " + query.lastError().text().toLocal8Bit()).constData());
        }
    };
    applyPragma("PRAGMA journal_mode=WAL");
    applyPragma("PRAGMA synchronous=NORMAL");
    applyPragma("PRAGMA busy_timeout=5000");
    // 1.0.237 (Phase 5.1 perf roadmap): PRAGMA aggiuntivi per persistence
    // di decode history. mmap 256MB + cache 64MB + temp in RAM riducono
    // I/O su SSD durante batch insert.
    applyPragma("PRAGMA temp_store=MEMORY");
    applyPragma("PRAGMA mmap_size=268435456");
    applyPragma("PRAGMA cache_size=-65536");

    // 1.0.237 (Phase 5.1): schema decode history. Tabelle vuote in 5.1,
    // populated dal write-behind worker thread in Phase 5.2.
    // Schema dalla roadmap performance: sessions + decodes con indici
    // per query (ts_utc, callsign_dx, band+mode).
    auto execDdl = [&db](char const* ddl) {
        QSqlQuery query = db.exec(QString::fromLatin1(ddl));
        if (query.lastError().isValid()) {
            L(("SQLite DDL failed: " + query.lastError().text().toLocal8Bit()
               + " | " + QByteArray(ddl)).constData());
        }
    };
    execDdl(
        "CREATE TABLE IF NOT EXISTS sessions ("
        "  id          INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  started_utc INTEGER NOT NULL,"
        "  ended_utc   INTEGER,"
        "  operator    TEXT,"
        "  station     TEXT,"
        "  decodium_ver TEXT NOT NULL"
        ")");
    execDdl(
        "CREATE TABLE IF NOT EXISTS decodes ("
        "  id          INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  ts_utc      INTEGER NOT NULL,"
        "  band        TEXT NOT NULL,"
        "  freq_hz     INTEGER NOT NULL,"
        "  mode        TEXT NOT NULL,"
        "  submode     TEXT,"
        "  callsign_dx TEXT,"
        "  callsign_de TEXT,"
        "  grid        TEXT,"
        "  snr_db      INTEGER,"
        "  dt_s        REAL,"
        "  df_hz       INTEGER,"
        "  message     TEXT NOT NULL,"
        "  confidence  INTEGER,"
        "  session_id  INTEGER NOT NULL,"
        "  FOREIGN KEY(session_id) REFERENCES sessions(id)"
        ")");
    execDdl("CREATE INDEX IF NOT EXISTS idx_decodes_ts ON decodes(ts_utc)");
    execDdl("CREATE INDEX IF NOT EXISTS idx_decodes_callsign ON decodes(callsign_dx)");
    execDdl("CREATE INDEX IF NOT EXISTS idx_decodes_band_mode ON decodes(band, mode)");

    L(("SQLite database OK: " + dbPath.toLocal8Bit()).constData());
    return true;
}

int main(int argc, char* argv[])
{
    if (argc == 3 && std::strcmp(argv[1], "--ft8-prime-retry") == 0)
        return decodium::prime8::isolatedMain(argc, argv);
    QElapsedTimer startupTimer;
    startupTimer.start();
    auto profileCheckpoint = [&startupTimer](const char *name) {
        if (startupProfileEnabled())
            startupProfileLog(QStringLiteral("%1_ms=%2").arg(QString::fromLatin1(name)).arg(startupTimer.elapsed()));
    };
    profileCheckpoint("main_entry");
    QString labStorageError;
    auto const labStorage = decodium::lab::configureStorage(argc, argv, &labStorageError);
    if (labStorage == decodium::lab::StorageSetup::Failed) {
        std::fprintf(stderr, "%s\n", qPrintable(labStorageError));
        return 2;
    }
    if (labStorage == decodium::lab::StorageSetup::NotRequested) {
        DecodiumStorageMigration::configure();
    } else {
        std::fprintf(stderr, "[LAB] Early storage isolation active; normal migration skipped\n");
    }
    profileCheckpoint("storage_configured");

    // Validate the test-only profile switch before startup workers exist.
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        const QString name = QStringLiteral("--lab-hamdrm-profile");
        if (arg == name || arg.startsWith(name + QLatin1Char('='))) {
            const QString value = arg == name
                ? (i + 1 < argc ? QString::fromLocal8Bit(argv[i + 1]) : QString {})
                : arg.mid(name.size() + 1);
            if (!hasCommandLineSwitchAny(argc, argv, "--test-mode")
                || !hasCommandLineSwitchAny(argc, argv, "--lab-hamdrm")
                || value.isEmpty() || value.startsWith(QLatin1Char('-'))) {
                std::fprintf(stderr, "HAMDRM lab profile requires --test-mode, --lab-hamdrm and a profile value\n");
                return 2;
            }
        }
    }

    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        const QString name = QStringLiteral("--lab-sstv-fax480-tx");
        if (arg == name || arg.startsWith(name + QLatin1Char('='))) {
            const QString value = arg == name
                ? (i + 1 < argc ? QString::fromLocal8Bit(argv[i + 1]) : QString {})
                : arg.mid(name.size() + 1);
            if (!hasCommandLineSwitchAny(argc, argv, "--test-mode")
                || hasCommandLineOptionAny(argc, argv, "--lab-sstv-fax-tx")
                || (value != QStringLiteral("dayton-480") && value != QStringLiteral("qsstv-500") && value != QStringLiteral("libsstv-vis-480"))) {
                std::fprintf(stderr, "FAX480 lab TX requires --test-mode and a valid exclusive profile\n");
                return 2;
            }
        }
    }

    for (int i=1;i<argc;++i) {
        const QString arg=QString::fromLocal8Bit(argv[i]);
        const QString name=QStringLiteral("--lab-sstv-fax480-rx");
        if (arg==name || arg.startsWith(name+QLatin1Char('='))) {
            const QString value=arg==name ? (i+1<argc ? QString::fromLocal8Bit(argv[i+1]) : QString {})
                                          : arg.mid(name.size()+1);
            if (!hasCommandLineSwitchAny(argc,argv,"--test-mode")
                || hasCommandLineOptionAny(argc,argv,"--lab-sstv-fax-rx")
                || (value!=QStringLiteral("dayton-480") && value!=QStringLiteral("qsstv-500") && value!=QStringLiteral("libsstv-vis-480"))) {
                std::fprintf(stderr,"FAX480 lab RX requires --test-mode and a valid exclusive profile\n");
                return 2;
            }
        }
    }

    // Reject malformed sharing-lab invocations before starting any Qt or
    // decoder workers. An early return after those threads start can strand
    // their shutdown path even though no sharing operation was authorized.
    QString earlyLabKeychain;
    QString earlyLabIdentity;
    QString earlyLabSession;
    QJsonObject earlyLabShareConfig;
    QByteArray earlyLabShareCa;
    bool earlyLabOption = false;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        for (const auto& entry : {std::pair<QString, QString*> {QStringLiteral("--lab-share-keychain"), &earlyLabKeychain},
                                  {QStringLiteral("--lab-share-identity-file"), &earlyLabIdentity},
                                  {QStringLiteral("--lab-share-session-file"), &earlyLabSession}}) {
            if (arg == entry.first || arg.startsWith(entry.first + QLatin1Char('='))) {
                earlyLabOption = true;
                *entry.second = arg == entry.first
                    ? (i + 1 < argc ? QString::fromLocal8Bit(argv[++i]) : QString {})
                    : arg.mid(entry.first.size() + 1);
                break;
            }
        }
    }
    if (earlyLabOption) {
#if !DECODIUM_HAS_SSTV || (!defined(Q_OS_MACOS) && !defined(Q_OS_LINUX) && !defined(Q_OS_WIN))
        std::fprintf(stderr, "Sharing identity lab requires SSTV and a supported platform\n");
        return 2;
#endif
#if defined(Q_OS_LINUX)
        // Linux uses the session Secret Service rather than a selectable
        // keychain. The caller must deliberately opt into an isolated test
        // session; this never activates in ordinary application launches.
        if (qEnvironmentVariableIntValue("DECODIUM_LAB_ALLOW_SECRET_SERVICE") != 1
            || qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS")) {
            std::fprintf(stderr, "Linux sharing lab requires an isolated Secret Service session\n");
            return 2;
        }
#endif
#if defined(Q_OS_WIN)
        // DPAPI is scoped to the logged-in Windows user. Lab runs must also
        // explicitly redirect the INI store before any backend is created.
        const QFileInfo labRoot(qEnvironmentVariable("DECODIUM_LAB_SETTINGS_DIR"));
        const QFileInfo labLocks(qEnvironmentVariable("DECODIUM_LAB_DPAPI_LOCK_DIR"));
        if (qEnvironmentVariableIntValue("DECODIUM_LAB_ALLOW_DPAPI") != 1
            || !labRoot.isAbsolute() || !labRoot.isDir() || labRoot.isSymLink()
            || !labLocks.isAbsolute() || !labLocks.isDir() || labLocks.isSymLink()) {
            std::fprintf(stderr, "Windows sharing lab requires isolated settings and lock roots\n");
            return 2;
        }
#endif
        const QFileInfo keychain(earlyLabKeychain);
        if (!hasCommandLineSwitchAny(argc, argv, "--test-mode")
            || !keychain.isAbsolute() || !keychain.isFile() || keychain.isSymLink()
            || (earlyLabIdentity.isEmpty() == earlyLabSession.isEmpty())
            || (!earlyLabIdentity.isEmpty() && !QDir::isAbsolutePath(earlyLabIdentity))
            || (!earlyLabSession.isEmpty() && (!QFileInfo(earlyLabSession).isAbsolute()
                                                || !QFileInfo(earlyLabSession).isFile()))) {
            std::fprintf(stderr, "Sharing lab requires --test-mode, an existing absolute keychain and one absolute identity or session path\n");
            return 2;
        }
#if defined(Q_OS_LINUX)
        QFile sentinel(earlyLabKeychain);
        if (!sentinel.open(QIODevice::ReadOnly) || sentinel.size() > 128
            || sentinel.readAll() != QByteArrayLiteral("decodium-linux-secret-service-lab-v1\n")) {
            std::fprintf(stderr, "Invalid Linux sharing lab sentinel\n");
            return 2;
        }
#endif
#if defined(Q_OS_WIN)
        QFile sentinel(earlyLabKeychain);
        if (!sentinel.open(QIODevice::ReadOnly) || sentinel.size() > 128
            || sentinel.readAll() != QByteArrayLiteral("decodium-windows-dpapi-lab-v1\n")) {
            std::fprintf(stderr, "Invalid Windows sharing lab sentinel\n");
            return 2;
        }
#endif
        if (!earlyLabSession.isEmpty()) {
            QFile input(earlyLabSession);
            if (!input.open(QIODevice::ReadOnly) || input.size() > 64 * 1024) {
                std::fprintf(stderr, "Invalid sharing lab session file\n"); return 2;
            }
            const auto parsed = QJsonDocument::fromJson(input.readAll());
            if (!parsed.isObject()) { std::fprintf(stderr, "Invalid sharing lab JSON\n"); return 2; }
            earlyLabShareConfig = parsed.object();
            const auto field = [&earlyLabShareConfig](const char* name) {
                return earlyLabShareConfig.value(QLatin1String(name)).toString();
            };
            const QUrl endpoint(field("endpoint"));
            QFile cert(field("certificate"));
            const QString role = field("role");
            bool valid = endpoint.isValid() && endpoint.scheme() == QStringLiteral("https")
                && endpoint.host() == QStringLiteral("127.0.0.1") && endpoint.port() > 0
                && endpoint.userInfo().isEmpty() && endpoint.query().isEmpty() && endpoint.fragment().isEmpty()
                && QFileInfo(cert).isAbsolute() && cert.open(QIODevice::ReadOnly) && cert.size() <= 64 * 1024
                && QDir::isAbsolutePath(field("identity")) && QDir::isAbsolutePath(field("result"))
                && (role == QStringLiteral("sender") || role == QStringLiteral("receiver"));
            if (qEnvironmentVariableIntValue("DECODIUM_LAB_EXPIRY_HOLD") == 1) {
                const QFileInfo identity(field("identity"));
                const QFileInfo marker(field("expiryMarker"));
                const QString temporaryRoot = QFileInfo(QDir::tempPath()).canonicalFilePath();
                const QString labDirectory = keychain.dir().canonicalPath();
                valid = valid && role == QStringLiteral("receiver")
                    && earlyLabShareConfig.value(QStringLiteral("expiryWhileAwaiting")).toBool()
                    && marker.fileName() == QStringLiteral("expiry-marker")
                    && keychain.fileName() == QStringLiteral("receiver.keychain-db")
                    && !temporaryRoot.isEmpty() && !labDirectory.isEmpty()
                    && labDirectory.startsWith(temporaryRoot + QLatin1Char('/'))
                    && QFileInfo(labDirectory).fileName().startsWith(QStringLiteral("decodium-share-transfer-"))
                    && marker.dir().canonicalPath() == labDirectory
                    && identity.dir().canonicalPath() == labDirectory;
            }
            if (earlyLabShareConfig.value(QStringLiteral("rotateRecipient")).toBool())
                valid = valid && role == QStringLiteral("receiver")
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1;
            if (earlyLabShareConfig.value(QStringLiteral("replaceRecipient")).toBool())
                valid = valid && role == QStringLiteral("sender")
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1;
            if (earlyLabShareConfig.value(QStringLiteral("reuseExistingPin")).toBool())
                valid = valid && role == QStringLiteral("sender")
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1;
            if (earlyLabShareConfig.value(QStringLiteral("restartImagesOnly")).toBool())
                valid = valid && role == QStringLiteral("receiver")
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1;
            if (!field("oldSigningFingerprint").isEmpty())
                valid = valid && (role == QStringLiteral("receiver")
                                   || (role == QStringLiteral("sender") && earlyLabShareConfig.value(QStringLiteral("rotateSenderSigning")).toBool()))
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1
                    && QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(field("oldSigningFingerprint")).hasMatch();
            if (earlyLabShareConfig.value(QStringLiteral("rotateSenderSigning")).toBool())
                valid = valid && role == QStringLiteral("sender") && !field("oldSigningFingerprint").isEmpty()
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1;
            if (earlyLabShareConfig.value(QStringLiteral("signingIdentityOnly")).toBool())
                valid = valid && role == QStringLiteral("sender")
                    && !earlyLabShareConfig.value(QStringLiteral("rotateSenderSigning")).toBool()
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1;
            if (!field("replayIncomingIdFile").isEmpty()) {
                const QFileInfo replayFile(field("replayIncomingIdFile"));
                const QFileInfo identity(field("identity"));
                valid = valid && role == QStringLiteral("receiver")
                    && earlyLabShareConfig.value(QStringLiteral("restartImagesOnly")).toBool()
                    && earlyLabShareConfig.value(QStringLiteral("replayExpectInvalidSignature")).toBool()
                    && (field("replayTarget") == QStringLiteral("a") || field("replayTarget") == QStringLiteral("b"))
                    && replayFile.isAbsolute() && !replayFile.isSymLink()
                    && replayFile.absolutePath() == identity.absolutePath();
            }
            if (earlyLabShareConfig.value(QStringLiteral("retiredUnseen")).toBool())
                valid = valid && role == QStringLiteral("receiver") && !field("replayIncomingIdFile").isEmpty()
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1;
            if (qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1) {
                const QFileInfo identity(field("identity"));
                for (const auto* name : {"signingIdentity", "signingReady"}) {
                    const QFileInfo path(field(name));
                    valid = valid && path.isAbsolute() && !path.isSymLink()
                        && path.absolutePath() == identity.absolutePath();
                }
            }
            if (valid && role == QStringLiteral("sender")) {
                valid = field("expiryMarker").isEmpty() && field("expiryTarget").isEmpty()
                    && field("replayTarget").isEmpty() && field("acceptTarget").isEmpty()
                    && field("policyTarget").isEmpty();
                for (const auto* name : {"imageA", "imageB"}) {
                    const QFileInfo image(field(name));
                    valid = valid && image.isAbsolute() && image.isFile();
                }
                valid = valid && !field("recipient").isEmpty();
                if (!field("corruptPinMarker").isEmpty() || !field("corruptPinCase").isEmpty()) {
#if defined(Q_OS_MACOS)
                    const QFileInfo identity(field("identity"));
                    const QFileInfo marker(field("corruptPinMarker"));
                    const QString temporaryRoot = QFileInfo(QDir::tempPath()).canonicalFilePath();
                    const QString labDirectory = keychain.dir().canonicalPath();
                    valid = valid && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1
                        && (field("corruptPinCase") == QStringLiteral("zero") || field("corruptPinCase") == QStringLiteral("one"))
                        && marker.isAbsolute() && !marker.exists() && !marker.isSymLink()
                        && marker.dir().canonicalPath() == identity.dir().canonicalPath()
                        && !temporaryRoot.isEmpty() && !labDirectory.isEmpty()
                        && labDirectory.startsWith(temporaryRoot + QLatin1Char('/'))
                        && QFileInfo(labDirectory).fileName().startsWith(QStringLiteral("decodium-share-transfer-"))
                        && keychain.fileName() == QStringLiteral("sender.keychain-db")
                        && labDirectory == identity.dir().canonicalPath();
#else
                    valid = false;
#endif
                }
                if (!field("resignTarget").isEmpty() || !field("resignOutput").isEmpty()) {
                    const QFileInfo target(field("resignOutput"));
                    const QFileInfo identity(field("identity"));
                    valid = valid && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1
                        && (field("resignTarget") == QStringLiteral("a") || field("resignTarget") == QStringLiteral("b"))
                        && target.isAbsolute() && !target.exists() && !target.isSymLink()
                        && target.dir().canonicalPath() == identity.dir().canonicalPath();
                }
            } else if (valid) {
                if (!field("corruptPinMarker").isEmpty() || !field("corruptPinCase").isEmpty()) {
#if defined(Q_OS_MACOS)
                    const QFileInfo identity(field("identity"));
                    const QFileInfo marker(field("corruptPinMarker"));
                    const QString temporaryRoot = QFileInfo(QDir::tempPath()).canonicalFilePath();
                    const QString labDirectory = keychain.dir().canonicalPath();
                    valid = valid && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1
                        && (field("corruptPinCase") == QStringLiteral("zero") || field("corruptPinCase") == QStringLiteral("one"))
                        && marker.isAbsolute() && !marker.exists() && !marker.isSymLink()
                        && marker.dir().canonicalPath() == identity.dir().canonicalPath()
                        && !temporaryRoot.isEmpty() && !labDirectory.isEmpty()
                        && labDirectory.startsWith(temporaryRoot + QLatin1Char('/'))
                        && QFileInfo(labDirectory).fileName().startsWith(QStringLiteral("decodium-share-transfer-"))
                        && keychain.fileName() == QStringLiteral("receiver.keychain-db")
                        && labDirectory == identity.dir().canonicalPath();
#else
                    valid = false;
#endif
                }
                valid = valid && field("resignTarget").isEmpty() && field("resignOutput").isEmpty();
                const QFileInfo output(field("outputDir"));
                valid = valid && output.isAbsolute() && output.isDir();
                if (!field("invalidSignatureMarker").isEmpty()) {
                    const QFileInfo marker(field("invalidSignatureMarker"));
                    valid = valid && qEnvironmentVariableIntValue("DECODIUM_LAB_SIGNED_ENVELOPE") == 1
                        && marker.isAbsolute() && !marker.exists() && !marker.isSymLink()
                        && marker.dir().canonicalPath() == output.dir().canonicalPath();
                }
                valid = valid && (field("replayTarget").isEmpty()
                    || field("replayTarget") == QStringLiteral("a")
                    || field("replayTarget") == QStringLiteral("b"));
                const auto expectedCopies=earlyLabShareConfig.value(QStringLiteral("expectedCopies"));
                valid = valid && (expectedCopies.isUndefined()
                    || (expectedCopies.isDouble() && (expectedCopies.toInt(-1)==1 || expectedCopies.toInt(-1)==2)));
                valid = valid && (field("acceptTarget").isEmpty()
                    || field("acceptTarget") == QStringLiteral("a")
                    || field("acceptTarget") == QStringLiteral("b"));
                valid = valid && (field("policyTarget").isEmpty()
                    || field("policyTarget") == QStringLiteral("a")
                    || field("policyTarget") == QStringLiteral("b"));
                if (!field("expiryMarker").isEmpty()) {
                    const QFileInfo marker(field("expiryMarker"));
                    const QString target = field("expiryTarget");
                    valid = valid && marker.isAbsolute() && !marker.exists()
                        && !marker.isSymLink()
                        && marker.dir().canonicalPath() == output.dir().canonicalPath()
                        && (target == QStringLiteral("a") || target == QStringLiteral("b"));
                } else valid = valid && field("expiryTarget").isEmpty();
            }
            if (valid) earlyLabShareCa = cert.readAll();
            if (!valid || QSslCertificate(earlyLabShareCa).isNull()) {
                std::fprintf(stderr, "Invalid sharing lab session parameters\n"); return 2;
            }
        }
    }

#ifdef Q_OS_WIN
    int graphicsSupervisorExitCode = 0;
    if (runWindowsGraphicsStartupSupervisor(argc, argv, &graphicsSupervisorExitCode))
        return graphicsSupervisorExitCode;
#endif

    // The reset can be armed from Setup and is intentionally one-shot. On
    // Windows the supervisor forwards it as --reset-safe-graphics to the
    // worker; on macOS/Linux this same block performs the portable part
    // directly before the graphics backend is selected.
    bool const startupResetFromCommandLine =
        hasCommandLineSwitchAny(argc, argv, "--reset-safe-graphics");
    bool const startupResetFromSettings = portableResetSafeGraphicsRequestedInSettings();
#ifdef Q_OS_LINUX
    g_linuxGraphicsRecovery = std::make_unique<decodium::linux_graphics::DeviceLossRecovery>(
        decodium::linux_graphics::recoveryMarkerPath());
#endif
    if (startupResetFromCommandLine || startupResetFromSettings) {
        clearPortableGraphicsFallbackSettings();
#ifdef Q_OS_LINUX
        if (!g_linuxGraphicsRecovery->reset())
            L("WARNING: could not clear Linux graphics recovery marker");
#endif
        if (startupResetFromSettings)
            clearPortableResetSafeGraphicsRequest();
        L("Graphics reset requested: cleared persistent fallback settings");
    }

    decodium::fft_compat::initialize_planner_thread_safety();

    qInstallMessageHandler(qtMsgHandler);
    L("main() START");
    L((QByteArray("Decodium version: ") + FORK_RELEASE_VERSION).constData());

    init_random_seed();
    Radio::register_types();
    register_types();
    registerLegacySettingsStreamTypes();
    L("legacy metatypes OK");

    // 1.0.180 — UI Revolution: stile QML Quick Controls selezionabile via QSettings.
    // 1.0.183 — FIX bug: usare lo stesso scope QSettings di DecodiumBridge
    // (IU8LMC/Decodium) altrimenti main_qml.cpp legge da un registry path
    // diverso (Decodium/Decodium3) e ignora le scelte dell'utente.
    // QQuickStyle::setStyle deve essere chiamato PRIMA di engine.load() ma
    // PUO' essere chiamato DOPO QApplication: lo spostiamo dopo cosi'
    // QSettings() default usa OrganizationName+ApplicationName corretti.
    // FluentWinUI3 = aspetto Windows 11 nativo (Qt 6.7+).

    // 1.0.180 — Per-monitor DPI v2 esplicito (gia' default Qt 6 ma chiaro)
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);

    // 1.0.307 (#2) — Scala UI globale opzionale (feedback tester "icone troppo piccole").
    // Va impostata PRIMA della QApplication: QT_SCALE_FACTOR e' il moltiplicatore nativo Qt
    // che ingrandisce icone+font+layout in modo coerente, sopra il DPI dello schermo.
    // Persistita come "uiScaleFactor" nello store canonico (Decodium3). Default 1.0 = nessun
    // cambio. Si applica al riavvio. Rispetta un QT_SCALE_FACTOR gia' impostato dall'utente.
    if (!qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) {
        double const uiScale = QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("Decodium"), QStringLiteral("Decodium3"))
                                   .value(QStringLiteral("uiScaleFactor"), 1.0).toDouble();
        if (uiScale >= 0.8 && uiScale <= 2.5 && !qFuzzyCompare(uiScale, 1.0)) {
            qputenv("QT_SCALE_FACTOR", QByteArray::number(uiScale, 'g', 4));
            L((QByteArray("UI scale factor applied (QT_SCALE_FACTOR): ")
               + QByteArray::number(uiScale, 'g', 4)).constData());
        }
    }

#if !defined(Q_OS_WIN)
#ifdef Q_OS_LINUX
    if (g_linuxGraphicsRecovery->active()) {
        if (!decodium::linux_graphics::hasExplicitGraphicsChoice()) {
            decodium::linux_graphics::useSoftwareRendering();
            L("[GPU-RECOVERY] Previous graphics device loss: using persistent software rendering; --reset-safe-graphics clears recovery");
        } else {
            L("[GPU-RECOVERY] Explicit graphics override respected; Linux recovery marker retained");
        }
    }
#endif
    bool const commandLineSoftwareGraphics =
        hasCommandLineSwitchAny(argc, argv, "--disable-gpu")
        || hasCommandLineSwitchAny(argc, argv, "--software-renderer");
    if (commandLineSoftwareGraphics) {
        qunsetenv("QSG_RHI_BACKEND");
        qputenv("QT_QUICK_BACKEND", "software");
        qputenv("QT_OPENGL", "software");
        L("Qt Quick graphics: command line requested the cross-platform software renderer");
    } else if (qEnvironmentVariableIsSet("DECODIUM_GRAPHICS_BACKEND")
        && !qEnvironmentVariableIsSet("QSG_RHI_BACKEND")
        && !qEnvironmentVariableIsSet("QT_QUICK_BACKEND")) {
        qputenv("QSG_RHI_BACKEND", qgetenv("DECODIUM_GRAPHICS_BACKEND"));
        QByteArray backendMessage("Qt Quick graphics backend from DECODIUM_GRAPHICS_BACKEND: ");
        backendMessage += qgetenv("DECODIUM_GRAPHICS_BACKEND");
        L(backendMessage.constData());
    }
#endif

#if defined(Q_OS_MACOS)
    if (!qEnvironmentVariableIsSet("QSG_RHI_BACKEND")
        && !qEnvironmentVariableIsSet("QT_QUICK_BACKEND")) {
        qputenv("QSG_RHI_BACKEND", "metal");
        L("Qt Quick graphics backend defaulted to Metal");
    } else if (qEnvironmentVariableIsSet("QSG_RHI_BACKEND")) {
        QByteArray backendMessage("Qt Quick graphics backend from environment: ");
        backendMessage += qgetenv("QSG_RHI_BACKEND");
        L(backendMessage.constData());
    }
#elif defined(Q_OS_LINUX)
    if (!qEnvironmentVariableIsSet("QSG_RHI_BACKEND")
        && !qEnvironmentVariableIsSet("QT_QUICK_BACKEND")) {
        L("Qt Quick graphics backend left to Qt auto-selection on Linux");
    } else if (qEnvironmentVariableIsSet("QSG_RHI_BACKEND")) {
        QByteArray backendMessage("Qt Quick graphics backend from environment: ");
        backendMessage += qgetenv("QSG_RHI_BACKEND");
        L(backendMessage.constData());
    }
#endif

#ifdef Q_OS_WIN
    QString const slowQmlStartupFlag = slowQmlStartupFlagPath();
    QString const graphicsStartupPendingFlag = graphicsStartupPendingFlagPath();
    QString const graphicsRuntimeCrashFlag = graphicsRuntimeCrashFlagPath();
    bool const graphicsRecoveryWorker =
        hasCommandLineSwitch(argc, argv, "--decodium-graphics-recovery");
    bool const settingsResetSafeGraphics = resetSafeGraphicsRequestedInSettings();
    bool const commandLineResetSafeGraphics =
        (hasCommandLineSwitch(argc, argv, "--reset-safe-graphics")
         || settingsResetSafeGraphics) && !graphicsRecoveryWorker;
    if (commandLineResetSafeGraphics) {
        removeFileIfExists(slowQmlStartupFlag);
        removeFileIfExists(graphicsStartupPendingFlag);
        removeFileIfExists(graphicsRuntimeCrashFlag);
        clearPersistentD3d11Fallback();
        if (settingsResetSafeGraphics)
            clearResetSafeGraphicsRequest();
    }
    auto normalizedBackend = [] (const char* name) -> QByteArray {
        return qEnvironmentVariableIsSet(name) ? qgetenv(name).trimmed().toLower() : QByteArray {};
    };
    auto requestsWarpGraphics = [] (QByteArray const& backend) {
        return backend == "safe" || backend == "warp";
    };
    auto requestsQtSoftwareGraphics = [] (QByteArray const& backend) {
        return backend == "software";
    };
    auto isSupportedWindowsRhiBackend = [] (QByteArray const& backend) {
        return backend.isEmpty()
            || backend == "d3d11"
            || backend == "d3d12"
            || backend == "opengl"
            || backend == "vulkan"
            || backend == "null";
    };

    // Low-end mode uses D3D11 hardware on Windows. OpenGL is kept only as an
    // explicit expert override because Qt 6 no longer ships ANGLE.
    bool lowEndForcedD3d11 = false;
    {
        QSettings lowEndProbe(QSettings::IniFormat, QSettings::UserScope,
                              QStringLiteral("Decodium"), QStringLiteral("Decodium3"));
        bool const lowEndMode = lowEndProbe.value(QStringLiteral("LowEndMode"), false).toBool();
        bool const previousGraphicsStartupFailed = QFile::exists(graphicsStartupPendingFlag);
        if (lowEndMode
            && !previousGraphicsStartupFailed
            && !qEnvironmentVariableIsSet("DECODIUM_GRAPHICS_BACKEND")
            && !qEnvironmentVariableIsSet("QSG_RHI_BACKEND")
            && !qEnvironmentVariableIsSet("QT_QUICK_BACKEND")) {
            qputenv("DECODIUM_GRAPHICS_BACKEND", "d3d11");
            lowEndForcedD3d11 = true;
            L("Windows low-end mode: using conservative D3D11 hardware backend");
        } else if (lowEndMode && previousGraphicsStartupFailed) {
            L("Windows low-end mode: previous graphics startup failed; using the automatic fallback chain");
        }
    }

    QByteArray const decodiumGraphicsBackend = normalizedBackend("DECODIUM_GRAPHICS_BACKEND");
    if (!decodiumGraphicsBackend.isEmpty()
        && !requestsWarpGraphics(decodiumGraphicsBackend)
        && !requestsQtSoftwareGraphics(decodiumGraphicsBackend)
        && !qEnvironmentVariableIsSet("QSG_RHI_BACKEND")
        && !qEnvironmentVariableIsSet("QT_QUICK_BACKEND")) {
        if (isSupportedWindowsRhiBackend(decodiumGraphicsBackend)) {
            qputenv("QSG_RHI_BACKEND", decodiumGraphicsBackend);
            QByteArray backendMessage("Qt Quick graphics backend from DECODIUM_GRAPHICS_BACKEND: ");
            backendMessage += decodiumGraphicsBackend;
            L(backendMessage.constData());
        } else {
            QByteArray backendMessage("Ignoring unsupported DECODIUM_GRAPHICS_BACKEND on Windows: ");
            backendMessage += decodiumGraphicsBackend;
            backendMessage += " (falling back to d3d11)";
            L(backendMessage.constData());
        }
    }

    QByteArray requestedRhiBackend = normalizedBackend("QSG_RHI_BACKEND");
    QByteArray requestedQuickBackend = normalizedBackend("QT_QUICK_BACKEND");
    bool const backendRequestsWarp =
        requestsWarpGraphics(decodiumGraphicsBackend)
        || requestsWarpGraphics(requestedRhiBackend)
        || requestsWarpGraphics(requestedQuickBackend);
    bool const backendRequestsQtSoftware =
        requestsQtSoftwareGraphics(decodiumGraphicsBackend)
        || requestsQtSoftwareGraphics(requestedRhiBackend)
        || requestsQtSoftwareGraphics(requestedQuickBackend);
    if (!requestedRhiBackend.isEmpty()
        && !requestsWarpGraphics(requestedRhiBackend)
        && !requestsQtSoftwareGraphics(requestedRhiBackend)
        && !isSupportedWindowsRhiBackend(requestedRhiBackend)) {
        QByteArray backendMessage("Ignoring unsupported QSG_RHI_BACKEND on Windows: ");
        backendMessage += requestedRhiBackend;
        backendMessage += " (falling back to d3d11)";
        L(backendMessage.constData());
        qunsetenv("QSG_RHI_BACKEND");
        requestedRhiBackend.clear();
    }

    bool const envSafeGraphics = qEnvironmentVariableIsSet("DECODIUM_SAFE_GRAPHICS");
    bool const commandLineWarpGraphics = hasCommandLineSwitch(argc, argv, "--safe-graphics");
    bool const commandLineQtSoftwareGraphics =
        hasCommandLineSwitch(argc, argv, "--disable-gpu")
        || hasCommandLineSwitch(argc, argv, "--software-renderer");
    bool const pendingGraphicsStartupMarker = QFile::exists(graphicsStartupPendingFlag);
    QByteArray const pendingGraphicsBackend =
        pendingGraphicsStartupMarker ? graphicsStartupFlagBackend(graphicsStartupPendingFlag) : QByteArray {};
    bool const runtimeGraphicsCrashMarker = QFile::exists(graphicsRuntimeCrashFlag);
    QByteArray const runtimeCrashedGraphicsBackend = runtimeGraphicsCrashMarker
        ? graphicsStartupFlagBackend(graphicsRuntimeCrashFlag) : QByteArray {};
    bool const explicitGraphicsBackend =
        (!decodiumGraphicsBackend.isEmpty() && !lowEndForcedD3d11)
        || !requestedRhiBackend.isEmpty()
        || !requestedQuickBackend.isEmpty();
    bool const slowQmlStartupMarker = QFile::exists(slowQmlStartupFlag);
    bool const previousSlowQmlStartup = previousStartupLogShowsSlowQml();
    QByteArray const persistentFallbackMode = commandLineResetSafeGraphics
        ? QByteArray {}
        : persistentGraphicsFallbackMode();
    auto fallbackAfter = [] (QByteArray const& failedBackend) -> QByteArray {
        if (failedBackend == QByteArrayLiteral("d3d11"))
            return QByteArrayLiteral("warp");
        if (failedBackend == QByteArrayLiteral("warp")
            || failedBackend == QByteArrayLiteral("software")) {
            return QByteArrayLiteral("software");
        }
        return QByteArrayLiteral("d3d11");
    };

    QByteArray activeWindowsGraphicsMode;
    bool graphicsRecoveryFromPendingMarker = false;
    bool graphicsRecoveryFromRuntimeCrash = false;
    bool automaticGraphicsFallback = false;
    bool usingPersistedGraphicsFallback = false;
    if (runtimeGraphicsCrashMarker && !commandLineResetSafeGraphics) {
        QByteArray const crashedBackend = runtimeCrashedGraphicsBackend.isEmpty()
            ? QByteArrayLiteral("d3d11") : runtimeCrashedGraphicsBackend;
        activeWindowsGraphicsMode = fallbackAfter(crashedBackend);
        graphicsRecoveryFromRuntimeCrash = true;
        automaticGraphicsFallback = true;
        L((QByteArray("Windows graphics recovery: runtime driver crash on backend=")
           + crashedBackend + " next=" + activeWindowsGraphicsMode).constData());
    } else if (pendingGraphicsStartupMarker && !commandLineResetSafeGraphics) {
        activeWindowsGraphicsMode = fallbackAfter(pendingGraphicsBackend);
        graphicsRecoveryFromPendingMarker = true;
        automaticGraphicsFallback = true;
        L((QByteArray("Windows graphics recovery: previous backend=")
           + (pendingGraphicsBackend.isEmpty() ? QByteArrayLiteral("unknown") : pendingGraphicsBackend)
           + " next=" + activeWindowsGraphicsMode).constData());
    } else if (commandLineQtSoftwareGraphics || backendRequestsQtSoftware) {
        activeWindowsGraphicsMode = QByteArrayLiteral("software");
    } else if (commandLineWarpGraphics || envSafeGraphics || backendRequestsWarp) {
        activeWindowsGraphicsMode = QByteArrayLiteral("warp");
    } else if (!persistentFallbackMode.isEmpty() && !explicitGraphicsBackend) {
        activeWindowsGraphicsMode = persistentFallbackMode;
        usingPersistedGraphicsFallback = true;
    } else if ((slowQmlStartupMarker || previousSlowQmlStartup) && !explicitGraphicsBackend) {
        activeWindowsGraphicsMode = QByteArrayLiteral("d3d11");
        automaticGraphicsFallback = true;
    } else if (!decodiumGraphicsBackend.isEmpty()
               && isSupportedWindowsRhiBackend(decodiumGraphicsBackend)) {
        activeWindowsGraphicsMode = decodiumGraphicsBackend;
    } else if (!requestedQuickBackend.isEmpty()) {
        activeWindowsGraphicsMode = requestedQuickBackend;
    } else if (!requestedRhiBackend.isEmpty()) {
        activeWindowsGraphicsMode = requestedRhiBackend;
    } else {
        activeWindowsGraphicsMode = QByteArrayLiteral("d3d12");
    }

    bool const safeGraphicsRequested =
        activeWindowsGraphicsMode == QByteArrayLiteral("warp")
        || activeWindowsGraphicsMode == QByteArrayLiteral("software");
    bool const automaticD3d11Fallback =
        automaticGraphicsFallback && activeWindowsGraphicsMode == QByteArrayLiteral("d3d11");
    bool const automaticSafeGraphics = automaticGraphicsFallback && safeGraphicsRequested;
    bool const persistentD3d11FallbackUsable =
        usingPersistedGraphicsFallback && activeWindowsGraphicsMode == QByteArrayLiteral("d3d11");

    if (activeWindowsGraphicsMode == QByteArrayLiteral("software")) {
        qputenv("QT_QUICK_BACKEND", "software");
        qunsetenv("QSG_RHI_BACKEND");
        qunsetenv("QSG_RHI_PREFER_SOFTWARE_RENDERER");
        qputenv("QT_OPENGL", "software");
        L("Qt Quick graphics: using the GPU-independent Qt software renderer");
    } else if (activeWindowsGraphicsMode == QByteArrayLiteral("warp")) {
        qunsetenv("QT_QUICK_BACKEND");
        qputenv("QSG_RHI_BACKEND", "d3d11");
        qputenv("QSG_RHI_PREFER_SOFTWARE_RENDERER", "1");
        qputenv("QT_OPENGL", "software");
        L("Qt Quick graphics: using D3D11 WARP software rasterizer");
    } else if (!requestedQuickBackend.isEmpty()
               && activeWindowsGraphicsMode == requestedQuickBackend
               && !automaticGraphicsFallback) {
        L((QByteArray("Qt Quick scene graph backend from environment: ")
           + requestedQuickBackend).constData());
    } else {
        qunsetenv("QT_QUICK_BACKEND");
        qputenv("QSG_RHI_BACKEND", activeWindowsGraphicsMode);
        qunsetenv("QSG_RHI_PREFER_SOFTWARE_RENDERER");
        if (qgetenv("QT_OPENGL").trimmed().toLower() == "software")
            qunsetenv("QT_OPENGL");
        L((QByteArray("Qt Quick graphics backend selected: ")
           + activeWindowsGraphicsMode).constData());
    }
    qputenv("DECODIUM_ACTIVE_WINDOWS_GRAPHICS_MODE", activeWindowsGraphicsMode);
    if (safeGraphicsRequested) {
        // WARP/software is the recovery path for an unstable hardware driver.
        // Do not layer the custom RHI-compute panadapter on top of it; FFTW is
        // the deterministic and substantially lighter safe-mode fallback.
        qputenv("DECODIUM_DISABLE_GPU_PANADAPTER_FFT", "1");
    }
    setWindowsAppUserModelId();
#endif

    DecodiumApplication app(argc, argv);
#ifdef Q_OS_WIN
    ClipboardUpdateGate const clipboardUpdateGate;
#endif
    // Some command-line and startup paths return without entering the Qt
    // event loop, so aboutToQuit alone cannot join the diagnostic writer.
    struct DiagnosticLogCleanup {
        ~DiagnosticLogCleanup() { DecodiumLogging::shutdownDiagnosticLog(); }
    } diagnosticLogCleanup;
    DecodiumLogging::installCrashHandler();
    L("QApplication OK");
    profileCheckpoint("qapplication_ready");
#ifdef Q_OS_LINUX
    configureLinuxVulkanGpuSelection();
#endif
#ifdef Q_OS_WIN
    L("Windows dGPU preference requested via NVIDIA Optimus / AMD PowerXpress exports");
#endif

    // Set the real app identity before any QStandardPaths lookup. In AppImage
    // builds argv[0] is the launcher wrapper, and using it for CacheLocation
    // creates paths such as ~/.cache/AppRun.decodium-real.
    app.setApplicationName("Decodium");
    app.setApplicationVersion(QStringLiteral(FORK_RELEASE_VERSION));
    app.setOrganizationName(DecodiumStorageMigration::organizationName());  // IU8LMC: "Decodium" su Windows
    app.setOrganizationDomain("decodium.iu8lmc.it");

    if (startupResetFromCommandLine || startupResetFromSettings) {
        clearPortableGraphicsPipelineCaches();
        L("Graphics reset requested: cleared scene-graph caches");
    }

    L((QByteArray("Qt version: ") + qVersion()).constData());
    L((QByteArray("OS: ") + QSysInfo::prettyProductName().toLocal8Bit()
       + " ABI=" + QSysInfo::buildAbi().toLocal8Bit()
       + " CPU=" + QSysInfo::currentCpuArchitecture().toLocal8Bit()).constData());
    logEnvVar("QSG_RHI_BACKEND");
    logEnvVar("QT_VK_PHYSICAL_DEVICE_INDEX");
    logEnvVar("QSG_RHI_PREFER_SOFTWARE_RENDERER");
    logEnvVar("QT_OPENGL");
    logEnvVar("QT_QUICK_BACKEND");
    logEnvVar("QML_DISABLE_DISK_CACHE");
    logEnvVar("QML_DISK_CACHE_PATH");
    logEnvVar("DECODIUM_SAFE_GRAPHICS");
    logEnvVar("DECODIUM_GRAPHICS_BACKEND");
    logEnvVar("DECODIUM_DISABLE_QML_CACHE");
    QIcon const appIcon = loadDecodiumApplicationIcon();
    if (!appIcon.isNull()) {
        app.setWindowIcon(appIcon);
        L("application icon OK");
    } else {
        L("WARNING: application icon is null");
    }

    QString const fixedFontFamily = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    if (!fixedFontFamily.isEmpty()) {
        QFont::insertSubstitution(QStringLiteral("Consolas"), fixedFontFamily);
        QFont::insertSubstitution(QStringLiteral("Monospace"), fixedFontFamily);
        QFont::insertSubstitution(QStringLiteral("monospace"), fixedFontFamily);
    }
    QString const uiFontFamily = firstInstalledFontFamily({
#if defined(Q_OS_MAC)
        QStringLiteral("Helvetica Neue"),
        QStringLiteral("Arial"),
#elif defined(Q_OS_WIN)
        QStringLiteral("Segoe UI"),
        QStringLiteral("Arial"),
#else
        QStringLiteral("Noto Sans"),
        QStringLiteral("DejaVu Sans"),
        QStringLiteral("Liberation Sans"),
        QStringLiteral("Sans Serif"),
#endif
    });
    if (!uiFontFamily.isEmpty()) {
        QFont::insertSubstitution(QStringLiteral("MS Shell Dlg 2"), uiFontFamily);
        QFont::insertSubstitution(QStringLiteral("MS Shell Dlg"), uiFontFamily);
#if defined(Q_OS_WIN)
        QFont::insertSubstitution(QStringLiteral("MS Sans Serif"), uiFontFamily);
        QFont::insertSubstitution(QStringLiteral("MS Serif"), uiFontFamily);
        QFont::insertSubstitution(QStringLiteral("System"), uiFontFamily);
        QFont::insertSubstitution(QStringLiteral("Small Fonts"), uiFontFamily);
#endif
#if !defined(Q_OS_WIN)
        QFont::insertSubstitution(QStringLiteral("Segoe UI"), uiFontFamily);
#endif
    }

    // Forza locale C per numeri (punto decimale) — evita problemi con locale FR/DE/IT
    // che usano la virgola e bloccano il parsing di frequenze/configurazioni
    QLocale::setDefault(QLocale::c());
    setlocale(LC_NUMERIC, "C");

    QApplication::setStyle(QStyleFactory::create("Fusion"));
    if (!uiFontFamily.isEmpty()) {
        QFont uiFont {uiFontFamily};
        uiFont.setPointSize(10);
        uiFont.setStyleHint(QFont::SansSerif);
        uiFont.setStyleStrategy(QFont::PreferAntialias);
        QGuiApplication::setFont(uiFont);
        QApplication::setFont(uiFont);
    }
    QQuickWindow::setTextRenderType(QQuickWindow::QtTextRendering);
    L("Qt Quick text render type forced: QtTextRendering");
    app.setApplicationName("Decodium");
    app.setApplicationVersion(QStringLiteral(FORK_RELEASE_VERSION));
    app.setOrganizationName(DecodiumStorageMigration::organizationName());  // IU8LMC: "Decodium" su Windows
    app.setOrganizationDomain("decodium.iu8lmc.it");
#ifdef Q_OS_WIN
    QGuiApplication::setDesktopFileName(QStringLiteral("IU8LMC.Decodium4"));
    scheduleWindowsTaskbarIconRefresh(&app, appIcon);
#endif

    // 1.0.183 — Lettura UI/Style DOPO QApplication cosi' QSettings() default
    // usa OrganizationName "IU8LMC" + ApplicationName "Decodium" — lo stesso
    // scope di DecodiumBridge::setUiStyle(). PRIMA della 1.0.183 usavamo
    // QSettings(QSettings::IniFormat, QSettings::UserScope, "Decodium", "Decodium3") che leggeva un registry path diverso
    // e il setter del bridge non era mai visto, fallback a "Material" sempre.
    // QQuickStyle::setStyle DEVE essere chiamato PRIMA di engine.load(),
    // qui siamo molto prima quindi OK.
    {
        QSettings s;  // default scope: IU8LMC / Decodium
        QString const styleName = s.value(QStringLiteral("UI/Style"),
                                          QStringLiteral("Default")).toString();

        // 1.0.185 — Whitelist stili supportati. Imagine e Basic rimossi (binding
        // loop / asset mancanti). "Default" diventa alias per "Material": motivo
        // e' che su Windows con Qt 6.11 il fallback Qt nativo risolve al Windows
        // Native style che NON permette customization di background/contentItem/
        // indicator (Decodium fa molte customizations -> warning massivi + UI
        // degradata). Material e' l'unico stile customizable che Decodium aspetta
        // come baseline visiva storica (default fino al 1.0.179). Quindi ora
        // SEMPRE QQuickStyle::setStyle viene chiamato, mai lasciato a Qt fallback.
        static QStringList const supportedStyles = {
            QStringLiteral("FluentWinUI3"),
            QStringLiteral("Material"),
            QStringLiteral("Universal"),
            QStringLiteral("Fusion")
        };
        QString effectiveStyle = styleName;
        if (effectiveStyle.compare(QStringLiteral("Default"), Qt::CaseInsensitive) == 0
            || !supportedStyles.contains(effectiveStyle)) {
            if (!supportedStyles.contains(effectiveStyle)
                && effectiveStyle.compare(QStringLiteral("Default"), Qt::CaseInsensitive) != 0) {
                qWarning() << "[UI] Style not in whitelist:" << effectiveStyle
                           << "-> fallback to Material";
            }
            effectiveStyle = QStringLiteral("Material");
        }
        QQuickStyle::setStyle(effectiveStyle);
        qInfo() << "[UI] QML style:" << effectiveStyle;
        L(QStringLiteral("QQuickStyle resolved: %1").arg(effectiveStyle).toUtf8().constData());
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("\nDecodium 4.0 Core Gallager: Digital Modes for Weak Signal Communications in Amateur Radio"));
    auto const helpOption = parser.addHelpOption();
    auto const versionOption = parser.addVersionOption();

    QCommandLineOption const rigOption(QStringList {} << "r" << "rig-name",
                                       QStringLiteral("Where <rig-name> is for multi-instance support."),
                                       QStringLiteral("rig-name"));
    QCommandLineOption const configOption(QStringList {} << "c" << "config",
                                          QStringLiteral("Where <configuration> is an existing one."),
                                          QStringLiteral("configuration"));
    QCommandLineOption const languageOption(QStringList {} << "l" << "language",
                                            QStringLiteral("Where <language> is <lang-code>[-<country-code>]."),
                                            QStringLiteral("language"));
    QCommandLineOption const testOption(QStringList {} << "test-mode",
                                        QStringLiteral("Writable files in test location. Use with caution, for testing only."));
    QCommandLineOption const safeGraphicsOption(
        QStringList {} << "safe-graphics",
        QStringLiteral("Use the Windows D3D11 WARP renderer for Qt Quick startup troubleshooting."));
    QCommandLineOption const softwareGraphicsOption(
        QStringList {} << "disable-gpu" << "software-renderer",
        QStringLiteral("Use the GPU-independent Qt Quick software renderer."));
    QCommandLineOption const resetSafeGraphicsOption(
        QStringList {} << "reset-safe-graphics",
        QStringLiteral("Clear automatic graphics recovery markers and cached pipelines (Windows/Linux)."));
    QCommandLineOption const graphicsWorkerOption(
        QStringList {} << "decodium-graphics-worker",
        QStringLiteral("Internal Windows graphics startup worker."));
    QCommandLineOption const graphicsRecoveryOption(
        QStringList {} << "decodium-graphics-recovery",
        QStringLiteral("Internal Windows graphics recovery worker."));
    QCommandLineOption const labCallsignOption(
        QStringList {} << "lab-callsign",
        QStringLiteral("Runtime lab override for the local callsign."),
        QStringLiteral("callsign"));
    QCommandLineOption const labGridOption(
        QStringList {} << "lab-grid",
        QStringLiteral("Runtime lab override for the local grid locator."),
        QStringLiteral("grid"));
    QCommandLineOption const labAudioDeviceOption(
        QStringList {} << "lab-audio-device",
        QStringLiteral("Runtime lab override for both audio input and output devices."),
        QStringLiteral("device"));
    QCommandLineOption const labAudioInputOption(
        QStringList {} << "lab-audio-input",
        QStringLiteral("Runtime lab override for the audio input device."),
        QStringLiteral("device"));
    QCommandLineOption const labAudioOutputOption(
        QStringList {} << "lab-audio-output",
        QStringLiteral("Runtime lab override for the audio output device."),
        QStringLiteral("device"));
    QCommandLineOption const labTxOutputLevelOption(
        QStringList {} << "lab-tx-output-level" << "lab-tx-level",
        QStringLiteral("Runtime lab override for TX output attenuation level 0..450; 0=max output, 450=45 dB attenuation."),
        QStringLiteral("level"));
    QCommandLineOption const labModeOption(
        QStringList {} << "lab-mode",
        QStringLiteral("Runtime lab override for the application mode."),
        QStringLiteral("mode"));
    QCommandLineOption const labDialHzOption(
        QStringList {} << "lab-dial-hz",
        QStringLiteral("Runtime lab override for the dial frequency in Hz."),
        QStringLiteral("hz"));
    QCommandLineOption const labNoCatOption(
        QStringList {} << "lab-no-cat",
        QStringLiteral("Disable CAT auto-connect for an isolated runtime lab session."));
    QCommandLineOption const labNoMonitorOption(
        QStringList {} << "lab-no-monitor",
        QStringLiteral("Force RX monitor off after lab startup/reapply for isolated TX tests."));
    QCommandLineOption const labReapplyMsOption(
        QStringList {} << "lab-reapply-ms",
        QStringLiteral("Delay before reapplying runtime lab overrides after QML/settings startup."),
        QStringLiteral("ms"),
        QStringLiteral("6500"));
    QCommandLineOption const labMonitorMsOption(
        QStringList {} << "lab-monitor-ms",
        QStringLiteral("Delay before starting RX monitor in a runtime lab session."),
        QStringLiteral("ms"));
    QCommandLineOption const labHamDrmOption(
        QStringList {} << "lab-hamdrm",
        QStringLiteral("Test-only: exercise HAMDRM with the existing SSTV lab RX/TX controls."));
    QCommandLineOption const labHamDrmProfileOption(
        QStringList {} << "lab-hamdrm-profile",
        QStringLiteral("Test-only: select a HAMDRM profile for the lab RX or TX."),
        QStringLiteral("profile"));
    QCommandLineOption const labShareKeychainOption(
        QStringList {} << "lab-share-keychain",
        QStringLiteral("Test-only: specify the isolated sharing lab keychain or platform sentinel."), QStringLiteral("path"));
    QCommandLineOption const labShareIdentityOption(
        QStringList {} << "lab-share-identity-file",
        QStringLiteral("Test-only: write the public sharing identity as JSON and exit."), QStringLiteral("path"));
    QCommandLineOption const labShareSessionOption(
        QStringList {} << "lab-share-session-file",
        QStringLiteral("Test-only: run a local HTTPS encrypted sharing session."), QStringLiteral("path"));
    QCommandLineOption const labSstvRxMsOption(
        QStringList {} << "lab-sstv-rx-ms",
        QStringLiteral("Delay before starting native SSTV RX in a runtime lab session."),
        QStringLiteral("ms"));
    QCommandLineOption const labSstvRxModeOption(
        QStringList {} << "lab-sstv-rx-mode",
        QStringLiteral("Manual native SSTV RX mode used by the runtime lab session."),
        QStringLiteral("mode"));
    QCommandLineOption const labSstvRxReadyFileOption(
        QStringList {} << "lab-sstv-rx-ready-file",
        QStringLiteral("Write this file when native SSTV RX is running and its capture worker has processed audio."),
        QStringLiteral("path"));
    QCommandLineOption const labSstvRxImageFileOption(
        QStringList {} << "lab-sstv-rx-image-file",
        QStringLiteral("Test-only absolute PNG destination for a terminal SSTV RX image."),
        QStringLiteral("path"));
    QCommandLineOption const labSstvTxImageFileOption(
        QStringList {} << "lab-sstv-tx-image-file",
        QStringLiteral("Test-only absolute PNG destination for the prepared SSTV TX image."),
        QStringLiteral("path"));
    QCommandLineOption const labSstvFaxRxOption(
        QStringList {} << "lab-sstv-fax-rx",
        QStringLiteral("Test-only Radiofax RX profile: IOC,width,height[,centered-phasing-0-or-1[,wmo-dead-sector-0-or-1[,wmo-timed-phasing-0-or-1]]]."), QStringLiteral("profile"));
    QCommandLineOption const labSstvFaxTxOption(
        QStringList {} << "lab-sstv-fax-tx",
        QStringLiteral("Test-only Radiofax TX profile: IOC,lines-per-minute[,centered-phasing-0-or-1[,wmo-dead-sector-0-or-1[,symmetric-phasing-0-or-1]]]."), QStringLiteral("profile"));
    QCommandLineOption const labSstvFax480RxOption(
        QStringList {} << "lab-sstv-fax480-rx",
        QStringLiteral("Test-only FAX480 RX profile: dayton-480 or qsstv-500."), QStringLiteral("profile"));
    QCommandLineOption const labSstvFax480TxOption(
        QStringList {} << "lab-sstv-fax480-tx",
        QStringLiteral("Test-only FAX480 TX profile: dayton-480 or qsstv-500."), QStringLiteral("profile"));
    QCommandLineOption const labSstvTxMsOption(
        QStringList {} << "lab-sstv-tx-ms",
        QStringLiteral("Delay before preparing and transmitting a native SSTV calibration image."),
        QStringLiteral("ms"));
    QCommandLineOption const labSstvTxWaitFileOption(
        QStringList {} << "lab-sstv-tx-wait-file",
        QStringLiteral("Do not start native SSTV TX until this lab readiness file exists."),
        QStringLiteral("path"));
    QCommandLineOption const labSstvTxWaitTimeoutOption(
        QStringList {} << "lab-sstv-tx-wait-timeout-ms",
        QStringLiteral("Maximum wait for --lab-sstv-tx-wait-file; zero means wait until the lab quits."),
        QStringLiteral("ms"),
        QStringLiteral("60000"));
    QCommandLineOption const labSstvModeOption(
        QStringList {} << "lab-sstv-mode",
        QStringLiteral("Native SSTV mode used by --lab-sstv-tx-ms."),
        QStringLiteral("mode"),
        QStringLiteral("martin-m1"));
    QCommandLineOption const labSstvImageOption(
        QStringList {} << "lab-sstv-image",
        QStringLiteral("Local image used by --lab-sstv-tx-ms; omitted means calibration pattern."),
        QStringLiteral("path"));
    QCommandLineOption const labSstvVoxOption(
        QStringList {} << "lab-sstv-vox",
        QStringLiteral("Use audio-only VOX PTT for a native SSTV lab TX without CAT."));
    QCommandLineOption const labBcastMsOption(
        QStringList {} << "lab-bcast-ms",
        QStringLiteral("Delay before sending an armed FT2-Link broadcast in a runtime lab session."),
        QStringLiteral("ms"));
    QCommandLineOption const labBcastTextOption(
        QStringList {} << "lab-bcast-text",
        QStringLiteral("Broadcast text used by --lab-bcast-ms."),
        QStringLiteral("text"),
        QStringLiteral("D4 LAB BCAST"));
    QCommandLineOption const labBeaconMsOption(
        QStringList {} << "lab-beacon-ms",
        QStringLiteral("Delay before sending an armed FT2-Link beacon/CQ in a runtime lab session."),
        QStringLiteral("ms"));
    QCommandLineOption const labBeaconCqOption(
        QStringList {} << "lab-beacon-cq",
        QStringLiteral("Send CQ instead of plain beacon with --lab-beacon-ms."));
    QCommandLineOption const labCqSlotMsOption(
        QStringList {} << "lab-cq-slot-ms",
        QStringLiteral("Delay before sending an armed FT2-Link CQ slot beacon."),
        QStringLiteral("ms"));
    QCommandLineOption const labCqSlotIdOption(
        QStringList {} << "lab-cq-slot-id",
        QStringLiteral("Slot id used by --lab-cq-slot-ms."),
        QStringLiteral("id"),
        QStringLiteral("1"));
    QCommandLineOption const labCqSlotSizeOption(
        QStringList {} << "lab-cq-slot-size",
        QStringLiteral("Slot size Hz used by --lab-cq-slot-ms."),
        QStringLiteral("hz"),
        QStringLiteral("500"));
    QCommandLineOption const labAutoCqMsOption(
        QStringList {} << "lab-auto-cq-ms",
        QStringLiteral("Delay before enabling FT2-Link auto CQ in a runtime lab session."),
        QStringLiteral("ms"));
    QCommandLineOption const labAutoCqIntervalOption(
        QStringList {} << "lab-auto-cq-interval",
        QStringLiteral("Auto CQ interval seconds used by --lab-auto-cq-ms."),
        QStringLiteral("seconds"),
        QStringLiteral("60"));
    QCommandLineOption const labSendTxMsOption(
        QStringList {} << "lab-sendtx-ms",
        QStringLiteral("Delay before sending a standard TX slot in a runtime lab session."),
        QStringLiteral("ms"));
    QCommandLineOption const labSendTxSlotOption(
        QStringList {} << "lab-sendtx-slot",
        QStringLiteral("TX slot used by --lab-sendtx-ms."),
        QStringLiteral("slot"),
        QStringLiteral("6"));
    QCommandLineOption const labSendTxPlanOption(
        QStringList {} << "lab-sendtx-plan",
        QStringLiteral("Comma-separated standard TX plan entries in the form ms:slot."),
        QStringLiteral("plan"));
    QCommandLineOption const labDxCallOption(
        QStringList {} << "lab-dx-call",
        QStringLiteral("Runtime lab override for the active DX callsign."),
        QStringLiteral("callsign"));
    QCommandLineOption const labDxGridOption(
        QStringList {} << "lab-dx-grid",
        QStringLiteral("Runtime lab override for the active DX grid locator."),
        QStringLiteral("grid"));
    QCommandLineOption const labStandardAutoCqMsOption(
        QStringList {} << "lab-standard-autocq-ms",
        QStringLiteral("Delay before enabling standard-mode AutoCQ in a runtime lab session."),
        QStringLiteral("ms"));
    QCommandLineOption const labStandardWaitPounceMsOption(
        QStringList {} << "lab-standard-wait-pounce-ms",
        QStringLiteral("Delay before enabling standard-mode Wait & Pounce in a runtime lab session."),
        QStringLiteral("ms"));
    QCommandLineOption const labFlexOption(
        QStringList {} << "lab-flex",
        QStringLiteral("Runtime lab: connect to a FlexRadio (or a simulated one) at host[:port] and use it as the radio."),
        QStringLiteral("host:port"));
    QCommandLineOption const labFlexTuneOption(
        QStringList {} << "lab-flex-tune",
        QStringLiteral("Runtime lab, with --lab-flex: press Tune on the radio in use after the link is up and release it after <ms> milliseconds."),
        QStringLiteral("ms"));
    QCommandLineOption const labFlexControlsOption(
        QStringList {} << "lab-flex-controls",
        QStringLiteral("Runtime lab, with --lab-flex: drive the FlexRadio controls (noise blanker, AGC, power, ATU, profile, filter, mixer) once the link is up."));
    QCommandLineOption const labRxInjectOption(
        QStringList {} << "lab-rx-inject",
        QStringLiteral("Runtime lab: every new line appended to this file is fed to the FT2 async decode path as a decoded row (sequencer tests without a radio)."),
        QStringLiteral("file"));
    QCommandLineOption const labTxPeriodOption(
        QStringList {} << "lab-tx-period",
        QStringLiteral("Runtime lab override for TX period: 0=even/first, 1=odd/second."),
        QStringLiteral("period"));
    QCommandLineOption const labHeardCallOption(
        QStringList {} << "lab-heard-call",
        QStringLiteral("Seed a recent heard/contact callsign for path/relay lab scenarios."),
        QStringLiteral("callsign"));
    QCommandLineOption const labHeardGridOption(
        QStringList {} << "lab-heard-grid",
        QStringLiteral("Grid locator used by --lab-heard-call."),
        QStringLiteral("grid"));
    QCommandLineOption const labHeardNameOption(
        QStringList {} << "lab-heard-name",
        QStringLiteral("Name used by --lab-heard-call."),
        QStringLiteral("name"),
        QStringLiteral("LAB"));
    QCommandLineOption const labPingMsOption(
        QStringList {} << "lab-ping-ms",
        QStringLiteral("Delay before sending an armed FT2-Link ping in a runtime lab session."),
        QStringLiteral("ms"));
    QCommandLineOption const labPingCallOption(
        QStringList {} << "lab-ping-call",
        QStringLiteral("Remote callsign used by --lab-ping-ms."),
        QStringLiteral("callsign"));
    QCommandLineOption const labPathMsOption(
        QStringList {} << "lab-path-ms",
        QStringLiteral("Delay before sending an armed FT2-Link path finder request."),
        QStringLiteral("ms"));
    QCommandLineOption const labPathTargetOption(
        QStringList {} << "lab-path-target",
        QStringLiteral("Target callsign used by --lab-path-ms/--lab-path-response-ms."),
        QStringLiteral("callsign"));
    QCommandLineOption const labPathResponseMsOption(
        QStringList {} << "lab-path-response-ms",
        QStringLiteral("Delay before sending an armed FT2-Link path finder response."),
        QStringLiteral("ms"));
    QCommandLineOption const labDigiEnableOption(
        QStringList {} << "lab-digi-enable",
        QStringLiteral("Enable FT2-Link digipeater forwarding in a runtime lab session."));
    QCommandLineOption const labDigiMsOption(
        QStringList {} << "lab-digi-ms",
        QStringLiteral("Delay before sending an armed FT2-Link digipeater frame."),
        QStringLiteral("ms"));
    QCommandLineOption const labDigiTargetOption(
        QStringList {} << "lab-digi-target",
        QStringLiteral("Target callsign for --lab-digi-ms."),
        QStringLiteral("callsign"),
        QStringLiteral("ALL"));
    QCommandLineOption const labDigiBodyOption(
        QStringList {} << "lab-digi-body",
        QStringLiteral("Payload text for --lab-digi-ms."),
        QStringLiteral("text"),
        QStringLiteral("D4 LAB DIGI"));
    QCommandLineOption const labDigiHopsOption(
        QStringList {} << "lab-digi-hops",
        QStringLiteral("Maximum hop count for --lab-digi-ms and --lab-digi-enable."),
        QStringLiteral("hops"),
        QStringLiteral("2"));
    QCommandLineOption const labProfileOption(
        QStringList {} << "lab-profile",
        QStringLiteral("Preferred FT2-Link lab profile: W500 or W2300."),
        QStringLiteral("profile"),
        QStringLiteral("W2300"));
    QCommandLineOption const labConnectMsOption(
        QStringList {} << "lab-connect-ms",
        QStringLiteral("Delay before starting an FT2-Link lab session handshake."),
        QStringLiteral("ms"));
    QCommandLineOption const labConnectCallOption(
        QStringList {} << "lab-connect-call",
        QStringLiteral("Remote callsign for --lab-connect-ms."),
        QStringLiteral("callsign"));
    QCommandLineOption const labConnectGridOption(
        QStringList {} << "lab-connect-grid",
        QStringLiteral("Remote grid locator advertised before --lab-connect-ms."),
        QStringLiteral("grid"));
    QCommandLineOption const labTextMsOption(
        QStringList {} << "lab-text-ms",
        QStringLiteral("Delay before sending a session text message in the FT2-Link lab."),
        QStringLiteral("ms"));
    QCommandLineOption const labTextOption(
        QStringList {} << "lab-text",
        QStringLiteral("Session text used by --lab-text-ms."),
        QStringLiteral("text"),
        QStringLiteral("D4 LAB TEXT"));
    QCommandLineOption const labQsyMsOption(
        QStringList {} << "lab-qsy-ms",
        QStringLiteral("Delay before sending an FT2-Link lab QSY invitation over a connected session."),
        QStringLiteral("ms"));
    QCommandLineOption const labQsyOffsetHzOption(
        QStringList {} << "lab-qsy-offset-hz",
        QStringLiteral("Frequency offset in Hz used by --lab-qsy-ms."),
        QStringLiteral("hz"),
        QStringLiteral("750"));
    QCommandLineOption const labAutoAcceptQsyOption(
        QStringList {} << "lab-auto-accept-qsy",
        QStringLiteral("Automatically accept incoming FT2-Link QSY invitations in lab mode."));
    QCommandLineOption const labMailMsOption(
        QStringList {} << "lab-mail-ms",
        QStringLiteral("Delay before sending FT2-Link lab mailbox traffic."),
        QStringLiteral("ms"));
    QCommandLineOption const labMailSubjectOption(
        QStringList {} << "lab-mail-subject",
        QStringLiteral("Mailbox subject used by --lab-mail-ms."),
        QStringLiteral("subject"),
        QStringLiteral("D4 LAB MAIL"));
    QCommandLineOption const labMailBodyOption(
        QStringList {} << "lab-mail-body",
        QStringLiteral("Mailbox body used by --lab-mail-ms."),
        QStringLiteral("body"),
        QStringLiteral("D4 LAB MAIL BODY"));
    QCommandLineOption const labFormMsOption(
        QStringList {} << "lab-form-ms",
        QStringLiteral("Delay before sending FT2-Link lab form traffic."),
        QStringLiteral("ms"));
    QCommandLineOption const labFormTypeOption(
        QStringList {} << "lab-form-type",
        QStringLiteral("Form type used by --lab-form-ms."),
        QStringLiteral("type"),
        QStringLiteral("ICS213"));
    QCommandLineOption const labFormMessageOption(
        QStringList {} << "lab-form-message",
        QStringLiteral("Form message field used by --lab-form-ms."),
        QStringLiteral("message"),
        QStringLiteral("D4 LAB FORM BODY"));
    QCommandLineOption const labFileMsOption(
        QStringList {} << "lab-file-ms",
        QStringLiteral("Delay before sending FT2-Link lab file traffic."),
        QStringLiteral("ms"));
    QCommandLineOption const labFileNameOption(
        QStringList {} << "lab-file-name",
        QStringLiteral("File name used by --lab-file-ms."),
        QStringLiteral("name"),
        QStringLiteral("d4-lab.txt"));
    QCommandLineOption const labFileTextOption(
        QStringList {} << "lab-file-text",
        QStringLiteral("File text used by --lab-file-ms."),
        QStringLiteral("text"),
        QStringLiteral("D4 LAB FILE BODY"));
    QCommandLineOption const labBbsServerEnableOption(
        QStringList {} << "lab-bbs-server-enable",
        QStringLiteral("Enable the FT2-Link BBS file server in a runtime lab session."));
    QCommandLineOption const labBbsPublishNameOption(
        QStringList {} << "lab-bbs-publish-name",
        QStringLiteral("File name published by --lab-bbs-server-enable."),
        QStringLiteral("name"),
        QStringLiteral("bbs-lab.txt"));
    QCommandLineOption const labBbsPublishTextOption(
        QStringList {} << "lab-bbs-publish-text",
        QStringLiteral("Text body published by --lab-bbs-server-enable."),
        QStringLiteral("text"),
        QStringLiteral("D4 LAB BBS FILE BODY"));
    QCommandLineOption const labBbsListMsOption(
        QStringList {} << "lab-bbs-list-ms",
        QStringLiteral("Delay before requesting a remote FT2-Link BBS file list."),
        QStringLiteral("ms"));
    QCommandLineOption const labBbsGetMsOption(
        QStringList {} << "lab-bbs-get-ms",
        QStringLiteral("Delay before requesting a remote FT2-Link BBS file."),
        QStringLiteral("ms"));
    QCommandLineOption const labBbsGetNameOption(
        QStringList {} << "lab-bbs-get-name",
        QStringLiteral("File name requested by --lab-bbs-get-ms."),
        QStringLiteral("name"),
        QStringLiteral("bbs-lab.txt"));
    QCommandLineOption const labBbsServerListMsOption(
        QStringList {} << "lab-bbs-server-list-ms",
        QStringLiteral("Delay before transmitting the local FT2-Link BBS file list."),
        QStringLiteral("ms"));
    QCommandLineOption const labBbsServerFileMsOption(
        QStringList {} << "lab-bbs-server-file-ms",
        QStringLiteral("Delay before transmitting a local FT2-Link BBS server file."),
        QStringLiteral("ms"));
    QCommandLineOption const labBulletinMsOption(
        QStringList {} << "lab-bulletin-ms",
        QStringLiteral("Delay before sending FT2-Link lab BBS bulletin traffic."),
        QStringLiteral("ms"));
    QCommandLineOption const labBulletinGroupOption(
        QStringList {} << "lab-bulletin-group",
        QStringLiteral("Bulletin group used by --lab-bulletin-ms."),
        QStringLiteral("group"),
        QStringLiteral("NET"));
    QCommandLineOption const labBulletinTitleOption(
        QStringList {} << "lab-bulletin-title",
        QStringLiteral("Bulletin title used by --lab-bulletin-ms."),
        QStringLiteral("title"),
        QStringLiteral("D4 LAB BBS"));
    QCommandLineOption const labBulletinBodyOption(
        QStringList {} << "lab-bulletin-body",
        QStringLiteral("Bulletin body used by --lab-bulletin-ms."),
        QStringLiteral("body"),
        QStringLiteral("D4 LAB BBS BODY"));
    QCommandLineOption const labParkRelayMsOption(
        QStringList {} << "lab-park-relay-ms",
        QStringLiteral("Delay before parking an FT2-Link relay mailbox item."),
        QStringLiteral("ms"));
    QCommandLineOption const labRelayTargetOption(
        QStringList {} << "lab-relay-target",
        QStringLiteral("Final destination callsign for --lab-park-relay-ms."),
        QStringLiteral("callsign"));
    QCommandLineOption const labRelaySubjectOption(
        QStringList {} << "lab-relay-subject",
        QStringLiteral("Relay mailbox subject used by --lab-park-relay-ms."),
        QStringLiteral("subject"),
        QStringLiteral("D4 LAB RELAY"));
    QCommandLineOption const labRelayBodyOption(
        QStringList {} << "lab-relay-body",
        QStringLiteral("Relay mailbox body used by --lab-park-relay-ms."),
        QStringLiteral("body"),
        QStringLiteral("D4 LAB RELAY BODY"));
    QCommandLineOption const labRelayTxMsOption(
        QStringList {} << "lab-relay-tx-ms",
        QStringLiteral("Delay before transmitting a parked relay mailbox item over a connected session."),
        QStringLiteral("ms"));
    QCommandLineOption const ft2LinkRfLabDirOption(
        QStringList {} << "ft2link-rflab-dir",
        QStringLiteral("Run the FT2-Link RF WAV self-test and write generated WAVs to this directory."),
        QStringLiteral("directory"));
    QCommandLineOption const ft2LinkRfLabReplayOption(
        QStringList {} << "ft2link-rflab-replay",
        QStringLiteral("Replay a PCM16 WAV through the FT2-Link RF lab decoder."),
        QStringLiteral("wav"));
    QCommandLineOption const ft2LinkRfLabSweepDirOption(
        QStringList {} << "ft2link-rflab-sweep-dir",
        QStringLiteral("Run the FT2-Link RF channel impairment sweep and write WAVs to this directory."),
        QStringLiteral("directory"));
    QCommandLineOption const ft2LinkRfLabSweepProfilesOption(
        QStringList {} << "ft2link-rflab-sweep-profiles",
        QStringLiteral("Comma-separated profiles for --ft2link-rflab-sweep-dir: W2300, W500, NARROW."),
        QStringLiteral("profiles"),
        QStringLiteral("W2300"));
    QCommandLineOption const ft2LinkRfLabSweepMaxCasesOption(
        QStringList {} << "ft2link-rflab-sweep-max-cases",
        QStringLiteral("Limit channel sweep case count for quick FT2-Link RF lab runs."),
        QStringLiteral("count"));
    QCommandLineOption const labQuitMsOption(
        QStringList {} << "lab-quit-ms",
        QStringLiteral("Delay before quitting the runtime lab session."),
        QStringLiteral("ms"));
    parser.addOption(rigOption);
    parser.addOption(configOption);
    parser.addOption(languageOption);
    parser.addOption(testOption);
    parser.addOption(safeGraphicsOption);
    parser.addOption(softwareGraphicsOption);
    parser.addOption(resetSafeGraphicsOption);
    parser.addOption(graphicsWorkerOption);
    parser.addOption(graphicsRecoveryOption);
    parser.addOption(labCallsignOption);
    parser.addOption(labGridOption);
    parser.addOption(labAudioDeviceOption);
    parser.addOption(labAudioInputOption);
    parser.addOption(labAudioOutputOption);
    parser.addOption(labTxOutputLevelOption);
    parser.addOption(labModeOption);
    parser.addOption(labDialHzOption);
    parser.addOption(labNoCatOption);
    parser.addOption(labNoMonitorOption);
    parser.addOption(labReapplyMsOption);
    parser.addOption(labMonitorMsOption);
    parser.addOption(labHamDrmOption);
    parser.addOption(labHamDrmProfileOption);
    parser.addOption(labShareKeychainOption);
    parser.addOption(labShareIdentityOption);
    parser.addOption(labShareSessionOption);
    parser.addOption(labSstvRxMsOption);
    parser.addOption(labSstvRxModeOption);
    parser.addOption(labSstvRxReadyFileOption);
    parser.addOption(labSstvRxImageFileOption);
    parser.addOption(labSstvTxImageFileOption);
    parser.addOption(labSstvFaxRxOption);
    parser.addOption(labSstvFaxTxOption);
    parser.addOption(labSstvFax480TxOption);
    parser.addOption(labSstvFax480RxOption);
    parser.addOption(labSstvTxMsOption);
    parser.addOption(labSstvTxWaitFileOption);
    parser.addOption(labSstvTxWaitTimeoutOption);
    parser.addOption(labSstvModeOption);
    parser.addOption(labSstvImageOption);
    parser.addOption(labSstvVoxOption);
    parser.addOption(labBcastMsOption);
    parser.addOption(labBcastTextOption);
    parser.addOption(labBeaconMsOption);
    parser.addOption(labBeaconCqOption);
    parser.addOption(labCqSlotMsOption);
    parser.addOption(labCqSlotIdOption);
    parser.addOption(labCqSlotSizeOption);
    parser.addOption(labAutoCqMsOption);
    parser.addOption(labAutoCqIntervalOption);
    parser.addOption(labSendTxMsOption);
    parser.addOption(labSendTxSlotOption);
    parser.addOption(labSendTxPlanOption);
    parser.addOption(labDxCallOption);
    parser.addOption(labDxGridOption);
    parser.addOption(labStandardAutoCqMsOption);
    parser.addOption(labStandardWaitPounceMsOption);
    parser.addOption(labRxInjectOption);
    parser.addOption(labFlexOption);
    parser.addOption(labFlexTuneOption);
    parser.addOption(labFlexControlsOption);
    parser.addOption(labTxPeriodOption);
    parser.addOption(labHeardCallOption);
    parser.addOption(labHeardGridOption);
    parser.addOption(labHeardNameOption);
    parser.addOption(labPingMsOption);
    parser.addOption(labPingCallOption);
    parser.addOption(labPathMsOption);
    parser.addOption(labPathTargetOption);
    parser.addOption(labPathResponseMsOption);
    parser.addOption(labDigiEnableOption);
    parser.addOption(labDigiMsOption);
    parser.addOption(labDigiTargetOption);
    parser.addOption(labDigiBodyOption);
    parser.addOption(labDigiHopsOption);
    parser.addOption(labProfileOption);
    parser.addOption(labConnectMsOption);
    parser.addOption(labConnectCallOption);
    parser.addOption(labConnectGridOption);
    parser.addOption(labTextMsOption);
    parser.addOption(labTextOption);
    parser.addOption(labQsyMsOption);
    parser.addOption(labQsyOffsetHzOption);
    parser.addOption(labAutoAcceptQsyOption);
    parser.addOption(labMailMsOption);
    parser.addOption(labMailSubjectOption);
    parser.addOption(labMailBodyOption);
    parser.addOption(labFormMsOption);
    parser.addOption(labFormTypeOption);
    parser.addOption(labFormMessageOption);
    parser.addOption(labFileMsOption);
    parser.addOption(labFileNameOption);
    parser.addOption(labFileTextOption);
    parser.addOption(labBbsServerEnableOption);
    parser.addOption(labBbsPublishNameOption);
    parser.addOption(labBbsPublishTextOption);
    parser.addOption(labBbsListMsOption);
    parser.addOption(labBbsGetMsOption);
    parser.addOption(labBbsGetNameOption);
    parser.addOption(labBbsServerListMsOption);
    parser.addOption(labBbsServerFileMsOption);
    parser.addOption(labBulletinMsOption);
    parser.addOption(labBulletinGroupOption);
    parser.addOption(labBulletinTitleOption);
    parser.addOption(labBulletinBodyOption);
    parser.addOption(labParkRelayMsOption);
    parser.addOption(labRelayTargetOption);
    parser.addOption(labRelaySubjectOption);
    parser.addOption(labRelayBodyOption);
    parser.addOption(labRelayTxMsOption);
    parser.addOption(ft2LinkRfLabDirOption);
    parser.addOption(ft2LinkRfLabReplayOption);
    parser.addOption(ft2LinkRfLabSweepDirOption);
    parser.addOption(ft2LinkRfLabSweepProfilesOption);
    parser.addOption(ft2LinkRfLabSweepMaxCasesOption);
    parser.addOption(labQuitMsOption);

    if (!parser.parse(app.arguments())) {
        L(("Command line error: " + parser.errorText()).toLocal8Bit().constData());
        return -1;
    }
    profileCheckpoint("command_line_parsed");
    if (parser.isSet(helpOption)) {
        const QByteArray help = parser.helpText().toLocal8Bit();
        std::fwrite(help.constData(), 1, static_cast<std::size_t>(help.size()), stdout);
        std::fflush(stdout);
        return 0;
    }
    if (parser.isSet(versionOption)) {
        const QByteArray version = (app.applicationName() + QLatin1Char(' ')
                                    + app.applicationVersion() + QLatin1Char('\n')).toLocal8Bit();
        std::fwrite(version.constData(), 1, static_cast<std::size_t>(version.size()), stdout);
        std::fflush(stdout);
        return 0;
    }

    if (parser.isSet(labHamDrmProfileOption)
        && (!parser.isSet(testOption) || !parser.isSet(labHamDrmOption))) {
        qCritical() << "HAMDRM lab profile requires --test-mode and --lab-hamdrm";
        return -1;
    }
    if (parser.isSet(labHamDrmOption) && !parser.isSet(testOption)) {
        qCritical() << "HAMDRM lab mode requires --test-mode";
        return -1;
    }
    const bool labShareIdentity = parser.isSet(labShareIdentityOption);
    const bool labShareSession = parser.isSet(labShareSessionOption);
    QJsonObject labShareConfig;
    if (labShareIdentity || labShareSession || parser.isSet(labShareKeychainOption)) {
        const QFileInfo keychain(parser.value(labShareKeychainOption));
        if (!parser.isSet(testOption) || labShareIdentity == labShareSession
            || !parser.isSet(labShareKeychainOption)
            || !keychain.isAbsolute() || !keychain.isFile() || keychain.isSymLink()
            || (labShareIdentity && !QDir::isAbsolutePath(parser.value(labShareIdentityOption)))
            || (labShareSession && !QFileInfo(parser.value(labShareSessionOption)).isAbsolute())) {
            qCritical() << "Invalid sharing lab configuration";
            return -1;
        }
#if !DECODIUM_HAS_SSTV || (!defined(Q_OS_MACOS) && !defined(Q_OS_LINUX) && !defined(Q_OS_WIN))
        qCritical() << "Sharing identity lab requires SSTV and a supported platform";
        return -1;
#endif
        app.setProperty("decodiumLabShareKeychain", keychain.canonicalFilePath());
        if (labShareSession) {
            labShareConfig = earlyLabShareConfig;
            if (!labShareConfig.value(QStringLiteral("resignTarget")).toString().isEmpty()) {
                app.setProperty("decodiumLabShareResignTarget", labShareConfig.value(QStringLiteral("resignTarget")).toString());
                app.setProperty("decodiumLabShareResignOutput", labShareConfig.value(QStringLiteral("resignOutput")).toString());
            }
            if (!labShareConfig.value(QStringLiteral("expiryMarker")).toString().isEmpty())
                app.setProperty("decodiumLabShareExpiryMarker", labShareConfig.value(QStringLiteral("expiryMarker")).toString());
            const QSslCertificate testCa(earlyLabShareCa);
            auto ssl = QSslConfiguration::defaultConfiguration();
            ssl.addCaCertificate(testCa);
            QSslConfiguration::setDefaultConfiguration(ssl);
        }
    }
#if !DECODIUM_HAS_HAMDRM
    if (parser.isSet(labHamDrmOption)) {
        qCritical() << "HAMDRM lab mode is unavailable in this build";
        return -1;
    }
#endif
    for (const auto& imageOption : {labSstvRxImageFileOption, labSstvTxImageFileOption}) {
        if (parser.isSet(imageOption)
            && (!parser.isSet(testOption) || !QDir::isAbsolutePath(parser.value(imageOption)))) {
            qCritical() << "Lab image output requires --test-mode and an absolute path";
            return -1;
        }
    }
    if ((parser.isSet(labSstvFaxRxOption) || parser.isSet(labSstvFaxTxOption)
         || parser.isSet(labSstvFax480TxOption))
        && !parser.isSet(testOption)) {
        qCritical() << "Radiofax lab options require --test-mode";
        return -1;
    }
    const QStringList labFaxRx = parser.isSet(labSstvFaxRxOption)
        ? parser.value(labSstvFaxRxOption).split(QLatin1Char(',')) : QStringList {};
    const QStringList labFaxTx = parser.isSet(labSstvFaxTxOption)
        ? parser.value(labSstvFaxTxOption).split(QLatin1Char(',')) : QStringList {};
    const QString labFax480Rx = parser.value(labSstvFax480RxOption).trimmed();
    const QString labFax480Tx = parser.value(labSstvFax480TxOption).trimmed();
    if (parser.isSet(labSstvFax480TxOption)
        && (parser.isSet(labSstvFaxTxOption) || (labFax480Tx != QStringLiteral("dayton-480")
            && labFax480Tx != QStringLiteral("qsstv-500") && labFax480Tx != QStringLiteral("libsstv-vis-480")))) {
        qCritical() << "Invalid FAX480 lab TX profile";
        return 2;
    }
    const auto numericProfile = [](const QStringList& parts, int expected) {
        if (parts.size() != expected) return false;
        for (const auto& part : parts) { bool ok = false; part.toInt(&ok); if (!ok) return false; }
        return true;
    };
    if ((!labFaxRx.isEmpty() && !(numericProfile(labFaxRx, 3)
          || (numericProfile(labFaxRx, 4) && (labFaxRx[3] == "0" || labFaxRx[3] == "1"))
          || (numericProfile(labFaxRx, 5) && labFaxRx[3] == "0" && (labFaxRx[4] == "0" || labFaxRx[4] == "1"))
          || (numericProfile(labFaxRx, 6) && labFaxRx[3] == "0" && (labFaxRx[4] == "0" || labFaxRx[4] == "1")
              && (labFaxRx[5] == "0" || labFaxRx[5] == "1"))))
        || (!labFaxTx.isEmpty() && !(numericProfile(labFaxTx, 2)
          || (numericProfile(labFaxTx, 3) && (labFaxTx[2] == "0" || labFaxTx[2] == "1"))
          || (numericProfile(labFaxTx, 4) && labFaxTx[2] == "0" && (labFaxTx[3] == "0" || labFaxTx[3] == "1"))
          || (numericProfile(labFaxTx, 5) && labFaxTx[2] == "0" && (labFaxTx[3] == "0" || labFaxTx[3] == "1")
              && (labFaxTx[4] == "0" || labFaxTx[4] == "1"))))) {
        qCritical() << "Invalid Radiofax lab profile";
        return -1;
    }
    QStandardPaths::setTestModeEnabled(parser.isSet(testOption));
    QString const rigName = parser.value(rigOption).trimmed();
    if (!rigName.isEmpty()) {
        if (rigName.contains(QRegularExpression(QStringLiteral(R"([\\/,])")))) {
            L("Invalid rig name - \\ & / not allowed");
            return -1;
        }
        app.setApplicationName(app.applicationName() + QStringLiteral(" - ") + rigName);
    }
    if (parser.isSet(testOption)) {
        app.setApplicationName(app.applicationName() + QStringLiteral(" - test"));
    }
    // Test mode must never write the operator's named INI stores, even when
    // no explicit laboratory settings directory was provided.
    if (parser.isSet(testOption)) {
        QString labSettingsRoot = qEnvironmentVariable("DECODIUM_LAB_SETTINGS_DIR");
        if (labSettingsRoot.isEmpty() || !QDir::isAbsolutePath(labSettingsRoot)) {
            labSettingsRoot = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
                                  .absoluteFilePath(QStringLiteral("lab-settings"));
        }
        QDir().mkpath(labSettingsRoot);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, labSettingsRoot);
    }
    // I percorsi delle impostazioni sono definitivi: da qui i QSettings del
    // thread principale possono restare aperti e venire riusati.
    decodium::enableSettingsPool();
    DecodiumLogging::reopenDiagnosticLog();
    L(("Application identity: " + app.applicationName().toLocal8Bit()).constData());
    ensureLegacySqliteDatabase();
    profileCheckpoint("sqlite_ready");

    QString configName = parser.value(configOption).trimmed();
    QSettings rootSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("Decodium"), QStringLiteral("Decodium3"));
    // --rig-name sceglie la configurazione per QUESTA istanza soltanto.
    // Scriverla nella radice faceva ripartire anche la prima istanza dentro
    // il profilo della seconda: chi apriva un secondo Decodium si ritrovava
    // le impostazioni scambiate al riavvio successivo.
    bool const configFromRigName = configName.isEmpty() && !rigName.isEmpty();
    if (configFromRigName) {
        configName = rigName;
    }
    if (configName.isEmpty()) {
        configName = rootSettings.value(QStringLiteral("CurrentMultiSettingsConfiguration")).toString().trimmed();
    }
    if (!configName.isEmpty()) {
        app.setProperty("decodiumConfigName", configName);
        if (!configFromRigName) {
            rootSettings.setValue(QStringLiteral("CurrentMultiSettingsConfiguration"), configName);
            rootSettings.sync();
        }
    }
#ifdef Q_OS_WIN
    configureWindowsQmlDiskCache(configName);
#endif
    profileCheckpoint("qml_cache_configured");
    QString languageOverride = parser.value(languageOption).trimmed();

    QString const labCallsign = parser.value(labCallsignOption).trimmed().toUpper();
    QString const labGrid = parser.value(labGridOption).trimmed().toUpper();
    QString const labAudioDevice = parser.value(labAudioDeviceOption).trimmed();
    QString const labAudioInput = parser.value(labAudioInputOption).trimmed();
    QString const labAudioOutput = parser.value(labAudioOutputOption).trimmed();
    bool const labTxOutputLevelSpecified = parser.isSet(labTxOutputLevelOption);
    bool labTxOutputLevelOk = false;
    double const labTxOutputLevel = qBound(0.0,
                                           parser.value(labTxOutputLevelOption).trimmed().toDouble(&labTxOutputLevelOk),
                                           450.0);
    QString const labMode = parser.value(labModeOption).trimmed();
    qint64 const labDialHz = parser.value(labDialHzOption).trimmed().toLongLong();
    QString const effectiveLabInput = labAudioInput.isEmpty() ? labAudioDevice : labAudioInput;
    QString const effectiveLabOutput = labAudioOutput.isEmpty() ? labAudioDevice : labAudioOutput;
    if (!labCallsign.isEmpty()) {
        app.setProperty("decodiumLabCallsign", labCallsign);
    }
    if (!labGrid.isEmpty()) {
        app.setProperty("decodiumLabGrid", labGrid);
    }
    if (!labMode.isEmpty()) {
        app.setProperty("decodiumLabMode", labMode);
    }
    if (!effectiveLabInput.isEmpty()) {
        app.setProperty("decodiumLabAudioInput", effectiveLabInput);
    }
    if (!effectiveLabOutput.isEmpty()) {
        app.setProperty("decodiumLabAudioOutput", effectiveLabOutput);
    }
    if (labTxOutputLevelSpecified && labTxOutputLevelOk) {
        app.setProperty("decodiumLabTxOutputLevel", labTxOutputLevel);
    } else if (labTxOutputLevelSpecified) {
        qWarning() << "[LAB] invalid --lab-tx-output-level ignored";
    }
    bool const labNoCat = parser.isSet(labNoCatOption);
    if (labNoCat) {
        qputenv("DECODIUM_DISABLE_CAT", QByteArrayLiteral("1"));
        qInfo() << "[LAB] CAT auto-connect disabled by --lab-no-cat";
    }
    if (parser.isSet(labStandardWaitPounceMsOption)) {
        app.setProperty("decodiumLabPassiveWaitPounce", true);
    }
    // Standard FTx lab triggers intentionally bypass slot timing so short
    // tests can start immediately. Legacy minute modes search sync inside a
    // UTC-aligned 60-second window, so an arbitrary start would create a false
    // decoder failure. Test mode can also opt into normal FTx slot scheduling.
    QString const normalizedLabMode = labMode.trimmed().toUpper();
    bool const labMinuteSlotTest = normalizedLabMode == QStringLiteral("JT4")
        || normalizedLabMode == QStringLiteral("JT9")
        || normalizedLabMode == QStringLiteral("JT65")
        || normalizedLabMode == QStringLiteral("FST4")
        || normalizedLabMode == QStringLiteral("FST4W")
        || normalizedLabMode.startsWith(QStringLiteral("FST4-"))
        || normalizedLabMode.startsWith(QStringLiteral("FST4W-"));
    const bool labPreserveFtxSlots = QStandardPaths::isTestModeEnabled()
        && qEnvironmentVariableIntValue("DECODIUM_LAB_FTX_SLOT_TIMING") == 1;
    if ((parser.isSet(labSendTxMsOption) || parser.isSet(labSendTxPlanOption))
        && !labMinuteSlotTest && !labPreserveFtxSlots) {
        qputenv("DECODIUM_LAB_FORCE_TX_IMMEDIATE", QByteArrayLiteral("1"));
        qInfo() << "[LAB] immediate TX timing bypass enabled by lab standard TX trigger";
    } else if ((labMinuteSlotTest || labPreserveFtxSlots)
               && (parser.isSet(labSendTxMsOption) || parser.isSet(labSendTxPlanOption))) {
        qInfo() << "[LAB]" << normalizedLabMode
                << "TX slot timing preserved for decoder validation";
    }
    bool const labNoMonitor = parser.isSet(labNoMonitorOption);
    if (labNoMonitor) {
        if (QStandardPaths::isTestModeEnabled()) {
            app.setProperty("decodiumLabNoMonitor", true);
        }
        qInfo() << "[LAB] RX monitor forced off by --lab-no-monitor";
    }
    auto const parseLabDelayMs = [&parser](QCommandLineOption const& option, int fallbackMs) {
        bool ok = false;
        int const value = parser.value(option).trimmed().toInt(&ok);
        if (!ok) {
            return fallbackMs;
        }
        return qMax(0, value);
    };
    int const labReapplyMs = parseLabDelayMs(labReapplyMsOption, 6500);
    int const labMonitorMs = parseLabDelayMs(labMonitorMsOption, 8000);
    [[maybe_unused]] int const labSstvRxMs = parseLabDelayMs(labSstvRxMsOption, 0);
    [[maybe_unused]] int const labSstvTxMs = parseLabDelayMs(labSstvTxMsOption, 0);
    [[maybe_unused]] int const labSstvTxWaitTimeoutMs = parseLabDelayMs(
        labSstvTxWaitTimeoutOption, 60'000);
    QString const labSstvMode = parser.value(labSstvModeOption).trimmed();
    QString const labSstvRxMode = parser.value(labSstvRxModeOption).trimmed();
    QString const labSstvRxReadyFile = parser.value(labSstvRxReadyFileOption).trimmed();
    QString const labSstvRxImageFile = parser.value(labSstvRxImageFileOption).trimmed();
    QString const labSstvTxImageFile = parser.value(labSstvTxImageFileOption).trimmed();
    QString const labSstvTxWaitFile = parser.value(labSstvTxWaitFileOption).trimmed();
    QString const labSstvImage = parser.value(labSstvImageOption).trimmed();
    [[maybe_unused]] bool const labSstvVox = parser.isSet(labSstvVoxOption);
    [[maybe_unused]] bool const labHamDrm = parser.isSet(labHamDrmOption);
    QString const labHamDrmProfile = parser.value(labHamDrmProfileOption).trimmed();
    int const labBcastMs = parseLabDelayMs(labBcastMsOption, 14000);
    int const labDigiMs = parseLabDelayMs(labDigiMsOption, 14000);
    int const labQuitMs = parseLabDelayMs(labQuitMsOption, 0);
    QString labBcastText = parser.value(labBcastTextOption).trimmed();
    if (labBcastText.isEmpty()) {
        labBcastText = QStringLiteral("D4 LAB BCAST");
    }
    QString const labDigiTarget = parser.value(labDigiTargetOption).trimmed().toUpper();
    QString const labDigiBody = parser.value(labDigiBodyOption).trimmed().isEmpty()
        ? QStringLiteral("D4 LAB DIGI")
        : parser.value(labDigiBodyOption).trimmed();
    bool labDigiHopsOk = false;
    int const labDigiHops = qBound(
        0, parser.value(labDigiHopsOption).trimmed().toInt(&labDigiHopsOk), 9);
    int const labBeaconMs = parseLabDelayMs(labBeaconMsOption, 0);
    bool const labBeaconCq = parser.isSet(labBeaconCqOption);
    int const labCqSlotMs = parseLabDelayMs(labCqSlotMsOption, 0);
    int const labCqSlotId = qBound(-10,
                                   parser.value(labCqSlotIdOption).trimmed().toInt(),
                                   10);
    int const labCqSlotSize = qBound(100,
                                     parser.value(labCqSlotSizeOption).trimmed().toInt(),
                                     5000);
    int const labAutoCqMs = parseLabDelayMs(labAutoCqMsOption, 0);
    int const labAutoCqInterval = qMax(
        60,
        parser.value(labAutoCqIntervalOption).trimmed().toInt());
    int const labSendTxMs = parseLabDelayMs(labSendTxMsOption, 0);
    int const labSendTxSlot = qBound(
        1,
        parser.value(labSendTxSlotOption).trimmed().toInt(),
        6);
    QString const labSendTxPlan = parser.value(labSendTxPlanOption).trimmed();
    QString const labDxCall = parser.value(labDxCallOption).trimmed().toUpper();
    QString const labDxGrid = parser.value(labDxGridOption).trimmed().toUpper();
    int const labStandardAutoCqMs = parseLabDelayMs(labStandardAutoCqMsOption, 0);
    int const labStandardWaitPounceMs = parseLabDelayMs(labStandardWaitPounceMsOption, 0);
    bool const labTxPeriodSpecified = parser.isSet(labTxPeriodOption);
    int const labTxPeriod = qBound(0,
                                   parser.value(labTxPeriodOption).trimmed().toInt(),
                                   1);
    QString const labHeardCall = parser.value(labHeardCallOption).trimmed().toUpper();
    QString const labHeardGrid = parser.value(labHeardGridOption).trimmed().toUpper();
    QString labHeardName = parser.value(labHeardNameOption).trimmed();
    if (labHeardName.isEmpty()) {
        labHeardName = QStringLiteral("LAB");
    }
    int const labPingMs = parseLabDelayMs(labPingMsOption, 0);
    QString const labPingCall = parser.value(labPingCallOption).trimmed().toUpper();
    int const labPathMs = parseLabDelayMs(labPathMsOption, 0);
    QString const labPathTarget = parser.value(labPathTargetOption).trimmed().toUpper();
    int const labPathResponseMs = parseLabDelayMs(labPathResponseMsOption, 0);
    auto const parseLabProfile = [](QString value) {
        QString const normalized = value.trimmed().toUpper();
        if (normalized == QStringLiteral("1")
            || normalized == QStringLiteral("500")
            || normalized == QStringLiteral("W500")) {
            return 1;
        }
        return 2;
    };
    int const labPreferredProfile = parseLabProfile(parser.value(labProfileOption));
    bool const labSupportsW2300 = labPreferredProfile == 2;
    QString const labProfileName = labSupportsW2300 ? QStringLiteral("W2300") : QStringLiteral("W500");
    int const labConnectMs = parseLabDelayMs(labConnectMsOption, 0);
    QString const labConnectCall = parser.value(labConnectCallOption).trimmed().toUpper();
    QString const labConnectGrid = parser.value(labConnectGridOption).trimmed().toUpper();
    int const labTextMs = parseLabDelayMs(labTextMsOption, 0);
    QString labText = parser.value(labTextOption).trimmed();
    if (labText.isEmpty()) {
        labText = QStringLiteral("D4 LAB TEXT");
    }
    int const labQsyMs = parseLabDelayMs(labQsyMsOption, 0);
    int const labQsyOffsetHz = qBound(
        -5000,
        parser.value(labQsyOffsetHzOption).trimmed().toInt(),
        5000);
    bool const labAutoAcceptQsy = parser.isSet(labAutoAcceptQsyOption);
    int const labMailMs = parseLabDelayMs(labMailMsOption, 0);
    QString labMailSubject = parser.value(labMailSubjectOption).trimmed();
    if (labMailSubject.isEmpty()) {
        labMailSubject = QStringLiteral("D4 LAB MAIL");
    }
    QString labMailBody = parser.value(labMailBodyOption).trimmed();
    if (labMailBody.isEmpty()) {
        labMailBody = QStringLiteral("D4 LAB MAIL BODY");
    }
    int const labFormMs = parseLabDelayMs(labFormMsOption, 0);
    QString labFormType = parser.value(labFormTypeOption).trimmed().toUpper();
    if (labFormType.isEmpty()) {
        labFormType = QStringLiteral("ICS213");
    }
    QString labFormMessage = parser.value(labFormMessageOption).trimmed();
    if (labFormMessage.isEmpty()) {
        labFormMessage = QStringLiteral("D4 LAB FORM BODY");
    }
    int const labFileMs = parseLabDelayMs(labFileMsOption, 0);
    QString labFileName = parser.value(labFileNameOption).trimmed();
    if (labFileName.isEmpty()) {
        labFileName = QStringLiteral("d4-lab.txt");
    }
    QString labFileText = parser.value(labFileTextOption).trimmed();
    if (labFileText.isEmpty()) {
        labFileText = QStringLiteral("D4 LAB FILE BODY");
    }
    bool const labBbsServerEnable = parser.isSet(labBbsServerEnableOption);
    QString labBbsPublishName = parser.value(labBbsPublishNameOption).trimmed();
    if (labBbsPublishName.isEmpty()) {
        labBbsPublishName = QStringLiteral("bbs-lab.txt");
    }
    QString labBbsPublishText = parser.value(labBbsPublishTextOption);
    if (labBbsPublishText.trimmed().isEmpty()) {
        labBbsPublishText = QStringLiteral("D4 LAB BBS FILE BODY");
    }
    int const labBbsListMs = parseLabDelayMs(labBbsListMsOption, 0);
    int const labBbsGetMs = parseLabDelayMs(labBbsGetMsOption, 0);
    QString labBbsGetName = parser.value(labBbsGetNameOption).trimmed();
    if (labBbsGetName.isEmpty()) {
        labBbsGetName = labBbsPublishName;
    }
    int const labBbsServerListMs =
        parseLabDelayMs(labBbsServerListMsOption, 0);
    int const labBbsServerFileMs =
        parseLabDelayMs(labBbsServerFileMsOption, 0);
    int const labBulletinMs = parseLabDelayMs(labBulletinMsOption, 0);
    QString labBulletinGroup = parser.value(labBulletinGroupOption).trimmed().toUpper();
    if (labBulletinGroup.isEmpty()) {
        labBulletinGroup = QStringLiteral("NET");
    }
    QString labBulletinTitle = parser.value(labBulletinTitleOption).trimmed();
    if (labBulletinTitle.isEmpty()) {
        labBulletinTitle = QStringLiteral("D4 LAB BBS");
    }
    QString labBulletinBody = parser.value(labBulletinBodyOption).trimmed();
    if (labBulletinBody.isEmpty()) {
        labBulletinBody = QStringLiteral("D4 LAB BBS BODY");
    }
    int const labParkRelayMs = parseLabDelayMs(labParkRelayMsOption, 0);
    QString const labRelayTarget = parser.value(labRelayTargetOption).trimmed().toUpper();
    QString labRelaySubject = parser.value(labRelaySubjectOption).trimmed();
    if (labRelaySubject.isEmpty()) {
        labRelaySubject = QStringLiteral("D4 LAB RELAY");
    }
    QString labRelayBody = parser.value(labRelayBodyOption).trimmed();
    if (labRelayBody.isEmpty()) {
        labRelayBody = QStringLiteral("D4 LAB RELAY BODY");
    }
    int const labRelayTxMs = parseLabDelayMs(labRelayTxMsOption, 0);
    QString const ft2LinkRfLabDir =
        parser.value(ft2LinkRfLabDirOption).trimmed();
    QString const ft2LinkRfLabReplay =
        parser.value(ft2LinkRfLabReplayOption).trimmed();
    QString const ft2LinkRfLabSweepDir =
        parser.value(ft2LinkRfLabSweepDirOption).trimmed();
    QString const ft2LinkRfLabSweepProfiles =
        parser.value(ft2LinkRfLabSweepProfilesOption).trimmed();
    int const ft2LinkRfLabSweepMaxCases =
        qMax(0, parser.value(ft2LinkRfLabSweepMaxCasesOption).trimmed().toInt());
    if (languageOverride.isEmpty()) {
        languageOverride = rootSettings.value(QStringLiteral("UILanguage")).toString().trimmed();
    }
    if (languageOverride.startsWith(QStringLiteral("en_"), Qt::CaseInsensitive)
        || languageOverride.startsWith(QStringLiteral("en-"), Qt::CaseInsensitive)) {
        languageOverride = QStringLiteral("en");
        rootSettings.setValue(QStringLiteral("UILanguage"), languageOverride);
        rootSettings.sync();
    }
    if (!languageOverride.isEmpty()) {
        app.setProperty("decodiumLanguageOverride", languageOverride);
    }
    QLocale const uiLocale;
    L("l10n constructing");
    L10nLoader l10n {&app, uiLocale, languageOverride};
    L("l10n OK");

    // Single-instance detection: prevent multiple QML instances from running
    QDir tempDir{QStandardPaths::writableLocation(QStandardPaths::TempLocation)};
    QLockFile instanceLock{tempDir.absoluteFilePath(app.applicationName() + QStringLiteral("_qml.lock"))};
    instanceLock.setStaleLockTime(0);
    // Solo per le prove di build: DECODIUM_TEST_NO_INSTANCE_LOCK=1 salta il controllo,
    // cosi' una copia di prova parte accanto a quella in uso. Da rimuovere prima
    // di qualunque integrazione: non e' una funzione del programma.
    bool const skipInstanceLock = qEnvironmentVariableIsSet("DECODIUM_TEST_NO_INSTANCE_LOCK");
    L(skipInstanceLock ? "instance lock skipped (test hook)" : "instance lock active");
    if (!skipInstanceLock && !instanceLock.tryLock(500)) {
        L("Another instance is already running - exiting");
        return -1;
    }

    // Write pipeline caches to a per-process staging file. They replace the
    // last known-good cache atomically only after the QML windows have been
    // destroyed and the event loop has exited cleanly. A pending marker from
    // an interrupted run makes this launch start cache-free automatically.
    decodium::graphics_cache::PipelineCacheSession pipelineCacheSession {
        decodium::graphics_cache::cacheDirectory(),
        startupResetFromCommandLine || startupResetFromSettings,
        [] {
#ifdef Q_OS_LINUX
            // A driver error can arrive while QML windows are being destroyed,
            // after app.exec() returned. Do not promote those staged caches.
            return !g_linuxGraphicsRecovery->observed();
#else
            return true;
#endif
        }
    };
    QString const pipelineCacheFile =
        decodium::graphics_cache::stableCacheFile(QStringLiteral("bootstrap"));
    QString const pipelineCacheSaveFile =
        decodium::graphics_cache::stagingCacheFile(pipelineCacheFile);
    L(("Pipeline cache load path: " + pipelineCacheFile.toLocal8Bit()).constData());
    L(("Pipeline cache staging path: " + pipelineCacheSaveFile.toLocal8Bit()).constData());
    if (pipelineCacheSession.recoveredFromInterruptedSession()) {
        L((QByteArray("Graphics cache recovery: interrupted previous session; discarded files=")
           + QByteArray::number(pipelineCacheSession.removedFileCount())).constData());
    }
    if (!pipelineCacheSession.markerArmed())
        L("WARNING: graphics cache session marker could not be armed");

    QObject::connect(&app, &QCoreApplication::aboutToQuit, []() {
        if (auto *instance = QCoreApplication::instance()) {
            instance->setProperty("decodiumShuttingDown", true);
        }
        g_shuttingDown.store(true, std::memory_order_relaxed);
        decodium::ft8::shutdownHashSeedWorker();
        decodium::ft4::shutdownHashSeedWorker();
    });

    L("bridge constructing");
    profileCheckpoint("pre_bridge");
    QElapsedTimer bridgeConstructionTimer;
    bridgeConstructionTimer.start();
    const QString primeDir = QDir::homePath() + QStringLiteral("/Decodium");
    const QString logDir = qEnvironmentVariableIsSet("LOCALAPPDATA")
        ? qEnvironmentVariable("LOCALAPPDATA") + QStringLiteral("/Decodium") : primeDir;
    prime_profile::lensLog = QFile::encodeName(logDir + QStringLiteral("/PrimeLens79-V6-SIC42-Advanced.csv")).toStdString();
    prime_profile::sicLog = QFile::encodeName(logDir + QStringLiteral("/PrimeSIC42-Advanced.csv")).toStdString();
    DecodiumBridge bridge;
    const bool advancedAtStartup = qEnvironmentVariableIntValue("DECODIUM_PRIMESIC42") == 1
        && qEnvironmentVariableIntValue("DECODIUM_LENS6") == 1;
    if (advancedAtStartup || bridge.getSetting(QStringLiteral("PrimeAdvanced"), false).toBool()) {
        QDir().mkpath(logDir);
        bridge.setPrimeSyncEnabled(true);
        prime_profile::mode.store(prime_profile::Advanced);
    }
    SotaSpotTracker sotaTracker;
    if (bridge.dxCluster()) {
        QObject::connect(bridge.dxCluster(), &DecodiumDxCluster::spotsChanged,
                         &sotaTracker, [&bridge, &sotaTracker] {
            if (sotaTracker.enabled()) sotaTracker.setSpots(bridge.dxCluster()->spots());
        });
        QObject::connect(&sotaTracker, &SotaSpotTracker::enabledChanged,
                         &sotaTracker, [&bridge, &sotaTracker] {
            if (sotaTracker.enabled()) sotaTracker.setSpots(bridge.dxCluster()->spots());
        });
    }
    QObject::connect(&bridge, &DecodiumBridge::offlineModeChanged, &sotaTracker,
                     [&bridge, &sotaTracker] { sotaTracker.setOffline(bridge.offlineMode()); });
    sotaTracker.setOffline(bridge.offlineMode());
    profileCheckpoint("bridge_ready");
    qInfo() << "[STARTUP-TIMING] bridge_constructor_ms=" << bridgeConstructionTimer.elapsed();
    if (parser.isSet(testOption)
        && qEnvironmentVariableIntValue("DECODIUM_LAB_SDR_LIFECYCLE") > 0) {
        for (const auto& step : {std::pair<int, bool>{8000, true}, {15000, false},
                                {25000, true}, {35000, false}, {45000, true}}) {
            QTimer::singleShot(step.first, &bridge, [&bridge, enabled = step.second]() {
                qInfo() << "[SDRLIFE] request enabled=" << enabled;
                bridge.setSetting(QStringLiteral("RtlSdrEnabled"), enabled);
            });
        }
    }
    // Expose the isolated lab bridge only for the deterministic hash-scan
    // mode-switch test. Never publish it in an operator session.
    if (parser.isSet(testOption)
        && (qEnvironmentVariableIntValue("DECODIUM_LAB_SWITCH_DURING_FT8_HASH") > 0
            || qEnvironmentVariableIntValue("DECODIUM_LAB_SWITCH_DURING_FT4_HASH") > 0
            || qEnvironmentVariableIntValue("DECODIUM_LAB_SWITCH_DURING_FT4_DECODE") > 0
            || qEnvironmentVariableIntValue("DECODIUM_LAB_SWITCH_DURING_FT8_DECODE") > 0)) {
        app.setProperty("decodiumHashLabBridge", QVariant::fromValue<QObject*>(&bridge));
    }
#if DECODIUM_HAS_SSTV && (defined(Q_OS_MACOS) || defined(Q_OS_LINUX) || defined(Q_OS_WIN))
    if (labShareSession) {
        auto* sharing = qobject_cast<decodium::sstv::SstvShareController*>(bridge.sstvShare());
        const QString role = labShareConfig.value(QStringLiteral("role")).toString();
        bool valid = sharing && (role == QStringLiteral("sender") || role == QStringLiteral("receiver"));
        for (const auto& name : {"identity", "result"})
            valid = valid && QDir::isAbsolutePath(labShareConfig.value(QLatin1String(name)).toString());
        if (role == QStringLiteral("sender")) {
            for (const auto& name : {"imageA", "imageB"})
                valid = valid && QFileInfo(labShareConfig.value(QLatin1String(name)).toString()).isAbsolute()
                    && QFileInfo(labShareConfig.value(QLatin1String(name)).toString()).isFile();
            valid = valid && !labShareConfig.value(QStringLiteral("recipient")).toString().isEmpty();
        } else {
            const QFileInfo dir(labShareConfig.value(QStringLiteral("outputDir")).toString());
            valid = valid && dir.isAbsolute() && dir.isDir();
        }
        if (!valid) {
            qCritical() << "[LAB][SHARE SESSION] invalid session parameters";
            QTimer::singleShot(0, &app, [&app]() { app.exit(2); });
        } else {
            new SstvShareLabSession(sharing, labShareConfig, &app);
        }
    }
    if (labShareIdentity) {
        auto* sharing = qobject_cast<decodium::sstv::SstvShareController*>(bridge.sstvShare());
        if (!sharing) {
            qCritical() << "[LAB][SHARE] sharing controller unavailable";
            return -1;
        }
        const QString identityPath = parser.value(labShareIdentityOption);
        QObject::connect(sharing, &decodium::sstv::SstvShareController::sharingIdentityReady,
                         &app, [&app, identityPath](const QString& publicKey, const QString& fingerprint) {
            QSaveFile file(identityPath);
            const QByteArray json = QJsonDocument(QJsonObject {
                {QStringLiteral("publicKey"), publicKey},
                {QStringLiteral("fingerprint"), fingerprint}
            }).toJson(QJsonDocument::Compact);
            if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit()) {
                qCritical() << "[LAB][SHARE] could not write public identity";
                app.exit(2);
                return;
            }
            qInfo() << "[LAB][SHARE] public identity written" << identityPath;
            app.exit(0);
        });
        QObject::connect(sharing, &decodium::sstv::SstvShareController::operationFinished,
                         &app, [&app](const QString& operation, bool ok, const QString& message) {
            if (operation == QStringLiteral("sharing-identity") && !ok) {
                qCritical() << "[LAB][SHARE] identity failed" << message;
                app.exit(2);
            }
        });
        auto* readiness = new QTimer(&app);
        readiness->setInterval(100);
        QObject::connect(readiness, &QTimer::timeout, &app, [sharing, readiness]() {
            if (sharing->ready()) {
                readiness->stop();
                if (!sharing->createSharingIdentity())
                    QCoreApplication::exit(2);
            }
        });
        readiness->start();
        QTimer::singleShot(60'000, &app, [&app]() {
            qCritical() << "[LAB][SHARE] identity timed out";
            app.exit(2);
        });
    }
#endif
    FT2LinkQmlAdapter ft2Link;
#if DECODIUM_HAS_RTTY
    // DecoRTTY: RTTY su VITA-49, FlexRadio diretto e FT-991A via gateway.
    // Tiene la propria sorgente audio e non tocca il percorso di Decodium:
    // FT8, FT4 e FT2 restano indipendenti da questo sottosistema.
    // Vedi doc/PIANO_INTEGRAZIONE_DECORTTY.md.
    decortty::DecoRttyHost rttyHost;
#endif
    // JTTY (WSJT-X 3.2) in C++ nativo: ricevitore su un thread suo, TX sulla
    // stessa uscita audio condivisa dei modi da tastiera.
    decodium::jtty::JttyController jtty;
    // CW: decodificatore, manipolatori e macro (vengono da DecoDXLog).
    decodium::cw::CwController cwModule;
    decodium::cw::MultiCwController multiCwModule;
    decodium::packet::PacketController packetModule;
    decodium::ssb::SsbController ssbModule;
    decodium::freedv::FreeDvRadeController freeDvRade;
#ifdef Q_OS_LINUX
    QObject::connect(&app, &QCoreApplication::aboutToQuit, &bridge,
                     [&bridge, &cwModule, &ssbModule, &jtty] {
        if (g_linuxGraphicsRecovery && g_linuxGraphicsRecovery->observed()) {
            // Device-loss shutdown bypasses the normal Main.qml close event.
            // Stop native keyers/voice and release PTT before disconnecting CAT.
            cwModule.suspend();
            ssbModule.stop();
            jtty.abort();
            bridge.shutdown();
        }
    });
#endif
    // Rotore d'antenna PRO.SIS.TEL (viene da DecoRotor): spento finche' l'operatore non lo accende.
    decodium::rotor::RotorModule rotorModule;
    auto labDialOverrideActive = std::make_shared<bool>(labDialHz > 0);
    auto applyLabRuntimeOverrides =
        [&bridge,
         &ft2Link,
         labCallsign,
         labGrid,
         effectiveLabInput,
         effectiveLabOutput,
         labTxOutputLevelSpecified,
         labTxOutputLevelOk,
         labTxOutputLevel,
         labMode,
         labDialHz,
         labDialOverrideActive,
         labDxCall,
         labDxGrid,
         labTxPeriodSpecified,
         labTxPeriod,
         labNoMonitor,
         labPreferredProfile,
         labSupportsW2300,
         labProfileName](QString const& reason) {
            bool active = false;
            if (!labCallsign.isEmpty()) {
                bridge.setCallsign(labCallsign);
                active = true;
            }
            if (!labGrid.isEmpty()) {
                bridge.setGrid(labGrid);
                active = true;
            }
            if (!effectiveLabInput.isEmpty()) {
                bridge.setAudioInputDevice(effectiveLabInput);
                active = true;
            }
            if (!effectiveLabOutput.isEmpty()) {
                bridge.setAudioOutputDevice(effectiveLabOutput);
                active = true;
            }
            if (labTxOutputLevelSpecified && labTxOutputLevelOk) {
                bridge.setTxOutputLevel(labTxOutputLevel);
                active = true;
            }
            bool modeAppliedWithDial = false;
            if (!labMode.isEmpty()) {
                if (labDialHz > 0 && labDialOverrideActive
                    && *labDialOverrideActive) {
                    bridge.qsyTo(static_cast<double>(labDialHz), labMode);
                    modeAppliedWithDial = true;
                } else {
                    bridge.setMode(labMode);
                }
                active = true;
            }
            if (labDialHz > 0 && labDialOverrideActive
                && *labDialOverrideActive && !modeAppliedWithDial) {
                bridge.qsyTo(static_cast<double>(labDialHz), QString());
                active = true;
            }
            if (!labDxCall.isEmpty()) {
                bridge.setDxCall(labDxCall);
                active = true;
            }
            if (!labDxGrid.isEmpty()) {
                bridge.setDxGrid(labDxGrid);
                active = true;
            }
            if (labTxPeriodSpecified) {
                bridge.setTxPeriod(labTxPeriod);
                active = true;
            }
            if (labNoMonitor) {
                if (bridge.monitoring()) {
                    bridge.stopMonitor();
                }
                active = true;
            }
            if (!labCallsign.isEmpty() || !labGrid.isEmpty()) {
                QString const adapterCall = labCallsign.isEmpty() ? bridge.callsign().trimmed().toUpper() : labCallsign;
                QString const adapterGrid = labGrid.isEmpty() ? bridge.grid().trimmed().toUpper() : labGrid;
                ft2Link.setLocalStation(adapterCall, adapterGrid, QStringLiteral("LAB"));
                ft2Link.setLocalCapabilities(true,
                                             labSupportsW2300,
                                             labSupportsW2300,
                                             labSupportsW2300,
                                             labPreferredProfile,
                                             0);
                active = true;
            }
            if (active) {
                qInfo().noquote()
                    << "[LAB] runtime overrides"
                    << reason
                    << "callsign=" << (labCallsign.isEmpty() ? QStringLiteral("<settings>") : labCallsign)
                    << "grid=" << (labGrid.isEmpty() ? QStringLiteral("<settings>") : labGrid)
                    << "audioIn=" << (effectiveLabInput.isEmpty() ? QStringLiteral("<settings>") : effectiveLabInput)
                    << "audioOut=" << (effectiveLabOutput.isEmpty() ? QStringLiteral("<settings>") : effectiveLabOutput)
                    << "txOutputLevel=" << (labTxOutputLevelSpecified && labTxOutputLevelOk
                                            ? QString::number(labTxOutputLevel, 'f', 1)
                                            : QStringLiteral("<settings>"))
                    << "mode=" << (labMode.isEmpty() ? QStringLiteral("<settings>") : labMode)
                    << "dialHz=" << (labDialHz > 0
                                      ? QString::number(labDialHz)
                                      : QStringLiteral("<settings>"))
                    << "dialReapply=" << (labDialOverrideActive && *labDialOverrideActive ? 1 : 0)
                    << "dxCall=" << (labDxCall.isEmpty() ? QStringLiteral("<settings>") : labDxCall)
                    << "dxGrid=" << (labDxGrid.isEmpty() ? QStringLiteral("<settings>") : labDxGrid)
                    << "txPeriod=" << (labTxPeriodSpecified ? QString::number(labTxPeriod) : QStringLiteral("<settings>"))
                    << "effectiveHz=" << qRound64(bridge.frequency())
                    << "monitor=" << (labNoMonitor ? QStringLiteral("forced-off") : QStringLiteral("<settings>"))
                    << "profile=" << labProfileName;
            }
            return active;
        };
    bool const labOverrideActive = applyLabRuntimeOverrides(QStringLiteral("initial"));
    QObject::connect(&app, &QCoreApplication::aboutToQuit,
                     &ft2Link,
                     [&ft2Link]() {
                         ft2Link.stopDecodeWorker();
                     });
    QObject::connect(&app, &QCoreApplication::aboutToQuit,
                     &ft2Link,
                     [&ft2Link]() {
                         ft2Link.saveLocalStore();
                     });
    ft2Link.setRadioTxBusyProbe([&bridge] {
        return bridge.transmitting() || bridge.tuning();
    });
    QObject::connect(&ft2Link, &FT2LinkQmlAdapter::radioTxAudioRequested,
                     &bridge,
                     [&bridge](QString const& displayMessage,
                               QVector<float> const& samples,
                               QVariantMap const& plan) {
                         qInfo().noquote()
                             << "[Ft2Link][TXSIGNAL]"
                             << "display=" << displayMessage
                             << "profile=" << plan.value(QStringLiteral("profileName")).toString()
                             << "kind=" << plan.value(QStringLiteral("kind")).toString()
                             << "centerHz=" << plan.value(QStringLiteral("audioCenterHz")).toDouble()
                             << "tones=" << plan.value(QStringLiteral("audioToneHz")).toString()
                             << "carriers=" << plan.value(QStringLiteral("audioCarrierHz")).toString()
                             << "samples=" << samples.size()
                             << "plan=" << plan.value(QStringLiteral("audioPlan")).toString();
                         bridge.transmitFt2LinkAudio(displayMessage, samples, plan);
                     });
    QObject::connect(&bridge, &DecodiumBridge::ft2LinkRxSamplesReady,
                     &ft2Link,
                     [&ft2Link](QVector<short> const& samples, quint64 nowMs) {
                         ft2Link.ingestRxSamples(samples, QString {}, nowMs);
                     });
    // P0b worker-move (1.0.458): il decode live FT2-Link gira su un QThread
    // dedicato LowPriority; il main fa solo il dispatch dei chunk.
    ft2Link.startDecodeWorker();
    // P0b TX closed-loop (1.0.459): la coda TX FT2-Link avanza sull'evento
    // REALE di fine trasmissione, non solo sulla stima di durata.
    QObject::connect(&bridge, &DecodiumBridge::ft2LinkTxFinished,
                     &ft2Link, &FT2LinkQmlAdapter::notifyRadioTxFinished);
    QObject::connect(&bridge, &DecodiumBridge::ft2LinkTxOutcome,
                     &ft2Link, &FT2LinkQmlAdapter::notifyRadioTxOutcome);
    auto logFt2LinkRfLabReport = [](QString const& label,
                                    QVariantMap const& report) {
        qInfo().noquote()
            << label
            << QString::fromUtf8(QJsonDocument::fromVariant(report).toJson(
                   QJsonDocument::Compact));
    };
    if (parser.isSet(ft2LinkRfLabDirOption)) {
        QTimer::singleShot(250, &ft2Link, [&ft2Link,
                                           ft2LinkRfLabDir,
                                           logFt2LinkRfLabReport]() {
            QVariantMap const report = ft2Link.runRfLabSelfTest(ft2LinkRfLabDir);
            logFt2LinkRfLabReport(QStringLiteral("[LAB][RFLAB] self-test"),
                                  report);
        });
    }
    if (parser.isSet(ft2LinkRfLabReplayOption)) {
        QTimer::singleShot(350, &ft2Link, [&ft2Link,
                                           ft2LinkRfLabReplay,
                                           logFt2LinkRfLabReport]() {
            QVariantMap options;
            options.insert(QStringLiteral("wide"), true);
            options.insert(QStringLiteral("applyToModel"), false);
            QVariantMap const report = ft2Link.replayRfLabWav(
                ft2LinkRfLabReplay,
                options);
            logFt2LinkRfLabReport(QStringLiteral("[LAB][RFLAB] replay"),
                                  report);
        });
    }
    if (parser.isSet(ft2LinkRfLabSweepDirOption)) {
        QTimer::singleShot(450, &ft2Link, [&ft2Link,
                                           ft2LinkRfLabSweepDir,
                                           ft2LinkRfLabSweepProfiles,
                                           ft2LinkRfLabSweepMaxCases,
                                           logFt2LinkRfLabReport]() {
            QVariantMap options;
            if (!ft2LinkRfLabSweepProfiles.isEmpty()) {
                options.insert(QStringLiteral("profiles"),
                               ft2LinkRfLabSweepProfiles);
            }
            if (ft2LinkRfLabSweepMaxCases > 0) {
                options.insert(QStringLiteral("maxCases"),
                               ft2LinkRfLabSweepMaxCases);
            }
            QVariantMap const report = ft2Link.runRfLabChannelSweep(
                ft2LinkRfLabSweepDir,
                options);
            logFt2LinkRfLabReport(QStringLiteral("[LAB][RFLAB] channel-sweep"),
                                  report);
        });
    }
    if (labOverrideActive) {
        QTimer::singleShot(labReapplyMs, &bridge, [applyLabRuntimeOverrides]() mutable {
            applyLabRuntimeOverrides(QStringLiteral("delayed"));
        });
    }
    if (parser.isSet(labMonitorMsOption) && !labNoMonitor) {
        QTimer::singleShot(labMonitorMs, &bridge, [&bridge, applyLabRuntimeOverrides]() mutable {
            applyLabRuntimeOverrides(QStringLiteral("pre-monitor"));
            if (!bridge.monitoring()) {
                bridge.startMonitor();
            }
            qInfo() << "[LAB] monitor requested active=" << bridge.monitoring();
        });
    } else if (parser.isSet(labMonitorMsOption) && labNoMonitor) {
        qInfo() << "[LAB] --lab-monitor-ms ignored because --lab-no-monitor is set";
    }
#if DECODIUM_HAS_SSTV
    auto writeLabSstvReadyFile = [](const QString& path,
                                    const QVariantMap& diagnostics) {
        if (path.isEmpty()) {
            return false;
        }
        QSaveFile readyFile(QFileInfo(path).absoluteFilePath());
        if (!readyFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            qWarning() << "[LAB][SSTV] cannot open RX readiness file"
                       << readyFile.fileName() << readyFile.errorString();
            return false;
        }
        QVariantMap payload = diagnostics;
        if (QStandardPaths::isTestModeEnabled()
            && qEnvironmentVariableIntValue("DECODIUM_LAB_VERIFY_HAMDRM_GALLERY") == 1) {
            payload.insert(QStringLiteral("labStorageRoot"), QDir(QStandardPaths::writableLocation(
                QStandardPaths::AppDataLocation)).absoluteFilePath(QStringLiteral("sstv")));
        }
        payload.insert(QStringLiteral("readyUtc"),
                       QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        const QByteArray json = QJsonDocument::fromVariant(payload).toJson(
            QJsonDocument::Compact);
        if (readyFile.write(json) != json.size() || !readyFile.commit()) {
            qWarning() << "[LAB][SSTV] cannot commit RX readiness file"
                       << readyFile.fileName() << readyFile.errorString();
            return false;
        }
        qInfo().noquote() << "[LAB][SSTV] RX readiness file written"
                          << readyFile.fileName();
        return true;
    };
    if (parser.isSet(labSstvRxMsOption)) {
        QTimer::singleShot(labSstvRxMs, &bridge,
                           [&bridge,
                            labSstvRxMode,
                            labFaxRx,
                            labFax480Rx,
                            labHamDrm,
                            labHamDrmProfile,
                            labSstvRxImageFile,
                            labSstvRxReadyFile,
                            writeLabSstvReadyFile]() {
            if (!labFax480Rx.isEmpty()) {
                const bool configured=bridge.configureSstvFax480Rx(true,labFax480Rx);
                qInfo() << "[LAB][SSTV] FAX480 RX configured" << configured << labFax480Rx;
                if (!configured) return;
            }
            if (!labFaxRx.isEmpty()) {
                const bool configured = bridge.configureSstvRadiofaxRxAdvanced(
                    true, labFaxRx[0].toInt(), labFaxRx[1].toInt(), labFaxRx[2].toInt(),
                    labFaxRx.size() >= 4 && labFaxRx[3] == "1",
                    labFaxRx.size() >= 5 && labFaxRx[4] == "1",
                    labFaxRx.size() == 6 && labFaxRx[5] == "1");
                qInfo() << "[LAB][SSTV] Radiofax RX configured" << configured;
                if (!configured) return;
            }
            if (!labSstvRxMode.isEmpty()) {
                if (QStandardPaths::isTestModeEnabled()
                    && qEnvironmentVariableIsSet("DECODIUM_LAB_SSTV_NOTCH_HZ")) {
                    bool valid = false;
                    const int notchHz = qEnvironmentVariableIntValue("DECODIUM_LAB_SSTV_NOTCH_HZ", &valid);
                    const bool configured = valid && bridge.configureSstvInterferenceNotch(true, notchHz);
                    if (!configured) { qWarning() << "[LAB][SSTV] interference notch rejected"; return; }
                    qInfo() << "[LAB][SSTV] manual interference notch" << notchHz << "Q" << 300;
                }
                const bool controlsAccepted = bridge.updateSstvRxControls(
                    {{QStringLiteral("modeControl"), QStringLiteral("manual")},
                     {QStringLiteral("manualMode"), labSstvRxMode}});
                qInfo().noquote()
                    << "[LAB][SSTV] RX manual mode requested mode="
                    << labSstvRxMode << "accepted=" << controlsAccepted;
            }
#if DECODIUM_HAS_HAMDRM
            if (labHamDrm) {
                if (QStandardPaths::isTestModeEnabled()
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_VERIFY_MONITOR_OFF") == 1) {
                    bridge.stopMonitor();
                }
                if (QStandardPaths::isTestModeEnabled()
                    && (qEnvironmentVariableIntValue("DECODIUM_LAB_VERIFY_LEGACY_RESTORE") == 1
                        || qEnvironmentVariableIntValue("DECODIUM_LAB_VERIFY_MONITOR_OFF") == 1)) {
                    qInfo().noquote() << "[LAB][HAMDRM] legacy before RX"
                        << QJsonDocument::fromVariant(bridge.sstvRxDiagnostics()).toJson(QJsonDocument::Compact);
                }
                auto* digital = qobject_cast<decodium::sstv::hamdrm::HamDrmController*>(bridge.sstvDigital());
                if (!digital) { qWarning() << "[LAB][HAMDRM] RX controller unavailable"; return; }
                if (QStandardPaths::isTestModeEnabled()
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_HAMDRM_USER_TIMING") == 1) {
                    digital->setExperimentalTiming(true);
                    if (!digital->experimentalTiming()) {
                        qWarning() << "[LAB][HAMDRM] operator timing selection rejected";
                        return;
                    }
                }
                if (!labHamDrmProfile.isEmpty()) {
                    digital->setSelectedProfileId(labHamDrmProfile);
                    if (digital->selectedProfileId() != labHamDrmProfile) {
                        qWarning() << "[LAB][HAMDRM] RX profile rejected" << labHamDrmProfile;
                        return;
                    }
                }
                const QString partialLab = QStandardPaths::isTestModeEnabled()
                    ? qEnvironmentVariable("DECODIUM_LAB_PARTIAL_PHASE") : QString {};
                if (!partialLab.isEmpty()) {
                    using namespace decodium::sstv::hamdrm;
                    const QFileInfo root(qEnvironmentVariable("DECODIUM_LAB_SETTINGS_DIR"));
                    const QFileInfo inputInfo(qEnvironmentVariable("DECODIUM_LAB_PARTIAL_INPUT"));
                    const QFileInfo outputInfo(qEnvironmentVariable("DECODIUM_LAB_PARTIAL_OUTPUT"));
                    if ((partialLab != QStringLiteral("seed") && partialLab != QStringLiteral("resume"))
                        || !root.isAbsolute() || !root.isDir() || root.isSymLink()
                        || !inputInfo.isFile() || inputInfo.isSymLink()
                        || inputInfo.dir().canonicalPath() != root.canonicalFilePath()
                        || !outputInfo.isAbsolute() || outputInfo.exists() || outputInfo.isSymLink()
                        || outputInfo.dir().canonicalPath() != root.canonicalFilePath()) {
                        qWarning() << "[LAB][PARTIAL] invalid isolated paths or phase"; return;
                    }
                    QFile input(inputInfo.absoluteFilePath());
                    if (!input.open(QIODevice::ReadOnly) || input.size() <= 0 || input.size() > 1024 * 1024) {
                        qWarning() << "[LAB][PARTIAL] invalid input"; return;
                    }
                    const QByteArray bytes = input.readAll();
                    HamDrmMotObjectMetadata metadata;
                    metadata.transportId = 0x4a31U;
                    metadata.filename = "partial-lab.jpg";
                    const auto object = encodeHamDrmObject(metadata,
                        std::vector<std::uint8_t>(bytes.cbegin(), bytes.cend()), 256U);
                    if (!object.ok() || object.value->bodyGroups.size() < 3U) {
                        qWarning() << "[LAB][PARTIAL] cannot construct partial"; return;
                    }
                    auto ingest = [digital](const std::vector<std::uint8_t>& group) {
                        return digital->ingestMotGroup(QByteArray(
                            reinterpret_cast<const char*>(group.data()), qsizetype(group.size()))).ok();
                    };
                    QJsonObject result {{QStringLiteral("phase"), partialLab},
                                        {QStringLiteral("selectedProfile"), digital->selectedProfileId()},
                                        {QStringLiteral("appData"), QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)}};
                    if (partialLab == QStringLiteral("seed")) {
                        for (const auto& group : object.value->headerGroups)
                            if (!ingest(group)) { qWarning() << "[LAB][PARTIAL] header failed"; return; }
                        if (!ingest(object.value->bodyGroups.front()) || !digital->canBuildBsr()) {
                            qWarning() << "[LAB][PARTIAL] seed failed"; return;
                        }
                    } else {
                        if (!digital->savedPartialIds().contains(QStringLiteral("4A31"))
                            || !digital->resumePartial(metadata.transportId)) {
                            qWarning() << "[LAB][PARTIAL] resume failed" << digital->error(); return;
                        }
                        const QByteArray bsr = digital->buildBsr(metadata.transportId, true).toLatin1();
                        const auto parsed = parseHamDrmBsr(
                            reinterpret_cast<const std::uint8_t*>(bsr.constData()), std::size_t(bsr.size()));
                        if (!parsed.ok() || !parsed.value->qsstvCompatibilityCode) {
                            qWarning() << "[LAB][PARTIAL] BSR failed"; return;
                        }
                        result.insert(QStringLiteral("bsrProfileCode"), static_cast<qint64>(*parsed.value->qsstvCompatibilityCode));
                        for (std::size_t i = 1; i < object.value->bodyGroups.size(); ++i)
                            if (!ingest(object.value->bodyGroups[i])) { qWarning() << "[LAB][PARTIAL] completion failed"; return; }
                        const auto completed = digital->completedObject(metadata.transportId);
                        if (!completed.ok() || completed.value->originalBytes != std::vector<std::uint8_t>(bytes.cbegin(), bytes.cend())) {
                            qWarning() << "[LAB][PARTIAL] reconstructed bytes differ"; return;
                        }
                        result.insert(QStringLiteral("complete"), true);
                    }
                    QSaveFile output(outputInfo.absoluteFilePath());
                    const QByteArray json = QJsonDocument(result).toJson(QJsonDocument::Compact);
                    if (!output.open(QIODevice::WriteOnly) || output.write(json) != json.size() || !output.commit()) {
                        qWarning() << "[LAB][PARTIAL] output failed"; return;
                    }
                    qInfo() << "[LAB][PARTIAL] completed" << partialLab;
                    return;
                }
                QObject::connect(digital, &decodium::sstv::hamdrm::HamDrmController::objectCompleted,
                    &bridge, [digital, labSstvRxImageFile, &bridge](quint16 id, const QString& filename) {
                        const auto object = digital->completedObject(id);
                        if (!object.ok() || labSstvRxImageFile.isEmpty()) {
                            qWarning() << "[LAB][HAMDRM] completed object unavailable" << filename;
                            return;
                        }
                        QSaveFile file(labSstvRxImageFile);
                        const auto& bytes = object.value->originalBytes;
                        if (QStandardPaths::isTestModeEnabled()
                            && !qEnvironmentVariable("DECODIUM_LAB_HAMDRM_STRUCTURAL_ONLY").isEmpty()) {
                            qInfo() << "[LAB][HAMDRM] image structural-only" << digital->selectedImageStructuralOnly();
                        }
                        if (QStandardPaths::isTestModeEnabled()
                            && qEnvironmentVariableIntValue("DECODIUM_LAB_VERIFY_HAMDRM_SAVE") == 1) {
                            const bool saved = digital->saveCompletedImage(
                                id, QUrl::fromLocalFile(labSstvRxImageFile + QStringLiteral(".user-saved")));
                            qInfo() << "[LAB][HAMDRM] completed image saved by controller" << saved;
                        }
                        if (!file.open(QIODevice::WriteOnly)
                            || file.write(reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size())) != qsizetype(bytes.size())
                            || !file.commit()) {
                            qWarning() << "[LAB][HAMDRM] RX image save failed";
                            return;
                        }
                        qInfo() << "[LAB][HAMDRM] RX object saved" << labSstvRxImageFile << "bytes" << bytes.size();
                        if (QStandardPaths::isTestModeEnabled()
                            && (qEnvironmentVariableIntValue("DECODIUM_LAB_VERIFY_LEGACY_RESTORE") == 1
                                || qEnvironmentVariableIntValue("DECODIUM_LAB_VERIFY_MONITOR_OFF") == 1)) {
                            QTimer::singleShot(250, &bridge, [digital, &bridge]() {
                                const qint64 restoreStartedMs = QDateTime::currentMSecsSinceEpoch();
                                const bool cancelled = digital->cancelRx();
                                bridge.stopSstvRx();
                                QTimer::singleShot(4000, &bridge, [cancelled, restoreStartedMs, &bridge]() {
                                    auto diagnostics = bridge.sstvRxDiagnostics();
                                    diagnostics.insert(QStringLiteral("legacyTestRestoreStartedMs"), restoreStartedMs);
                                    qInfo().noquote() << "[LAB][HAMDRM] legacy restore"
                                        << "cancelled=" << cancelled
                                        << QJsonDocument::fromVariant(diagnostics).toJson(QJsonDocument::Compact);
                                });
                            });
                        }
                    });
                if (QStandardPaths::isTestModeEnabled()
                    && !qEnvironmentVariable("DECODIUM_LAB_HAMDRM_HYBRID").isEmpty()) {
                    QObject::connect(digital, &decodium::sstv::hamdrm::HamDrmController::hybridReferenceReceived,
                        &bridge, [digital, labSstvRxImageFile, &bridge](quint16 id, const QString&) {
                            const auto object = digital->completedObject(id);
                            if (!object.ok() || labSstvRxImageFile.isEmpty()) return;
                            QSaveFile file(labSstvRxImageFile);
                            const auto& bytes = object.value->originalBytes;
                            if (file.open(QIODevice::WriteOnly)
                                && file.write(reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size())) == qsizetype(bytes.size())
                                && file.commit()) {
                                qInfo() << "[LAB][HAMDRM] hybrid reference saved" << bytes.size();
                                if (qEnvironmentVariableIntValue("DECODIUM_LAB_HYBRID_FTP_PORT") > 0) {
                                    const auto destination = QUrl::fromLocalFile(labSstvRxImageFile + QStringLiteral(".download"));
                                    QString referenceToken;
                                    for (const auto& entry : digital->inbox()) {
                                        const auto row = entry.toMap();
                                        if (row.value(QStringLiteral("transportId")).toInt() == id) {
                                            referenceToken = row.value(QStringLiteral("hybridReferenceToken")).toString();
                                            break;
                                        }
                                    }
                                    qInfo() << "[LAB][HAMDRM] hybrid FTP started"
                                            << digital->downloadHybridIfUnchanged(id, destination, referenceToken);
                                    if (qEnvironmentVariableIntValue("DECODIUM_LAB_HYBRID_REDOWNLOAD") == 1) {
                                        QTimer::singleShot(2500, digital, [digital, id, labSstvRxImageFile, referenceToken] {
                                            const auto second = QUrl::fromLocalFile(labSstvRxImageFile + QStringLiteral(".download2"));
                                            qInfo() << "[LAB][HAMDRM] hybrid FTP second download"
                                                    << digital->downloadHybridIfUnchanged(id, second, referenceToken);
                                        });
                                    }
                                    if (qEnvironmentVariableIntValue("DECODIUM_LAB_CANCEL_HYBRID_DOWNLOAD") == 1) {
                                        QTimer::singleShot(750, digital, [digital] {
                                            qInfo() << "[LAB][HAMDRM] hybrid download cancelAll" << digital->cancelAll();
                                        });
                                    }
                                }
                                if (qEnvironmentVariableIntValue("DECODIUM_LAB_VERIFY_LEGACY_RESTORE") == 1
                                    || qEnvironmentVariableIntValue("DECODIUM_LAB_VERIFY_MONITOR_OFF") == 1) {
                                    QTimer::singleShot(250, &bridge, [digital, &bridge]() {
                                        const qint64 restoreStartedMs = QDateTime::currentMSecsSinceEpoch();
                                        const bool cancelled = digital->cancelRx();
                                        bridge.stopSstvRx();
                                        QTimer::singleShot(4000, &bridge, [cancelled, restoreStartedMs, &bridge]() {
                                            auto diagnostics = bridge.sstvRxDiagnostics();
                                            diagnostics.insert(QStringLiteral("legacyTestRestoreStartedMs"), restoreStartedMs);
                                            qInfo().noquote() << "[LAB][HAMDRM] legacy restore"
                                                << "cancelled=" << cancelled
                                                << QJsonDocument::fromVariant(diagnostics).toJson(QJsonDocument::Compact);
                                        });
                                    });
                                }
                            }
                        });
                    QObject::connect(digital, &decodium::sstv::hamdrm::HamDrmController::hybridDownloadFinished,
                        &bridge, [](bool success) { qInfo() << "[LAB][HAMDRM] hybrid FTP finished" << success; });
                }
                const QString rsRecoveryTrigger = QStandardPaths::isTestModeEnabled()
                    ? qEnvironmentVariable("DECODIUM_LAB_RS_RECOVERY_TRIGGER") : QString {};
                if (!rsRecoveryTrigger.isEmpty()) {
                    auto* timer = new QTimer(&bridge);
                    timer->setInterval(200);
                    QObject::connect(timer, &QTimer::timeout, &bridge, [timer, digital, rsRecoveryTrigger, &bridge]() {
                        if (!QFile::exists(rsRecoveryTrigger)) return;
                        timer->stop();
                        timer->deleteLater();
                        QTimer::singleShot(4000, &bridge, [digital]() {
                            const bool stopped = digital->cancelRx();
                            const bool recovered = digital->tryRsRecovery(digital->selectedTransportId());
                            qInfo() << "[LAB][HAMDRM] manual RS recovery" << stopped << recovered << digital->error();
                        });
                    });
                    timer->start();
                }
                QObject::connect(digital, &decodium::sstv::hamdrm::HamDrmController::bsrReceived,
                    &bridge, [digital, labSstvRxImageFile](quint16, quint16 requested) {
                        if (labSstvRxImageFile.isEmpty()) return;
                        QSaveFile file(labSstvRxImageFile);
                        const QByteArray text = digital->receivedBsrText().toLatin1();
                        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
                            qWarning() << "[LAB][HAMDRM] RX BSR save failed"; return;
                        }
                        qInfo() << "[LAB][HAMDRM] RX BSR saved" << labSstvRxImageFile << "requested" << requested;
                    });
                const QString repairFixture = QStandardPaths::isTestModeEnabled()
                    ? qEnvironmentVariable("DECODIUM_LAB_REPAIR_FIXTURE") : QString {};
                if (!repairFixture.isEmpty()) {
                    if (qEnvironmentVariableIntValue("DECODIUM_LAB_REPAIR_AIR") == 1
                        && !bridge.enterSstvWorkspace()) {
                        qWarning() << "[LAB][REPAIR] receiver workspace failed"; return;
                    }
                    using namespace decodium::sstv::hamdrm;
                    QFile input(repairFixture);
                    if (!input.open(QIODevice::ReadOnly)) { qWarning() << "[LAB][REPAIR] fixture unavailable"; return; }
                    const QByteArray raw = input.readAll();
                    HamDrmMotObjectMetadata metadata;
                    metadata.filename = QFileInfo(repairFixture).fileName().toStdString();
                    metadata.transportId = qsstvCompatibleTransportId(metadata.filename);
                    const auto encoded = encodeHamDrmObject(metadata,
                        std::vector<std::uint8_t>(raw.cbegin(), raw.cend()), 1024);
                    if (!encoded.ok() || encoded.value->bodyGroups.size() < 3) {
                        qWarning() << "[LAB][REPAIR] invalid fixture"; return;
                    }
                    auto ingest = [digital](const std::vector<std::uint8_t>& group) {
                        return digital->ingestMotGroup(QByteArray(reinterpret_cast<const char*>(group.data()), qsizetype(group.size()))).ok();
                    };
                    for (const auto& group : encoded.value->headerGroups)
                        if (!ingest(group)) { qWarning() << "[LAB][REPAIR] seed header failed"; return; }
                    for (std::size_t i = 0; i < encoded.value->bodyGroups.size(); ++i)
                        if (i != 1 && !ingest(encoded.value->bodyGroups[i])) { qWarning() << "[LAB][REPAIR] seed body failed"; return; }
                    if (digital->missingSegments().size() != 1) { qWarning() << "[LAB][REPAIR] fixture is not partial"; return; }
                    qInfo() << "[LAB][REPAIR] RX partial seeded" << metadata.transportId;
                    if (qEnvironmentVariableIntValue("DECODIUM_LAB_REPAIR_AIR") == 1) {
                        if (QObject* cat = bridge.catManagerObj()) cat->setProperty("pttMethod", QStringLiteral("VOX"));
                        const QString variant = qEnvironmentVariable("DECODIUM_LAB_REPAIR_VARIANT");
                        const QString ready = qEnvironmentVariable("DECODIUM_LAB_REPAIR_READY");
                        if ((variant != QStringLiteral("a") && variant != QStringLiteral("b"))
                            || !QDir::isAbsolutePath(ready)) return;
                        auto handled = std::make_shared<bool>(false);
                        QObject::connect(digital, &HamDrmController::operationStateChanged, &bridge,
                            [digital, handled, ready, &bridge]() {
                            if (*handled || digital->txState() != HamDrmController::OperationState::Completed) return;
                            *handled = true;
                            QTimer::singleShot(1000, &bridge, [digital, ready, &bridge]() {
                                if (!digital->startRx()) {
                                    qWarning() << "[LAB][REPAIR] receiver restart failed" << digital->error(); return;
                                }
                                auto* readyTimer = new QTimer(&bridge);
                                readyTimer->setInterval(500);
                                auto previous = std::make_shared<qulonglong>(0);
                                auto advancing = std::make_shared<int>(0);
                                QObject::connect(readyTimer, &QTimer::timeout, &bridge,
                                    [readyTimer, ready, previous, advancing, &bridge]() {
                                    QVariantMap d = bridge.sstvRxDiagnostics();
                                    const qulonglong chunks = d.value(QStringLiteral("hamdrmAcceptedChunks")).toULongLong();
                                    *advancing = chunks > *previous ? *advancing + 1 : 0;
                                    *previous = chunks;
                                    if (*advancing < 3) return;
                                    d.insert(QStringLiteral("sourceDevice"), bridge.audioInputDevice());
                                    QSaveFile file(ready);
                                    const QByteArray json = QJsonDocument::fromVariant(d).toJson(QJsonDocument::Compact);
                                    if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit())
                                        qWarning() << "[LAB][REPAIR] receiver ready marker failed";
                                    readyTimer->stop(); readyTimer->deleteLater();
                                });
                                readyTimer->start();
                            });
                        });
                        const bool started = digital->startBsrTx(metadata.transportId, variant == QStringLiteral("a"));
                        qInfo() << "[LAB][REPAIR] over-audio BSR TX started" << started << digital->error();
                        return;
                    }
                }
                const bool started = digital->startRx();
                qInfo() << "[LAB][HAMDRM] RX started" << started << digital->selectedProfileId() << digital->error();
                if (!started) return;
                const QString liveRepair = QStandardPaths::isTestModeEnabled()
                    ? qEnvironmentVariable("DECODIUM_LAB_REPAIR_LIVE") : QString {};
                if (liveRepair == QStringLiteral("a") || liveRepair == QStringLiteral("b")) {
                    const QString initial = qEnvironmentVariable("DECODIUM_LAB_REPAIR_INITIAL");
                    const QString ready = qEnvironmentVariable("DECODIUM_LAB_REPAIR_READY");
                    if (!QDir::isAbsolutePath(initial) || !QDir::isAbsolutePath(ready)) {
                        qWarning() << "[LAB][REPAIR] live marker paths invalid"; return;
                    }
                    if (QObject* cat = bridge.catManagerObj()) cat->setProperty("pttMethod", QStringLiteral("VOX"));
                    auto handled = std::make_shared<bool>(false);
                    QObject::connect(digital, &decodium::sstv::hamdrm::HamDrmController::operationStateChanged,
                        &bridge, [digital, handled, ready, &bridge]() {
                        using Controller = decodium::sstv::hamdrm::HamDrmController;
                        if (*handled || digital->txState() != Controller::OperationState::Completed) return;
                        *handled = true;
                        QTimer::singleShot(1000, &bridge, [digital, ready, &bridge]() {
                            if (!digital->startRx() || !bridge.startSstvRx()) {
                                qWarning() << "[LAB][REPAIR] live receiver restart failed" << digital->error(); return;
                            }
                            auto* timer = new QTimer(&bridge);
                            timer->setInterval(500);
                            auto previous = std::make_shared<qulonglong>(0);
                            auto advancing = std::make_shared<int>(0);
                            QObject::connect(timer, &QTimer::timeout, &bridge,
                                [timer, ready, previous, advancing, &bridge]() {
                                QVariantMap d = bridge.sstvRxDiagnostics();
                                const qulonglong chunks = d.value(QStringLiteral("hamdrmAcceptedChunks")).toULongLong();
                                *advancing = chunks > *previous ? *advancing + 1 : 0;
                                *previous = chunks;
                                if (*advancing < 3) return;
                                d.insert(QStringLiteral("sourceDevice"), bridge.audioInputDevice());
                                QSaveFile file(ready);
                                const QByteArray json = QJsonDocument::fromVariant(d).toJson(QJsonDocument::Compact);
                                if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit())
                                    qWarning() << "[LAB][REPAIR] live ready marker failed";
                                timer->stop(); timer->deleteLater();
                            });
                            timer->start();
                        });
                    });
                    auto* timer = new QTimer(&bridge);
                    timer->setInterval(250);
                    QObject::connect(timer, &QTimer::timeout, &bridge, [digital, timer, initial, liveRepair, &bridge]() {
                        if (!QFile::exists(initial) || !digital->canBuildBsr()) return;
                        const QVariantList missing = digital->missingSegments();
                        const bool audioLoss = qEnvironmentVariableIntValue("DECODIUM_LAB_REPAIR_AUDIO_LOSS") == 1;
                        const bool missingFinal = qEnvironmentVariableIntValue("DECODIUM_LAB_DROP_MOT_FINAL") == 1;
                        const bool unmarkedFinal = qEnvironmentVariableIntValue("DECODIUM_LAB_REPAIR_UNMARK_FINAL") == 1;
                        if (missing.isEmpty() || (!audioLoss && (missing.size() != 1
                            || (!missingFinal && missing.front().toInt() != 1))
                            && !(unmarkedFinal && missing.size() == 2 && missing.front().toInt() == 1))) {
                            qWarning() << "[LAB][REPAIR] unexpected live missing segments" << missing;
                            timer->stop(); timer->deleteLater(); return;
                        }
                        const int id = digital->selectedTransportId();
                        qInfo() << "[LAB][REPAIR] live partial received" << id << missing;
                        timer->stop(); timer->deleteLater();
                        if (qEnvironmentVariableIntValue("DECODIUM_LAB_REPAIR_EXTERNAL_BSR") == 1) {
                            QVariantMap d = bridge.sstvRxDiagnostics();
                            d.insert(QStringLiteral("sourceDevice"), bridge.audioInputDevice());
                            QSaveFile file(qEnvironmentVariable("DECODIUM_LAB_REPAIR_READY"));
                            const QByteArray json = QJsonDocument::fromVariant(d).toJson(QJsonDocument::Compact);
                            if (!file.open(QIODevice::WriteOnly) || file.write(json) != json.size() || !file.commit())
                                qWarning() << "[LAB][REPAIR] external BSR ready marker failed";
                            else qInfo() << "[LAB][REPAIR] waiting for external BSR waveform";
                            return;
                        }
                        if (!digital->cancelRx()) { qWarning() << "[LAB][REPAIR] live RX stop failed"; return; }
                        bridge.stopSstvRx();
                        const bool sent = digital->startBsrTx(id, liveRepair == QStringLiteral("a"));
                        qInfo() << "[LAB][REPAIR] over-audio BSR TX started" << sent << digital->error();
                        if (audioLoss) qInfo().noquote() << "[LAB][REPAIR] generated BSR" << digital->bsrText();
                    });
                    timer->start();
                }
            }
#endif
            const bool accepted = bridge.startSstvRx();
            qInfo().noquote()
                << "[LAB][SSTV] RX requested accepted=" << accepted
                << "state=" << bridge.sstvRxState()
                << "source=" << bridge.sstvRxSource();

            if (!labSstvRxReadyFile.isEmpty()) {
                // Running only proves that the state machine was armed.  Wait
                // for at least one callback from the dedicated capture worker
                // before releasing the TX side of an A/B test.  This avoids
                // declaring readiness while a stale BlackHole AudioQueue is
                // still being replaced.
                auto* readyTimer = new QTimer(&bridge);
                readyTimer->setInterval(200);
                auto readyElapsed = std::make_shared<QElapsedTimer>();
                readyElapsed->start();
                QObject::connect(
                    readyTimer, &QTimer::timeout, &bridge,
                    [readyTimer,
                     readyElapsed,
                     &bridge,
                     labSstvRxReadyFile,
                     writeLabSstvReadyFile]() mutable {
                    const QVariantMap diagnostics = bridge.sstvRxDiagnostics();
                    const bool active = diagnostics.value(QStringLiteral("active"))
                                            .toBool();
                    const bool workerRunning = diagnostics.value(
                        QStringLiteral("workerRunning")).toBool();
                    const qulonglong chunks = diagnostics.value(
                        QStringLiteral("chunksProcessed")).toULongLong();
                    if (active && workerRunning && chunks > 0U) {
                        writeLabSstvReadyFile(labSstvRxReadyFile, diagnostics);
                        readyTimer->stop();
                        readyTimer->deleteLater();
                        return;
                    }
                    if (readyElapsed->elapsed() >= 10'000) {
                        qWarning().noquote()
                            << "[LAB][SSTV] RX readiness timed out"
                            << QJsonDocument::fromVariant(diagnostics)
                                   .toJson(QJsonDocument::Compact);
                        readyTimer->stop();
                        readyTimer->deleteLater();
                    }
                });
                readyTimer->start();
            }
        });
        auto* sstvRxTraceTimer = new QTimer(&bridge);
        sstvRxTraceTimer->setInterval(5'000);
        const auto labRxImageSaved = std::make_shared<bool>(false);
        const auto labRxSavedAcquisition = std::make_shared<qulonglong>(0);
        const bool labRxImageSequence = QStandardPaths::isTestModeEnabled()
            && qEnvironmentVariableIntValue("DECODIUM_LAB_RX_IMAGE_SEQUENCE") == 1;
        const bool labFaxPartialSnapshot = QStandardPaths::isTestModeEnabled()
            && qEnvironmentVariableIntValue("DECODIUM_LAB_FAX_PARTIAL_SNAPSHOT") == 1;
        const QString labRecentAudioRequest = QStandardPaths::isTestModeEnabled()
            ? qEnvironmentVariable("DECODIUM_LAB_SAVE_RECENT_AUDIO_REQUEST") : QString {};
        QObject::connect(sstvRxTraceTimer, &QTimer::timeout, &bridge,
                         [&bridge, labSstvRxImageFile, labRxImageSaved, labRxSavedAcquisition, labRxImageSequence, labFaxPartialSnapshot, labHamDrm, labRecentAudioRequest]() {
            if (!labRecentAudioRequest.isEmpty() && QFile::exists(labRecentAudioRequest)
                && QFile::remove(labRecentAudioRequest)) {
                qInfo() << "[LAB][SSTV] recent audio export requested"
                        << bridge.saveSstvRecentRxAudio();
            }
            if (!labRecentAudioRequest.isEmpty() && !bridge.sstvRxRawAudioPath().isEmpty()) {
                qInfo().noquote() << "[LAB][SSTV] recent audio export path" << bridge.sstvRxRawAudioPath();
            }
            const QVariantMap diagnostics = bridge.sstvRxDiagnostics();
            const qulonglong acquisition = diagnostics.value(QStringLiteral("imageAcquisitionId")).toULongLong();
            const bool terminalRxImage = diagnostics.value(QStringLiteral("imageComplete")).toBool()
                || diagnostics.value(QStringLiteral("imageRadiofaxStopDetected")).toBool();
            const bool partialFaxSnapshot = labFaxPartialSnapshot && acquisition != 0
                && !terminalRxImage
                && diagnostics.value(QStringLiteral("imageMode")).toString() == QStringLiteral("hffax-experimental")
                && diagnostics.value(QStringLiteral("imageLinesPublished")).toUInt() > 0U;
            if (!labHamDrm && (partialFaxSnapshot || !*labRxImageSaved || (labRxImageSequence && acquisition != 0
                                 && acquisition != *labRxSavedAcquisition)) && !labSstvRxImageFile.isEmpty()
                && (terminalRxImage
                    || partialFaxSnapshot
                    || (diagnostics.value(QStringLiteral("imageMode")).toString() == QStringLiteral("fax480-experimental")
                        && diagnostics.value(QStringLiteral("imagePartial")).toBool()))) {
                DecodiumSstvImageProvider provider(&bridge);
                const QImage image = provider.requestImage(QStringLiteral("rx"), nullptr, {});
                // Keep the laboratory evidence honest: a visually plausible
                // raster can still contain uncovered pixels in a partial row.
                const auto coverage = bridge.sstvRxImageSnapshot();
                if (coverage) {
                    unsigned reportedRows = 0U;
                    for (std::uint32_t y = 0; y < coverage->height && reportedRows < 8U; ++y) {
                        const auto completed = coverage->completedPixelsPerScanline[y];
                        if (completed == 0U || completed == coverage->width) continue;
                        QStringList missing;
                        for (std::uint32_t x = 0; x < coverage->width && missing.size() < 8; ++x) {
                            if (coverage->channelCoverage[std::size_t(y) * coverage->width + x] != 7U)
                                missing.append(QString::number(x));
                        }
                        qInfo().noquote() << "[LAB][SSTV] incomplete row" << y
                                          << "covered" << completed << "missing x" << missing.join(',');
                        ++reportedRows;
                    }
                }
                const QString destination = labRxImageSequence
                    ? labSstvRxImageFile + QStringLiteral(".%1.png").arg(acquisition)
                    : labSstvRxImageFile;
                QSaveFile file(destination);
                if (!image.isNull() && file.open(QIODevice::WriteOnly)
                    && image.save(&file, "PNG") && file.commit()) {
                    *labRxImageSaved = !partialFaxSnapshot;
                    *labRxSavedAcquisition = acquisition;
                    qInfo().noquote() << (partialFaxSnapshot ? "[LAB][SSTV] partial RX PNG snapshot saved" : "[LAB][SSTV] terminal RX PNG saved") << destination;
                } else {
                    qWarning().noquote() << "[LAB][SSTV] RX PNG save failed" << labSstvRxImageFile;
                }
            }
            qInfo().noquote()
                << "[LAB][SSTV] RX diagnostics"
                << QJsonDocument::fromVariant(diagnostics)
                       .toJson(QJsonDocument::Compact);
#if DECODIUM_HAS_HAMDRM
            if (labHamDrm && QStandardPaths::isTestModeEnabled()
                && qEnvironmentVariableIsSet("DECODIUM_HAMDRM_RX_TRACE")) {
                const auto* digital = qobject_cast<decodium::sstv::hamdrm::HamDrmController*>(bridge.sstvDigital());
                if (digital) {
                    const QVariantMap state {
                        {QStringLiteral("state"), digital->rxStateName()},
                        {QStringLiteral("inbox"), digital->inbox()},
                        {QStringLiteral("selectedTransportId"), digital->selectedTransportId()},
                        {QStringLiteral("missingSegments"), digital->missingSegments()},
                        {QStringLiteral("error"), digital->error()}};
                    qInfo().noquote() << "[LAB][HAMDRM] RX objects"
                                      << QJsonDocument::fromVariant(state).toJson(QJsonDocument::Compact);
                }
            }
#endif
        });
        sstvRxTraceTimer->start();
    }
    if (!labFax480Tx.isEmpty()) {
        const auto lastState=std::make_shared<QString>();
        QObject::connect(&bridge, &DecodiumBridge::sstvTxStateChanged, &bridge,
                         [&bridge,lastState]() {
            const QString state=bridge.sstvTxState();
            if (state!=*lastState) {
                *lastState=state;
                qInfo().noquote() << "[LAB][FAX480] TX state" << state << "error" << bridge.sstvTxError();
            }
        });
    }
    if (parser.isSet(labSstvTxMsOption)) {
        QTimer::singleShot(labSstvTxMs, &bridge,
                           [&bridge,
                            labSstvMode,
                            labSstvImage,
                            labSstvVox,
                            labHamDrm,
                            labHamDrmProfile,
                            labFaxTx,
                            labFax480Tx,
                            labSstvTxImageFile,
                            labSstvTxWaitFile,
                            labSstvTxWaitTimeoutMs]() {
            auto startTxPreparation = [&bridge,
                                       labSstvMode,
                                       labSstvImage,
                                       labSstvVox,
                                       labHamDrm,
                                       labHamDrmProfile,
                                       labFaxTx,
                                       labFax480Tx,
                                       labSstvTxImageFile]() {
            auto* studio = qobject_cast<decodium::sstv::SstvStudioController*>(
                bridge.sstvStudio());
            if (!studio) {
                qWarning() << "[LAB][SSTV] TX unavailable: studio controller missing";
                return;
            }
            if (labSstvVox) {
                if (QStandardPaths::isTestModeEnabled()
                    && qEnvironmentVariableIsSet("DECODIUM_LAB_SSTV_VOX_PREKEY_MS")) {
                    bool ok = false;
                    const int value = qEnvironmentVariable("DECODIUM_LAB_SSTV_VOX_PREKEY_MS").toInt(&ok);
                    if (!ok || value < 100 || value > 4000) {
                        qWarning() << "[LAB][SSTV] invalid VOX pre-key duration";
                        return;
                    }
                    bridge.setSstvVoxPreKeyMs(value);
                    if (bridge.sstvVoxPreKeyMs() != value) {
                        qWarning() << "[LAB][SSTV] VOX pre-key duration rejected";
                        return;
                    }
                    qInfo() << "[LAB][SSTV] VOX pre-key milliseconds" << value;
                }
                if (QObject* cat = bridge.catManagerObj()) {
                    cat->setProperty("pttMethod",
                                     QStringLiteral("VOX"));
                    qInfo() << "[LAB][SSTV] VOX PTT forced on active CAT manager";
                }
            }
#if DECODIUM_HAS_HAMDRM
            if (labHamDrm) {
                auto* digital = qobject_cast<decodium::sstv::hamdrm::HamDrmController*>(bridge.sstvDigital());
                if (!digital || labSstvImage.isEmpty()) { qWarning() << "[LAB][HAMDRM] TX requires controller and image"; return; }
                if (QStandardPaths::isTestModeEnabled()
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_HAMDRM_USER_TIMING") == 1) {
                    digital->setExperimentalTiming(true);
                    if (!digital->experimentalTiming()) {
                        qWarning() << "[LAB][HAMDRM] sender timing selection rejected";
                        return;
                    }
                }
                if (!labHamDrmProfile.isEmpty()) {
                    digital->setSelectedProfileId(labHamDrmProfile);
                    if (digital->selectedProfileId() != labHamDrmProfile) {
                        qWarning() << "[LAB][HAMDRM] TX profile rejected" << labHamDrmProfile;
                        return;
                    }
                }
                QObject::connect(digital, &decodium::sstv::hamdrm::HamDrmController::operationStateChanged,
                    &bridge, [digital]() { qInfo() << "[LAB][HAMDRM] TX state" << digital->txStateName() << digital->error(); });
                const QString bsrLab = QStandardPaths::isTestModeEnabled()
                    ? qEnvironmentVariable("DECODIUM_LAB_HAMDRM_BSR") : QString {};
                if (!bsrLab.isEmpty()) {
                    if (bsrLab != QStringLiteral("a") && bsrLab != QStringLiteral("b")) {
                        qWarning() << "[LAB][HAMDRM] invalid BSR lab fixture"; return;
                    }
                    using namespace decodium::sstv::hamdrm;
                    HamDrmMotObjectMetadata metadata;
                    metadata.transportId = bsrLab == QStringLiteral("a") ? 0x2451 : 0x5372;
                    metadata.filename = bsrLab == QStringLiteral("a") ? "probe-a.jpg" : "probe-b.jpg";
                    bool customSegmentSize = false;
                    const int requestedSegmentSize = qEnvironmentVariableIntValue(
                        "DECODIUM_LAB_BSR_SEGMENT_SIZE", &customSegmentSize);
                    const int segmentSize = customSegmentSize ? requestedSegmentSize : 64;
                    if (segmentSize != 64 && segmentSize != 154) {
                        qWarning() << "[LAB][HAMDRM] invalid BSR fixture segment size"; return;
                    }
                    const auto partial = encodeHamDrmObject(metadata,
                        std::vector<std::uint8_t>(static_cast<std::size_t>(segmentSize) * 5U, 0x42),
                        static_cast<std::size_t>(segmentSize));
                    if (!partial.ok() || partial.value->bodyGroups.size() != 5) {
                        qWarning() << "[LAB][HAMDRM] BSR fixture encoding failed"; return;
                    }
                    auto ingest = [digital](const std::vector<std::uint8_t>& data) {
                        return digital->ingestMotGroup(QByteArray(reinterpret_cast<const char*>(data.data()), qsizetype(data.size()))).ok();
                    };
                    for (const auto& header : partial.value->headerGroups)
                        if (!ingest(header)) { qWarning() << "[LAB][HAMDRM] BSR fixture header failed"; return; }
                    if (!ingest(partial.value->bodyGroups.front()) || !ingest(partial.value->bodyGroups.back())) {
                        qWarning() << "[LAB][HAMDRM] BSR fixture body failed"; return;
                    }
                    if (qEnvironmentVariableIntValue("DECODIUM_LAB_HAMDRM_BSR_REPEAT") == 1) {
                        const auto nextGroup = partial.value->bodyGroups[1];
                        auto repeated = std::make_shared<bool>(false);
                        QObject::connect(digital, &HamDrmController::operationStateChanged, &bridge,
                            [digital, repeated, nextGroup, metadata, bsrLab, &bridge]() {
                            if (*repeated || digital->txState() != HamDrmController::OperationState::Completed) return;
                            *repeated = true;
                            QTimer::singleShot(1500, &bridge, [digital, nextGroup, metadata, bsrLab]() {
                                const QByteArray group(reinterpret_cast<const char*>(nextGroup.data()), qsizetype(nextGroup.size()));
                                if (!digital->ingestMotGroup(group).ok()) {
                                    qWarning() << "[LAB][HAMDRM] repeated BSR fixture body failed"; return;
                                }
                                const bool started = digital->startBsrTx(metadata.transportId, bsrLab == QStringLiteral("a"));
                                qInfo() << "[LAB][HAMDRM] repeated BSR TX started" << started << digital->error();
                            });
                        });
                    }
                    const bool started = digital->startBsrTx(metadata.transportId, bsrLab == QStringLiteral("a"));
                    qInfo() << "[LAB][HAMDRM] BSR TX started" << started << digital->selectedProfileId() << digital->error();
                    return;
                }
                const QString repairLab = QStandardPaths::isTestModeEnabled()
                    ? qEnvironmentVariable("DECODIUM_LAB_REPAIR_VARIANT") : QString {};
                if (repairLab == QStringLiteral("a") || repairLab == QStringLiteral("b")) {
                    if (qEnvironmentVariableIntValue("DECODIUM_LAB_REPAIR_AIR") == 1
                        && !bridge.enterSstvWorkspace()) {
                        qWarning() << "[LAB][REPAIR] sender workspace failed"; return;
                    }
                    using namespace decodium::sstv::hamdrm;
                    const QString marker = qEnvironmentVariable("DECODIUM_LAB_REPAIR_INITIAL");
                    const QString ready = qEnvironmentVariable("DECODIUM_LAB_REPAIR_READY");
                    if (!QDir::isAbsolutePath(marker) || !QDir::isAbsolutePath(ready)) {
                        qWarning() << "[LAB][REPAIR] absolute marker paths required"; return;
                    }
                    auto handled = std::make_shared<bool>(false);
                    QObject::connect(digital, &HamDrmController::operationStateChanged, &bridge,
                        [digital, handled, marker, ready, repairLab, labSstvImage, &bridge]() {
                        if (*handled || digital->txState() != HamDrmController::OperationState::Completed) return;
                        *handled = true;
                        if (qEnvironmentVariableIntValue("DECODIUM_LAB_REPAIR_AIR") == 1) {
                            QObject::connect(digital, &HamDrmController::bsrReceived, &bridge,
                                [digital, ready, &bridge](quint16, quint16 requested) {
                                qInfo() << "[LAB][REPAIR] over-audio BSR received" << requested;
                                if (qEnvironmentVariableIntValue("DECODIUM_LAB_REPAIR_AUDIO_LOSS") == 1
                                    || qEnvironmentVariableIntValue("DECODIUM_LAB_DROP_MOT_FINAL") == 1)
                                    qInfo().noquote() << "[LAB][REPAIR] received BSR" << digital->receivedBsrText();
                                if (!digital->cancelRx()) { qWarning() << "[LAB][REPAIR] sender RX stop failed"; return; }
                                bridge.stopSstvRx();
                                auto* timer = new QTimer(&bridge);
                                timer->setInterval(200);
                                QObject::connect(timer, &QTimer::timeout, &bridge, [digital, timer, ready, &bridge]() {
                                    if (!QFile::exists(ready)) return;
                                    const QString playbackDone = qEnvironmentVariable("DECODIUM_LAB_REPAIR_EXTERNAL_DONE");
                                    if (!playbackDone.isEmpty() && !QFile::exists(playbackDone)) return;
                                    timer->stop(); timer->deleteLater();
                                    QTimer::singleShot(3000, &bridge, [digital]() {
                                        const bool started = digital->startBsrRepair();
                                        qInfo() << "[LAB][REPAIR] TX started" << started << digital->error();
                                    });
                                });
                                timer->start();
                            });
                            if (!digital->startRx() || !bridge.startSstvRx()) {
                                qWarning() << "[LAB][REPAIR] sender RX start failed" << digital->error(); return;
                            }
                            auto* timer = new QTimer(&bridge);
                            timer->setInterval(200);
                            QObject::connect(timer, &QTimer::timeout, &bridge, [timer, marker, &bridge]() {
                                const QVariantMap d = bridge.sstvRxDiagnostics();
                                if (!d.value(QStringLiteral("active")).toBool()
                                    || d.value(QStringLiteral("chunksProcessed")).toULongLong() == 0) return;
                                QSaveFile file(marker);
                                if (!file.open(QIODevice::WriteOnly) || file.write("complete\n") != 9 || !file.commit())
                                    qWarning() << "[LAB][REPAIR] sender ready marker failed";
                                timer->stop(); timer->deleteLater();
                            });
                            timer->start();
                            return;
                        }
                        QSaveFile file(marker);
                        if (!file.open(QIODevice::WriteOnly) || file.write("complete\n") != 9 || !file.commit()) {
                            qWarning() << "[LAB][REPAIR] initial marker failed"; return;
                        }
                        auto* timer = new QTimer(&bridge);
                        timer->setInterval(200);
                        QObject::connect(timer, &QTimer::timeout, &bridge,
                            [digital, timer, ready, repairLab, labSstvImage]() {
                            if (!QFile::exists(ready)) return;
                            timer->stop(); timer->deleteLater();
                            HamDrmBsrRequest request;
                            request.filename = QFileInfo(labSstvImage).fileName().toStdString();
                            request.transportId = qsstvCompatibleTransportId(*request.filename);
                            request.segmentSize = 1024;
                            request.missingSegments = {1};
                            if (repairLab == QStringLiteral("a")) request.qsstvCompatibilityCode = 0;
                            else request.filename.reset();
                            const auto body = encodeHamDrmBsr(request, repairLab == QStringLiteral("a")
                                ? HamDrmBsrDialect::QsstvExtended : HamDrmBsrDialect::EasyPalCompatible);
                            HamDrmMotObjectMetadata metadata;
                            metadata.filename = "bsr.bin";
                            metadata.transportId = qsstvCompatibleTransportId(metadata.filename);
                            if (!body.ok()) { qWarning() << "[LAB][REPAIR] request encode failed"; return; }
                            const auto object = encodeHamDrmObject(metadata, *body.value, 1024);
                            if (!object.ok()) { qWarning() << "[LAB][REPAIR] request object failed"; return; }
                            auto ingest = [digital](const std::vector<std::uint8_t>& group) {
                                return digital->ingestMotGroup(QByteArray(reinterpret_cast<const char*>(group.data()), qsizetype(group.size()))).ok();
                            };
                            for (const auto& group : object.value->headerGroups) if (!ingest(group)) return;
                            for (const auto& group : object.value->bodyGroups) if (!ingest(group)) return;
                            const bool started = digital->startBsrRepair();
                            qInfo() << "[LAB][REPAIR] TX started" << started << digital->error();
                        });
                        timer->start();
                    });
                }
                const int rsLevel = QStandardPaths::isTestModeEnabled()
                    ? qEnvironmentVariableIntValue("DECODIUM_LAB_HAMDRM_RS_LEVEL") : 0;
                qInfo() << "[LAB][HAMDRM] RS level" << rsLevel;
                const auto imageUrl = QUrl::fromLocalFile(QFileInfo(labSstvImage).absoluteFilePath());
                const bool hybridUploadLab = QStandardPaths::isTestModeEnabled()
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_HYBRID_UPLOAD") == 1;
                const bool qsstvRsCompat = QStandardPaths::isTestModeEnabled()
                    && qEnvironmentVariableIntValue("DECODIUM_LAB_HAMDRM_QSSTV_COMPAT") == 1;
                const bool started = hybridUploadLab
                    ? digital->startHybridTx(imageUrl, QStringLiteral("TEST1"), QStringLiteral("127.0.0.1"),
                                             QStringLiteral("operator"), QStringLiteral("dummy"), QStringLiteral("radio"))
                    : qsstvRsCompat ? digital->startTxWithRsQsstvCompatibility(imageUrl, rsLevel)
                                    : digital->startTxWithRs(imageUrl, rsLevel);
                if (hybridUploadLab) qInfo() << "[LAB][HAMDRM] hybrid upload and TX started" << started;
                if (hybridUploadLab && started && qEnvironmentVariableIntValue("DECODIUM_LAB_CANCEL_HYBRID_UPLOAD") == 1) {
                    QTimer::singleShot(750, digital, [digital] {
                        qInfo() << "[LAB][HAMDRM] hybrid upload cancelAll" << digital->cancelAll();
                    });
                }
                qInfo() << "[LAB][HAMDRM] TX started" << started << digital->selectedProfileId() << digital->error();
                return;
            }
#endif
            studio->setModeId(labSstvMode.isEmpty()
                              ? QStringLiteral("martin-m1") : labSstvMode);
            const auto txStarted = std::make_shared<bool>(false);
            QObject::connect(
                studio, &decodium::sstv::SstvStudioController::sourceChanged,
                &bridge, [studio]() {
                    if (studio->sourceReady() && !studio->busy()) {
                        const bool accepted = studio->prepareImage();
                        qInfo() << "[LAB][SSTV] image preparation requested accepted="
                                << accepted;
                    }
                });
            QObject::connect(
                studio, &decodium::sstv::SstvStudioController::preparedChanged,
                &bridge, [&bridge, studio, txStarted, labSstvTxImageFile, labFaxTx, labFax480Tx]() {
                    if (*txStarted || !studio->preparedReady() || studio->busy()) {
                        return;
                    }
                    *txStarted = true;
                    if (!labSstvTxImageFile.isEmpty()) {
                        const auto image = studio->preparedSnapshot();
                        QImage reference;
                        if (image && !image->isNull()) {
                            if (!labFax480Tx.isEmpty()) {
                                const int height = labFax480Tx == QStringLiteral("qsstv-500") ? 500 : 480;
                                reference = image->scaled(512, height, Qt::IgnoreAspectRatio,
                                    Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
                            } else reference = labFaxTx.isEmpty() ? *image : image->convertToFormat(QImage::Format_Grayscale8);
                        }
                        QSaveFile file(labSstvTxImageFile);
                        if (reference.isNull() || !file.open(QIODevice::WriteOnly)
                            || !reference.save(&file, "PNG") || !file.commit()) {
                            qWarning().noquote() << "[LAB][SSTV] TX reference save failed" << labSstvTxImageFile;
                            return;
                        }
                        qInfo().noquote() << "[LAB][SSTV] TX reference PNG saved" << labSstvTxImageFile;
                    }
                    qInfo().noquote()
                        << "[LAB][SSTV] TX preflight snapshot canStart="
                        << bridge.sstvTxCanStart()
                        << "legacy=" << bridge.legacyBackendActive()
                        << "transmitting=" << bridge.transmitting()
                        << "txRequested=" << bridge.txRequested()
                        << "pttPending=" << bridge.pttPending()
                        << "pttConfirmed=" << bridge.pttConfirmed()
                        << "output=" << bridge.audioOutputDevice();
                    const bool accepted = !labFax480Tx.isEmpty() ? bridge.startSstvFax480Tx(labFax480Tx)
                        : (labFaxTx.isEmpty() ? bridge.startSstvTx()
                        : bridge.startSstvRadiofaxTxAdvanced(labFaxTx[0].toInt(), labFaxTx[1].toInt(),
                                                          labFaxTx.size() >= 3 && labFaxTx[2] == "1",
                                                          labFaxTx.size() >= 4 && labFaxTx[3] == "1",
                                                          labFaxTx.size() == 5 && labFaxTx[4] == "1"));
                    qInfo().noquote()
                        << "[LAB][SSTV] TX requested accepted=" << accepted
                        << "mode=" << studio->modeId()
                        << "output=" << bridge.audioOutputDevice();
                });

            bool accepted = false;
            if (!labSstvImage.isEmpty()) {
                accepted = studio->loadSource(
                    QUrl::fromLocalFile(QFileInfo(labSstvImage).absoluteFilePath()));
            } else {
                accepted = studio->generateCalibrationPattern();
            }
            qInfo().noquote()
                << "[LAB][SSTV] TX source requested accepted=" << accepted
                << "mode=" << studio->modeId()
                << "image=" << (labSstvImage.isEmpty()
                                  ? QStringLiteral("calibration-pattern")
                                  : labSstvImage);
            };

            if (labSstvTxWaitFile.isEmpty()) {
                startTxPreparation();
                return;
            }

            auto* waitTimer = new QTimer(&bridge);
            waitTimer->setInterval(200);
            auto waitElapsed = std::make_shared<QElapsedTimer>();
            waitElapsed->start();
            QObject::connect(
                waitTimer, &QTimer::timeout, &bridge,
                [waitTimer,
                 waitElapsed,
                 labSstvTxWaitFile,
                 labSstvTxWaitTimeoutMs,
                 startTxPreparation]() mutable {
                if (QFileInfo::exists(labSstvTxWaitFile)) {
                    qInfo().noquote() << "[LAB][SSTV] RX readiness observed; releasing TX"
                                      << labSstvTxWaitFile;
                    waitTimer->stop();
                    waitTimer->deleteLater();
                    startTxPreparation();
                    return;
                }
                if (labSstvTxWaitTimeoutMs > 0
                    && waitElapsed->elapsed() >= labSstvTxWaitTimeoutMs) {
                    qWarning().noquote()
                        << "[LAB][SSTV] TX readiness wait timed out"
                        << labSstvTxWaitFile;
                    waitTimer->stop();
                    waitTimer->deleteLater();
                }
            });
            qInfo().noquote() << "[LAB][SSTV] TX waiting for RX readiness file"
                              << labSstvTxWaitFile;
            waitTimer->start();
        });
    }
#endif
    if (parser.isSet(labSendTxMsOption)) {
        QTimer::singleShot(labSendTxMs, &bridge, [&bridge,
                                                  applyLabRuntimeOverrides,
                                                  labSendTxSlot]() mutable {
            applyLabRuntimeOverrides(QStringLiteral("pre-sendtx"));
            bridge.resetStandardTxMessages();
            bridge.sendTx(labSendTxSlot);
            qInfo().noquote()
                << "[LAB] auto SENDTX requested"
                << "slot=" << labSendTxSlot
                << "mode=" << bridge.mode()
                << "message=" << bridge.currentTxMessage();
        });
    }
    if (parser.isSet(labSendTxPlanOption)) {
        QStringList const entries = labSendTxPlan.split(',', Qt::SkipEmptyParts);
        for (QString const& rawEntry : entries) {
            QStringList const parts = rawEntry.trimmed().split(':', Qt::SkipEmptyParts);
            if (parts.size() != 2) {
                qWarning() << "[LAB] ignoring invalid sendtx plan entry" << rawEntry;
                continue;
            }
            bool okMs = false;
            bool okSlot = false;
            int const delayMs = parts.at(0).trimmed().toInt(&okMs);
            int const slot = qBound(1, parts.at(1).trimmed().toInt(&okSlot), 6);
            if (!okMs || !okSlot || delayMs < 0) {
                qWarning() << "[LAB] ignoring invalid sendtx plan entry" << rawEntry;
                continue;
            }
            QTimer::singleShot(delayMs,
                               &bridge,
                               [&bridge, applyLabRuntimeOverrides, delayMs, slot]() mutable {
                applyLabRuntimeOverrides(QStringLiteral("pre-sendtx-plan"));
                bridge.sendTx(slot);
                qInfo().noquote()
                    << "[LAB] TXPLAN fired"
                    << "ms=" << delayMs
                    << "slot=" << slot
                    << "mode=" << bridge.mode()
                    << "message=" << bridge.currentTxMessage();
            });
        }
    }
    if (parser.isSet(labStandardAutoCqMsOption)) {
        QTimer::singleShot(labStandardAutoCqMs,
                           &bridge,
                           [&bridge, applyLabRuntimeOverrides]() mutable {
            applyLabRuntimeOverrides(QStringLiteral("pre-standard-autocq"));
            bridge.setAutoSeq(true);
            bridge.setCurrentTx(6);
            bridge.setAutoCqRepeat(true);
            qInfo().noquote()
                << "[LAB] standard AutoCQ enabled"
                << "mode=" << bridge.mode()
                << "message=" << bridge.currentTxMessage();
        });
    }
    // Lab: un FlexRadio (vero, o simulato da tests/flex_fake_radio) come radio
    // di Decodium, collegato e messo in uso senza passare dalla finestra.
    QString const labFlexTarget = parser.value(labFlexOption).trimmed();
    if (!labFlexTarget.isEmpty() && parser.isSet(testOption)) {
        const int tuneLabMs = parser.value(labFlexTuneOption).toInt();
        const bool controlsLab = parser.isSet(labFlexControlsOption);
        QTimer::singleShot(2000, &bridge, [&bridge, labFlexTarget, tuneLabMs, controlsLab]() {
            auto* flex = qobject_cast<RemoteRadioLink*>(bridge.flexLinkObject());
            if (!flex)
                return;
            QMetaObject::invokeMethod(flex, "connectToAddress", Qt::DirectConnection,
                                      Q_ARG(QString, labFlexTarget));
            qInfo().noquote() << "[LAB] flex connecting to" << labFlexTarget;
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = QObject::connect(flex, &RemoteRadioLink::linkedChanged, &bridge,
                                     [&bridge, flex, conn, tuneLabMs, controlsLab]() {
                if (!flex->isLinked())
                    return;
                QObject::disconnect(*conn);
                // Un attimo per i flussi DAX, che nascono dopo la slice.
                QTimer::singleShot(1500, &bridge, [&bridge, flex, tuneLabMs, controlsLab]() {
                    bridge.setFlexUseRemote(true);
                    qInfo().noquote() << "[LAB] flex in use:" << flex->rigLabel()
                                      << "remote=" << bridge.flexUseRemote();
                    if (controlsLab) {
                        QTimer::singleShot(6000, &bridge, [flex]() {
                            QObject* c = flex->property("controls").value<QObject*>();
                            if (!c)
                                return;
                            qInfo().noquote() << "[LAB] driving the FlexRadio controls";
                            const auto slice = [c](const char* key, const QVariant& v) {
                                QMetaObject::invokeMethod(c, "setSliceOption", Q_ARG(QString, QString::fromLatin1(key)),
                                                          Q_ARG(QVariant, v));
                            };
                            const auto tx = [c](const char* key, const QVariant& v) {
                                QMetaObject::invokeMethod(c, "setTransmitOption", Q_ARG(QString, QString::fromLatin1(key)),
                                                          Q_ARG(QVariant, v));
                            };
                            slice("nb", true);
                            slice("nb_level", 70);
                            slice("nr", true);
                            slice("agc_mode", QStringLiteral("fast"));
                            slice("agc_threshold", 40);
                            tx("rfpower", 35);
                            tx("compander", false);
                            tx("speech_processor_enable", false);
                            QMetaObject::invokeMethod(c, "setMixer", Q_ARG(QString, QStringLiteral("lineout")),
                                                      Q_ARG(QString, QStringLiteral("gain")), Q_ARG(int, 40));
                            QMetaObject::invokeMethod(c, "setSliceFilter", Q_ARG(int, 200), Q_ARG(int, 2700));
                            QMetaObject::invokeMethod(c, "loadTxProfile", Q_ARG(QString, QStringLiteral("Digitale FT8")));
                            QMetaObject::invokeMethod(c, "atuStart");
                        });
                    }
                    const int tuneMs = tuneLabMs;
                    if (tuneMs > 0) {
                        QTimer::singleShot(4000, &bridge, [&bridge, tuneMs]() {
                            qInfo().noquote() << "[LAB] pressing Tune";
                            bridge.startTune();
                            QTimer::singleShot(tuneMs, &bridge, [&bridge]() {
                                qInfo().noquote() << "[LAB] releasing Tune tuning=" << bridge.tuning();
                                bridge.stopTune();
                            });
                        });
                    }
                });
            });
        });
    } else if (!labFlexTarget.isEmpty()) {
        qWarning() << "[LAB] --lab-flex ignored without --test-mode";
    }
    // Lab: righe decodificate finte, lette da un file a cui un "corrispondente
    // robot" aggiunge le risposte. Entrano dallo stesso ingresso del decode FT2
    // asincrono, quindi il sequencer vero le tratta come segnali ricevuti.
    QString const labRxInjectPath = parser.value(labRxInjectOption).trimmed();
    if (!labRxInjectPath.isEmpty()) {
        auto const injectOffset = std::make_shared<qint64>(0);
        {
            QFile existing {labRxInjectPath};
            if (existing.exists()) {
                *injectOffset = existing.size();
            }
        }
        auto* injectTimer = new QTimer(&bridge);
        injectTimer->setInterval(150);
        QObject::connect(injectTimer, &QTimer::timeout, &bridge,
                         [&bridge, labRxInjectPath, injectOffset]() {
            QFile file {labRxInjectPath};
            if (!file.open(QIODevice::ReadOnly)) {
                return;
            }
            if (file.size() < *injectOffset) {
                *injectOffset = 0;
            }
            file.seek(*injectOffset);
            QByteArray const data = file.readAll();
            int const lastNewline = data.lastIndexOf('\n');
            if (lastNewline < 0) {
                return;
            }
            *injectOffset += lastNewline + 1;
            QStringList rows;
            for (QByteArray const& raw : data.left(lastNewline).split('\n')) {
                QString const row = QString::fromUtf8(raw).remove(QLatin1Char('\r'));
                if (!row.trimmed().isEmpty()) {
                    rows << row;
                }
            }
            if (rows.isEmpty()) {
                return;
            }
            qInfo().noquote() << "[LAB] rx inject" << rows.join(QStringLiteral(" | "));
            QMetaObject::invokeMethod(&bridge, "onFt2AsyncDecodeReady", Qt::DirectConnection,
                                      Q_ARG(QStringList, rows));
        });
        injectTimer->start();
        qInfo().noquote() << "[LAB] rx inject armed file=" << labRxInjectPath;
    }
    if (parser.isSet(labStandardWaitPounceMsOption)) {
        QTimer::singleShot(labStandardWaitPounceMs,
                           &bridge,
                           [&bridge, applyLabRuntimeOverrides]() mutable {
            applyLabRuntimeOverrides(QStringLiteral("pre-standard-wait-pounce"));
            bridge.setAutoSeq(true);
            bridge.setCurrentTx(6);
            bridge.setWaitPounceActive(true);
            bridge.setTxEnabled(false);
            qInfo().noquote()
                << "[LAB] standard passive WaitPounce armed"
                << "mode=" << bridge.mode()
                << "txEnabled=" << bridge.txEnabled()
                << "message=" << bridge.currentTxMessage();
        });
    }
    if (!labHeardCall.isEmpty()) {
        QTimer::singleShot(1000,
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labHeardCall,
                            labHeardGrid,
                            labHeardName,
                            labPreferredProfile,
                            labSupportsW2300]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-heard"));
                               quint64 const nowMs = static_cast<quint64>(
                                   QDateTime::currentMSecsSinceEpoch());
                               bool const ok = ft2Link.observeStation(labHeardCall,
                                                                      labHeardGrid,
                                                                      labHeardName,
                                                                      true,
                                                                      true,
                                                                      labSupportsW2300,
                                                                      labSupportsW2300,
                                                                      labSupportsW2300,
                                                                      labPreferredProfile,
                                                                      0,
                                                                      nowMs);
                               qInfo().noquote()
                                   << "[LAB] seeded HEARD"
                                   << "ok=" << (ok ? 1 : 0)
                                   << "call=" << labHeardCall
                                   << "grid=" << labHeardGrid
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    if (parser.isSet(labBeaconMsOption)) {
        QTimer::singleShot(labBeaconMs,
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labBeaconCq]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-beacon"));
                               ft2Link.setRadioTxArmed(true);
                               bool const ok = ft2Link.transmitBeaconRadio(
                                   labBeaconCq,
                                   static_cast<quint64>(
                                       QDateTime::currentMSecsSinceEpoch()));
                               qInfo().noquote()
                                   << "[LAB] auto BEACON requested"
                                   << "ok=" << (ok ? 1 : 0)
                                   << "cq=" << (labBeaconCq ? 1 : 0)
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    if (parser.isSet(labCqSlotMsOption)) {
        QTimer::singleShot(labCqSlotMs,
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labCqSlotId,
                            labCqSlotSize]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-cq-slot"));
                               ft2Link.setRadioTxArmed(true);
                               bool const ok = ft2Link.transmitCqSlotRadio(
                                   labCqSlotId,
                                   labCqSlotSize,
                                   static_cast<quint64>(
                                       QDateTime::currentMSecsSinceEpoch()));
                               qInfo().noquote()
                                   << "[LAB] auto CQ_SLOT requested"
                                   << "ok=" << (ok ? 1 : 0)
                                   << "slot=" << labCqSlotId
                                   << "sizeHz=" << labCqSlotSize
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    if (parser.isSet(labAutoCqMsOption)) {
        QTimer::singleShot(labAutoCqMs,
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labAutoCqInterval]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-auto-cq"));
                               ft2Link.setRadioTxArmed(true);
                               bool const ok = ft2Link.configureAutoBeacon(
                                   true,
                                   labAutoCqInterval,
                                   true,
                                   static_cast<quint64>(
                                       QDateTime::currentMSecsSinceEpoch()));
                               qInfo().noquote()
                                   << "[LAB] auto AUTO_CQ requested"
                                   << "ok=" << (ok ? 1 : 0)
                                   << "interval=" << labAutoCqInterval
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    if (parser.isSet(labPingMsOption)) {
        QTimer::singleShot(labPingMs,
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labPingCall]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-ping"));
                               ft2Link.setRadioTxArmed(true);
                               bool const ok = !labPingCall.isEmpty()
                                   && ft2Link.transmitPingRadio(
                                       labPingCall,
                                       static_cast<quint64>(
                                           QDateTime::currentMSecsSinceEpoch()));
                               qInfo().noquote()
                                   << "[LAB] auto PING requested"
                                   << "ok=" << (ok ? 1 : 0)
                                   << "call=" << labPingCall
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    if (parser.isSet(labPathMsOption)) {
        QTimer::singleShot(labPathMs,
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labPathTarget]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-path"));
                               ft2Link.setRadioTxArmed(true);
                               bool const ok = !labPathTarget.isEmpty()
                                   && ft2Link.transmitPathFinderRadio(
                                       labPathTarget,
                                       static_cast<quint64>(
                                           QDateTime::currentMSecsSinceEpoch()));
                               qInfo().noquote()
                                   << "[LAB] auto PATH requested"
                                   << "ok=" << (ok ? 1 : 0)
                                   << "target=" << labPathTarget
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    if (parser.isSet(labPathResponseMsOption)) {
        QTimer::singleShot(labPathResponseMs,
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labPathTarget]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-path-response"));
                               ft2Link.setRadioTxArmed(true);
                               bool const ok = !labPathTarget.isEmpty()
                                   && ft2Link.transmitPathFinderResponseRadio(
                                       labPathTarget,
                                       static_cast<quint64>(
                                           QDateTime::currentMSecsSinceEpoch()));
                               qInfo().noquote()
                                   << "[LAB] auto PATH_RESPONSE requested"
                                   << "ok=" << (ok ? 1 : 0)
                                   << "target=" << labPathTarget
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    if (parser.isSet(labDigiEnableOption)) {
        QTimer::singleShot(qMax(0, labReapplyMs + 500),
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labDigiHops]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-digi-enable"));
                               QVariantMap const result = ft2Link.configureDigipeater(
                                   true, labDigiHops);
                               qInfo().noquote()
                                   << "[LAB] digipeater enabled"
                                   << "state=" << QJsonDocument::fromVariant(result).toJson(
                                          QJsonDocument::Compact);
                           });
    }
    if (parser.isSet(labDigiMsOption)) {
        QTimer::singleShot(labDigiMs,
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labDigiTarget,
                            labDigiBody,
                            labDigiHops]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-digi"));
                               ft2Link.setRadioTxArmed(true);
                               bool const ok = ft2Link.transmitDigipeaterRadio(
                                   labDigiTarget,
                                   labDigiBody,
                                   labDigiHops,
                                   static_cast<quint64>(
                                       QDateTime::currentMSecsSinceEpoch()));
                               qInfo().noquote()
                                   << "[LAB] auto DIGI requested"
                                   << "ok=" << (ok ? 1 : 0)
                                   << "target=" << labDigiTarget
                                   << "hops=" << labDigiHops
                                   << "body=" << labDigiBody
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    if (parser.isSet(labBcastMsOption)) {
        QTimer::singleShot(labBcastMs, &ft2Link, [&ft2Link, applyLabRuntimeOverrides, labBcastText]() mutable {
            applyLabRuntimeOverrides(QStringLiteral("pre-bcast"));
            ft2Link.setRadioTxArmed(true);
            bool const ok = ft2Link.transmitBroadcastRadio(
                labBcastText,
                static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));
            qInfo().noquote()
                << "[LAB] auto BCAST requested"
                << "ok=" << (ok ? 1 : 0)
                << "text=" << labBcastText
                << "lastError=" << ft2Link.lastError();
        });
    }
    if (parser.isSet(labConnectMsOption)) {
        QTimer::singleShot(labConnectMs,
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labConnectCall,
                            labConnectGrid,
                            labPreferredProfile,
                            labSupportsW2300]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-connect"));
                               quint64 const nowMs = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
                               bool observed = false;
                               if (!labConnectCall.isEmpty()) {
                                   observed = ft2Link.observeStation(labConnectCall,
                                                                     labConnectGrid,
                                                                     QStringLiteral("LAB"),
                                                                     true,
                                                                     true,
                                                                     labSupportsW2300,
                                                                     labSupportsW2300,
                                                                     labSupportsW2300,
                                                                     labPreferredProfile,
                                                                     0,
                                                                     nowMs);
                               }
                               ft2Link.setRadioTxArmed(true);
                               bool const ok = !labConnectCall.isEmpty()
                                   && ft2Link.startSessionRadioHandshake(labConnectCall, nowMs);
                               qInfo().noquote()
                                   << "[LAB] auto CONNECT requested"
                                   << "ok=" << (ok ? 1 : 0)
                                   << "observed=" << (observed ? 1 : 0)
                                   << "call=" << labConnectCall
                                   << "session=" << ft2Link.activeSessionId()
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    auto scheduleLabConnectedSessionTx =
        [&ft2Link, applyLabRuntimeOverrides](
            int delayMs,
            QString label,
            std::function<bool(quint16, quint64)> transmit) mutable {
            auto attempt = std::make_shared<std::function<void(int)>>();
            *attempt =
                [&ft2Link,
                 applyLabRuntimeOverrides,
                 label,
                 transmit,
                 attempt](int attemptNumber) mutable {
                    applyLabRuntimeOverrides(QStringLiteral("pre-") + label.toLower());
                    quint16 const sessionId = ft2Link.activeSessionId();
                    QVariantMap const session = sessionId == 0u
                        ? QVariantMap {}
                        : ft2Link.sessionInfo(sessionId);
                    QString const state = session.value(QStringLiteral("stateName")).toString();
                    if (sessionId == 0u || state != QStringLiteral("Connected")) {
                        qInfo().noquote()
                            << "[LAB] auto" << label << "waiting"
                            << "attempt=" << attemptNumber
                            << "session=" << sessionId
                            << "state=" << (state.isEmpty()
                                            ? QStringLiteral("<none>")
                                            : state);
                        if (attemptNumber < 20) {
                            QTimer::singleShot(1500, &ft2Link, [attempt, attemptNumber] {
                                (*attempt)(attemptNumber + 1);
                            });
                        }
                        return;
                    }
                    ft2Link.setRadioTxArmed(true);
                    quint64 const nowMs = static_cast<quint64>(
                        QDateTime::currentMSecsSinceEpoch());
                    bool const ok = transmit(sessionId, nowMs);
                    QVariantMap const after = ft2Link.sessionInfo(sessionId);
                    qInfo().noquote()
                        << "[LAB] auto" << label << "requested"
                        << "ok=" << (ok ? 1 : 0)
                        << "session=" << sessionId
                        << "state=" << after.value(QStringLiteral("stateName")).toString()
                        << "profile=" << after.value(QStringLiteral("profileName")).toString()
                        << "lastError=" << ft2Link.lastError();
                };
            QTimer::singleShot(delayMs, &ft2Link, [attempt] {
                (*attempt)(0);
            });
        };
    if (labBbsServerEnable) {
        QTimer::singleShot(qMax(0, labReapplyMs + 900),
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labBbsPublishName,
                            labBbsPublishText]() mutable {
                               applyLabRuntimeOverrides(
                                   QStringLiteral("pre-bbs-server"));
                               QVariantMap const enabled =
                                   ft2Link.configureBbsFileServer(true);
                               QVariantMap const published =
                                   ft2Link.publishBbsSharedFileText(
                                       labBbsPublishName,
                                       labBbsPublishText,
                                       static_cast<quint64>(
                                           QDateTime::currentMSecsSinceEpoch()));
                               qInfo().noquote()
                                   << "[LAB] BBS server configured"
                                   << "enabled="
                                   << (enabled.value(QStringLiteral("enabled")).toBool()
                                       ? 1
                                       : 0)
                                   << "file=" << labBbsPublishName
                                   << "ok="
                                   << (published.value(QStringLiteral("ok")).toBool()
                                       ? 1
                                       : 0)
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    if (parser.isSet(labBbsListMsOption)) {
        scheduleLabConnectedSessionTx(
            labBbsListMs,
            QStringLiteral("BBS_LIST_REQ"),
            [&ft2Link](quint16 sessionId, quint64 nowMs) {
                return ft2Link.requestBbsFileListRadio(sessionId, nowMs);
            });
    }
    if (parser.isSet(labBbsGetMsOption)) {
        scheduleLabConnectedSessionTx(
            labBbsGetMs,
            QStringLiteral("BBS_FILE_REQ"),
            [&ft2Link, labBbsGetName](quint16 sessionId, quint64 nowMs) {
                return ft2Link.requestBbsFileRadio(
                    sessionId, labBbsGetName, nowMs);
            });
    }
    if (parser.isSet(labBbsServerListMsOption)) {
        scheduleLabConnectedSessionTx(
            labBbsServerListMs,
            QStringLiteral("BBS_LIST_TX"),
            [&ft2Link](quint16 sessionId, quint64 nowMs) {
                return ft2Link.transmitBbsSharedFileListRadio(
                    sessionId, nowMs);
            });
    }
    if (parser.isSet(labBbsServerFileMsOption)) {
        scheduleLabConnectedSessionTx(
            labBbsServerFileMs,
            QStringLiteral("BBS_FILE_TX"),
            [&ft2Link, labBbsPublishName](quint16 sessionId, quint64 nowMs) {
                return ft2Link.transmitBbsSharedFileRadio(
                    sessionId, labBbsPublishName, nowMs);
            });
    }
    struct LabQsyState
    {
        quint16 pendingSessionId {0u};
        qint64 pendingDialHz {0};
        quint64 startedAtMs {0u};
        QStringList processedMessageKeys;
    };
    auto labQsyState = std::make_shared<LabQsyState>();
    labQsyState->startedAtMs = static_cast<quint64>(
        QDateTime::currentMSecsSinceEpoch());
    auto const labApplyQsy =
        [&bridge, labDialOverrideActive](qint64 targetHz, QString const& reason) {
            qint64 const beforeHz = qRound64(bridge.frequency());
            if (labDialOverrideActive) {
                *labDialOverrideActive = false;
            }
            bridge.qsyTo(static_cast<double>(targetHz), QStringLiteral("FT2-Link"));
            qint64 const afterHz = qRound64(bridge.frequency());
            qInfo().noquote()
                << "[LAB] QSY apply"
                << "reason=" << reason
                << "targetHz=" << targetHz
                << "beforeHz=" << beforeHz
                << "afterHz=" << afterHz;
        };
    auto const labScheduleQsyApply =
        [&ft2Link, &bridge, labApplyQsy](qint64 targetHz,
                                         QString const& reason) {
            QVariantMap const plan = ft2Link.lastRadioTxPlan();
            int delayMs = qMax(
                1200,
                qRound(plan.value(QStringLiteral("audioSeconds")).toDouble()
                       * 1000.0) + 900);
            qInfo().noquote()
                << "[LAB] QSY apply queued"
                << "reason=" << reason
                << "targetHz=" << targetHz
                << "delayMs=" << delayMs;
            QTimer::singleShot(delayMs, &bridge, [labApplyQsy, targetHz, reason] {
                labApplyQsy(targetHz, reason);
            });
        };
    if (labAutoAcceptQsy || parser.isSet(labQsyMsOption)) {
        QObject::connect(&ft2Link,
                         &FT2LinkQmlAdapter::messagesChanged,
                         &bridge,
                         [&ft2Link,
                          &bridge,
                          labQsyState,
                          labAutoAcceptQsy,
                          labApplyQsy,
                          labScheduleQsyApply](quint16 sessionId) mutable {
            QVariantList const messages = ft2Link.chatLog(sessionId);
            for (QVariant const& value : messages) {
                QVariantMap const message = value.toMap();
                QString const direction =
                    message.value(QStringLiteral("directionName")).toString();
                if (direction != QStringLiteral("Incoming")) {
                    continue;
                }
                QString const text = message.value(QStringLiteral("text")).toString();
                quint64 const atMs = message.value(QStringLiteral("atMs")).toULongLong();
                if (atMs > 0u && atMs < labQsyState->startedAtMs) {
                    continue;
                }
                QString const upper = text.toUpper();
                QString const key = QStringLiteral("%1|%2|%3|%4")
                    .arg(sessionId)
                    .arg(direction, text)
                    .arg(static_cast<qulonglong>(atMs));
                if (labQsyState->processedMessageKeys.contains(key)) {
                    continue;
                }

                if ((upper.contains(QStringLiteral("<QSYJ>"))
                     || upper.contains(QStringLiteral("<QJO>")))
                    && labQsyState->pendingSessionId == sessionId) {
                    labQsyState->processedMessageKeys.push_back(key);
                    qInfo().noquote()
                        << "[LAB] QSY rejected"
                        << "session=" << sessionId
                        << "text=" << text;
                    labQsyState->pendingSessionId = 0u;
                    labQsyState->pendingDialHz = 0;
                    continue;
                }

                if (upper.contains(QStringLiteral("<QSYR>"))
                    && labQsyState->pendingSessionId == sessionId
                    && labQsyState->pendingDialHz > 0) {
                    labQsyState->processedMessageKeys.push_back(key);
                    qint64 const targetHz = labQsyState->pendingDialHz;
                    labQsyState->pendingSessionId = 0u;
                    labQsyState->pendingDialHz = 0;
                    labApplyQsy(targetHz, QStringLiteral("remote-accepted"));
                    continue;
                }

                if (!labAutoAcceptQsy) {
                    continue;
                }

                QVariantMap const plan = ft2Link.qsyPlanForText(
                    text, qRound64(bridge.frequency()));
                if (!plan.value(QStringLiteral("valid")).toBool()) {
                    continue;
                }
                labQsyState->processedMessageKeys.push_back(key);
                qint64 const targetHz =
                    plan.value(QStringLiteral("dialFrequencyHz")).toLongLong();
                bool const allowed = plan.value(QStringLiteral("allowed")).toBool();
                QString const response = allowed
                    ? QStringLiteral("<QSYR>")
                    : QStringLiteral("<QJO>");
                ft2Link.setRadioTxArmed(true);
                bool const ok = ft2Link.transmitPreparedRadioTxAudio(
                    sessionId,
                    response,
                    static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));
                qInfo().noquote()
                    << "[LAB] QSY auto-accept"
                    << "ok=" << (ok ? 1 : 0)
                    << "session=" << sessionId
                    << "targetHz=" << targetHz
                    << "allowed=" << (allowed ? 1 : 0)
                    << "response=" << response
                    << "lastError=" << ft2Link.lastError();
                if (ok && allowed && targetHz > 0) {
                    labScheduleQsyApply(targetHz, QStringLiteral("local-accepted"));
                }
            }
            if (labQsyState->processedMessageKeys.size() > 200) {
                labQsyState->processedMessageKeys =
                    labQsyState->processedMessageKeys.mid(
                        labQsyState->processedMessageKeys.size() - 100);
            }
        });
    }
    if (parser.isSet(labParkRelayMsOption)) {
        QTimer::singleShot(labParkRelayMs,
                           &ft2Link,
                           [&ft2Link,
                            applyLabRuntimeOverrides,
                            labRelayTarget,
                            labRelaySubject,
                            labRelayBody]() mutable {
                               applyLabRuntimeOverrides(QStringLiteral("pre-park-relay"));
                               bool const ok = !labRelayTarget.isEmpty()
                                   && ft2Link.parkMailboxTyped(
                                       labRelayTarget,
                                       labRelaySubject,
                                       labRelayBody,
                                       false,
                                       false,
                                       static_cast<quint64>(
                                           QDateTime::currentMSecsSinceEpoch()));
                               qInfo().noquote()
                                   << "[LAB] auto PARK_RELAY requested"
                                   << "ok=" << (ok ? 1 : 0)
                                   << "target=" << labRelayTarget
                                   << "subject=" << labRelaySubject
                                   << "lastError=" << ft2Link.lastError();
                           });
    }
    if (parser.isSet(labRelayTxMsOption)) {
        scheduleLabConnectedSessionTx(
            labRelayTxMs,
            QStringLiteral("RELAY"),
            [&ft2Link,
             labRelayTarget,
             labRelaySubject,
             labRelayBody](quint16 sessionId, quint64 nowMs) {
                quint32 mailboxId = 0u;
                for (QVariant const& value : ft2Link.mailbox()) {
                    QVariantMap const item = value.toMap();
                    if (item.value(QStringLiteral("toCall")).toString() == labRelayTarget
                        && item.value(QStringLiteral("subject")).toString() == labRelaySubject
                        && item.value(QStringLiteral("body")).toString() == labRelayBody) {
                        mailboxId = item.value(QStringLiteral("id")).toUInt();
                        break;
                    }
                }
                return mailboxId != 0u
                    && ft2Link.transmitRelayMailboxRadio(
                        sessionId,
                        mailboxId,
                        nowMs);
            });
    }
    if (parser.isSet(labTextMsOption)) {
        auto textAttempt = std::make_shared<std::function<void(int)>>();
        *textAttempt =
            [&ft2Link, applyLabRuntimeOverrides, labText, textAttempt](int attempt) mutable {
                applyLabRuntimeOverrides(QStringLiteral("pre-text"));
                quint16 const sessionId = ft2Link.activeSessionId();
                QVariantMap const session = sessionId == 0u
                    ? QVariantMap {}
                    : ft2Link.sessionInfo(sessionId);
                QString const state = session.value(QStringLiteral("stateName")).toString();
                if (sessionId == 0u || state != QStringLiteral("Connected")) {
                    qInfo().noquote()
                        << "[LAB] auto TEXT waiting"
                        << "attempt=" << attempt
                        << "session=" << sessionId
                        << "state=" << (state.isEmpty() ? QStringLiteral("<none>") : state);
                    if (attempt < 12) {
                        QTimer::singleShot(1500, &ft2Link, [textAttempt, attempt] {
                            (*textAttempt)(attempt + 1);
                        });
                    }
                    return;
                }
                ft2Link.setRadioTxArmed(true);
                bool const ok = ft2Link.transmitPreparedRadioTxAudio(
                    sessionId,
                    labText,
                    static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));
                QVariantMap const after = ft2Link.sessionInfo(sessionId);
                qInfo().noquote()
                    << "[LAB] auto TEXT requested"
                    << "ok=" << (ok ? 1 : 0)
                    << "session=" << sessionId
                    << "state=" << after.value(QStringLiteral("stateName")).toString()
                    << "profile=" << after.value(QStringLiteral("profileName")).toString()
                    << "text=" << labText
                    << "lastError=" << ft2Link.lastError();
            };
        QTimer::singleShot(labTextMs, &ft2Link, [textAttempt] {
            (*textAttempt)(0);
        });
    }
    if (parser.isSet(labQsyMsOption)) {
        scheduleLabConnectedSessionTx(
            labQsyMs,
            QStringLiteral("QSY"),
            [&ft2Link,
             &bridge,
             labQsyOffsetHz,
             labQsyState](quint16 sessionId, quint64 nowMs) {
                if (labQsyOffsetHz == 0) {
                    qInfo() << "[LAB] QSY invite rejected: zero offset";
                    return false;
                }
                qint64 const currentHz = qRound64(bridge.frequency());
                qint64 const proposedTargetHz = currentHz + labQsyOffsetHz;
                QString const tag = ft2Link.qsyFrequencyTag(proposedTargetHz);
                if (tag.isEmpty()) {
                    qInfo() << "[LAB] QSY invite rejected: empty frequency tag";
                    return false;
                }
                QVariantMap const plan = ft2Link.qsyPlanForText(tag, currentHz);
                qint64 const targetHz =
                    plan.value(QStringLiteral("dialFrequencyHz")).toLongLong();
                bool const allowed =
                    plan.value(QStringLiteral("allowed")).toBool();
                if (!plan.value(QStringLiteral("valid")).toBool()
                    || !allowed
                    || targetHz <= 0) {
                    qInfo().noquote()
                        << "[LAB] QSY invite rejected before TX"
                        << "session=" << sessionId
                        << "currentHz=" << currentHz
                        << "offsetHz=" << labQsyOffsetHz
                        << "targetHz=" << targetHz
                        << "allowed=" << (allowed ? 1 : 0)
                        << "plan=" << plan;
                    return false;
                }
                bool const ok = ft2Link.transmitPreparedRadioTxAudio(
                    sessionId,
                    tag,
                    nowMs);
                if (ok) {
                    labQsyState->pendingSessionId = sessionId;
                    labQsyState->pendingDialHz = targetHz;
                }
                qInfo().noquote()
                    << "[LAB] QSY invite requested"
                    << "ok=" << (ok ? 1 : 0)
                    << "session=" << sessionId
                    << "currentHz=" << currentHz
                    << "offsetHz=" << labQsyOffsetHz
                    << "targetHz=" << targetHz
                    << "tag=" << tag
                    << "lastError=" << ft2Link.lastError();
                return ok;
            });
    }
    if (parser.isSet(labMailMsOption)) {
        scheduleLabConnectedSessionTx(
            labMailMs,
            QStringLiteral("MAIL"),
            [&ft2Link, labMailSubject, labMailBody](quint16 sessionId, quint64 nowMs) {
                return ft2Link.transmitMailboxRadioTyped(
                    sessionId,
                    QString {},
                    labMailSubject,
                    labMailBody,
                    false,
                    false,
                    nowMs);
            });
    }
    if (parser.isSet(labFormMsOption)) {
        scheduleLabConnectedSessionTx(
            labFormMs,
            QStringLiteral("FORM"),
            [&ft2Link, labFormType, labFormMessage](quint16 sessionId, quint64 nowMs) {
                QVariantMap fields;
                fields.insert(QStringLiteral("message"), labFormMessage);
                return ft2Link.transmitFormRadio(
                    sessionId,
                    QString {},
                    labFormType,
                    fields,
                    nowMs);
            });
    }
    if (parser.isSet(labFileMsOption)) {
        scheduleLabConnectedSessionTx(
            labFileMs,
            QStringLiteral("FILE"),
            [&ft2Link, labFileName, labFileText](quint16 sessionId, quint64 nowMs) {
                return ft2Link.transmitFileRadio(
                    sessionId,
                    QString {},
                    labFileName,
                    labFileText,
                    nowMs);
            });
    }
    if (parser.isSet(labBulletinMsOption)) {
        scheduleLabConnectedSessionTx(
            labBulletinMs,
            QStringLiteral("BBS"),
            [&ft2Link,
             labBulletinGroup,
             labBulletinTitle,
             labBulletinBody](quint16 sessionId, quint64 nowMs) {
                return ft2Link.transmitBulletinRadio(
                    sessionId,
                    labBulletinGroup,
                    labBulletinTitle,
                    labBulletinBody,
                    nowMs);
            });
    }
    if (parser.isSet(labQuitMsOption)) {
        QTimer::singleShot(labQuitMs, &app, [&app] {
            qInfo() << "[LAB] quit requested";
            app.quit();
        });
    }
    app.setProperty("decodiumBridge", QVariant::fromValue<QObject*>(&bridge));
#ifdef Q_OS_WIN
    QObject::connect(&bridge, &DecodiumBridge::mainQmlReadyForNativeWindowing, &app,
                     [&app, appIcon] {
                         applyApplicationIconToTopLevelWindows(appIcon);
                         for (int delayMs : {100, 500, 1500, 3000, 7000}) {
                             QTimer::singleShot(delayMs, &app, [appIcon] {
                                 applyApplicationIconToTopLevelWindows(appIcon);
                             });
                         }
                     });
#endif
    DecodiumLogging::logStartupDiagnostics();
    L("bridge OK");

    // 1.0.364+ — MAM multi-stream nativo (FASE 1): hook di verifica env-gated.
    // Con DECODIUM_MAM_DUMP impostato, genera un WAV multi-stream FT8 di test e
    // lo scrive su disco. Gated da env var => zero impatto in produzione; utile
    // per l'analisi spettrale offline delle fasi 2-3.
    if (qEnvironmentVariableIsSet("DECODIUM_MAM_DUMP")) {
        bridge.mamDumpTestWav(QStringLiteral("C:/decodium-4.0/_mam_test.wav"),
                              {QStringLiteral("CQ TEST AA1AAA"),
                               QStringLiteral("BB2BBB AA1AAA -10"),
                               QStringLiteral("CC3CCC AA1AAA RR73")},
                              {600, 1200, 1800});
        L("MAM dump test WAV requested via DECODIUM_MAM_DUMP");
    }

    // Keep the bridge alive longer than the QML engine. During shutdown QML
    // bindings still reevaluate while root objects are being torn down.
    // If the context object dies first, QML sees bridge == null and floods the
    // terminal with TypeError messages on exit.
    bool const runningFromAppImage =
        qEnvironmentVariableIsSet("APPIMAGE")
        || qEnvironmentVariableIsSet("APPDIR")
        || QCoreApplication::applicationDirPath().startsWith(QStringLiteral("/tmp/.mount_"));
    QString stableAppImageQmlPath;
#if defined(Q_OS_LINUX)
    if (runningFromAppImage && !qEnvironmentVariableIsSet("DECODIUM_DISABLE_QML_CACHE")
        && !qEnvironmentVariableIsSet("QML_DISABLE_DISK_CACHE")) {
        QElapsedTimer snapshotTimer;
        snapshotTimer.start();
        QString const cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
        if (!cacheRoot.isEmpty()) {
            QString const source = QDir(QCoreApplication::applicationDirPath())
                                       .absoluteFilePath(QStringLiteral("qml"));
            QString const salt = QStringLiteral("appimage-qml-v1|%1|%2|%3")
                                     .arg(QStringLiteral(FORK_RELEASE_VERSION),
                                          QString::fromLatin1(qVersion()), QSysInfo::buildAbi());
            stableAppImageQmlPath = decodium::appimage_qml::prepare(
                source, QDir(cacheRoot).filePath(QStringLiteral("appimage-qml-snapshots")), salt);
        }
        if (stableAppImageQmlPath.isEmpty())
            L("AppImage QML snapshot unavailable; falling back to uncached mounted files");
        else
            L(("AppImage QML snapshot: " + stableAppImageQmlPath.toLocal8Bit()).constData());
        L(("AppImage QML snapshot preparation ms=" + QByteArray::number(snapshotTimer.elapsed())).constData());
    }
#endif

    // Keep QML disk cache enabled by default. Disabling it forces every launch
    // to recompile QML/JS and is expensive on older machines. AppImages use
    // it only with a verified content-addressed snapshot: their mount paths
    // change between runs, and stale bytecode has caused startup failures.
    if (qEnvironmentVariableIsSet("DECODIUM_DISABLE_QML_CACHE")) {
        qputenv("QML_DISABLE_DISK_CACHE", "1");
        L("QML disk cache disabled by DECODIUM_DISABLE_QML_CACHE");
    } else if (qEnvironmentVariableIsSet("QML_DISABLE_DISK_CACHE")) {
        L("QML disk cache disabled by environment");
    } else if (runningFromAppImage && stableAppImageQmlPath.isEmpty()) {
        qputenv("QML_DISABLE_DISK_CACHE", "1");
        L("QML disk cache disabled for AppImage runtime");
    } else {
        L("QML disk cache enabled");
    }
    logEnvVar("QML_DISABLE_DISK_CACHE");
    logEnvVar("QML_DISK_CACHE_PATH");
    L(("Qt CacheLocation: " + QStandardPaths::writableLocation(QStandardPaths::CacheLocation).toLocal8Bit()).constData());
    L(("Qt GenericCacheLocation: " + QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation).toLocal8Bit()).constData());
    L(("Qt AppDataLocation: " + QStandardPaths::writableLocation(QStandardPaths::AppDataLocation).toLocal8Bit()).constData());
    L(("Qt AppLocalDataLocation: " + QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation).toLocal8Bit()).constData());
    L(("Qt TempLocation: " + QStandardPaths::writableLocation(QStandardPaths::TempLocation).toLocal8Bit()).constData());

#if DECODIUM_HAS_SSTV && defined(Q_OS_LINUX)
    // The sharing lab exercises the application controller and actual secure
    // backend without a window. Finishing an HTTPS exchange while BootLoader
    // is asynchronously creating Main.qml can otherwise destroy Qt's QML
    // engine mid-load during this deliberately short-lived test process.
    if (labShareSession || labShareIdentity) {
        qInfo() << "[LAB][SHARE] running without QML window";
        const int result = app.exec();
        g_shuttingDown.store(true, std::memory_order_relaxed);
        return result;
    }
#endif
    DxCalendarCache dxCalendarCache;
    QQmlApplicationEngine engine;
    L("engine OK");
#if DECODIUM_HAS_SSTV
    engine.addImageProvider(QStringLiteral("decodium-sstv"),
                            new DecodiumSstvImageProvider(&bridge));
    // QQmlEngine owns both providers. The gallery provider's destructor
    // cancels responses and joins its bounded decode worker; the bridge keeps
    // only a QPointer and is constructed before/destroyed after this engine.
    auto* sstvThumbnailProvider
        = new decodium::sstv::SstvThumbnailProvider();
    bridge.setSstvThumbnailProvider(sstvThumbnailProvider);
    engine.addImageProvider(QStringLiteral("decodium-sstv-gallery"),
                            sstvThumbnailProvider);
#endif
    engine.setOutputWarningsToStandardError(true);  // show QML errors on stderr for debugging
    QStringList qmlWarningMessages;
    QObject::connect(&engine, &QQmlEngine::warnings, &app,
                     [&bridge, &qmlWarningMessages] (const QList<QQmlError>& warnings) {
        logQmlWarnings(warnings);
        for (auto const& w : warnings) {
            QString const warning = w.toString();
            qmlWarningMessages.push_back(warning);
            qWarning("QML WARNING: %s", qPrintable(warning));
            // Feed warnings to the in-app diagnostics system
            if (auto *diag = qobject_cast<DecodiumDiagnostics*>(bridge.diagnostics()))
                diag->addQmlWarning(warning);
        }
    });
    QString const mountedAppQmlPath = QCoreApplication::applicationDirPath() + QStringLiteral("/qml");
    QString const appQmlPath = stableAppImageQmlPath.isEmpty() ? mountedAppQmlPath : stableAppImageQmlPath;
    QString const bundledQtQmlPath = QDir(QCoreApplication::applicationDirPath())
        .absoluteFilePath(QStringLiteral("../Resources/qml"));
    engine.addImportPath(QLibraryInfo::path(QLibraryInfo::QmlImportsPath));
    if (appQmlPath != mountedAppQmlPath)
        engine.addImportPath(mountedAppQmlPath);
    engine.addImportPath(appQmlPath);
    if (QDir(bundledQtQmlPath).exists()) {
        engine.addImportPath(QDir(bundledQtQmlPath).canonicalPath());
    }
    {
        QStringList importPaths = engine.importPathList();
        auto promoteImportPath = [&importPaths](const QString& path) {
            QString normalized = path;
            if (QDir(path).exists()) {
                normalized = QDir(path).canonicalPath();
            }
            qsizetype index = importPaths.indexOf(normalized);
            if (index < 0 && normalized != path) {
                index = importPaths.indexOf(path);
            }
            if (index > 0) {
                importPaths.move(index, 0);
            }
        };
        promoteImportPath(appQmlPath);
        if (QDir(bundledQtQmlPath).exists()) {
            promoteImportPath(QDir(bundledQtQmlPath).canonicalPath());
        }
        engine.setImportPathList(importPaths);
    }
    for (const QString& importPath : engine.importPathList()) {
        L(("QML import path: " + importPath.toLocal8Bit()).constData());
    }

    engine.rootContext()->setContextProperty("bridge", &bridge);
    // PrimeSync uses the same signal for native and embedded decoders.
    auto* primeHistory = new prime_monitor::HistoryModel(&engine);
    engine.rootContext()->setContextProperty("primeHistoryModel", primeHistory->filtered());
    QObject::connect(&bridge, &DecodiumBridge::primeRecovery, primeHistory,
        [](const QString& utc, QString message, int snr, double dt, int hz, double quality, bool combined) {
            const int mode = message.startsWith(QStringLiteral("[FT2] ")) ? 2
                           : message.startsWith(QStringLiteral("[FT4] ")) ? 4 : 8;
            if (mode != 8) message.remove(0, 6);
            bool ok = false;
            const int slot = utc.toInt(&ok);
            if (ok) prime_monitor::session.record(slot, prime_monitor::Sync, message.trimmed().toStdString(),
                                                   snr, float(dt), hz, float(quality), 0, mode, combined);
        });
    auto* coolerStatus = new QQmlPropertyMap(&engine);
    coolerStatus->insert("uses", 0u);
    coolerStatus->insert("advanced", prime_profile::mode.load() == prime_profile::Advanced);
    coolerStatus->insert("enabled", prime_profile::option("PRIME_COOLING") != nullptr);
    auto switchAdvanced = [&bridge, coolerStatus, logDir](bool on) {
        if (on) {
            QDir().mkpath(logDir);
            bridge.setPrimeSyncEnabled(true);
        }
        prime_profile::mode.store(on ? prime_profile::Advanced : prime_profile::Standard);
        bridge.setSetting(QStringLiteral("PrimeAdvanced"), on);
        coolerStatus->insert("advanced", on);
        coolerStatus->insert("enabled", on);
    };
    QObject::connect(coolerStatus, &QQmlPropertyMap::valueChanged, coolerStatus,
        [switchAdvanced](const QString& key, const QVariant& value) {
            if (key == QStringLiteral("advanced")) switchAdvanced(value.toBool());
        });
    QObject::connect(&bridge, &DecodiumBridge::primeSyncEnabledChanged, coolerStatus, [&bridge, switchAdvanced] {
        if (!bridge.primeSyncEnabled() && prime_profile::mode.load() == prime_profile::Advanced)
            switchAdvanced(false);
    });
    auto publishPrime = [coolerStatus, primeHistory] {
        primeHistory->collect(prime_monitor::session);
        auto const stats = prime_monitor::session.snapshot();
        QVariantMap data;
        data["ft2Count"] = primeHistory->countForMode(2);
        data["ft4Count"] = primeHistory->countForMode(4);
        data["ft8Count"] = primeHistory->countForMode(8);
        data["visibleCount"] = stats.visible;
        data["base"] = stats.base;
        data["extra"] = stats.extra;
        data["frames"] = stats.frames;
        data["minimum"] = stats.minimum;
        data["mean"] = stats.visible ? double(stats.sum)/stats.visible : 0.;
        QVariantList rows;
        for(int i=0;i<prime_monitor::Count;++i) {
            auto const& m = prime_monitor::meters[i];
            QVariantMap row;
            row["tries"] = i==prime_monitor::Cooler ? qlonglong(decodium::ft8_coherent::coolerActivity()) : m.tries.load();
            row["actions"] = m.actions.load();
            auto const& diag=prime_monitor::diagnostic[i];
            row["stalled"]=diag.stalled.load();
            row["osd"]=diag.osd.load();
            row["support"]=diag.support.load();
            row["other"]=diag.other.load();
            row["extraTries"]=diag.extraTries.load();
            row["extraHits"]=diag.extraHits.load();
            row["added"] = m.added.load();
            row["uniqueCount"] = stats.attributed[i];
            row["ms"] = m.cpu.load()/1000.;
            rows.append(row);
        }
        data["rows"] = rows;
        if (coolerStatus->value("monitor").toMap() != data)
            coolerStatus->insert("monitor",data);
    };
    publishPrime();
    auto* primePoll = new QTimer(coolerStatus);
    QObject::connect(primePoll,&QTimer::timeout,coolerStatus,publishPrime);
    primePoll->start(1000);
    engine.rootContext()->setContextProperty("primeCoolerStatus", coolerStatus);
    {
        auto* poll = new QTimer(coolerStatus);
        QObject::connect(poll, &QTimer::timeout, coolerStatus, [coolerStatus, last=0u]() mutable {
            unsigned const count = decodium::ft8_coherent::coolerActivity();
            if (count != last) {
                last = count;
                coolerStatus->insert("uses", count);
            }
        });
        poll->start(200);
    }
    engine.rootContext()->setContextProperty("sotaTracker", &sotaTracker);
    engine.rootContext()->setContextProperty("dxCalendarCache", &dxCalendarCache);
    engine.rootContext()->setContextProperty("appEngine", &bridge);
    engine.rootContext()->setContextProperty("ft2Link", &ft2Link);
#if DECODIUM_HAS_RTTY
    {
        // Le impostazioni RTTY usano le stesse chiavi del progetto originale,
        // cosi' chi viene da DecoRTTY ritrova la propria configurazione.
        QSettings rttySettings {QSettings::IniFormat, QSettings::UserScope,
                                QStringLiteral("Decodium"), QStringLiteral("Decodium")};
        // La radio di RTTY e' quella di Decodium: frequenza, modo e PTT
        // arrivano dal CAT dell'applicazione attraverso questi ganci, come
        // gia' fa DecoPort. Il trasporto di rete del progetto originale —
        // VITA-49 verso un FlexRadio, il gateway per una FT-991A altrove —
        // e' stato tolto: cercava in rete una radio che qui sta su una porta
        // seriale, e non poteva che non trovarla.
        decortty::link::DecodiumLink::Ganci ganci;
        ganci.connesso           = [&bridge] { return bridge.catConnected (); };
        ganci.nomeRadio          = [&bridge] { return bridge.catRigName (); };
        ganci.frequenzaHz        = [&bridge] { return bridge.frequency (); };
        ganci.modo               = [&bridge] { return bridge.catMode (); };
        // Report ownership of this RTTY audio session, not another mode's
        // transmission or invented CAT feedback for a radio without CAT.
        ganci.inTrasmissione     = [&bridge] {
            return bridge.rttyTxActive ();
        };
        // The shared output excludes simultaneous local/DecoPort producers.
        // CAT is optional for local audio/AFSK (VOX or manual PTT). Readiness
        // still checks the audio device and excludes competing transmitters.
        ganci.puoTrasmettere     = [&bridge] {
            return bridge.rttyCanTransmit ();
        };
        ganci.impostaPtt         = [&bridge] (bool on) { bridge.rttyAlzaPtt (on); };
        ganci.mandaAudioTx       = [&bridge] (QVector<short> const& c) {
            bridge.rttyMandaAudioTx (c);
        };
        ganci.impostaFrequenzaHz = [&bridge] (double hz) { bridge.setFrequency (hz); };
        // Questo e' un modo della RADIO, non dell'applicazione. setMode()
        // accetta RTTY/FT8/FT4 ecc. e scarta correttamente DATA-U come modo
        // applicativo; usarlo qui faceva quindi apparire "Set radio" riuscito
        // senza mandare alcun comando CAT all'apparato.
        ganci.impostaModo        = [&bridge] (QString const& m) {
            bridge.impostaModoRadioRtty (m);
        };
        rttyHost.impostaGanciRadio (std::move (ganci));

        rttyHost.avvia (rttySettings);
        QObject::connect (&bridge, &DecodiumBridge::rttyModeLeaving,
                          &rttyHost, [&rttyHost] {
            rttyHost.motore().stopAutoCq();
            rttyHost.motore().stopTransmit(true);
        });

        // Il sottosistema originale aveva un secondo profilo stazione e una
        // seconda lingua. Dentro Decodium non devono esistere due verita': le
        // macro RTTY prendono nominativo, nome/etichetta e QTH dal profilo
        // generale e si aggiornano immediatamente quando quel profilo cambia.
        auto sincronizzaProfiloRtty = [&bridge, &rttyHost] {
            rttyHost.macro ().setStationProfile (bridge.callsign (),
                                                  bridge.stationName (),
                                                  bridge.stationQth ());
        };
        sincronizzaProfiloRtty ();
        QObject::connect (&bridge, &DecodiumBridge::callsignChanged,
                          &rttyHost, sincronizzaProfiloRtty);
        QObject::connect (&bridge, &DecodiumBridge::stationNameChanged,
                          &rttyHost, sincronizzaProfiloRtty);
        QObject::connect (&bridge, &DecodiumBridge::stationQthChanged,
                          &rttyHost, sincronizzaProfiloRtty);

        // Anche RTTY parte nella lingua scelta per Decodium. Il selettore
        // globale richiede il riavvio dell'applicazione, quindi questa lettura
        // iniziale mantiene entrambe le interfacce coerenti per tutta la
        // sessione senza conservare una preferenza RTTY concorrente.
        rttyHost.lingua ().attachEngine (&engine);
        rttyHost.lingua ().setCurrent (
            bridge.getSetting (QStringLiteral ("UILanguage"),
                               QStringLiteral ("en")).toString ());

        // L'audio: quello che la radio ascolta, gia' a 12 kHz, dallo stesso
        // rubinetto di DecoPort. L'host lo porta a 24 kHz per il motore RTTY.
        QObject::connect (&bridge, &DecodiumBridge::campioniRxRtty,
                          &rttyHost, [&rttyHost] (QVector<short> const& campioni) {
            std::vector<float> f (static_cast<size_t> (campioni.size ()));
            for (int i = 0; i < campioni.size (); ++i)
                f[static_cast<size_t> (i)] = campioni[i] / 32768.0f;
            rttyHost.consegnaAudio (f, campioni.size ());
        });
        // Le righe RTTY complete entrano nella lista dei decodificati come
        // le altre: cosi' finiscono nella cronologia e nell'archivio. Il
        // testo continua a scorrere carattere per carattere nella finestra
        // dedicata, che e' il modo naturale di leggere un flusso.
        QObject::connect (&rttyHost, &decortty::DecoRttyHost::rigaDecodificata,
                          &bridge, &DecodiumBridge::aggiungiRigaRtty);
        rttyHost.esponiAlQml (*engine.rootContext(),
                              QStringLiteral (FORK_RELEASE_VERSION));
        L("DecoRTTY: sottosistema RTTY avviato");
    }
#endif
    {
        // JTTY: frequenze RX/TX, nominativi e log sono quelli dell'applicazione;
        // PTT e audio passano dall'uscita dei modi da tastiera, la stessa di
        // RTTY (e' il modo attivo a decidere chi la usa).
        static QSettings jttySettings {QSettings::IniFormat, QSettings::UserScope,
                                       QStringLiteral ("Decodium"), QStringLiteral ("Decodium")};
        decodium::jtty::JttyController::Hooks h;
        h.rxFrequency    = [&bridge] { return bridge.rxFrequency (); };
        h.txFrequency    = [&bridge] { return bridge.txFrequency (); };
        h.setRxFrequency = [&bridge] (int hz) { bridge.setRxFrequency (hz); };
        h.myCall         = [&bridge] { return bridge.callsign (); };
        h.myGrid         = [&bridge] { return bridge.grid (); };
        h.hisCall        = [&bridge] { return bridge.dxCall (); };
        h.setHisCall     = [&bridge] (QString const& c) { bridge.setDxCall (c); };
        h.monitoring     = [&bridge] { return bridge.monitoring (); };
        h.canTransmit    = [&bridge] { return bridge.rttyCanTransmit (); };
        h.keyPtt         = [&bridge] (bool on) { bridge.rttyAlzaPtt (on); };
        h.txActive       = [&bridge] { return bridge.rttyTxActive (); };
        h.sendAudio      = [&bridge] (QVector<short> const& c) { bridge.rttyMandaAudioTx (c); };
        // Il cursore di uscita di Decodium: 0..450 = 0..45 dB di attenuazione.
        h.txAmplitude    = [&bridge] {
            double const att = qBound (0.0, bridge.txOutputLevel () / 10.0, 45.0);
            return 0.9 * std::pow (10.0, -att / 20.0);
        };
        h.decodedLine    = [&bridge] (QString const& t, double f, QDateTime const& w) {
            bridge.aggiungiRigaJtty (t, f, w);
        };
        h.allTxt         = [&bridge] (bool tx, int f, QString const& t, QDateTime const& w) {
            bridge.appendJttyAllTxt (tx, f, t, w);
        };
        h.logQso         = [&bridge] (QString const& call, QString const& sent, QString const& rcvd) {
            bridge.registraQsoRtty (call, sent, rcvd, QString {}, QString {}, QString {});
        };
        h.log            = [] (QString const& s) { qInfo ().noquote () << s; };
        jtty.setHooks (std::move (h));
        jtty.load (jttySettings);
        QObject::connect (&bridge, &DecodiumBridge::campioniRxJtty,
                          &jtty, &decodium::jtty::JttyController::feedAudio);
        QObject::connect (&bridge, &DecodiumBridge::jttyModeLeaving,
                          &jtty, &decodium::jtty::JttyController::leave);
        QObject::connect (&bridge, &DecodiumBridge::jttyAbortRequested,
                          &jtty, &decodium::jtty::JttyController::abort);
        // The six generic TX buttons contain useful manually composed text,
        // but their usual route builds FT/JT waveforms. JTTY must instead
        // pack its own frames and own the shared PTT/audio lifecycle.
        QObject::connect (&bridge, &DecodiumBridge::jttyPanelTransmitRequested,
                          &jtty, [&bridge, &jtty] (QString const& text) {
            if (!jtty.active ()) {
                bridge.reportJttyPanelTransmitResult (
                    false, text, QStringLiteral ("JTTY is no longer the active mode."));
                return;
            }
            if (jtty.send (text)) {
                bridge.reportJttyPanelTransmitResult (true, text);
            } else {
                bridge.reportJttyPanelTransmitResult (false, text, jtty.lastError ());
            }
        });
        // Monitor spento e riacceso: l'audio riprende dopo un buco di durata
        // ignota, e il ricevitore riparte da zero invece di sbagliare gli orari.
        QObject::connect (&bridge, &DecodiumBridge::monitoringChanged, &jtty, [&bridge, &jtty] {
            if (bridge.monitoring ())
                jtty.restartReceiver ();
        });
        QObject::connect (&bridge, &DecodiumBridge::modeChanged, &jtty, [&bridge, &jtty] {
            jtty.setActive (bridge.mode () == QStringLiteral ("JTTY"));
        });
        jtty.setActive (bridge.mode () == QStringLiteral ("JTTY"));
        engine.rootContext ()->setContextProperty ("jtty", &jtty);
        L("JTTY: controller avviato");
    }
    {
        // CW: nominativi e macro sono quelli dell'applicazione; il testo parte
        // come audio (sidetone) dal percorso TX di Decodium, locale o verso
        // la radio remota, oppure da un manipolatore seriale / WinKeyer.
        static QSettings cwSettings {QSettings::IniFormat, QSettings::UserScope,
                                     QStringLiteral ("Decodium"), QStringLiteral ("Decodium")};
        decodium::cw::CwController::Hooks h;
        h.frequency = [&bridge] { return bridge.frequency (); };
        h.tuneFrequency = [&bridge] (double hz) { return bridge.cwTuneFrequency (hz); };
        h.myCall      = [&bridge] { return bridge.callsign (); };
        h.hisCall     = [&bridge] { return bridge.dxCall (); };
        h.canTransmit = [&bridge] { return bridge.cwCanTransmit (); };
        // A separate physical keyer can work without a CAT connection.
        // Never translate a held key into PTT, a text message or DATA-U.
        h.straightKeySupported = [&bridge] {
            return bridge.mode() == QStringLiteral("CW") && !bridge.decoPortUseRemote()
                && !bridge.transmitting() && !bridge.tuning() && !bridge.ssbTxActive()
                && !bridge.rttyTxActive() && !bridge.sstvTxActive();
        };
        h.straightKeyMonitor = [&bridge] (bool down, int hz) {
            // A standalone zero-delay edge controls only the local monitor.
            bridge.playCwMonitor({{0, down}}, hz);
        };
        h.remoteRadio = [&bridge] { return bridge.decoPortUseRemote (); };
        h.remoteKeySupported = [&bridge] { return bridge.cwRemoteKeySupported (); };
        h.rigKeyerAvailable = [&bridge] { return bridge.cwRigKeyerAvailable (); };
        h.serialPortReservation = [&bridge] (QString const& port) {
            return bridge.cwSerialKeyerPortReservation(port);
        };
        h.sendRigMorse = [&bridge] (QString const& t, int wpm) { return bridge.cwSendRigMorse (t, wpm); };
        h.sendRigMorseAsync = [&bridge] (QString const& t, int wpm,
                                         decodium::cw::CwController::Hooks::MorseCompletion done) {
            auto* cat = bridge.hamlibCat();
            return bridge.cwRigKeyerAvailable() && cat && cat->sendRigMorse(t, wpm, std::move(done));
        };
        h.rigMorseTextLimit = [&bridge] {
            auto* cat = bridge.hamlibCat();
            return cat ? cat->rigMorseTextLimit() : 0;
        };
        h.usesIcomMorseJoins = [&bridge] {
            auto* cat = bridge.hamlibCat();
            return cat && cat->usesIcomMorseJoins();
        };
        // Native CAT CW owns its own break-in/PTT timing. Keeping CAT PTT
        // high here would turn every word gap into a continuous carrier,
        // unlike the 1.17.02 DecoDXLog path.
        h.rigCwRequiresExplicitPtt = [] { return false; };
        h.stopRigMorse = [&bridge] { bridge.cwStopRigMorse (); };
        h.rigPtt       = [&bridge] (bool on) { bridge.cwRigPtt (on); };
        h.sendKey = [&bridge] (QVector<decodium::cw::KeyEvent> const& events, int toneHz) {
            QVector<CwKeyEvent> out;
            out.reserve (events.size ());
            for (auto const& e : events)
                out.append ({e.deltaMs, e.down});
            return bridge.cwRemoteSendKey (out, toneHz);
        };
        h.remotePtt = [&bridge] (bool on) { bridge.cwRemotePtt (on); };
        h.remoteLeadMs = [&bridge] { return bridge.cwRemoteLeadMs (); };
        h.sendAudio   = [&bridge] (QString const& t, int wpm) { return bridge.cwSendAudio (t, wpm); };
        h.abortAudio  = [&bridge] { bridge.cwAbortAudio (); };
        cwModule.setHooks (std::move (h));
        QObject::connect(&app, &QCoreApplication::aboutToQuit,
                         &cwModule, &decodium::cw::CwController::endStraightKey);
        // Niente avvio automatico: il modulo parte quando l'operatore apre la finestra CW.
        cwModule.deferStart (&cwSettings);
        QObject::connect (&bridge, &DecodiumBridge::rxFrequencyChanged,
                          &cwModule, &decodium::cw::CwController::clearAutoDecoderTone);
        QObject::connect (&bridge, &DecodiumBridge::catModeChanged,
                          &cwModule, &decodium::cw::CwController::invalidateTuningSignal);
        QObject::connect (&bridge, &DecodiumBridge::catConnectedChanged,
                          &cwModule, &decodium::cw::CwController::invalidateTuningSignal);
        // Il CAT puo' connettersi dopo l'avvio del modulo CW. In quel caso
        // effectiveBackend()/canSend() devono essere rivalutati, altrimenti
        // la finestra resta sul messaggio iniziale "keyer non aperto".
        QObject::connect (&bridge, &DecodiumBridge::catModeChanged,
                          &cwModule, &decodium::cw::CwController::refreshTransmitState);
        QObject::connect (&bridge, &DecodiumBridge::catConnectedChanged,
                          &cwModule, &decodium::cw::CwController::refreshTransmitState);
        QObject::connect (&bridge, &DecodiumBridge::modeChanged,
                          &cwModule, &decodium::cw::CwController::refreshTransmitState);
        QObject::connect (&bridge, &DecodiumBridge::decoPortUseRemoteChanged,
                          &cwModule, &decodium::cw::CwController::refreshTransmitState);
        QObject::connect (&bridge, &DecodiumBridge::catBackendChanged,
                          &cwModule, &decodium::cw::CwController::refreshTransmitState);
        // The CAT configuration is loaded before CW, but can be edited while
        // the CW window is open.  Revalidate the local keyer immediately so a
        // newly selected CAT/PTT COM port is never opened by both subsystems.
        if (auto* hamlibCat = bridge.hamlibCat ()) {
            QObject::connect (hamlibCat, &DecodiumTransceiverManager::serialPortChanged,
                              &cwModule, &decodium::cw::CwController::refreshKeyerSetup);
            QObject::connect (hamlibCat, &DecodiumTransceiverManager::portTypeChanged,
                              &cwModule, &decodium::cw::CwController::refreshKeyerSetup);
            QObject::connect (hamlibCat, &DecodiumTransceiverManager::pttMethodChanged,
                              &cwModule, &decodium::cw::CwController::refreshKeyerSetup);
            QObject::connect (hamlibCat, &DecodiumTransceiverManager::pttPortChanged,
                              &cwModule, &decodium::cw::CwController::refreshKeyerSetup);
        }
        QObject::connect (&bridge, &DecodiumBridge::transmittingChanged,
                          &cwModule, &decodium::cw::CwController::refreshTransmitState);
        QObject::connect (&bridge, &DecodiumBridge::tuningChanged,
                          &cwModule, &decodium::cw::CwController::refreshTransmitState);
        // L'audio della radio, gia' a 12 kHz, dallo stesso rubinetto di RTTY e
        // JTTY: vale anche con la radio remota.
        QObject::connect (&bridge, &DecodiumBridge::campioniRxCw,
                          &cwModule, [&bridge, &cwModule] (QVector<short> const& campioni) {
            if (cwModule.started () && bridge.cwInAscolto())
                cwModule.feedRxAudio (campioni, 12000);
        });
        QObject::connect (&packetModule, &decodium::packet::PacketController::activeChanged,
                          &bridge, [&bridge, &packetModule] {
            bridge.setProperty("packetRxActive", packetModule.active());
        });
        QObject::connect (&bridge, &DecodiumBridge::campioniRxCw,
                          &packetModule, [&packetModule] (QVector<short> const& samples) {
            packetModule.feed(samples, 12000);
        });
        QObject::connect (&bridge, &DecodiumBridge::campioniRxCw,
                          &multiCwModule, [&bridge, &multiCwModule] (QVector<short> const& samples) {
            if (bridge.cwInAscolto()) multiCwModule.feed(samples, 12000);
        });
        engine.rootContext()->setContextProperty("packetModule", &packetModule);
        engine.rootContext()->setContextProperty("multiCwModule", &multiCwModule);
        // Cambiando la banda il decodificatore dimentica quello che ha letto:
        // il testo di un'altra banda non e' il seguito del nuovo.
        QObject::connect (&bridge, &DecodiumBridge::frequencyChanged,
                          &cwModule, [&bridge, &cwModule, &multiCwModule, last = bridge.frequency ()] () mutable {
            cwModule.dialFrequencyChanged (bridge.frequency ());
            if (std::abs (bridge.frequency () - last) > 100000.0) {
                last = bridge.frequency ();
                cwModule.releaseDecoderToneHold ();
                cwModule.clearDecoder ();
                if (multiCwModule.active()) multiCwModule.clear();
            }
        });
        QObject::connect (&bridge, &DecodiumBridge::cwModeLeaving,
                          &cwModule, &decodium::cw::CwController::suspend);
        engine.rootContext ()->setContextProperty ("cwModule", &cwModule);
        L("CW: modulo avviato");
        decodium::ssb::SsbController::Hooks voice;
        voice.begin=[&bridge]{return bridge.ssbBegin();};
        voice.end=[&bridge]{bridge.ssbStop();};
        voice.valid=[&bridge]{return bridge.ssbTxActive() && bridge.ssbValid();};
        voice.send=[&bridge](const QVector<short>& samples){bridge.ssbSend(samples);};
        voice.leadMs=[&bridge]{return bridge.decoPortUseRemote() ? bridge.cwRemoteLeadMs() : 150;};
        ssbModule.setHooks(std::move(voice));
        QObject::connect(&bridge,&DecodiumBridge::ssbStateChanged,&ssbModule,[&]{if(!bridge.ssbTxActive())ssbModule.stop();});
        QObject::connect(&app,&QCoreApplication::aboutToQuit,&ssbModule,&decodium::ssb::SsbController::stop);
        engine.rootContext()->setContextProperty("ssbModule",&ssbModule);
        // Voice keyer: otto messaggi preregistrati sullo stesso percorso TX della finestra SSB.
        // Pacchetti opzionali (voce, riconoscimento, assistente): ciascuno si installa o si rimuove a parte.
        static decodium::voicekeyer::PackManager packs(
            QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/voicepack"));
        static decodium::voicekeyer::VoiceKeyer voiceKeyer(
            QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/voicekeyer"),
            &packs);
        decodium::voicekeyer::VoiceKeyer::Hooks keyerHooks;
        keyerHooks.begin=[&bridge]{return bridge.ssbBegin();};
        keyerHooks.end=[&bridge]{bridge.ssbStop();};
        keyerHooks.valid=[&bridge]{return bridge.ssbTxActive() && bridge.ssbValid();};
        keyerHooks.send=[&bridge](const QVector<short>& samples){bridge.ssbSend(samples);};
        keyerHooks.leadMs=[&bridge]{return bridge.decoPortUseRemote() ? bridge.cwRemoteLeadMs() : 150;};
        voiceKeyer.setHooks(std::move(keyerHooks));
        QObject::connect(&app,&QCoreApplication::aboutToQuit,&voiceKeyer,&decodium::voicekeyer::VoiceKeyer::stop);
        engine.rootContext()->setContextProperty("voiceKeyer",&voiceKeyer);
        decodium::freedv::FreeDvRadeController::Hooks radeHooks;
        radeHooks.begin = [&bridge, &ssbModule] {
            if (ssbModule.transmitting() || voiceKeyer.playing()) return false;
            return bridge.ssbBegin();
        };
        radeHooks.end = [&bridge] { bridge.ssbStop(); };
        radeHooks.valid = [&bridge] { return bridge.ssbTxActive() && bridge.ssbValid(); };
        radeHooks.send = [&bridge](const QVector<short>& samples) { bridge.ssbSend(samples); };
        radeHooks.leadMs = [&bridge] {
            return bridge.decoPortUseRemote() ? bridge.cwRemoteLeadMs() : 150;
        };
        freeDvRade.setHooks(std::move(radeHooks));
        QObject::connect(&bridge, &DecodiumBridge::ssbRadeRxAudioReady,
                         &freeDvRade, &decodium::freedv::FreeDvRadeController::feedReceivedAudio,
                         Qt::QueuedConnection);
        QObject::connect(&freeDvRade, &decodium::freedv::FreeDvRadeController::changed,
                         &bridge, [&bridge, &freeDvRade] {
            bridge.setSsbRadeRxActive(freeDvRade.receiving());
        });
        QObject::connect(&bridge, &DecodiumBridge::modeChanged, &freeDvRade,
                         [&bridge, &freeDvRade] {
            if (bridge.mode() != QStringLiteral("SSB")) {
                freeDvRade.stopTransmit();
                freeDvRade.stopReceive();
            }
        });
        QObject::connect(&bridge, &DecodiumBridge::ssbStateChanged, &freeDvRade,
                         [&bridge, &freeDvRade] {
            if (freeDvRade.transmitting() && !bridge.ssbValid())
                freeDvRade.stopTransmit();
        });
        QObject::connect(&app, &QCoreApplication::aboutToQuit, &freeDvRade,
                         [&freeDvRade] {
            freeDvRade.stopTransmit();
            freeDvRade.stopReceive();
        });
        engine.rootContext()->setContextProperty("freeDvRade", &freeDvRade);
        // Riconoscimento vocale locale (whisper.cpp), stesso pacchetto vocale.
        static decodium::voicekeyer::SpeechToText speech(&packs);
        engine.rootContext()->setContextProperty("speech",&speech);
        // Assistente: chat in testo con il modello locale del pacchetto Assistente.
        static decodium::voicekeyer::AssistantChat assistant(&packs);
        engine.rootContext()->setContextProperty("assistant",&assistant);
        engine.rootContext()->setContextProperty("packs",&packs);
    }
    {
        // Rotore: nominativo e locatore sono quelli di Decodium; ogni stazione
        // sentita finisce sulla mappa con la sua rotta.
        static QSettings rotorSettings {QSettings::IniFormat, QSettings::UserScope,
                                        QStringLiteral ("Decodium"), QStringLiteral ("Decodium")};
        auto syncStation = [&bridge, &rotorModule] {
            rotorModule.setStation (bridge.callsign (), bridge.grid ());
        };
        QObject::connect (&bridge, &DecodiumBridge::callsignChanged, &rotorModule, syncStation);
        QObject::connect (&bridge, &DecodiumBridge::gridChanged, &rotorModule, syncStation);
        QObject::connect (&bridge, &DecodiumBridge::dxCallChanged, &rotorModule, [&bridge, &rotorModule] {
            rotorModule.setWorkingCall (bridge.dxCall ());
        });
        QObject::connect (&bridge, &DecodiumBridge::rotorDecodeHeard, &rotorModule,
                          [&bridge, &rotorModule] (QString const& message, int snr, bool hasSnr, QString const& mode) {
            rotorModule.noteDecode (message, snr, hasSnr, mode, static_cast<qint64> (bridge.frequency ()));
        });
        syncStation ();
        rotorModule.start (&rotorSettings);
        engine.rootContext ()->setContextProperty ("rotor", &rotorModule);
        L("Rotore: modulo avviato");
    }
    // IU8LMC: aggiornamento automatico con avviso e conferma. Il checker
    // storico (DecodiumBridge::checkForUpdates) e' spento dalla 1.0.62 e non ha
    // mai avvisato nessuno: e' il motivo per cui i tester restano su release
    // vecchissime e segnalano bug gia' corretti.
    static DecodiumUpdater updater;
    engine.rootContext()->setContextProperty("updater", &updater);
    // Icona nel tray: chiudere la finestra non ferma Decodium, e una nuova
    // versione arriva anche come notifica di sistema.
    updater.startPeriodicCheck();
    static DecodiumTray tray;
    engine.rootContext()->setContextProperty("tray", &tray);
    // Con l'icona nel tray la finestra puo' essere nascosta senza chiudere l'app:
    // senza questo Qt uscirebbe appena non c'e' piu' nessuna finestra visibile.
    // L'uscita vera passa dal menu del tray (chiude e spegne in ordine).
    if (tray.available())
        app.setQuitOnLastWindowClosed(false);
    // Notizie DX da hamhub.cloud (sola lettura, cache locale).
    static DecodiumNews news;
    engine.rootContext()->setContextProperty("news", &news);
    if (auto* map = qobject_cast<MapIntelligenceService*>(bridge.mapIntelligenceService())) {
        QObject::connect(map, &MapIntelligenceService::offlineModeChanged, &news, [map]() {
            news.setOfflineMode(map->offlineMode());
        });
        news.setOfflineMode(map->offlineMode());
    }
    QObject::connect(&updater, &DecodiumUpdater::updateFound, &tray,
                     [](const QString& version) {
        tray.notify(QObject::tr("Decodium: nuova versione %1").arg(version),
                    QObject::tr("Apri Decodium per aggiornare. Le note sono nella finestra di aggiornamento."));
    });
    if (auto* map = qobject_cast<MapIntelligenceService*>(bridge.mapIntelligenceService())) {
        DecodiumUpdater* updaterPtr = &updater;
        QObject::connect(map, &MapIntelligenceService::offlineModeChanged,
                         updaterPtr, [updaterPtr, map]() {
            updaterPtr->setOfflineMode(map->offlineMode());
        });
        updater.setOfflineMode(map->offlineMode());
    }
    // IU8LMC: segnalazione problemi al forum community.ft2.it (sostituisce GitHub).
    static DecodiumCommunityReport community;
    engine.rootContext()->setContextProperty("community", &community);
    engine.rootContext()->setContextProperty(
        "decodiumMonoFontFamily",
        fixedFontFamily.isEmpty() ? QStringLiteral("monospace") : fixedFontFamily);
    L("QSG Live Map enabled by default; CPU WorldMapItem fallback remains available via LiveMapUseGpu=false");

    // Load BootLoader first so the process shows a real window before the
    // heavy QML tree is compiled. This also lets Windows users recover from
    // driver-specific Qt Quick stalls instead of waiting on a silent startup.
    QString bundledAppQmlPath = QDir(bundledQtQmlPath).absoluteFilePath(QStringLiteral("decodium"));
    if (!QFile::exists(QDir(bundledAppQmlPath).absoluteFilePath(QStringLiteral("BootLoader.qml")))) {
        bundledAppQmlPath = QDir(appQmlPath).absoluteFilePath(QStringLiteral("decodium"));
    }
    QDir const qmlDir {bundledAppQmlPath};

    QString qmlPath = qmlDir.absoluteFilePath(QStringLiteral("BootLoader.qml"));

    // Fallback to Main.qml if BootLoader doesn't exist (portable/dev builds)
    if (!QFile::exists(qmlPath)) {
        qmlPath = qmlDir.absoluteFilePath(QStringLiteral("Main.qml"));
    }

    if (!QFile::exists(qmlPath)) {
        L("QML file NOT FOUND");
        return -1;
    }
    L(("qmlPath=" + qmlPath.toLocal8Bit()).constData());
    auto logQmlFileInfo = [] (const QString& label, const QString& path) {
        QFileInfo const info(path);
        QByteArray line("QML file ");
        line += label.toLocal8Bit();
        line += ": exists=";
        line += info.exists() ? "1" : "0";
        line += " size=";
        line += QByteArray::number(info.exists() ? info.size() : -1);
        line += " path=";
        line += QDir::toNativeSeparators(path).toLocal8Bit();
        L(line.constData());
    };
    logQmlFileInfo(QStringLiteral("BootLoader"), qmlDir.absoluteFilePath(QStringLiteral("BootLoader.qml")));
    logQmlFileInfo(QStringLiteral("Main"), qmlDir.absoluteFilePath(QStringLiteral("Main.qml")));
    logQmlFileInfo(QStringLiteral("SettingsDialog"), qmlDir.absoluteFilePath(QStringLiteral("components/SettingsDialog.qml")));

    qmlRegisterType<WaterfallItem>("Decodium", 1, 0, "WaterfallItem");
    qmlRegisterType<DecodeSequenceCounter>("Decodium", 1, 0, "DecodeSequenceCounter");
    qmlRegisterType<PanadapterItem>("Decodium", 1, 0, "PanadapterItem");
    qmlRegisterType<WorldMapItem>("Decodium", 1, 0, "WorldMapItem");
    qmlRegisterType<WorldMapGpuItem>("Decodium", 1, 0, "WorldMapGpuItem");
    // Registra DecodiumDxCluster come tipo QML non-creabile (accessibile solo come proprietà di bridge)
    qmlRegisterUncreatableType<DecodiumDxCluster>("Decodium", 1, 0, "DecodiumDxCluster",
        "DecodiumDxCluster is created by DecodiumBridge");

    // Log any QML component creation failures
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreated, &app,
                     [](QObject *obj, const QUrl &url) {
        if (!obj) {
            qCritical("QML FAILED to create object from: %s", qPrintable(url.toString()));
        } else {
            qDebug("QML object created OK from: %s", qPrintable(url.toString()));
        }
    });

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // 1.0.180 — Apply pipeline cache to each QQuickWindow before scene graph init.
    // setGraphicsConfiguration is an instance method; objectCreated fires before
    // the scene graph starts, so this is the correct hook per Qt docs.
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreated, &app,
                     [&pipelineCacheFile, &pipelineCacheSaveFile](QObject *obj, const QUrl &) {
        if (auto *win = qobject_cast<QQuickWindow *>(obj)) {
            QQuickGraphicsConfiguration gc;
            gc.setAutomaticPipelineCache(false);
            gc.setPipelineCacheSaveFile(pipelineCacheSaveFile);
            bool const canLoadPipelineCache =
                decodium::graphics_cache::isUsableCacheFile(pipelineCacheFile);
            if (canLoadPipelineCache) {
                gc.setPipelineCacheLoadFile(pipelineCacheFile);
            }
            win->setGraphicsConfiguration(gc);
            qInfo() << "[UI] Transactional pipeline cache applied to window: load="
                    << pipelineCacheFile << "save=" << pipelineCacheSaveFile
                    << "seeded=" << canLoadPipelineCache;
        }
    });
#else
    qInfo() << "[UI] Pipeline cache skipped: Qt" << QT_VERSION_STR
            << "does not expose QQuickGraphicsConfiguration pipeline cache files";
#endif

    L("loading QML...");
    // Watchdog: log if QML loading takes too long (helps diagnose hangs)
    QElapsedTimer loadTimer;
    loadTimer.start();
    std::atomic_bool qmlLoadDone {false};
    std::mutex qmlLoadWatchdogMutex;
    std::condition_variable qmlLoadWatchdogCv;
    QByteArray const startupLogPath =
        (QStandardPaths::writableLocation(QStandardPaths::TempLocation)
         + QStringLiteral("/decodium-start.log")).toLocal8Bit();
    QByteArray const watchedQmlPath = qmlPath.toLocal8Bit();
    QByteArray slowQmlStartupFlagBytes;
#ifdef Q_OS_WIN
    slowQmlStartupFlagBytes = slowQmlStartupFlag.toLocal8Bit();
    QByteArray pendingReason("Windows graphics startup did not complete; backend=");
    pendingReason += activeWindowsGraphicsMode;
    writeWindowsGraphicsStartupFlag(graphicsStartupPendingFlag,
                                    activeWindowsGraphicsMode,
                                    pendingReason);
    L((QByteArray("Windows graphics startup marker written: backend=")
       + activeWindowsGraphicsMode
       + " path=" + graphicsStartupPendingFlag.toLocal8Bit()).constData());

    QByteArray const forcedFailureModes =
        qgetenv("DECODIUM_TEST_FAIL_GRAPHICS_BACKENDS").trimmed().toLower();
    if (!forcedFailureModes.isEmpty()
        && forcedFailureModes.split(',').contains(activeWindowsGraphicsMode)) {
        L((QByteArray("[GRAPHICS-TEST] simulating startup failure for backend=")
           + activeWindowsGraphicsMode).constData());
        ExitProcess(86);
    }
#endif
    std::thread qmlLoadWatchdog([&qmlLoadDone, &qmlLoadWatchdogMutex, &qmlLoadWatchdogCv,
                                  startupLogPath, watchedQmlPath,
                                  slowQmlStartupFlagBytes]() {
        std::unique_lock<std::mutex> lock(qmlLoadWatchdogMutex);
        for (int elapsedSeconds = 10; elapsedSeconds <= 900; elapsedSeconds += 10) {
            if (qmlLoadWatchdogCv.wait_for(lock, std::chrono::seconds(10),
                                           [&qmlLoadDone]() {
                                               return qmlLoadDone.load(std::memory_order_relaxed);
                                           })) {
                return;
            }

            QByteArray msg("QML LOAD WATCHDOG: engine.load(");
            msg += watchedQmlPath;
            msg += ") still running after ";
            msg += QByteArray::number(elapsedSeconds);
            msg += " s";
            writeStartupLogLine(startupLogPath, msg);

#ifdef Q_OS_WIN
            if (elapsedSeconds == 60 && !slowQmlStartupFlagBytes.isEmpty()) {
                QByteArray reason("QML load exceeded 60 seconds; use safe graphics on next launch");
                writeSlowQmlStartupFlag(slowQmlStartupFlagBytes, reason);
                QByteArray flagMsg("QML LOAD WATCHDOG: slow startup marker written: ");
                flagMsg += slowQmlStartupFlagBytes;
                writeStartupLogLine(startupLogPath, flagMsg);
            }
#endif
        }
    });

    engine.load(QUrl::fromLocalFile(qmlPath));
#ifdef Q_OS_WIN
    applyApplicationIconToTopLevelWindows(appIcon);
#endif

    {
        std::lock_guard<std::mutex> lock(qmlLoadWatchdogMutex);
        qmlLoadDone.store(true, std::memory_order_relaxed);
    }
    qmlLoadWatchdogCv.notify_all();
    if (qmlLoadWatchdog.joinable())
        qmlLoadWatchdog.join();
    L(("engine.load() returned in " + QByteArray::number(loadTimer.elapsed()) + " ms").constData());
    // Lab --lab-flex: si apre anche la finestra FlexRadio, cosi' la prova
    // passa dalla sua QML e un errore li' finisce nel registro.
    if (parser.isSet(testOption) && !parser.value(labFlexOption).trimmed().isEmpty()) {
        QTimer::singleShot(9000, &engine, []() {
            // La finestra principale arriva dal BootLoader: la si cerca fra le
            // finestre di primo livello.
            bool opened = false;
            for (QWindow* window : QGuiApplication::topLevelWindows()) {
                if (window->metaObject()->indexOfMethod("openFlexRadioWindow()") >= 0) {
                    opened = QMetaObject::invokeMethod(window, "openFlexRadioWindow");
                    // ...e il pannello dei controlli, per vederlo nelle prove.
                    QMetaObject::invokeMethod(window, "openFlexControlWindow");
                    QMetaObject::invokeMethod(window, "openDecometerWindow");
                    break;
                }
            }
            qInfo().noquote() << "[LAB] flex window open requested ok=" << opened;
        });
    }

#ifdef Q_OS_WIN
    if (loadTimer.elapsed() > 60000) {
        QByteArray reason("Last QML load took ");
        reason += QByteArray::number(loadTimer.elapsed());
        reason += " ms; use safe graphics on next launch";
        writeSlowQmlStartupFlag(slowQmlStartupFlag.toLocal8Bit(), reason);
        L(("Slow QML startup marker kept for next launch: "
           + slowQmlStartupFlag.toLocal8Bit()).constData());
    }
#endif


    if (engine.rootObjects().isEmpty()) {
        L("ERROR: rootObjects empty — QML failed to load. Check console for QML errors.");
        QString const startupLogPath = QDir {QStandardPaths::writableLocation(QStandardPaths::TempLocation)}
            .absoluteFilePath(QStringLiteral("decodium-start.log"));
        QString const details = qmlWarningMessages.isEmpty()
            ? QStringLiteral("No QML warning was reported before the root object failed.")
            : qmlWarningMessages.join(QStringLiteral("\n"));
        // Show a native error dialog so user knows what happened
        QMessageBox::critical(nullptr, QStringLiteral("Decodium — QML Error"),
            QStringLiteral("The user interface failed to load.\n\n"
                           "This is usually caused by a missing Qt plugin or a corrupted installation.\n\n"
                           "Try reinstalling Decodium or deleting the qmlcache folder in the install directory.\n\n"
                           "QML path: %1\n\n"
                           "Startup log: %2\n\n"
                           "QML details:\n%3").arg(qmlPath, startupLogPath, details));
        return -1;
    }
    logFirstQuickWindowGraphicsApi(engine, "after engine.load");
    QTimer::singleShot(0, &app, [&engine] {
        logFirstQuickWindowGraphicsApi(engine, "event loop start");
    });

    // 1.0.233 — DevOverlay (Sprint 2 Phase 7): connect frameSwapped a Bridge
    // per ring buffer frame time, ed espone il backend RHI corrente.
    // Lo slot recordFrameTimestamp short-circuita quando overlay e' off,
    // quindi overhead a riposo = costo di una virtual call + branch.
    // 1.0.236 fix: QueuedConnection invece di DirectConnection.
    // frameSwapped e' emesso dal RENDER thread mentre recordFrameTimestamp
    // scrive in m_frameTimeRing[] / m_perfFrameElapsed (non atomic) e legge
    // m_devOverlayActive: con DirectConnection si esegue sul render thread
    // -> race con il QTimer GUI thread che legge gli stessi membri.
    // Queued route i frame swap sul GUI thread (eventloop bridge), no race.
    // 1.0.249 fix: connettiamo frameSwapped a TUTTI i QQuickWindow trovati.
    // 1.0.248 ha mostrato totalFrameSamples=205 costante in ogni sessione ->
    // il signal scattava solo durante startup poi si fermava. Probabile che
    // firstQuickWindow ritornava un Window splash/temporaneo non quello del
    // root ApplicationWindow attivo per i waterfall paint.
    {
        QList<QQuickWindow*> windows;
        for (QObject* root : engine.rootObjects()) {
            if (auto* qw = qobject_cast<QQuickWindow*>(root)) windows.append(qw);
            for (QObject* child : root->findChildren<QObject*>()) {
                if (auto* qw = qobject_cast<QQuickWindow*>(child)) windows.append(qw);
            }
        }
        QString rhiName = QStringLiteral("unknown");
        for (QQuickWindow* qw : std::as_const(windows)) {
            // 1.0.250: connetto BOTH frameSwapped E afterRendering.
            // 1.0.249 mostrava totalFrameSamples=205 fisso anche con
            // connect all-windows: frameSwapped non scatta dopo init su
            // Qt 6.11 con RHI in alcune pipeline. afterRendering invece
            // emette piu' affidabilmente per ogni render pass.
            QObject::connect(qw, &QQuickWindow::frameSwapped,
                             &bridge, &DecodiumBridge::recordFrameTimestamp,
                             Qt::QueuedConnection);
            QObject::connect(qw, &QQuickWindow::afterRendering,
                             &bridge, &DecodiumBridge::recordFrameTimestamp,
                             Qt::QueuedConnection);
            if (rhiName == QStringLiteral("unknown") && qw->rendererInterface()) {
                rhiName = QString::fromLatin1(
                    qsgGraphicsApiName(qw->rendererInterface()->graphicsApi()));
            }
        }
        if (rhiName == QStringLiteral("unknown")) {
            QByteArray const env = qgetenv("QSG_RHI_BACKEND");
            if (!env.isEmpty()) rhiName = QString::fromLatin1(env);
        }
        bridge.setActiveRhiBackend(rhiName);
        L(("DevOverlay: frameSwapped wired su " + QByteArray::number(windows.size())
           + " QQuickWindow(s), RHI backend = "
           + rhiName.toLocal8Bit()).constData());
    }
#ifdef Q_OS_WIN
    // Piano "Lite", Fase 1: CPU del thread GUI e del processo, ogni 10 s, nel
    // log diagnostico come [GUIMETRIC]. Opt-in con DECODIUM_GUI_METRICS=1:
    // a riposo costa un controllo dell'ambiente all'avvio e nient'altro. Non
    // si misura l'FPS da frameSwapped perche' con RHI on-demand non e'
    // affidabile (vedi DevOverlay, 1.0.252); la CPU del thread GUI si'.
    if (qEnvironmentVariableIntValue("DECODIUM_GUI_METRICS") > 0) {
        struct GuiMetricState {
            quint64 guiTicks = 0;
            quint64 procTicks = 0;
            qint64 wallMs = 0;
            QElapsedTimer wall;
        };
        auto state = std::make_shared<GuiMetricState>();
        auto const toTicks = [](FILETIME const& kernel, FILETIME const& user) {
            return ((quint64(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime)
                 + ((quint64(user.dwHighDateTime) << 32) | user.dwLowDateTime);
        };
        auto const sample = [toTicks](quint64& gui, quint64& proc) {
            FILETIME creation {}, exitTime {}, kernel {}, user {};
            gui = GetThreadTimes(GetCurrentThread(), &creation, &exitTime, &kernel, &user)
                ? toTicks(kernel, user) : 0;
            proc = GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user)
                ? toTicks(kernel, user) : 0;
        };
        sample(state->guiTicks, state->procTicks);
        state->wall.start();
        auto* metricTimer = new QTimer(&app);
        metricTimer->setInterval(10000);
        QObject::connect(metricTimer, &QTimer::timeout, &app, [state, sample] {
            quint64 gui = 0, proc = 0;
            sample(gui, proc);
            qint64 const wallMs = state->wall.restart();
            if (wallMs <= 0) return;
            // 1 tick = 100 ns; percentuali di UN core (il processo puo' superare 100).
            double const wallTicks = double(wallMs) * 10000.0;
            qInfo().noquote()
                << "[GUIMETRIC] gui_thread_cpu_pct="
                << QString::number(double(gui - state->guiTicks) * 100.0 / wallTicks, 'f', 1)
                << "process_cpu_pct="
                << QString::number(double(proc - state->procTicks) * 100.0 / wallTicks, 'f', 1)
                << "window_ms=" << wallMs;
            state->guiTicks = gui;
            state->procTicks = proc;
        });
        metricTimer->start();
        L("GUI metrics: [GUIMETRIC] ogni 10 s (DECODIUM_GUI_METRICS=1)");
    }
#endif
#ifdef Q_OS_WIN
    QTimer::singleShot(8000, &app, [graphicsStartupPendingFlag,
                                    graphicsRuntimeCrashFlag,
                                    slowQmlStartupFlag,
                                    activeWindowsGraphicsMode,
                                    graphicsRecoveryFromPendingMarker,
                                    graphicsRecoveryFromRuntimeCrash,
                                    persistentD3d11FallbackUsable,
                                    automaticSafeGraphics,
                                    automaticD3d11Fallback] {
        if (QFile::exists(graphicsStartupPendingFlag)) {
            if (g_windowsD3d12DeviceFailed.load(std::memory_order_relaxed)) {
                L("Windows D3D12 device failure observed; persistent fallback kept for future launches");
            } else {
                QFile::remove(graphicsStartupPendingFlag);
                L((QByteArray("Windows graphics startup completed; marker cleared backend=")
                   + activeWindowsGraphicsMode).constData());
                if (graphicsRecoveryFromPendingMarker) {
                    writePersistentGraphicsFallback(
                        activeWindowsGraphicsMode,
                        QStringLiteral("Automatic recovery after a graphics startup failure"));
                    L((QByteArray("Windows graphics fallback persisted after successful recovery: ")
                       + activeWindowsGraphicsMode).constData());
                }
            }
        }
        if (graphicsRecoveryFromRuntimeCrash
            && QFile::exists(graphicsRuntimeCrashFlag)) {
            QFile::remove(graphicsRuntimeCrashFlag);
            writePersistentGraphicsFallback(
                activeWindowsGraphicsMode,
                QStringLiteral("Automatic recovery after a runtime graphics-driver crash"));
            L((QByteArray("Windows runtime graphics-crash recovery stable; fallback persisted: ")
               + activeWindowsGraphicsMode).constData());
        }
        if (persistentD3d11FallbackUsable)
            L("Windows persistent D3D11 fallback remains active; use --reset-safe-graphics to retry D3D12");
        if ((automaticSafeGraphics || automaticD3d11Fallback) && QFile::exists(slowQmlStartupFlag)) {
            QFile::remove(slowQmlStartupFlag);
            L("Windows automatic graphics fallback stable; slow-startup marker cleared");
        }
    });
#endif
    L("QML OK - entering event loop");

    // 1.0.220 — Smoke TX test mode: DECODIUM_TX_SMOKE_TEST=I_UNDERSTAND_THIS_KEYS_TX
    // attiva una sequenza di startTune/stopTune programmatica per stressare il
    // lifecycle audio sink senza UI interaction. Questa prova puo' keyare la
    // radio: la semplice presenza della variabile non e' sufficiente. Sequenza:
    //   t=5s   tune ON  (first cycle, ctor sink + WASAPI start)
    //   t=8s   tune OFF (retire + park 8s window inizia)
    //   t=11s  tune ON  (verifica recovery: sink_create durante park overlap)
    //   t=14s  tune OFF (retire seconda volta)
    //   t=17s  quit     (esegue exit cleanup, verifica delete delayed)
    // Tutti gli eventi loggati con prefix [TX-SMOKE] + i marker [TX-TL]
    // standard dei fix 1.0.218 sono visibili nel diagnostic log.
    QString const txSmokeTest = qEnvironmentVariable("DECODIUM_TX_SMOKE_TEST").trimmed();
    if (!txSmokeTest.isEmpty() && txSmokeTest != QStringLiteral("I_UNDERSTAND_THIS_KEYS_TX")) {
        L("[TX-SMOKE] DECODIUM_TX_SMOKE_TEST ignored: set it to I_UNDERSTAND_THIS_KEYS_TX to run the unsafe Tune cycle");
    } else if (txSmokeTest == QStringLiteral("I_UNDERSTAND_THIS_KEYS_TX")) {
        L("[TX-SMOKE] explicit DECODIUM_TX_SMOKE_TEST consent detected — arming Tune cycle");
        QTimer::singleShot(5000, &bridge, [&bridge]() {
            qInfo() << "[TX-SMOKE] t=5s startTune (cycle 1)";
            bridge.startTune();
        });
        QTimer::singleShot(8000, &bridge, [&bridge]() {
            qInfo() << "[TX-SMOKE] t=8s stopTune (cycle 1)";
            bridge.stopTune();
        });
        QTimer::singleShot(11000, &bridge, [&bridge]() {
            qInfo() << "[TX-SMOKE] t=11s startTune (cycle 2, during park overlap)";
            bridge.startTune();
        });
        QTimer::singleShot(14000, &bridge, [&bridge]() {
            qInfo() << "[TX-SMOKE] t=14s stopTune (cycle 2)";
            bridge.stopTune();
        });
        QTimer::singleShot(17000, &app, [&app]() {
            qInfo() << "[TX-SMOKE] t=17s quit";
            app.quit();
        });
    }

    QString const rxRecordSecondsText = qEnvironmentVariable("DECODIUM_RX_RECORD_SECONDS").trimmed();
    if (!rxRecordSecondsText.isEmpty()) {
        bool secondsOk = false;
        int const requestedSeconds = rxRecordSecondsText.toInt(&secondsOk);
        if (!secondsOk || requestedSeconds <= 0) {
            L("[RX-RECORD] ignored: DECODIUM_RX_RECORD_SECONDS must be a positive integer");
        } else {
            bool delayOk = false;
            int const requestedDelayMs = qEnvironmentVariableIntValue("DECODIUM_RX_RECORD_START_DELAY_MS", &delayOk);
            int const startDelayMs = delayOk ? qBound(0, requestedDelayMs, 600000) : 5000;
            bool alignOk = false;
            int const requestedAlignMs = qEnvironmentVariableIntValue("DECODIUM_RX_RECORD_ALIGN_PERIOD_MS", &alignOk);
            int const alignPeriodMs = alignOk ? qBound(0, requestedAlignMs, 60000) : 0;
            bool quitDelayOk = false;
            int const requestedQuitDelayMs = qEnvironmentVariableIntValue("DECODIUM_RX_RECORD_QUIT_DELAY_MS", &quitDelayOk);
            int const quitDelayMs = quitDelayOk ? qBound(0, requestedQuitDelayMs, 120000) : 1500;
            bool readyTimeoutOk = false;
            int const requestedReadyTimeoutMs = qEnvironmentVariableIntValue("DECODIUM_RX_RECORD_READY_TIMEOUT_MS", &readyTimeoutOk);
            int const readyTimeoutMs = readyTimeoutOk ? qBound(0, requestedReadyTimeoutMs, 120000) : 30000;
            int const seconds = qBound(1, requestedSeconds, 3600);
            QString const forcedMode = qEnvironmentVariable("DECODIUM_RX_RECORD_MODE").trimmed().toUpper();
            bool forcedDialOk = false;
            int const requestedForcedDialHz =
                qEnvironmentVariableIntValue("DECODIUM_RX_RECORD_DIAL_HZ", &forcedDialOk);
            int const forcedDialHz = forcedDialOk
                ? qBound(100000, requestedForcedDialHz, 2000000000)
                : 0;
            QString const quitText = qEnvironmentVariable("DECODIUM_RX_RECORD_QUIT").trimmed().toLower();
            bool const quitAfter =
                quitText == QStringLiteral("1")
                || quitText == QStringLiteral("true")
                || quitText == QStringLiteral("yes");
            L(QStringLiteral("[RX-RECORD] armed: delay_ms=%1 align_period_ms=%2 seconds=%3 quit=%4 quit_delay_ms=%5 ready_timeout_ms=%6 forced_mode=%7 forced_dial_hz=%8")
                  .arg(startDelayMs)
                  .arg(alignPeriodMs)
                  .arg(seconds)
                  .arg(quitAfter ? 1 : 0)
                  .arg(quitDelayMs)
                  .arg(readyTimeoutMs)
                  .arg(forcedMode.isEmpty() ? QStringLiteral("<none>") : forcedMode)
                  .arg(forcedDialHz)
                  .toUtf8()
                  .constData());
              QTimer::singleShot(startDelayMs, &bridge, [&bridge, seconds, quitAfter, quitDelayMs, alignPeriodMs, readyTimeoutMs, forcedMode, forcedDialHz, &app]() {
                auto applyForcedRecordState = [&bridge, forcedMode, forcedDialHz]() {
                  if (!forcedMode.isEmpty()) {
                      qInfo().noquote() << "[RX-RECORD] force_mode=" << forcedMode;
                      bridge.setMode(forcedMode);
                  }
                  if (forcedDialHz > 0) {
                      qInfo().noquote() << "[RX-RECORD] force_dial_hz=" << forcedDialHz;
                      bridge.setFrequency(static_cast<double>(forcedDialHz));
                  }
                };
                applyForcedRecordState();
                auto startAlignedRecording = [&bridge, seconds, quitAfter, quitDelayMs, alignPeriodMs, applyForcedRecordState, &app]() {
                  applyForcedRecordState();
                  int alignDelayMs = 0;
                  if (alignPeriodMs > 0) {
                    qint64 const nowMs = QDateTime::currentMSecsSinceEpoch();
                    qint64 const remainder = nowMs % alignPeriodMs;
                    alignDelayMs = remainder == 0 ? 0 : int(alignPeriodMs - remainder);
                    qInfo().noquote() << "[RX-RECORD] align_delay_ms="
                                      << alignDelayMs
                                      << "period_ms=" << alignPeriodMs;
                }
                QTimer::singleShot(alignDelayMs, &bridge, [&bridge, seconds, quitAfter, quitDelayMs, &app]() {
                qInfo().noquote() << "[RX-RECORD] start_utc="
                                  << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)
                                  << "seconds=" << seconds;
                bridge.setRecordRxEnabled(true);
                QTimer::singleShot(seconds * 1000, &bridge, [&bridge, quitAfter, quitDelayMs, &app]() {
                    qInfo().noquote() << "[RX-RECORD] stop_utc="
                                      << QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
                    bridge.setRecordRxEnabled(false);
                    if (quitAfter) {
                        QTimer::singleShot(quitDelayMs, &app, [&app]() {
                            qInfo() << "[RX-RECORD] quit";
                            app.quit();
                        });
                    }
                });
                });
                };

                if (bridge.monitoring()) {
                    startAlignedRecording();
                    return;
                }

                qInfo().noquote() << "[RX-RECORD] waiting_for_monitoring timeout_ms=" << readyTimeoutMs;
                bridge.setMonitoring(true);
                auto* readyTimer = new QTimer(&bridge);
                readyTimer->setInterval(250);
                auto waitTimer = std::make_shared<QElapsedTimer>();
                waitTimer->start();
                QObject::connect(readyTimer, &QTimer::timeout, &bridge,
                                 [&bridge, readyTimer, waitTimer, readyTimeoutMs, startAlignedRecording]() mutable {
                    if (bridge.monitoring()) {
                        qInfo().noquote() << "[RX-RECORD] monitoring_ready elapsed_ms="
                                          << waitTimer->elapsed();
                        readyTimer->stop();
                        readyTimer->deleteLater();
                        startAlignedRecording();
                        return;
                    }
                    if (readyTimeoutMs > 0 && waitTimer->elapsed() >= readyTimeoutMs) {
                        qWarning().noquote() << "[RX-RECORD] monitoring_wait_timeout elapsed_ms="
                                             << waitTimer->elapsed()
                                             << "starting_recording_anyway=1";
                        readyTimer->stop();
                        readyTimer->deleteLater();
                        startAlignedRecording();
                    }
                });
                readyTimer->start();
            });
        }
    }

    auto mainThreadWatchdogInstalled = std::make_shared<bool>(false);
    QObject::connect(&bridge,
                     &DecodiumBridge::mainQmlReadyForNativeWindowing,
                     &app,
                     [&app, &bridge, mainThreadWatchdogInstalled]() {
        if (*mainThreadWatchdogInstalled) {
            return;
        }
        *mainThreadWatchdogInstalled = true;
        installMainThreadWatchdog(&app, &bridge);
    });
    qInfo().noquote() << "[MAINWATCH] event loop watchdog waiting for Main.qml ready";

    int r = app.exec();
    g_shuttingDown.store(true, std::memory_order_relaxed);
    bool graphicsSessionHealthy = *mainThreadWatchdogInstalled;
#ifdef Q_OS_LINUX
    graphicsSessionHealthy = graphicsSessionHealthy && !g_linuxGraphicsRecovery->observed();
#endif
    if (graphicsSessionHealthy) {
        pipelineCacheSession.markCleanShutdown();
        L("Graphics cache session marked clean; staged caches will be promoted after window teardown");
    } else {
        L("Graphics cache session left pending: startup incomplete or graphics device lost");
    }
    L("app.exec() exited");
    destroyQmlRoots(engine);
    return r;
}
