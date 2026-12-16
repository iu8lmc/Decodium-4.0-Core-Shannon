// macOS-only isolated A/B test. The only possible output is BlackHole 2ch.
// All PCM is zero. No CAT, bridge, settings or input device is used.
#include "Audio/soundout.h"

#include <QBuffer>
#include <QDebug>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QMediaDevices>
#include <cstdio>

#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "line %d failed: %s\n", __LINE__, #x); return 1; } } while (false)

static void waitMs(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QAudioDevice device;
    for (auto const& candidate : QMediaDevices::audioOutputs()) {
        if (candidate.description() == QStringLiteral("BlackHole 2ch")
            && candidate.id() == QByteArrayLiteral("BlackHole2ch_UID")) {
            device = candidate;
            break;
        }
    }
    REQUIRE(!device.isNull());
    SoundOutput output;
    int errors = 0, events = 0, reuse = 0;
    QObject::connect(&output, &SoundOutput::error, [&](QString const& text) {
        ++errors;
        qWarning() << text;
    });
    QObject::connect(&output, &SoundOutput::status, [&](QString const& text) {
        ++events;
        if (text.endsWith(QStringLiteral("reuse=1"))) ++reuse;
    });
    QElapsedTimer clock;
    clock.start();
#ifdef TEST_SILENT_PREPARE
    REQUIRE(!output.prepareSilentOutput(QAudioDevice(), 2));
    REQUIRE(!output.prepareSilentOutput(device, 3));
    REQUIRE(output.prepareSilentOutput(device, 2));
    qint64 const preopenUs = clock.nsecsElapsed() / 1000;
    REQUIRE(output.prepareSilentOutput(device, 2, 16384));
#else
    qint64 const preopenUs = 0;
#endif
    waitMs(200);
    REQUIRE(!events && !errors);
    output.setFormat(device, 2, 16384);
    output.setAttenuation(0);
    QByteArray silence(48000 * 4 * 3, 0);
    QBuffer pcm(&silence);
    REQUIRE(pcm.open(QIODevice::ReadOnly));
    qint64 atCheckUs = -1;
    qint64 atCheckPos = -1;
    clock.restart();
    REQUIRE(output.restartGuarded(&pcm, [&] {
        atCheckUs = clock.nsecsElapsed() / 1000;
        atCheckPos = pcm.pos();
        return true;
    }));
    qint64 const restartUs = clock.nsecsElapsed() / 1000;
    REQUIRE(atCheckUs >= 0 && atCheckPos == 0 && !errors);
    REQUIRE(pcm.pos() > 0);
#ifdef TEST_SILENT_PREPARE
    REQUIRE(reuse == 1);
    REQUIRE(!output.prepareSilentOutput(device, 2));
    output.releaseSilentOutput();
#else
    REQUIRE(reuse == 0);
#endif
    qint64 const pos = pcm.pos();
    waitMs(90);
    REQUIRE(pcm.pos() > pos);
    output.stop();
    std::printf("preopen_us=%lld guard_us=%lld restart_us=%lld first_bytes=%lld reuse=%d\n",
                static_cast<long long>(preopenUs), static_cast<long long>(atCheckUs),
                static_cast<long long>(restartUs), static_cast<long long>(pos), reuse);

#ifdef TEST_SILENT_PREPARE
    // Exercise disarm, re-arm and a denied start on a fresh silent sink.
    SoundOutput other;
    QObject::connect(&other, &SoundOutput::error, [&](QString const&) { ++errors; });
    bool reusedOnTrackedStart = false;
    QObject::connect(&other, &SoundOutput::status, [&](QString const& text) {
        ++events;
        if (text.endsWith(QStringLiteral("reuse=1"))) reusedOnTrackedStart = true;
    });
    int const before = events;
    REQUIRE(other.prepareSilentOutput(device, 2));
    other.releaseSilentOutput();
    REQUIRE(other.prepareSilentOutput(device, 2));
    REQUIRE(before == events && !errors);
    other.setFormat(device, 2, 16384);
    REQUIRE(pcm.seek(0));
    int calls = 0;
    REQUIRE(!other.restartGuarded(&pcm, [&] { ++calls; return false; }));
    waitMs(30);
    REQUIRE(calls == 1 && pcm.pos() == 0 && !errors);
    REQUIRE(other.prepareSilentOutput(device, 2));
    other.releaseSilentOutput();
    REQUIRE(other.restartTrackedPlayback(&pcm, 75, silence.size() / 4));
    REQUIRE(reusedOnTrackedStart);
    REQUIRE(!other.prepareSilentOutput(device, 2));
    other.releaseSilentOutput();
    auto const status = other.trackedPlaybackStatus(75);
    REQUIRE(status.valid && !status.failed && status.started && status.sourceFrames > 0);
    REQUIRE(other.stopTrackedPlayback(75));
    REQUIRE(!errors);

    // A changed buffer size invalidates the prepared sink. The normal open
    // must still succeed, with exactly one guard before the first read.
    SoundOutput changed;
    bool reopened = false, reused = false;
    QObject::connect(&changed, &SoundOutput::error, [&](QString const&) { ++errors; });
    QObject::connect(&changed, &SoundOutput::status, [&](QString const& text) {
        if (text.startsWith(QStringLiteral("TX audio sink opened"))) reopened = true;
        if (text.endsWith(QStringLiteral("reuse=1"))) reused = true;
    });
    REQUIRE(changed.prepareSilentOutput(device, 2, 16384));
    changed.setFormat(device, 2, 8192);
    REQUIRE(pcm.seek(0));
    calls = 0;
    REQUIRE(changed.restartGuarded(&pcm, [&] { ++calls; return pcm.pos() == 0; }));
    REQUIRE(reopened && !reused && !errors && calls == 1 && pcm.pos() > 0);
    changed.stop();
#endif
    return 0;
}
