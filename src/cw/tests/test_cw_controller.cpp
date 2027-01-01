#include "CwController.h"
#include "CwCatText.h"

#include <QFile>
#include <QRandomGenerator>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace decodium::cw;

namespace {

// Un testo in CW come audio mono a 16 bit: il tono acceso per i punti e le
// linee, spento per gli spazi. Le tre lunghezze sono quelle di sempre: punto 1,
// linea 3, spazio fra i segni 1, fra le lettere 3, fra le parole 7.
QVector<short> morseAudio(const QString& text, int wpm, int toneHz, int rate, double amp = 8000.0)
{
    const double dot = 1.2 / wpm;
    QVector<short> out;
    auto tone = [&](double seconds) {
        const int n = int(seconds * rate);
        for (int i = 0; i < n; ++i) {
            // un po' di rampa agli estremi, come ogni manipolatore fatto bene
            const double edge = std::min({1.0, i / (0.004 * rate), (n - i) / (0.004 * rate)});
            out.append(short(amp * edge * std::sin(2.0 * M_PI * toneHz * i / rate)));
        }
    };
    auto silence = [&](double seconds) { out.append(QVector<short>(int(seconds * rate), 0)); };
    silence(0.5);
    for (QChar c : text.toUpper()) {
        if (c == QLatin1Char(' ')) { silence(dot * 4); continue; }   // 4 + i 3 della lettera = 7
        const QString m = CwKeyer::morseOf(c);
        for (QChar s : m) {
            tone(s == QLatin1Char('.') ? dot : dot * 3);
            silence(dot);
        }
        silence(dot * 2);                                             // 1 + 2 = 3
    }
    silence(1.5);
    return out;
}

struct KeyRig {
    bool remote {true};
    bool supported {true};
    bool failSend {false};
    QVector<bool> ptt;
    QVector<QVector<KeyEvent>> pieces;
    QVector<int> tones;
    int audioCalls {0};
    QVector<QString> order;     // "ptt1", "key", "ptt0"

    CwController::Hooks hooks()
    {
        CwController::Hooks h;
        h.canTransmit = [] { return true; };
        h.remoteRadio = [this] { return remote; };
        h.remoteKeySupported = [this] { return supported; };
        h.remoteLeadMs = [] { return 10; };
        h.remotePtt = [this](bool on) { ptt.append(on); order.append(on ? "ptt1" : "ptt0"); };
        h.sendKey = [this](const QVector<KeyEvent>& ev, int tone) {
            if (failSend) return false;
            pieces.append(ev); tones.append(tone); order.append("key");
            return true;
        };
        h.sendAudio = [this](const QString&, int) { ++audioCalls; return true; };
        return h;
    }
    QVector<KeyEvent> all() const
    {
        QVector<KeyEvent> out;
        for (const auto& p : pieces) out += p;
        return out;
    }
};


}  // namespace

class TestCwController : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    QString iniPath() const { return m_dir.filePath("cw.ini"); }

