#include <QCommandLineParser>
#include <QFile>
#include <QGuiApplication>
#if defined(Q_OS_LINUX) && QT_CONFIG(vulkan)
#include <QVulkanInstance>
#endif
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>
#include <rhi/qshader.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

constexpr int sampleCount = 4096;
constexpr int binCount = 2048;
constexpr float tau = 6.2831853071795864769f;
using Frame = std::array<float, sampleCount>;
using Bins = std::array<float, binCount>;
using Clock = std::chrono::steady_clock;

struct Params
{
    int32_t n = sampleCount;
    int32_t binStart = 51;
    int32_t nBins = binCount;
    int32_t waterfallRows = 256;
    int32_t waterfallWriteRow = 0;
    int32_t peakHold = 0;
    int32_t resetPeak = 1;
    int32_t reserved0 = 0;
    float inverseNormSquared = 1.0f / (2048.0f * 2048.0f);
    float powerFloor = 1e-24f;
    float binStep = 1159.f / (binCount - 1);
    float displayMinDb = -100.f;
    float displayInvRange = .01f;
    float peakDecay = .97f;
    float reserved1 = 0;
    float reserved2 = 0;
};
static_assert(sizeof(Params) == 64);

void require(bool ok, const char* message)
{
    if (!ok)
        throw std::runtime_error(message);
}

class Kernel
{
public:
    Kernel(QRhi& graphics, const QString& file)
        : rhi(graphics)
    {
        QFile serialized(file);
        require(serialized.open(QIODevice::ReadOnly), "shader open failed");
        QShader shader = QShader::fromSerialized(serialized.readAll());
        require(shader.isValid(), "shader invalid");
        params.reset(rhi.newBuffer(QRhiBuffer::Static, QRhiBuffer::StorageBuffer, sizeof(Params)));
        sample.reset(rhi.newBuffer(QRhiBuffer::Static, QRhiBuffer::StorageBuffer, sizeof(Frame)));
        result.reset(rhi.newBuffer(QRhiBuffer::Static, QRhiBuffer::StorageBuffer, sizeof(Bins)));
        require(params->create() && sample->create() && result->create(), "buffer create failed");
        for (auto [texture, dimensions] : {std::pair{&spectrum, QSize{binCount, 1}},
                                          std::pair{&waterfall, QSize{binCount, 256}},
                                          std::pair{&rowParams, QSize{2, 256}},
                                          std::pair{&peak, QSize{binCount, 1}}}) {
            texture->reset(rhi.newTexture(QRhiTexture::R32F, dimensions, 1,
                                          QRhiTexture::UsedWithLoadStore
                                          | QRhiTexture::UsedAsTransferSource));
            require((*texture)->create(), "texture create failed");
        }
        using B = QRhiShaderResourceBinding;
        auto const compute = B::ComputeStage;
        srb.reset(rhi.newShaderResourceBindings());
        srb->setBindings({B::bufferLoad(0, compute, params.get()),
                          B::bufferLoad(1, compute, sample.get()),
                          B::bufferStore(2, compute, result.get()),
                          B::imageStore(3, compute, spectrum.get(), 0),
                          B::imageStore(4, compute, waterfall.get(), 0),
                          B::imageStore(5, compute, rowParams.get(), 0),
                          B::imageLoadStore(6, compute, peak.get(), 0)});
        require(srb->create(), "SRB create failed");
        pipeline.reset(rhi.newComputePipeline());
        pipeline->setShaderStage(QRhiShaderStage(QRhiShaderStage::Compute, shader));
        pipeline->setShaderResourceBindings(srb.get());
        require(pipeline->create(), "pipeline create failed");
    }

