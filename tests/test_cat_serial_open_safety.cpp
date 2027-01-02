#include "src/radio/CatSerialOpenSafety.h"
#include "src/radio/CatSerialDefaults.h"
#include "src/radio/CatModelIdentity.h"

#include <QFile>
#include <QtTest>

namespace {

QString readSource(const QString& relativePath)
{
    QFile file(QStringLiteral(DECODIUM_SOURCE_DIR "/") + relativePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(file.readAll());
}

decodium::cat::SerialOpenLineSafetyInput ordinarySerialCat()
{
    decodium::cat::SerialOpenLineSafetyInput input;
    input.serialCat = true;
    input.canForceDtr = true;
    input.canForceRts = true;
    return input;
}

} // namespace

class TestCatSerialOpenSafety final : public QObject
{
    Q_OBJECT

private slots:
    void protectsUnusedControlLinesOnEveryPlatform();
    void preservesExplicitLineRequests();
    void neverStealsAPttLineOrHardwareHandshake();
    void defaultHandshakeDoesNotForceLines();
    void managerUsesTheSharedOpeningPolicy();
    void ratesRespectModelLimitsAndHistory();
    void autoRequiresAnAddressedFrequency();
    void modelNamesAreNotPrefixes();
};

void TestCatSerialOpenSafety::ratesRespectModelLimitsAndHistory()
{
    using namespace decodium::cat;
    SerialDefaults s;
    s.minimum = 4800;
    s.maximum = 38400;
    QCOMPARE(s.preferredBaud(57600), 38400);
    QVERIFY(s.rates(38400).isEmpty()); // no generic serial probing
    s.query = FrequencyQuery::Yaesu;
    QCOMPARE(s.preferredBaud(19200), 19200);
    QCOMPARE(s.rates(19200), QList<int>({19200, 38400, 9600, 4800}));
    QCOMPARE(s.rates(57600), QList<int>({38400, 19200, 9600, 4800}));
    s.query = FrequencyQuery::Icom;
    s.maximum = 115200;
    QCOMPARE(s.preferredBaud(0), 19200);
    QCOMPARE(s.preferredBaud(115200), 115200);
    s.minimum = s.maximum = 3000000;
    QCOMPARE(s.preferredBaud(19200), 3000000);
    QCOMPARE(s.rates(s.preferredBaud(0)), QList<int>({3000000}));
}

void TestCatSerialOpenSafety::autoRequiresAnAddressedFrequency()
{
    using namespace decodium::cat;
    const auto yaesu = FrequencyQuery::Yaesu;
    const auto kenwood = FrequencyQuery::Kenwood;
    const auto icom = FrequencyQuery::Icom;
    QVERIFY(frequencyRequest(FrequencyQuery::None, 0).isEmpty());
    QCOMPARE(frequencyRequest(yaesu, 0), QByteArray("FA;"));
    QVERIFY(validFrequencyReply(yaesu, 0, "FA;FA007024000;"));
    QVERIFY(validFrequencyReply(yaesu, 0, "FA14074000;"));
    QVERIFY(!validFrequencyReply(yaesu, 0, "FA;"));
    QVERIFY(!validFrequencyReply(yaesu, 0, "FA000000000;"));
    QVERIFY(!validFrequencyReply(yaesu, 0, "FA0140740X0;"));
    QVERIFY(!validFrequencyReply(yaesu, 0, "XFA014074000;"));
    QVERIFY(!validFrequencyReply(yaesu, 0, "FA014074000"));
    QVERIFY(validFrequencyReply(kenwood, 0, "FA00014074000;"));
    QVERIFY(!validFrequencyReply(kenwood, 0, "FA014074000;"));
    const auto echo = QByteArray::fromHex("fefe94e003fd");
    const auto reply = QByteArray::fromHex("fefee094030040071400fd");
    QVERIFY(frequencyRequest(icom, 0).isEmpty());
    QVERIFY(frequencyRequest(icom, 0xe0).isEmpty());
    QCOMPARE(frequencyRequest(icom, 0x94), echo);
    QVERIFY(validFrequencyReply(icom, 0x94, echo + reply));
    QVERIFY(!validFrequencyReply(icom, 0x94, echo));
    QVERIFY(!validFrequencyReply(icom, 0x94, reply.chopped(1)));
    QVERIFY(!validFrequencyReply(icom, 0xa2, reply));
    QVERIFY(!validFrequencyReply(icom, 0x94, QByteArray::fromHex("fefee0940300a0071400fd")));
    QVERIFY(!validFrequencyReply(icom, 0x94, QByteArray::fromHex("fefee094030000000000fd")));
}

void TestCatSerialOpenSafety::modelNamesAreNotPrefixes()
{
    using decodium::cat::mentionsModel;
    QVERIFY(mentionsModel("Icom IC-7300 03001234", "IC-7300"));
    QVERIFY(mentionsModel("USB Yaesu FTDX-10", "FT-DX10"));
    QVERIFY(mentionsModel("ftdx101d (COM3)", "FT-DX101D"));
    QVERIFY(!mentionsModel("FTDX101D", "FT-DX10"));
    QVERIFY(!mentionsModel("FT-991A", "FT-991"));
    QVERIFY(!mentionsModel("IC-7300MK2", "IC-7300"));
    QVERIFY(!mentionsModel("TS-590SG", "TS-590S"));
    QVERIFY(!mentionsModel("CP2105 Enhanced COM", "FT-991"));
}

void TestCatSerialOpenSafety::protectsUnusedControlLinesOnEveryPlatform()
{
    const auto safety = decodium::cat::serialOpenLineSafety(ordinarySerialCat());
    QVERIFY(safety.automaticDtrLow);
    QVERIFY(safety.automaticRtsLow);
    QVERIFY(safety.forceDtr);
    QVERIFY(!safety.dtrHigh);
    QVERIFY(safety.forceRts);
    QVERIFY(!safety.rtsHigh);
}

void TestCatSerialOpenSafety::preservesExplicitLineRequests()
{
    auto input = ordinarySerialCat();
    input.userForceDtr = true;
    input.userDtrHigh = true;
    input.userForceRts = true;
    input.userRtsHigh = true;

    const auto safety = decodium::cat::serialOpenLineSafety(input);
    QVERIFY(!safety.automaticDtrLow);
    QVERIFY(!safety.automaticRtsLow);
    QVERIFY(safety.forceDtr);
    QVERIFY(safety.dtrHigh);
    QVERIFY(safety.forceRts);
    QVERIFY(safety.rtsHigh);
}

void TestCatSerialOpenSafety::neverStealsAPttLineOrHardwareHandshake()
{
    auto dtrPtt = ordinarySerialCat();
    dtrPtt.dtrIsPttOnCatPort = true;
    const auto dtrSafety = decodium::cat::serialOpenLineSafety(dtrPtt);
    QVERIFY(!dtrSafety.forceDtr);
    QVERIFY(!dtrSafety.automaticDtrLow);
    QVERIFY(dtrSafety.forceRts);

    auto rtsPtt = ordinarySerialCat();
    rtsPtt.rtsIsPttOnCatPort = true;
    const auto rtsSafety = decodium::cat::serialOpenLineSafety(rtsPtt);
    QVERIFY(!rtsSafety.forceRts);
    QVERIFY(!rtsSafety.automaticRtsLow);
    QVERIFY(rtsSafety.forceDtr);

    auto hardware = ordinarySerialCat();
    hardware.hardwareHandshake = true;
    const auto hardwareSafety = decodium::cat::serialOpenLineSafety(hardware);
    QVERIFY(!hardwareSafety.forceRts);
    QVERIFY(!hardwareSafety.automaticRtsLow);
    QVERIFY(hardwareSafety.forceDtr);
}

void TestCatSerialOpenSafety::defaultHandshakeDoesNotForceLines()
{
    // The manager represents an unresolved/default handshake by disabling
    // both force capabilities before this shared opening policy is called.
    auto input = ordinarySerialCat();
    input.canForceDtr = false;
    input.canForceRts = false;
    const auto safety = decodium::cat::serialOpenLineSafety(input);
    QVERIFY(!safety.automaticDtrLow);
    QVERIFY(!safety.automaticRtsLow);
    QVERIFY(!safety.forceDtr);
    QVERIFY(!safety.forceRts);
}

void TestCatSerialOpenSafety::managerUsesTheSharedOpeningPolicy()
{
    const QString source = readSource(QStringLiteral("src/radio/DecodiumTransceiverManager.cpp"));
    QVERIFY(!source.isEmpty());
    QVERIFY(source.contains(QStringLiteral("CatSerialOpenSafety.h")));
    QVERIFY(source.contains(QStringLiteral("SerialOpenLineSafetyInput lineSafetyInput")));
    QVERIFY(source.contains(QStringLiteral("serialOpenLineSafety(lineSafetyInput)")));
    QVERIFY(source.contains(QStringLiteral("d3ForceDtrAvailable(m->portType(), m->handshake()")));
    QVERIFY(source.contains(QStringLiteral("defaultHandshake")));
    QVERIFY(source.contains(QStringLiteral("autoDtrLow=")));
    QVERIFY(source.contains(QStringLiteral("autoRtsLow=")));
}

QTEST_APPLESS_MAIN(TestCatSerialOpenSafety)
#include "test_cat_serial_open_safety.moc"