private slots:
    void init() { QFile::remove(iniPath()); }

    void weatherFieldsExpandForTransmission()
    {
        QSettings settings(iniPath(), QSettings::IniFormat);
        CwController c;
        QString sent;
        CwController::Hooks hooks;
        hooks.canTransmit = [] { return true; };
        hooks.sendAudio = [&](const QString& text, int) { sent = text; return true; };
        c.setHooks(hooks);
        c.start(&settings);
        const QVariantMap values{{QStringLiteral("wx"), QStringLiteral("SUNNY")},
                                 {QStringLiteral("temp"), QStringLiteral("17.4 DEG C")}};
        QCOMPARE(c.expandText(QStringLiteral("WX {WX} {WX} TEMP {TEMP} {TEMP}"), values),
                 QStringLiteral("WX SUNNY SUNNY TEMP 17.4 DEG C 17.4 DEG C"));
        c.setMacro(2, QStringLiteral("Weather"), QStringLiteral("WX {WX} {WX} TEMP {TEMP} {TEMP}"));
        c.sendMacro(2, values);
        QCOMPARE(sent, QStringLiteral("WX SUNNY SUNNY TEMP 17.4 DEG C 17.4 DEG C"));
        c.stop();
    }

    void weatherActionRequiresACompleteReportAndAnIdleKeyer()
    {
        QStringList reports;
        bool available = false;
        CwController c;
        CwController::Hooks hooks;
        hooks.canTransmit = [&] { return available; };
        hooks.sendAudio = [&](const QString& text, int) { reports << text; return true; };
        c.setHooks(hooks);
        c.setWpm(20);
        const QVariantMap values{{"wx", "  sunny "}, {"temp", "17.4 deg c"}};
        QVERIFY(!c.sendWeather(values));
        available = true;
        QVERIFY(!c.sendWeather({{"wx", "SUNNY"}}));
        QVERIFY(!c.sendWeather({{"wx", " "}, {"temp", "17.4 DEG C"}}));
        QVERIFY(!c.sendWeather({{"wx", "{TEMP}"}, {"temp", "17.4 DEG C"}}));
        QVERIFY(!c.sendWeather({{"wx", "SUNNY"}, {"temp", QString(errorProsign)}}));
        c.setWpm(10);
        QVERIFY(!c.sendWeather(values));
        QVERIFY(reports.isEmpty() && !c.sending() && c.txText().isEmpty());
        c.setWpm(20);
        QVERIFY(c.sendWeather(values));
        QVERIFY(!c.sendWeather(values));
        QCOMPARE(reports, QStringList{"WX SUNNY SUNNY TEMP 17.4 DEG C 17.4 DEG C"});
        QCOMPARE(c.activeMacroIndex(), -1);
        c.stop();
    }

    void weatherActionUsesTheNormalCatChunkQueue()
    {
        QStringList chunks;
        CwController c;
        CwController::Hooks hooks;
        hooks.rigKeyerAvailable = [] { return true; };
        hooks.usesIcomMorseJoins = [] { return true; };
        hooks.rigMorseTextLimit = [] { return icomTextLimit; };
        hooks.sendRigMorse = [&](const QString& text, int) { chunks << text; return true; };
        c.setHooks(hooks);
        c.setWpm(60);
        const QVariantMap values{{"wx", "sunny"}, {"temp", "17.4 deg c"}};
        QVERIFY(c.sendWeather(values));
        QVERIFY(!c.sendWeather(values));
        QCOMPARE(chunks.size(), 1);
        QCOMPARE(chunks.first().size(), icomTextLimit);
        QTRY_COMPARE_WITH_TIMEOUT(chunks.size(), 2, 9000);
        QCOMPARE(chunks.join(QString()), QStringLiteral("WX SUNNY SUNNY TEMP 17.4 DEG C 17.4 DEG C"));
        c.stop();
    }

    void vfoRejectsInvalidTargets()
    {
        CwController c;
        double dial = 14025000;
        bool connected = true;
        CwController::Hooks h;
        h.frequency = [&] { return dial; };
        h.tuneFrequency = [&](double hz) { if (!connected) return false; dial = hz; return true; };
        c.setHooks(h);
        QVERIFY(c.tuneBy(1)); QCOMPARE(dial, 14025001.0);
        QVERIFY(c.tuneBy(-10)); QCOMPARE(dial, 14024991.0);
        QVERIFY(!c.tuneTo(-1));
        QVERIFY(!c.tuneTo(std::numeric_limits<double>::quiet_NaN()));
        connected = false;
        QVERIFY(!c.tuneBy(100)); QCOMPARE(dial, 14024991.0);
    }
    void centerMeasuredTone_data()
    {
        QTest::addColumn<bool>("lower"); QTest::addColumn<int>("pitch");
        QTest::addColumn<int>("target");
        QTest::newRow("upper-high") << false << 800 << 700;
        QTest::newRow("lower-high") << true << 800 << 700;
        QTest::newRow("upper-low") << false << 600 << 700;
        QTest::newRow("lower-low") << true << 600 << 700;
        QTest::newRow("radio-600-upper") << false << 800 << 600;
        QTest::newRow("radio-600-lower") << true << 800 << 600;
        QTest::newRow("radio-650-upper") << false << 600 << 650;
    }
    void centerMeasuredTone()
    {
        QFETCH(bool, lower); QFETCH(int, pitch); QFETCH(int, target);
        CwController c; c.setTuningLowerSideband(lower);
        double dial = 14025000;
        int tunes = 0;
        CwController::Hooks h;
        h.frequency = [&] { return dial; };
        h.tuneFrequency = [&](double hz) { ++tunes; dial = hz; return true; };
        c.setHooks(h);
        c.setToneHz(target);
        QCOMPARE(tunes, 0); // Setting the target does not retune the radio.
        QVERIFY(!c.centerSignal());
        auto audio = morseAudio("CQ CQ CQ DE IU8LMC TEST TEST", 20, pitch, 12000);
        audio.resize(audio.size() - 12000);
        c.feedRxAudio(audio, 12000);
        QVERIFY(c.decoderScope().value("reading").toBool());
        QVERIFY(c.centerSignal());
        const double expected = 14025000 + (lower ? -1 : 1) * (pitch - target);
        QCOMPARE(tunes, 1);
        QVERIFY2(std::abs(dial - expected) < 12, qPrintable(QString::number(dial)));
        const double once = dial;
        QVERIFY(!c.centerSignal()); QCOMPARE(dial, once);
    }
    void centerRejectsLockedDecoderAndStaleAudio()
    {
        CwController c; int calls = 0;
        CwController::Hooks h;
        h.frequency = [] { return 14025000.; };
        h.tuneFrequency = [&](double) { ++calls; return true; };
        c.setHooks(h);
        auto audio = morseAudio("CQ CQ CQ DE IU8LMC TEST", 20, 800, 12000);
        audio.resize(audio.size() - 12000);
        c.setDecoderToneLock(800); c.feedRxAudio(audio, 12000);
        QVERIFY(!c.toggleDecoderToneHold());
        QVERIFY(!c.centerSignal()); QCOMPARE(calls, 0);
        c.setDecoderToneLock(0); c.feedRxAudio(audio, 12000);
        QTest::qWait(800);
        QVERIFY(!c.toggleDecoderToneHold());
        QVERIFY(!c.centerSignal()); QCOMPARE(calls, 0);
        c.feedRxAudio({0}, 12000);
        QVERIFY(!c.toggleDecoderToneHold()); // A partial packet after an outage.
        QVERIFY(!c.centerSignal()); QCOMPARE(calls, 0);
    }

    void holdKeepsOriginalMessageWhenStrongerStationArrives()
    {
        constexpr int rate = 12000;
        const QString original = "CQ DE IU8LMC IU8LMC TEST DE IU8LMC IU8LMC TEST DE IU8LMC K";
        auto mix = morseAudio(original, 20, 641, rate, 4000);
        const auto other = morseAudio("CQ CQ DX DE W1AW W1AW CQ DX DE W1AW W1AW K", 23, 875, rate, 16000);
        for (int i = 12 * rate; i < mix.size() && i - 12 * rate < other.size(); ++i)
            mix[i] += other.at(i - 12 * rate);

        for (bool hold : {false, true}) {
            CwController c;
            c.feedRxAudio(mix.first(10 * rate), rate);
            QCOMPARE(c.autoDecoderTone(), 641);
            if (hold) {
                QVERIFY(c.toggleDecoderToneHold());
                QCOMPARE(c.heldDecoderTone(), 641);
            }
            bool followedOther = false;
            for (int i = 10 * rate; i < mix.size(); i += 240) {
                c.feedRxAudio(mix.mid(i, 240), rate);
                if (hold) {
                    QCOMPARE(c.heldDecoderTone(), 641);
                    QCOMPARE(c.autoDecoderTone(), 0);
                } else {
                    QCOMPARE(c.decoderToneLock(), 0);
                    QVERIFY(c.autoDecoderTone() == 641 || c.autoDecoderTone() == 875);
                    followedOther |= c.autoDecoderTone() == 875;
                }
            }
            QCOMPARE(followedOther, !hold);
            c.setDecoderOn(false); // Flush the final character before dropping Hold.
            QCOMPARE(c.heldDecoderTone(), 0);
            QCOMPARE(c.autoDecoderTone(), 0);
            if (hold)
                QCOMPARE(c.decoderText().simplified(), original);
            else
                QVERIFY2(c.decoderText().contains("W1AW"), qPrintable(c.decoderText()));
        }
    }

    void holdIsTemporaryAndDoesNotTuneOrTransmit()
    {
        QSettings settings(iniPath(), QSettings::IniFormat);
        int tunes = 0, ptt = 0, sends = 0;
        CwController c;
        CwController::Hooks hooks;
        hooks.frequency = [] { return 14025000.; };
        hooks.tuneFrequency = [&](double) { ++tunes; return true; };
        hooks.rigPtt = [&](bool) { ++ptt; };
        hooks.sendRigMorse = [&](const QString&, int) { ++sends; return true; };
        c.setHooks(hooks);
        c.start(&settings);
        QVERIFY(!c.toggleDecoderToneHold());
        auto audio = morseAudio("CQ CQ CQ DE IU8LMC TEST", 20, 641, 12000);
        audio.resize(audio.size() - 12000);
        c.feedRxAudio(audio, 12000);
        QVERIFY(c.toggleDecoderToneHold());
        QCOMPARE(c.decoderToneLock(), 641);
        QVERIFY(!c.centerSignal());
        c.setWpm(24); // Saving unrelated settings must not persist Hold.
        QCOMPARE(settings.value("CW/toneLock", -1).toInt(), 0);
        c.invalidateTuningSignal();
        QCOMPARE(c.heldDecoderTone(), 641);
        c.releaseDecoderToneHold();
        QCOMPARE(c.decoderToneLock(), 0);
        QCOMPARE(c.autoDecoderTone(), 0);
        QVERIFY(!c.toggleDecoderToneHold());
        QCOMPARE(tunes, 0);
        QCOMPARE(ptt, 0);
        QCOMPARE(sends, 0);
    }

    void choosingAutoFromAHeldToneKeepsTheMarker()
    {
        CwController c;
        auto audio = morseAudio("CQ CQ CQ DE W1AW TEST", 20, 617, 12000);
        audio.resize(audio.size() - 12000);
        c.feedRxAudio(audio, 12000);
        QVERIFY(c.toggleDecoderToneHold());
        QCOMPARE(c.heldDecoderTone(), 617);
        c.setDecoderToneLock(0);
        QCOMPARE(c.heldDecoderTone(), 0);
        QCOMPARE(c.decoderToneLock(), 0);
        QCOMPARE(c.autoDecoderTone(), 617);
    }

    void autoMarkerResumesTrackingAfterHold()
    {
        QSettings settings(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&settings);
        auto receive = [&](int hz) {
            auto audio = morseAudio("CQ CQ CQ DE W1AW TEST", 20, hz, 12000);
            audio.resize(audio.size() - 12000);
            c.feedRxAudio(audio, 12000);
        };
        receive(617);
        QCOMPARE(c.autoDecoderTone(), 617);
        QVERIFY(c.toggleDecoderToneHold());
        QCOMPARE(c.heldDecoderTone(), 617);
        QCOMPARE(c.autoDecoderTone(), 0);
        QSignalSpy changes(&c, &CwController::decoderChanged);
        QVERIFY(c.toggleDecoderToneHold());
        QCOMPARE(changes.size(), 1);
        QCOMPARE(c.heldDecoderTone(), 0);
        QCOMPARE(c.decoderToneLock(), 0);
        QCOMPARE(c.autoDecoderTone(), 617);
        c.setWpm(24);
        QCOMPARE(settings.value("CW/toneLock", -1).toInt(), 0);
        QVERIFY(!c.toggleDecoderToneHold()); // Must wait for fresh Auto audio.
        c.feedRxAudio({0}, 12000);
        QCOMPARE(c.autoDecoderTone(), 617);
        receive(875);
        QCOMPARE(c.autoDecoderTone(), 875);
        QVERIFY(c.toggleDecoderToneHold());
        QCOMPARE(c.heldDecoderTone(), 875);
        QCOMPARE(c.autoDecoderTone(), 0);
        c.clearAutoDecoderTone(); // RX changes must not cancel an active Hold.
        QCOMPARE(c.heldDecoderTone(), 875);
        QVERIFY(c.toggleDecoderToneHold());
        QCOMPARE(c.autoDecoderTone(), 875);
        c.releaseDecoderToneHold(); // Band change, already in Auto.
        QCOMPARE(c.autoDecoderTone(), 0);
        QCOMPARE(c.decoderToneLock(), 0);
    }

    void smallDialStepsKeepOnlyTheVisualReference()
    {
        CwController c;
        double dial = 14025000;
        CwController::Hooks hooks;
        hooks.frequency = [&] { return dial; };
        hooks.tuneFrequency = [&](double hz) { dial = hz; return true; };
        c.setHooks(hooks);
        auto audio = morseAudio("CQ CQ DE 9H1SR TEST", 20, 617, 12000);
        audio.resize(audio.size() - 12000);
        c.feedRxAudio(audio, 12000);
        QCOMPARE(c.autoDecoderTone(), 617);
        for (int step : {10, 10, -5}) {
            QVERIFY(c.tuneBy(step));
            QCOMPARE(c.autoDecoderTone(), 617);
            QVERIFY(!c.toggleDecoderToneHold());
            QVERIFY(!c.centerSignal());
        }
        QCOMPARE(dial, 14025015.);
        c.feedRxAudio(audio, 12000); // Discard any queued pre-QSY samples.
        QVERIFY(!c.toggleDecoderToneHold());
        QCOMPARE(c.autoDecoderTone(), 617);
        dial += 10;
        c.dialFrequencyChanged(dial); // Physical VFO via CAT.
        QCOMPARE(c.autoDecoderTone(), 617);
        QTest::qWait(1050);
        auto next = morseAudio("CQ CQ DE 9H1SR TEST", 20, 875, 12000);
        next.resize(next.size() - 12000);
        c.feedRxAudio(next, 12000);
        QCOMPARE(c.autoDecoderTone(), 875);
        QVERIFY(c.toggleDecoderToneHold());
        QCOMPARE(c.heldDecoderTone(), 875);
        QVERIFY(c.toggleDecoderToneHold());
        QCOMPARE(c.autoDecoderTone(), 875);
        QVERIFY(c.tuneBy(10));
        QCOMPARE(c.autoDecoderTone(), 875);
        QVERIFY(c.tuneTo(7030000));
        QCOMPARE(c.autoDecoderTone(), 0);
    }

    void autoMarkerIgnoresNoiseSilenceAndIsolatedPulses()
    {
        CwController c;
        constexpr int rate = 12000;
        QRandomGenerator random(150);
        QVector<short> noise(4 * rate);
        for (auto& sample : noise)
            sample = short(random.bounded(-1200, 1201));
        auto checkPosition = [&](const QVector<short>& samples, int expected) {
            for (int i = 0; i < samples.size(); i += 240) {
                c.feedRxAudio(samples.mid(i, 240), rate);
                QCOMPARE(c.autoDecoderTone(), expected);
            }
        };
        checkPosition(noise, 0);
        auto signal = morseAudio("CQ DE 9H1SR TEST", 20, 617, rate);
        signal.resize(signal.size() - rate);
        c.feedRxAudio(signal, rate);
        QCOMPARE(c.autoDecoderTone(), 617);
        checkPosition(QVector<short>(4 * rate, 0), 617);
        QVERIFY(!c.toggleDecoderToneHold()); // A remembered position cannot be locked.
        checkPosition(morseAudio("E", 20, 875, rate, 24000), 617);
        checkPosition(noise, 617);
        c.invalidateTuningSignal();
        QCOMPARE(c.autoDecoderTone(), 0);
    }

    void autoMarkerNeedsFreshAudioAndRespectsManualMode()
    {
        CwController c;
        auto signal = morseAudio("CQ CQ DE 9H1SR TEST", 20, 617, 12000);
        signal.resize(signal.size() - 12000);
        c.feedRxAudio(signal, 12000);
        QCOMPARE(c.autoDecoderTone(), 617);
        c.clearAutoDecoderTone();
        QVERIFY(!c.toggleDecoderToneHold());
        c.feedRxAudio({0}, 12000);
        QCOMPARE(c.autoDecoderTone(), 0);
        c.feedRxAudio(QVector<short>(1200, 0), 12000);
        QCOMPARE(c.autoDecoderTone(), 0);
        c.setDecoderToneLock(700);
        c.feedRxAudio(signal, 12000);
        QCOMPARE(c.decoderToneLock(), 700);
        QCOMPARE(c.autoDecoderTone(), 0);
        c.setDecoderToneLock(0);
        QCOMPARE(c.autoDecoderTone(), 0);
        c.feedRxAudio(signal, 12000);
        QCOMPARE(c.autoDecoderTone(), 617);
        c.setDecoderOn(false);
        c.feedRxAudio(signal, 12000);
        QCOMPARE(c.autoDecoderTone(), 0);
    }

    void autoMarkerTracksTheSameToneRegardlessOfPacketSize()
    {
        const auto signal = morseAudio("CQ CQ DE 9H1SR TEST", 20, 617, 12000);
        // The last 1.5 s are silent. A single block must retain the same
        // visual reference as a live stream, without enabling a stale Hold.
        for (auto size : {qsizetype(240), qsizetype(1321), signal.size()}) {
            CwController c;
            for (qsizetype i = 0; i < signal.size(); i += size)
                c.feedRxAudio(signal.mid(i, size), 12000);
            QCOMPARE(c.autoDecoderTone(), 617);
            QVERIFY(!c.toggleDecoderToneHold());
        }
    }

    void holdRejectsSilenceAndRespectsManualSelection()
    {
        QSettings settings(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&settings);
        auto audio = morseAudio("CQ CQ CQ DE IU8LMC TEST", 20, 641, 12000);
        audio.resize(audio.size() - 12000);
        c.feedRxAudio(audio, 12000);
        c.feedRxAudio(QVector<short>(4 * 12000, 0), 12000);
        QVERIFY(!c.toggleDecoderToneHold());
        c.feedRxAudio(audio, 12000);
        QVERIFY(c.toggleDecoderToneHold());
        c.setDecoderToneLock(0); // Waterfall clear.
        QCOMPARE(c.heldDecoderTone(), 0);
        QVERIFY(!c.toggleDecoderToneHold());
        c.feedRxAudio({0}, 12000); // Still no complete Auto frame.
        QVERIFY(!c.toggleDecoderToneHold());
        auto next = morseAudio("CQ CQ CQ DE W1AW TEST", 20, 875, 12000);
        next.resize(next.size() - 12000);
        c.feedRxAudio(next, 12000);
        QVERIFY(c.toggleDecoderToneHold());
        QCOMPARE(c.heldDecoderTone(), 875);
        c.setDecoderToneLock(875); // Explicitly pin even the same frequency.
        QCOMPARE(c.heldDecoderTone(), 0);
        QCOMPARE(settings.value("CW/toneLock").toInt(), 875);
        c.releaseDecoderToneHold();
        QCOMPARE(c.decoderToneLock(), 875);
        c.setDecoderOn(false);
        QVERIFY(!c.toggleDecoderToneHold());
    }

    void audioBackendSendsTheExpandedMacroThroughTheHook()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        QString sent;
        int sentWpm = 0;
        int aborts = 0;
        CwController::Hooks h;
        h.myCall = [] { return QStringLiteral("iu8lmc"); };
        h.hisCall = [] { return QStringLiteral("dl1abc"); };
        h.canTransmit = [] { return true; };
        h.sendAudio = [&](const QString& t, int w) { sent = t; sentWpm = w; return true; };
        h.abortAudio = [&] { ++aborts; };
        c.setHooks(h);
        c.start(&s);
        QVERIFY(c.canSend());
        c.setWpm(25);
        // F3 is initially blank. Use a user macro to exercise {NR}.
        c.setMacro(2, QStringLiteral("Exchange"), QStringLiteral("{CALL} 5NN {NR}"));

        c.sendMacro(0, {});
        QCOMPARE(sent, QString("CQ CQ CQ DE IU8LMC IU8LMC IU8LMC K"));
        QCOMPARE(sentWpm, 25);
        QVERIFY(c.sending());
        QCOMPARE(c.activeMacroIndex(), 0);

        c.sendMacro(1, {});                                    // {CALL} dal gancio
        QCOMPARE(sent, QString("DL1ABC DE IU8LMC"));
        c.sendMacro(2, {{"nr", "042"}});                       // {NR} dalla finestra
        QCOMPARE(sent, QString("DL1ABC 5NN 042"));

        c.stop();
        QCOMPARE(aborts, 1);
        QVERIFY(!c.sending());
        QCOMPARE(c.activeMacroIndex(), -1);
    }

    void f2ExpandsTheLowercaseCallPlaceholderBeforeTransmission()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        QString sent;
        CwController::Hooks h;
        h.canTransmit = [] { return true; };
        h.rigKeyerAvailable = [] { return true; };
        h.sendRigMorse = [&](const QString& text, int) { sent = text; return true; };
        c.setHooks(h);
        c.start(&s);
        c.setMacro(1, QStringLiteral("F2 Call"), QStringLiteral("{call}"));

        c.sendMacro(1, {{QStringLiteral("call"), QStringLiteral("it9xyz")}});

        QCOMPARE(sent, QStringLiteral("IT9XYZ"));
        QVERIFY(c.sending());
        c.stop();
    }

    void audioSendingEndsByItself()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        CwController::Hooks h;
        h.canTransmit = [] { return true; };
        h.sendAudio = [](const QString&, int) { return true; };
        c.setHooks(h);
        c.start(&s);
        c.setWpm(60);
        c.sendText("E", {});
        QVERIFY(c.sending());
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 4000);
    }

    void shortAudioChunkDoesNotAddLongTypingPause()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        CwController::Hooks h;
        bool radioReady = true;
        h.canTransmit = [&] { return radioReady; };
        h.sendAudio = [](const QString&, int) { return true; };
        c.setHooks(h);
        c.start(&s);
        c.setWpm(20);

        QElapsedTimer elapsed;
        elapsed.start();
        c.sendText(QStringLiteral("E"), {});
        QVERIFY(c.sending());
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 300);
        QVERIFY2(elapsed.elapsed() < 300,
                 qPrintable(QStringLiteral("short typed chunk held for %1 ms").arg(elapsed.elapsed())));
    }

    void audioCompletionWaitsForTheRadioGate()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        bool radioReady = true;
        CwController::Hooks h;
        h.canTransmit = [&] { return radioReady; };
        h.sendAudio = [&](const QString&, int) { radioReady = false; return true; };
        c.setHooks(h);
        c.start(&s);
        c.setWpm(60);
        c.sendText(QStringLiteral("E"), {});
        QTest::qWait(180);
        QVERIFY(c.sending());
        radioReady = true;
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 200);
    }

    void refusesToSendWhenTheRadioCannotTransmit()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        int calls = 0;
        CwController::Hooks h;
        h.canTransmit = [] { return false; };
        h.sendAudio = [&](const QString&, int) { ++calls; return true; };
        c.setHooks(h);
        c.start(&s);
        QVERIFY(!c.canSend());
        QSignalSpy msg(&c, &CwController::message);
        c.sendMacro(0, {});
        QCOMPARE(calls, 0);
        QCOMPARE(msg.size(), 1);
        QVERIFY(!c.sending());
    }

    void aFailingHookLeavesNothingArmed()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        CwController::Hooks h;
        h.canTransmit = [] { return true; };
        h.sendAudio = [](const QString&, int) { return false; };
        c.setHooks(h);
        c.start(&s);
        QSignalSpy msg(&c, &CwController::message);
        c.sendText("TEST", {});
        QVERIFY(!c.sending());
        QCOMPARE(msg.size(), 1);
    }

    void serialAndWinKeyerNeedTheirPort()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&s);
        c.setTxBackend("serial");
        QCOMPARE(c.txBackend(), QString("serial"));
        QVERIFY(!c.canSend());
        c.setTxBackend("winkeyer");
        QVERIFY(!c.canSend());
        c.setTxBackend("qualcosa");                            // sconosciuto: torna all'audio
        QCOMPARE(c.txBackend(), QString("audio"));
    }

    void tcpEndpointsAreRejectedAsKeyerPorts()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&s);
        QSignalSpy messages(&c, &CwController::message);

        c.setKeyerPort(QStringLiteral("127.0.0.1:4533"));
        QVERIFY(c.keyerPort().isEmpty());
        QVERIFY(c.txSetupError().contains(QStringLiteral("TCP CAT/rigctld")));
        QCOMPARE(messages.size(), 1);

        c.setWinKeyerPort(QStringLiteral("tcp://localhost:4532"));
        QVERIFY(c.winKeyerPort().isEmpty());
        QVERIFY(c.txSetupError().contains(QStringLiteral("localhost:4532")));
        QCOMPARE(messages.size(), 2);

        c.setKeyerPort(QStringLiteral("COM7"));
        QCOMPARE(c.keyerPort(), QStringLiteral("COM7"));
        QVERIFY(c.txSetupError().isEmpty());
    }

    void savedTcpKeyerEndpointIsDiscardedBeforeOpening()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        s.beginGroup(QStringLiteral("CW"));
        s.setValue(QStringLiteral("backend"), QStringLiteral("winkeyer"));
        s.setValue(QStringLiteral("winKeyerPort"), QStringLiteral("127.0.0.1:4533"));
        s.endGroup();
        s.sync();

        CwController c;
        c.start(&s);
        QVERIFY(c.winKeyerPort().isEmpty());
        QVERIFY(c.txSetupError().contains(QStringLiteral("127.0.0.1:4533")));

        s.beginGroup(QStringLiteral("CW"));
        QCOMPARE(s.value(QStringLiteral("winKeyerPort")).toString(), QString());
        s.endGroup();
    }

    void catReservedPortIsNeverOpenedAsASerialCwKeyer()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        s.beginGroup(QStringLiteral("CW"));
        s.setValue(QStringLiteral("backend"), QStringLiteral("serial"));
        s.setValue(QStringLiteral("keyerPort"), QStringLiteral("COM5"));
        s.endGroup();
        s.sync();

        CwController c;
        CwController::Hooks h;
        h.serialPortReservation = [](const QString& port) {
            return port.compare(QStringLiteral("COM5"), Qt::CaseInsensitive) == 0
                       ? QStringLiteral("the Hamlib CAT port COM5")
                       : QString();
        };
        c.setHooks(h);
        QSignalSpy messages(&c, &CwController::message);
        c.start(&s);

        QCOMPARE(c.txBackend(), QStringLiteral("serial"));
        QCOMPARE(c.keyerPort(), QStringLiteral("COM5"));
        QVERIFY(!c.keyerOn());
        QVERIFY(!c.canSend());
        QVERIFY(c.txSetupError().contains(QStringLiteral("COM5")));
        QVERIFY(c.txSetupError().contains(QStringLiteral("Hamlib CAT")));
        QCOMPARE(messages.size(), 1);

        // Selecting audio clears the actionable warning but does not mutate
        // the saved serial-port choice behind the operator's back.
        c.setTxBackend(QStringLiteral("audio"));
        QVERIFY(c.txSetupError().isEmpty());
        QCOMPARE(c.keyerPort(), QStringLiteral("COM5"));
    }

    void aRemoteRadioAlwaysUsesTheAudioPath()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        bool remote = false;
        QString sent;
        CwController::Hooks h;
        h.canTransmit = [] { return true; };
        h.remoteRadio = [&] { return remote; };
        h.sendAudio = [&](const QString& t, int) { sent = t; return true; };
        c.setHooks(h);
        c.start(&s);
        c.setTxBackend("serial");                              // un keyer su questo computer...
        QVERIFY(!c.canSend());                                 // ...senza porta aperta: non puo'
        remote = true;                                         // ma con la radio lontana conta l'audio
        QCOMPARE(c.effectiveBackend(), QString("audio"));
        QVERIFY(c.remoteRadio());
        QVERIFY(c.canSend());
        c.sendText("CQ", {});
        QCOMPARE(sent, QString("CQ"));
        QCOMPARE(c.txBackend(), QString("serial"));            // la scelta dell'operatore non si perde
    }

    // ── CW a tasto verso la radio remota ───────────────────────────────────

    void remoteKeyIsPreferredOnARemoteRadio()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        KeyRig rig;
        c.setHooks(rig.hooks());
        c.start(&s);
        QCOMPARE(c.effectiveBackend(), QString("remotekey"));
        QVERIFY(c.canSend());
        c.setRemoteKey(false);                                  // l'operatore preferisce il tono audio
        QCOMPARE(c.effectiveBackend(), QString("audio"));
        c.setRemoteKey(true);
        rig.supported = false;                                  // gateway che non sa farlo
        QCOMPARE(c.effectiveBackend(), QString("audio"));
        rig.supported = true;
        rig.remote = false;                                     // radio locale: la scelta e' del tipo di keyer
        QCOMPARE(c.effectiveBackend(), QString("audio"));
    }

    void localRigKeyerIsPreferredWhenAvailable()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        bool available = true;
        bool stopped = false;
        QString sent;
        QVector<bool> ptt;
        QStringList order;
        CwController::Hooks h;
        h.canTransmit = [] { return true; };
        h.remoteRadio = [] { return false; };
        h.rigKeyerAvailable = [&] { return available; };
        h.rigPtt = [&](bool on) { ptt.append(on); order.append(on ? "ptt1" : "ptt0"); };
        h.sendRigMorse = [&](const QString& text, int) { sent = text; order.append("morse"); return true; };
        h.stopRigMorse = [&] { stopped = true; order.append("stop"); };
        c.setHooks(h);
        c.start(&s);
        QCOMPARE(c.effectiveBackend(), QString("rigkey"));
        QVERIFY(c.canSend());
        c.sendText(QStringLiteral("CQ TEST"), {});
        QCOMPARE(sent, QStringLiteral("CQ TEST"));
        QCOMPARE(order, (QStringList{"ptt1", "morse"}));
        QVERIFY(c.sending());
        c.stop();
        QVERIFY(stopped);
        QCOMPARE(ptt, (QVector<bool>{true, false}));
        QCOMPARE(order.last(), QStringLiteral("ptt0"));
        QVERIFY(!c.sending());
        ptt.clear();
        order.clear();
        c.setWpm(60);
        c.sendText(QStringLiteral("E"), {});
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 3000);
        QCOMPARE(ptt, (QVector<bool>{true, false}));
        QCOMPARE(order, (QStringList{"ptt1", "morse", "ptt0"}));
        available = false;
        QCOMPARE(c.effectiveBackend(), QString("audio"));
    }

    void nativeRadioKeyerOwnsPttTiming()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        QString sent;
        QVector<bool> ptt;
        CwController::Hooks h;
        h.canTransmit = [] { return true; };
        h.remoteRadio = [] { return false; };
        h.rigKeyerAvailable = [] { return true; };
        h.rigCwRequiresExplicitPtt = [] { return false; };
        h.rigPtt = [&](bool on) { ptt.append(on); };
        h.sendRigMorse = [&](const QString& text, int) { sent = text; return true; };
        c.setHooks(h);
        c.start(&s);

        c.sendText(QStringLiteral("CQ TEST"), {});
        QCOMPARE(sent, QStringLiteral("CQ TEST"));
        QVERIFY(ptt.isEmpty());
        c.stop();
        QCOMPARE(ptt, (QVector<bool>{false}));
    }

    void oneCharacterMacroReachesTheRigKeyer()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        QString sent;
        CwController::Hooks h;
        h.canTransmit = [] { return true; };
        h.remoteRadio = [] { return false; };
        h.rigKeyerAvailable = [] { return true; };
        h.sendRigMorse = [&](const QString& text, int) { sent = text; return true; };
        c.setHooks(h);
        c.start(&s);
        c.setMacro(4, QStringLiteral("F5 ?"), QStringLiteral("?"));

        c.sendMacro(4, {});

        QCOMPARE(sent, QStringLiteral("?"));
        QVERIFY(c.sending());
        c.stop();
        QVERIFY(!c.sending());
    }

    void nativeRadioStopRemainsArmedAfterEstimatedCompletion()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        bool stopped = false;
        QVector<bool> ptt;
        CwController::Hooks h;
        h.canTransmit = [] { return true; };
        h.remoteRadio = [] { return false; };
        h.rigKeyerAvailable = [] { return true; };
        h.rigCwRequiresExplicitPtt = [] { return false; };
        h.rigPtt = [&](bool on) { ptt.append(on); };
        h.stopRigMorse = [&] { stopped = true; };
        h.sendRigMorse = [&](const QString&, int) { return true; };
        c.setHooks(h);
        c.start(&s);
        c.setWpm(60);

        c.sendText(QStringLiteral("E"), {});
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 3000);
        QVERIFY(ptt.isEmpty());

        // The controller is idle by estimate, but Stop must still release a
        // radio that is draining its native CAT keyer buffer.
        c.stop();
        QVERIFY(stopped);
        QCOMPARE(ptt, (QVector<bool>{false}));
    }

    void stopAlwaysSendsTheCatEmergencyReleaseEvenWhenAlreadyIdle()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        int stops = 0;
        QVector<bool> ptt;
        CwController::Hooks h;
        h.stopRigMorse = [&] { ++stops; };
        h.rigPtt = [&](bool on) { ptt.append(on); };
        c.setHooks(h);
        c.start(&s);

        QVERIFY(!c.sending());
        c.stop();

        QCOMPARE(stops, 1);
        QCOMPARE(ptt, (QVector<bool>{false}));
        QVERIFY(!c.sending());
    }

    void txTranscriptShowsExpandedTextAndCanBeCleared()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        QString sent;
        CwController::Hooks h;
        h.canTransmit = [] { return true; };
        h.remoteRadio = [] { return false; };
        h.myCall = [] { return QStringLiteral("IU8LMC"); };
        h.rigKeyerAvailable = [] { return true; };
        h.sendRigMorse = [&](const QString& text, int) { sent = text; return true; };
        c.setHooks(h);
        c.start(&s);
        c.setMacro(0, QStringLiteral("F1 CQ"), QStringLiteral("CQ {MYCALL}"));

        c.sendMacro(0, {});

        QCOMPARE(sent, QStringLiteral("CQ IU8LMC"));
        QVERIFY(c.txText().contains(QStringLiteral("CQ IU8LMC")));
        QVERIFY(!c.txText().contains(QStringLiteral("{MYCALL}")));
        QCOMPARE(c.txProgressIndex(), c.txText().indexOf("CQ IU8LMC"));
        c.clearTxTranscript();
        QVERIFY(c.txText().isEmpty());
        QCOMPARE(c.txProgressIndex(), -1);
        QVERIFY(c.sending());
        c.stop();
    }

    void audioProgressFollowsCharactersWithoutChangingTheTranscript()
    {
        CwController c;
        CwController::Hooks hooks;
        hooks.sendAudio = [](const QString&, int) { return true; };
        c.setHooks(hooks);
        c.setWpm(40);
        QString shown;
        connect(&c, &CwController::txProgressIndexChanged, &c, [&] {
            if (c.txProgressIndex() >= 0)
                shown += c.txText().at(c.txProgressIndex());
        });
        QSignalSpy transcript(&c, &CwController::txTranscriptChanged);
        c.sendText("e#t o", {});
        QCOMPARE(shown, QStringLiteral("E"));
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 2500);
        QCOMPARE(shown, QStringLiteral("ETO"));
        QCOMPARE(c.txProgressIndex(), -1);
        QCOMPARE(transcript.count(), 1);
        QVERIFY(c.txText().endsWith("E#T O"));
        QVERIFY(c.sendTypedText("TE"));
        QCOMPARE(c.txProgressIndex(), -1);
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 1500);
        QCOMPARE(shown, QStringLiteral("ETO"));
    }

    void progressWaitsForCatAndTracksQueuedMacrosAcrossTranscriptChanges()
    {
        CwController c;
        CwController::Hooks hooks;
        CwController::Hooks::MorseCompletion confirm;
        QStringList chunks;
        hooks.rigKeyerAvailable = [] { return true; };
        hooks.sendRigMorseAsync = [&](const QString& text, int, auto done) {
            chunks << text;
            confirm = done;
            return true;
        };
        c.setHooks(hooks);
        c.setWpm(60);
        c.sendText(QString(3950, '#') + "O", {});
        QVERIFY(confirm);
        QCOMPARE(c.txProgressIndex(), -1);
        confirm({});
        QCOMPARE(c.txProgressIndex(), c.txText().size() - 1);

        c.setMacro(0, "Test", QString(80, '#') + "{CALL}");
        c.sendMacro(0, {{"call", "ABC"}});
        QCOMPARE(c.txText().size(), 3000);
        QCOMPARE(c.txProgressIndex(), c.txText().indexOf('O'));
        QTRY_COMPARE_WITH_TIMEOUT(chunks.size(), 2, 1500);
        QCOMPARE(chunks.last(), " " + QString(80, '#') + "ABC");
        QCOMPARE(c.txProgressIndex(), -1);
        confirm({});
        c.clearTxTranscript();
        c.sendText("DE", {});
        // Even a late mark for 'ABC' must not point into the new text.
        QTRY_COMPARE_WITH_TIMEOUT(chunks.size(), 3, 2000);
        QCOMPARE(c.txProgressIndex(), -1);
        confirm({});
        QTRY_COMPARE_WITH_TIMEOUT(c.txProgressIndex(), c.txText().indexOf("DE"), 1000);
        c.stop();
        QCOMPARE(c.txProgressIndex(), -1);
        confirm({});
        QCOMPARE(c.txProgressIndex(), -1);
    }

    void remoteProgressWaitsForKeyEventsAndStopsOnFailure()
    {
        KeyRig rig;
        CwController c;
        c.setHooks(rig.hooks());
        c.setWpm(20);
        c.sendText("TT", {});
        QCOMPARE(c.txProgressIndex(), -1);
        QTRY_VERIFY(!rig.pieces.isEmpty());
        QCOMPARE(c.txProgressIndex(), c.txText().indexOf("TT"));
        c.stop();
        QCOMPARE(c.txProgressIndex(), -1);
        rig.failSend = true;
        c.sendText("EE", {});
        QTRY_VERIFY(!c.sending());
        QCOMPARE(c.txProgressIndex(), -1);
    }

    void explicitHardwareBackendIsNotOverriddenByCat()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        CwController::Hooks h;
        h.rigKeyerAvailable = [] { return true; };
        c.setHooks(h);
        c.start(&s);
        c.setTxBackend("serial");
        QCOMPARE(c.effectiveBackend(), QStringLiteral("serial"));
        c.setTxBackend("winkeyer");
        QCOMPARE(c.effectiveBackend(), QStringLiteral("winkeyer"));
        c.setTxBackend("audio");
        QCOMPARE(c.effectiveBackend(), QStringLiteral("rigkey"));
    }

    void catDoesNotStartWhenAnotherTransmissionIsActive()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        int calls = 0;
        CwController::Hooks h;
        h.rigKeyerAvailable = [] { return true; };
        h.canTransmit = [] { return false; };
        h.sendRigMorse = [&](const QString&, int) { ++calls; return true; };
        c.setHooks(h);
        c.start(&s);
        QVERIFY(!c.canSend());
        c.sendText("V", {});
        QCOMPARE(calls, 0);
        QVERIFY(!c.sending());
    }

    void catDurationBeginsAfterTheWorkerAcknowledges()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        CwController::Hooks::MorseCompletion done;
        QVector<bool> ptt;
        CwController::Hooks h;
        h.rigKeyerAvailable = [] { return true; };
        h.rigPtt = [&](bool on) { ptt.append(on); };
        h.sendRigMorseAsync = [&](const QString&, int, auto completion) { done = completion; return true; };
        c.setHooks(h);
        c.start(&s);
        c.setWpm(60);
        c.sendText("E", {});
        QTest::qWait(250); // longer than the entire E: it is still awaiting CAT
        QVERIFY(c.sending());
        QCOMPARE(ptt, (QVector<bool>{true}));
        QVERIFY(bool(done));
        done({});
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 400);
        QCOMPARE(ptt, (QVector<bool>{true, false}));
    }

    void failedCatCommandReleasesPttAndReportsTheDriverError()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        CwController::Hooks::MorseCompletion done;
        QVector<bool> ptt;
        CwController::Hooks h;
        h.rigKeyerAvailable = [] { return true; };
        h.rigPtt = [&](bool on) { ptt.append(on); };
        h.sendRigMorseAsync = [&](const QString&, int, auto completion) { done = completion; return true; };
        c.setHooks(h);
        c.start(&s);
        QSignalSpy messages(&c, &CwController::message);
        c.sendText("TEST", {});
        done(QStringLiteral("Setting CW speed failed: timeout (-5)"));
        QVERIFY(!c.sending());
        QCOMPARE(ptt, (QVector<bool>{true, false}));
        QCOMPARE(messages.size(), 1);
        QVERIFY(messages.first().first().toString().contains("timeout"));
    }

    void longCatMessageIsSplitWithoutLosingTextOrCyclingPtt()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        QStringList sent;
        QVector<bool> ptt;
        CwController::Hooks h;
        h.rigKeyerAvailable = [] { return true; };
        h.rigMorseTextLimit = [] { return 49; };
        h.rigPtt = [&](bool on) { ptt.append(on); };
        h.sendRigMorse = [&](const QString& text, int) { sent.append(text); return true; };
        c.setHooks(h);
        c.start(&s);
        c.setWpm(60);
        const QString text(101, QLatin1Char('E'));
        c.sendText(text, {});
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent.first().size(), 49);
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 10000);
        QCOMPARE(sent.size(), 3);
        QCOMPARE(sent.join(QString()), text);
        QCOMPARE(ptt, (QVector<bool>{true, false}));
    }

    void icomChunkBoundariesPreserveTheLastCharacter_data()
    {
        QTest::addColumn<int>("length");
        for (int length : {1, 29, 30, 31, 59, 60, 61, 67})
            QTest::newRow(qPrintable(QString::number(length))) << length;
    }

    void icomChunkBoundariesPreserveTheLastCharacter()
    {
        QFETCH(int, length);
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        QStringList sent;
        QVector<bool> ptt;
        int stops = 0;
        CwController::Hooks h;
        h.rigKeyerAvailable = [] { return true; };
        h.rigMorseTextLimit = [] { return catMorseTextLimit("Icom", false); };
        h.rigCwRequiresExplicitPtt = [] { return false; };
        h.rigPtt = [&](bool on) { ptt.append(on); };
        h.stopRigMorse = [&] { ++stops; };
        h.sendRigMorse = [&](const QString& text, int) { sent.append(text); return true; };
        c.setHooks(h);
        c.start(&s);
        c.setWpm(60);
        const QString text = QString(length - 1, QLatin1Char('E')) + QLatin1Char('9');
        // A refill is accepted while the preceding 30 characters still play.
        // The last digit must wait for them and for their final letter gap.
        QElapsedTimer clock;
        qint64 digitStarted = -1;
        connect(&c, &CwController::txProgressIndexChanged, &c, [&] {
            if (c.txProgressIndex() == c.txText().size() - 1 && digitStarted < 0)
                digitStarted = clock.elapsed();
        });
        clock.start();
        c.sendText(text, {});
        QCOMPARE(sent.size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 8000);
        QCOMPARE(sent.size(), (length + icomTextLimit - 1) / icomTextLimit);
        QCOMPARE(sent.join(QString()), text);
        // Each E and its following gap take four 20 ms units at 60 WPM.
        QVERIFY(digitStarted >= qMax(0, (length - 1) * 80 - 20));
        QCOMPARE(c.txProgressIndex(), -1);
        for (const auto& chunk : sent) {
            QVERIFY(!chunk.isEmpty());
            QVERIFY(chunk.size() <= icomTextLimit);
        }
        QVERIFY(ptt.isEmpty()); // Native break-in, no continuous PTT or cycling.
        QCOMPARE(stops, 0);     // Never flush the final characters on completion.
    }

    void icomJoinedCharactersWaitForLetterGap()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        QStringList sent;
        QList<qint64> times;
        QElapsedTimer clock;
        CwController::Hooks h;
        h.rigKeyerAvailable = [] { return true; };
        h.rigMorseTextLimit = [] { return icomTextLimit; };
        h.usesIcomMorseJoins = [] { return true; };
        h.rigCwRequiresExplicitPtt = [] { return false; };
        h.sendRigMorse = [&](const QString& text, int) {
            sent.append(text);
            times.append(clock.elapsed());
            return true;
        };
        c.setHooks(h);
        c.start(&s);
        c.setWpm(60);
        clock.start();
        c.sendText(QStringLiteral("&H"), {});
        QTRY_COMPARE_WITH_TIMEOUT(sent.size(), 2, 3000);
        QCOMPARE(sent, (QStringList{QStringLiteral("&"), QStringLiteral("H")}));
        QVERIFY(times[1] - times[0] >= CwKeyer::millisFor(QStringLiteral("&"), 60) + 60 - 15);
        c.stop();
    }

    void stoppingIcomCancelsTheUnsentTail_data()
    {
        QTest::addColumn<bool>("acknowledgeBeforeStop");
        QTest::newRow("waiting-for-CAT") << false;
        QTest::newRow("keying-first-chunk") << true;
    }

    void stoppingIcomCancelsTheUnsentTail()
    {
        QFETCH(bool, acknowledgeBeforeStop);
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        QStringList sent;
        QVector<bool> ptt;
        int stops = 0;
        CwController::Hooks::MorseCompletion done;
        CwController::Hooks h;
        h.rigKeyerAvailable = [] { return true; };
        h.rigMorseTextLimit = [] { return catMorseTextLimit("Icom", false); };
        h.rigCwRequiresExplicitPtt = [] { return false; };
        h.rigPtt = [&](bool on) { ptt.append(on); };
        h.stopRigMorse = [&] { ++stops; };
        h.sendRigMorseAsync = [&](const QString& text, int, auto completion) {
            sent.append(text);
            done = completion;
            return true;
        };
        c.setHooks(h);
        c.start(&s);
        c.setWpm(60);
        c.sendText(QString(60, QLatin1Char('E')) + QStringLiteral("589 589"), {});
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent.first().size(), icomTextLimit);
        QVERIFY(bool(done));
        if (acknowledgeBeforeStop)
            done({});
        c.stop();
        QVERIFY(!c.sending());
        QCOMPARE(stops, 1);
        QCOMPARE(ptt, (QVector<bool>{false}));
        if (!acknowledgeBeforeStop)
            done({}); // A late successful ACK must not restart the queue.
        QTest::qWait(CwKeyer::millisFor(sent.first(), 60) + 350);
        QCOMPARE(sent.size(), 1);
        QVERIFY(!c.sending());
        QCOMPARE(stops, 1);
        QCOMPARE(ptt, (QVector<bool>{false}));
    }

    void stoppingCatAfterBackendChangeIgnoresLateAcknowledgements()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        CwController::Hooks::MorseCompletion done;
        bool available = true;
        int stops = 0;
        QVector<bool> ptt;
        CwController::Hooks h;
        h.rigKeyerAvailable = [&] { return available; };
        h.rigPtt = [&](bool on) { ptt.append(on); };
        h.stopRigMorse = [&] { ++stops; };
        h.sendRigMorseAsync = [&](const QString&, int, auto completion) { done = completion; return true; };
        c.setHooks(h);
        c.start(&s);
        c.sendText("TEST", {});
        available = false;
        c.stop();
        QCOMPARE(stops, 1);
        QCOMPARE(ptt, (QVector<bool>{true, false}));
        done({});
        QTest::qWait(200);
        QVERIFY(!c.sending());
        QCOMPARE(ptt.size(), 2);
    }

    void typedChunksKeepWordBoundariesAndRejectBusyInput()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        QStringList sent;
        CwController::Hooks h;
        h.rigKeyerAvailable = [] { return true; };
        h.sendRigMorse = [&](const QString& text, int) { sent.append(text); return true; };
        c.setHooks(h);
        c.start(&s);
        c.setWpm(60);
        QVERIFY(c.sendTypedText("e"));
        QVERIFY(!c.sendTypedText("x"));
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 400);
        QVERIFY(c.sendTypedText(" k "));
        QCOMPARE(sent, (QStringList{"E", " K "}));
        c.stop();
    }

    void remoteKeySendsThePttThenTheWholeTraceThenReleasesIt()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        KeyRig rig;
        c.setHooks(rig.hooks());
        c.start(&s);
        c.setWpm(60);
        c.setToneHz(650);
        c.sendText("CQ CQ", {});
        QVERIFY(c.sending());
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 8000);
        QCOMPARE(rig.audioCalls, 0);                            // il tono audio non e' stato toccato
        QCOMPARE(rig.order.first(), QString("ptt1"));           // il PTT prima del primo evento
        QCOMPARE(rig.order.last(), QString("ptt0"));            // e abbassato alla fine
        QCOMPARE(rig.ptt, (QVector<bool>{true, false}));
        QCOMPARE(rig.tones.first(), 650);
        const QVector<KeyEvent> sent = rig.all();
        const QVector<KeyEvent> wanted = timelineFor("CQ CQ", 60);
        QCOMPARE(sent.size(), wanted.size());                   // tutta la traccia, uguale, nell'ordine
        for (int i = 0; i < wanted.size(); ++i) {
            QCOMPARE(sent[i].deltaMs, wanted[i].deltaMs);
            QCOMPARE(sent[i].down, wanted[i].down);
        }
        QVERIFY(!sent.last().down);                             // finisce a tasto su
    }

    void remoteKeyDeliversALongMessageInPiecesAheadOfPlayback()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        KeyRig rig;
        c.setHooks(rig.hooks());
        c.start(&s);
        c.setWpm(60);
        c.sendText("CQ CQ CQ DE IU8LMC IU8LMC K", {});
        QTRY_VERIFY_WITH_TIMEOUT(rig.pieces.size() >= 2, 3000);
        for (const auto& piece : rig.pieces) {
            QVERIFY(piece.first().down);
            QVERIFY(!piece.last().down);                        // mai un pezzo a tasto giu'
        }
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 15000);
        QCOMPARE(rig.all().size(), timelineFor("CQ CQ CQ DE IU8LMC IU8LMC K", 60).size());
    }

    void stopReleasesThePttAndTheKeyAtOnce()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        KeyRig rig;
        c.setHooks(rig.hooks());
        c.start(&s);
        c.setWpm(5);                                            // lento: il messaggio e' ancora in corso
        c.sendText("CQ CQ CQ DE IU8LMC", {});
        QTRY_VERIFY_WITH_TIMEOUT(!rig.pieces.isEmpty(), 2000);
        const int before = rig.pieces.size();
        c.stop();
        QVERIFY(!c.sending());
        QCOMPARE(rig.ptt.last(), false);                        // PTT giu' subito
        QVERIFY(rig.pieces.size() > before);                    // e un "su" mandato per spegnere la nota
        QCOMPARE(rig.pieces.last().size(), 1);
        QVERIFY(!rig.pieces.last().first().down);
        const int after = rig.pieces.size();
        QTest::qWait(1500);
        QCOMPARE(rig.pieces.size(), after);                     // e non parte nient'altro
    }

    void suspendAllowsCleanRestartAfterLeavingCw()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        KeyRig rig;
        c.setHooks(rig.hooks());
        c.deferStart(&s);

        QVERIFY(!c.started());
        c.ensureStarted();
        QVERIFY(c.started());
        c.suspend();
        QVERIFY(!c.started());
        QVERIFY(!c.sending());

        c.ensureStarted();
        QVERIFY(c.started());
        c.sendText(QStringLiteral("TEST"), {});
        QTRY_VERIFY_WITH_TIMEOUT(!rig.pieces.isEmpty(), 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 5000);
    }

    void aFailedSendDropsThePttAndTellsWhy()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        KeyRig rig;
        rig.failSend = true;
        c.setHooks(rig.hooks());
        c.start(&s);
        QSignalSpy msg(&c, &CwController::message);
        c.sendText("TEST", {});
        QTRY_VERIFY_WITH_TIMEOUT(!c.sending(), 3000);
        QCOMPARE(rig.ptt, (QVector<bool>{true, false}));
        QCOMPARE(msg.size(), 1);
    }

    void toneIsClamped()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&s);
        c.setToneHz(50);
        QCOMPARE(c.toneHz(), 400);
        c.setToneHz(5000);
        QCOMPARE(c.toneHz(), 1000);
    }

    void settingsPersist()
    {
        {
            QSettings s(iniPath(), QSettings::IniFormat);
            CwController c;
            c.start(&s);
            c.setWpm(31);
            c.setKeyerLine("RTS");
            c.setMacro(0, "F1 CQ", "CQ DX DE {MYCALL}");
            c.setDecoderToneLock(650);
            c.setToneHz(600);
            c.setDecoderSpeedLock(22);
            c.setDecoderOn(false);
            s.sync();
        }
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&s);
        QCOMPARE(c.wpm(), 31);
        QCOMPARE(c.keyerLine(), QString("RTS"));
        QCOMPARE(c.macros().first().toMap().value("text").toString(), QString("CQ DX DE {MYCALL}"));
        QCOMPARE(c.decoderToneLock(), 650);
        QCOMPARE(c.toneHz(), 600);
        QCOMPARE(c.decoderSpeedLock(), 22);
        QVERIFY(!c.decoderOn());
    }

    void macroListKeepsItsLimits()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&s);
        QCOMPARE(c.macros().size(), 12);
        for (int i = 0; i < 40; ++i) c.addMacro();
        QCOMPARE(c.macros().size(), kMaxMacros);
        while (c.macros().size() > 1) c.removeMacro(0);
        c.removeMacro(0);                                      // l'ultima non si toglie
        QCOMPARE(c.macros().size(), 1);
        c.resetMacros();
        QCOMPARE(c.macros().size(), 12);
        c.setMacro(99, "x", "y");                              // fuori lista: ignorato
        QCOMPARE(c.macros().size(), 12);
    }

    void limitsOfTheLocks()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&s);
        c.setDecoderToneLock(5);
        QCOMPARE(c.decoderToneLock(), 100);
        c.setDecoderToneLock(99999);
        QCOMPARE(c.decoderToneLock(), 3000);
        c.setDecoderToneLock(0);
        QCOMPARE(c.decoderToneLock(), 0);
        c.setDecoderSpeedLock(2);
        QCOMPARE(c.decoderSpeedLock(), 5);
        c.setDecoderSpeedLock(500);
        QCOMPARE(c.decoderSpeedLock(), 60);
        c.setWpm(1);
        QCOMPARE(c.wpm(), 5);
        c.setWpm(1000);
        QCOMPARE(c.wpm(), 60);
    }

    void decoderReadsTheRadioAudio()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&s);
        const QVector<short> audio = morseAudio("CQ CQ DE IU8LMC", 20, 700, 12000);
        const int chunk = 240;                                 // 20 ms a 12 kHz, come arrivano dalla radio
        for (int i = 0; i < audio.size(); i += chunk)
            c.feedRxAudio(audio.mid(i, chunk), 12000);
        QVERIFY2(c.decoderText().contains("IU8LMC"), qPrintable(c.decoderText()));
        QVERIFY(c.decoderWpm() >= 15 && c.decoderWpm() <= 25);
        QVERIFY(c.decoderTone() > 600 && c.decoderTone() < 800);
    }

    void actionShortcutsAreNotEditableMacros_data()
    {
        QTest::addColumn<int>("key");
        QTest::newRow("error") << int(Qt::Key_H);
        QTest::newRow("weather") << int(Qt::Key_W);
        QTest::newRow("straight key") << int(Qt::Key_Space);
    }

    void actionShortcutsAreNotEditableMacros()
    {
        QFETCH(int, key);
        QSettings settings(iniPath(), QSettings::IniFormat);
        CwController c;
        const QString shortcut = key == Qt::Key_Space ? c.straightKeyShortcut()
            : key == Qt::Key_H ? c.errorShortcut() : c.weatherShortcut();
        const QString name = key == Qt::Key_Space ? QStringLiteral("Space") : QString(QChar(key));
        settings.setValue("CW/macros", macrosToJson({{"Report", "579", shortcut}}));
        c.start(&settings);
        QCOMPARE(c.macros().size(), 1);
        QCOMPARE(c.macros().first().toMap().value("text").toString(), QStringLiteral("579"));
        QVERIFY(c.macros().first().toMap().value("shortcut").toString().isEmpty());
        QVERIFY(c.setMacroShortcut(0, "F4"));
        QVERIFY(!c.setMacroShortcut(0, QStringLiteral(" ctrl+%1 ").arg(name.toLower())));
        QVERIFY(!c.setMacroShortcut(0, shortcut));
        QVERIFY(!c.setMacroShortcut(0, shortcut + ", F1"));
        QCOMPARE(c.macroForKey(Qt::Key_F4, Qt::NoModifier), 0);
        QCOMPARE(c.macroForKey(key, Qt::ControlModifier), -1);
        QVERIFY(c.setMacroShortcut(0, QStringLiteral("Ctrl+Shift+%1").arg(name)));
    }

    void straightKeyNeverFallsBackToTextAudioOrPtt()
    {
        KeyRig rig;
        auto h = rig.hooks();
        int frames = 0;
        h.sendRigMorse = [&](const QString&, int) { ++frames; return true; };
        h.rigPtt = [&](bool) { ++frames; };
        h.rigKeyerAvailable = [] { return true; };
        h.straightKeySupported = [] { return true; };
        CwController c;
        c.setHooks(h);
        QCOMPARE(c.effectiveBackend(), QStringLiteral("remotekey"));
        QVERIFY(!c.straightKeyAvailable() && !c.beginStraightKey());
        rig.remote = false;
        QCOMPARE(c.effectiveBackend(), QStringLiteral("rigkey"));
        QVERIFY(!c.straightKeyAvailable() && !c.beginStraightKey());
        h.rigKeyerAvailable = [] { return false; };
        c.setHooks(h);
        QCOMPARE(c.effectiveBackend(), QStringLiteral("audio"));
        QVERIFY(!c.straightKeyAvailable() && !c.beginStraightKey());
        c.endStraightKey();
        QVERIFY(!c.straightKeyDown() && !c.sending() && c.txText().isEmpty());
        QVERIFY(rig.pieces.isEmpty() && rig.ptt.isEmpty());
        QCOMPARE(rig.audioCalls, 0);
        QCOMPARE(frames, 0);
    }

    void straightKeyKeepsExclusiveOwnershipAndReleasesOriginalContact()
    {
        QVector<bool> contact;
        QVector<int> tone;
        bool ready = true;
        int frames = 0;
        CwController::Hooks h;
        h.straightKeySupported = [&] { return ready; };
        h.straightKey = [&](bool down) { contact.append(down); return true; };
        h.straightKeyMonitor = [&](bool down, int hz) { tone.append(down ? hz : 0); };
        h.sendAudio = [&](const QString&, int) { ++frames; return true; };
        {
            CwController c;
            c.setHooks(h);
            c.setToneHz(640);
            c.sendText("CQ", {});
            QVERIFY(!c.beginStraightKey());
            c.stop();
            const auto prior = c.txText();
            QVERIFY(prior.endsWith("CQ"));
            QSignalSpy changed(&c, &CwController::txTranscriptChanged);
            QVERIFY(c.beginStraightKey());
            QVERIFY(c.sending() && c.straightKeyDown() && !c.canSend());
            QVERIFY(!c.beginStraightKey());
            c.sendMacro(0, {});
            c.sendText("CQ", {});
            QVERIFY(!c.sendTypedText("K"));
            QVERIFY(!c.sendErrorProsign());
            QVERIFY(!c.sendWeather({{"wx", "SUN"}, {"temp", "20"}}));
            QCOMPARE(frames, 1);
            QCOMPARE(contact, QVector<bool>{true});
            QCOMPARE(tone, QVector<int>{640});
            ready = false;
            c.refreshTransmitState();
            QVERIFY(!c.straightKeyDown() && !c.sending());
            c.endStraightKey();
            QVERIFY(!c.beginStraightKey());
            ready = true;
            QVERIFY(c.beginStraightKey());
            c.suspend();
            QVERIFY(!c.straightKeyDown() && !c.sending());
            c.start(nullptr);
            QVERIFY(c.beginStraightKey());
            c.setHooks(h);
            QVERIFY(c.beginStraightKey());
            QCOMPARE(c.txText(), prior);
            QVERIFY(changed.isEmpty());
        }
        QCOMPARE(contact, (QVector<bool>{true, false, true, false, true, false, true, false}));
        QCOMPARE(tone, (QVector<int>{640, 0, 640, 0, 640, 0, 640, 0}));
    }

    void failedKeyDownAttemptsReleaseWithoutSendingText()
    {
        QVector<bool> edges;
        CwController::Hooks h;
        h.straightKeySupported = [] { return true; };
        h.straightKey = [&](bool down) { edges.append(down); return !down; };
        CwController c;
        c.setHooks(h);
        QVERIFY(!c.beginStraightKey());
        c.endStraightKey();
        QCOMPARE(edges, (QVector<bool>{true, false}));
        QVERIFY(!c.sending() && !c.straightKeyDown() && c.txText().isEmpty());
    }

    void errorSignalChecksTheKeyerBeforeArming()
    {
        CwController c;
        CwController::Hooks hooks;
        int ptt = 0, cat = 0;
        QStringList audio;
        hooks.rigKeyerAvailable = [] { return true; };
        hooks.rigPtt = [&](bool) { ++ptt; };
        hooks.sendRigMorse = [&](const QString&, int) { ++cat; return true; };
        hooks.sendAudio = [&](const QString& text, int) { audio << text; return true; };
        c.setHooks(hooks);
        QVERIFY(!c.errorProsignSupported());
        QVERIFY(!c.sendErrorProsign());
        QVERIFY(!c.sending() && c.txText().isEmpty() && audio.isEmpty());
        QCOMPARE(ptt, 0);
        QCOMPARE(cat, 0);

        hooks.rigKeyerAvailable = [] { return false; };
        c.setHooks(hooks);
        QVERIFY(c.errorProsignSupported());
        QVERIFY(c.sendErrorProsign());
        QVERIFY(!c.sendErrorProsign());
        QCOMPARE(audio, QStringList{QString(errorProsign)});
        QVERIFY(c.txText().endsWith("<HH>"));
        c.stop();
    }

    void configuredMacroKeysMatchModifiers()
    {
        CwController c;
        c.setMacroShortcut(0, QStringLiteral("Ctrl+Z"));
        c.setMacroShortcut(1, QStringLiteral("Ctrl+C"));
        c.setMacroShortcut(2, QStringLiteral("Ctrl+L"));
        QCOMPARE(c.macroForKey(Qt::Key_Z, Qt::ControlModifier), 0);
        QCOMPARE(c.macroForKey(Qt::Key_C, Qt::ControlModifier), 1);
        QCOMPARE(c.macroForKey(Qt::Key_L, Qt::ControlModifier), 2);
        QCOMPARE(c.macroForKey(Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier), -1);
    }

    void decoderExposesClickableCallsigns()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&s);
        QSignalSpy stations(&c, &CwController::decodedStation);
        QSignalSpy cleared(&c, &CwController::decodedStationsCleared);
        const QVector<short> audio = morseAudio("CQ DE IU8LMC K1ABC", 20, 700, 12000);
        for (int i = 0; i < audio.size(); i += 240)
            c.feedRxAudio(audio.mid(i, 240), 12000);

        const QStringList calls = c.decoderCalls();
        QVERIFY2(calls.contains(QStringLiteral("IU8LMC")), qPrintable(c.decoderText()));
        QVERIFY2(calls.contains(QStringLiteral("K1ABC")), qPrintable(c.decoderText()));
        QVERIFY(!calls.contains(QStringLiteral("CQ")));
        bool found = false;
        for (const auto& event : stations) {
            if (event.at(0).toString() == QStringLiteral("IU8LMC")) {
                found = true;
                QVERIFY(event.at(1).toInt() > 600 && event.at(1).toInt() < 800);
            }
        }
        QVERIFY(found);

        c.clearDecoder();
        QCOMPARE(cleared.size(), 1);
        QVERIFY(c.decoderCalls().isEmpty());
    }

    void decoderOffReadsNothing()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&s);
        c.setDecoderOn(false);
        const QVector<short> audio = morseAudio("CQ DE IU8LMC", 20, 700, 12000);
        for (int i = 0; i < audio.size(); i += 240)
            c.feedRxAudio(audio.mid(i, 240), 12000);
        QVERIFY(c.decoderText().isEmpty());
    }

    void clearDecoderStartsOver()
    {
        QSettings s(iniPath(), QSettings::IniFormat);
        CwController c;
        c.start(&s);
        const QVector<short> audio = morseAudio("TEST", 20, 700, 12000);
        for (int i = 0; i < audio.size(); i += 240)
            c.feedRxAudio(audio.mid(i, 240), 12000);
        QVERIFY(!c.decoderText().isEmpty());
        c.clearDecoder();
        QVERIFY(c.decoderText().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestCwController)
#include "test_cw_controller.moc"