    std::pair<double, double> run(const Frame& input, const Params& arguments, Bins* output = nullptr)
    {
        auto const begin = Clock::now();
        QRhiCommandBuffer* cb{};
        require(rhi.beginOffscreenFrame(&cb) == QRhi::FrameOpSuccess, "begin frame failed");
        auto* upload = rhi.nextResourceUpdateBatch();
        upload->uploadStaticBuffer(sample.get(), 0, sizeof(Frame), input.data());
        upload->uploadStaticBuffer(params.get(), 0, sizeof(Params), &arguments);
        QRhiReadbackResult readback;
        bool complete = false;
        QRhiResourceUpdateBatch* download = nullptr;
        if (output) {
            download = rhi.nextResourceUpdateBatch();
            readback.completed = [&]{ complete = true; };
            download->readBackBuffer(result.get(), 0, sizeof(Bins), &readback);
        }
        cb->beginComputePass(upload);
        cb->setComputePipeline(pipeline.get());
        cb->setShaderResources(srb.get());
        cb->dispatch((arguments.nBins + 63) / 64, 1, 1);
        cb->endComputePass(download);
        require(rhi.endOffscreenFrame() == QRhi::FrameOpSuccess, "end frame failed");
        double const wallMs = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        double const gpuMs = cb->lastCompletedGpuTime() * 1000.0;
        if (output) {
            require(complete && readback.data.size() == static_cast<qsizetype>(sizeof(Bins)), "readback failed");
            std::memcpy(output->data(), readback.data.constData(), sizeof(Bins));
        }
        return {wallMs, gpuMs};
    }

    void clearTextures()
    {
        QRhiCommandBuffer* cb{};
        require(rhi.beginOffscreenFrame(&cb) == QRhi::FrameOpSuccess, "begin clear failed");
        auto* batch = rhi.nextResourceUpdateBatch();
        for (auto* texture : {spectrum.get(), waterfall.get(), rowParams.get(), peak.get()}) {
            QSize const size = texture->pixelSize();
            QByteArray bytes(size.width() * size.height() * sizeof(float), char(0));
            QRhiTextureSubresourceUploadDescription upload(bytes);
            upload.setSourceSize(size);
            upload.setDataStride(size.width() * sizeof(float));
            batch->uploadTexture(texture, QRhiTextureUploadDescription(
                QRhiTextureUploadEntry(0, 0, upload)));
        }
        cb->resourceUpdate(batch);
        require(rhi.endOffscreenFrame() == QRhi::FrameOpSuccess, "end clear failed");
    }

    std::array<QByteArray, 4> textures()
    {
        QRhiCommandBuffer* cb{};
        require(rhi.beginOffscreenFrame(&cb) == QRhi::FrameOpSuccess, "begin texture readback failed");
        auto* batch = rhi.nextResourceUpdateBatch();
        std::array<QRhiReadbackResult, 4> readback;
        std::array<QRhiTexture*, 4> texture{spectrum.get(), waterfall.get(), rowParams.get(), peak.get()};
        int complete = 0;
        for (size_t i = 0; i < texture.size(); ++i) {
            readback[i].completed = [&]{ ++complete; };
            batch->readBackTexture(QRhiReadbackDescription(texture[i]), &readback[i]);
        }
        cb->resourceUpdate(batch);
        require(rhi.endOffscreenFrame() == QRhi::FrameOpSuccess, "end texture readback failed");
        require(complete == 4, "incomplete texture readback");
        std::array<QByteArray, 4> values;
        for (size_t i = 0; i < texture.size(); ++i) {
            QSize const size = texture[i]->pixelSize();
            require(readback[i].data.size() == size.width() * size.height() * qsizetype(sizeof(float)),
                    "texture readback size mismatch");
            values[i] = std::move(readback[i].data);
        }
        return values;
    }

private:
    QRhi& rhi;
    std::unique_ptr<QRhiBuffer> params, sample, result;
    std::unique_ptr<QRhiTexture> spectrum, waterfall, rowParams, peak;
    std::unique_ptr<QRhiShaderResourceBindings> srb;
    std::unique_ptr<QRhiComputePipeline> pipeline;
};

int main(int argc, char** argv) try
{
    QGuiApplication app(argc, argv);
    QCommandLineParser options;
    options.addHelpOption();
    QCommandLineOption softwareOption(QStringLiteral("software"),
        QStringLiteral("Require a CPU renderer, such as WARP or Lavapipe."));
    options.addOption(softwareOption);
#if defined(Q_OS_WIN)
    QCommandLineOption d3d12Option(QStringLiteral("d3d12"),
        QStringLiteral("Use Direct3D 12 instead of Direct3D 11."));
    options.addOption(d3d12Option);
#endif
    options.process(app);
    bool const softwareRequested = options.isSet(softwareOption);
#if defined(Q_OS_MACOS)
    QRhiMetalInitParams init;
    auto const backend = QRhi::Metal;
    QRhiInitParams* const params = &init;
#elif defined(Q_OS_WIN)
    QRhiD3D11InitParams init11;
    QRhiD3D12InitParams init12;
    bool const d3d12Requested = options.isSet(d3d12Option);
    auto const backend = d3d12Requested ? QRhi::D3D12 : QRhi::D3D11;
    QRhiInitParams* const params = d3d12Requested ? static_cast<QRhiInitParams*>(&init12) : &init11;
#elif defined(Q_OS_LINUX) && QT_CONFIG(vulkan)
    QVulkanInstance vk;
    require(vk.create(), "Vulkan unavailable");
    QRhiVulkanInitParams init;
    init.inst = &vk;
    auto const backend = QRhi::Vulkan;
    QRhiInitParams* const params = &init;
#else
#error "This probe requires Qt RHI Metal, D3D11 or Vulkan"
#endif
    QRhi::Flags flags = QRhi::EnableTimestamps;
    if (softwareRequested)
        flags |= QRhi::PreferSoftwareRenderer;
    std::unique_ptr<QRhi> rhi(QRhi::create(backend, params, flags));
    require(bool(rhi), "QRhi backend unavailable");
    QRhiDriverInfo const driver = rhi->driverInfo();
    bool const software = driver.deviceType == QRhiDriverInfo::CpuDevice;
    std::printf("backend=%s renderer=\"%s\" software_requested=%d software=%d vendor_id=%llx device_id=%llx timestamps=%d\n",
                rhi->backendName(), driver.deviceName.constData(), softwareRequested, software,
                static_cast<unsigned long long>(driver.vendorId),
                static_cast<unsigned long long>(driver.deviceId),
                rhi->isFeatureSupported(QRhi::Timestamps));
    require(!softwareRequested || software, "The requested CPU renderer is unavailable");
    require(rhi->isFeatureSupported(QRhi::Compute), "GPU compute unavailable");
    require(rhi->isTextureFormatSupported(QRhiTexture::R32F, QRhiTexture::UsedWithLoadStore),
            "R32F storage textures unavailable");
    Kernel base(*rhi, QStringLiteral("baseline.qsb"));
    Kernel candidate(*rhi, QStringLiteral("candidate.qsb"));
    const std::array<Kernel*, 2> kernels{&base, &candidate};
    const std::array<const char*, 2> names{"baseline", "candidate"};
    std::mt19937 prng(42);
    std::uniform_real_distribution<float> noise(-.5f, .5f);
    std::array<Frame, 5> cases{};
    Params args;
    for (int i = 0; i < sampleCount; ++i) {
        float t = float(i) / 12000.f;
        cases[1][i] = .5f * std::sin(tau * 1373.f * t);
        cases[2][i] = .5f * std::sin(tau * 448.f * t) + .03f * std::cos(tau * 1467.f * t) + .005f * noise(prng);
        if (i < 1024)
            cases[3][i] = .4f * std::sin(tau * 1450.f * t) + .1f * std::sin(tau * 1620.f * t);
        cases[4][i] = noise(prng);
    }

    // Differences below the display range are expected to be immaterial.
    // Keep the bound well below one normal colour step across the range.
    constexpr float noiseFloorDb = -120.f;
    constexpr float maxDbDifference = 0.02f;
    auto equivalentDb = [](float before, float after) {
        return std::isfinite(before) && std::isfinite(after)
            && ((before < noiseFloorDb && after < noiseFloorDb)
                || std::abs(before - after) <= maxDbDifference);
    };

    for (int width : {binCount, 1001, 257, 65}) {
        args.nBins = width;
        args.binStep = 1159.f / (width - 1);
        for (size_t scenario = 0; scenario < cases.size(); ++scenario) {
            Bins before;
            Bins after;
            base.run(cases[scenario], args, &before);
            candidate.run(cases[scenario], args, &after);
            auto const oldPeak = std::max_element(before.begin(), before.begin() + width) - before.begin();
            auto const newPeak = std::max_element(after.begin(), after.begin() + width) - after.begin();
            float maxDeltaDb = 0.f;
            int equalBins = 0;
            bool equivalent = true;
            for (int i = 0; i < width; ++i) {
                equivalent = equivalent && equivalentDb(before[i], after[i]);
                if (before[i] >= noiseFloorDb || after[i] >= noiseFloorDb)
                    maxDeltaDb = std::max(maxDeltaDb, std::abs(before[i] - after[i]));
                if (before[i] == after[i])
                    ++equalBins;
            }
            std::printf("width=%d case=%zu baseline_peak=%td candidate_peak=%td max_delta_db=%.5f exact=%d/%d\n",
                        width, scenario, oldPeak, newPeak, maxDeltaDb, equalBins, width);
            require(oldPeak == newPeak && equivalent, "spectrum bins differ");
        }
    }

    auto sampleAt = [](QByteArray const& texture, qsizetype index) {
        float value;
        std::memcpy(&value, texture.constData() + index * sizeof(float), sizeof(value));
        return value;
    };

    for (int width : {binCount, 1001}) {
        args = Params{};
        args.nBins = width;
        args.binStep = 1159.f / (width - 1);
        args.peakHold = 1;
        base.clearTextures();
        candidate.clearTextures();
        for (int i = 0; i < 6; ++i) {
            args.waterfallWriteRow = 253 + i;
            args.resetPeak = i == 0 || i == 3;
            args.displayMinDb = -100.f + i;
            args.displayInvRange = .01f + i * .0005f;
            base.run(cases[(i + 1) % cases.size()], args);
            candidate.run(cases[(i + 1) % cases.size()], args);
        }
        auto const before = base.textures();
        auto const after = candidate.textures();
        require(before[2] == after[2], "waterfall range metadata differs");
        for (int textureIndex : {0, 1, 3}) {
            auto const& oldBytes = before[textureIndex];
            auto const& newBytes = after[textureIndex];
            for (qsizetype i = 0; i < oldBytes.size() / qsizetype(sizeof(float)); ++i)
                require(equivalentDb(sampleAt(oldBytes, i), sampleAt(newBytes, i)),
                        "spectrum, waterfall or peak texture differs");
        }
        require(sampleAt(after[2], 0) == -97.f && sampleAt(after[2], 4) == -95.f,
                "ring rows did not wrap");
        require(after[0] != QByteArray(after[0].size(), char(0))
                && after[1] != QByteArray(after[1].size(), char(0))
                && after[3] != QByteArray(after[3].size(), char(0)),
                "expected rendered texture contents are empty");
        std::printf("textures_equal_within_tolerance=yes exact=%s width=%d ring_wrap=yes peak_reset=yes\n",
                    before == after ? "yes" : "no", width);
    }

    args = Params{};
    std::array<std::vector<double>, 2> wall, gpu;
    for (int k : {0, 1, 1, 0}) {
        for (int i = 0; i < 80; ++i) {
            args.waterfallWriteRow = i;
            auto [wallMs, gpuMs] = kernels[k]->run(cases[2], args);
            if (i < 8)
                continue;
            wall[k].push_back(wallMs);
            gpu[k].push_back(gpuMs);
        }
    }
    for (size_t k = 0; k < kernels.size(); ++k) {
        auto percentile = [](auto& v, size_t pct) {
            std::sort(v.begin(), v.end());
            return v[(v.size() - 1) * pct / 100];
        };
        std::printf("variant=%s samples=%zu wall_median_ms=%.4f wall_p95_ms=%.4f gpu_median_ms=%.4f gpu_p95_ms=%.4f\n",
                    names[k], wall[k].size(), percentile(wall[k], 50), percentile(wall[k], 95), percentile(gpu[k], 50), percentile(gpu[k], 95));
    }
}
catch (const std::exception& error)
{
    std::fprintf(stderr, "%s\n", error.what());
    return EXIT_FAILURE;
}
