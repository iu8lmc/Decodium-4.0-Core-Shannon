#include <QtTest>

#include <hamlib/rig.h>
#include <hamlib/riglist.h>
#include <memory>

#include "../Transceiver/IcomStartupRead.hpp"

// This is deliberately a no-radio test.  It exercises the precise Hamlib
// shared library linked into a release build and validates the model metadata
// Decodium relies on for CAT, ATU and dashboard power controls.
class TestHamlibReleaseContract final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QCOMPARE(rig_load_all_backends(), RIG_OK);
    }

    void ic7300ModelCapabilitiesArePresent()
    {
        QCOMPARE(static_cast<rig_port_t>(rig_get_caps_int(RIG_MODEL_IC7300,
                                                           RIG_CAPS_PORT_TYPE)),
                 RIG_PORT_SERIAL);
        const char* const modelName = rig_get_caps_cptr(RIG_MODEL_IC7300,
                                                        RIG_CAPS_MODEL_NAME_CPTR);
        QVERIFY(modelName != nullptr);
        QVERIFY(QString::fromLatin1(modelName).contains(QStringLiteral("IC-7300"),
                                                        Qt::CaseInsensitive));

        RIG* const rig = rig_init(RIG_MODEL_IC7300);
        QVERIFY(rig != nullptr);
        QVERIFY(rig->caps != nullptr);
        QVERIFY(rig->caps->set_powerstat != nullptr);
        QVERIFY(rig_has_set_func(rig, RIG_FUNC_TUNER));
        QCOMPARE(rig_cleanup(rig), RIG_OK);
    }

    void icomStartupReadRestoresNormalTiming()
    {
        std::unique_ptr<RIG, decltype(&rig_cleanup)> rig(rig_init(RIG_MODEL_IC7300), &rig_cleanup);
        QVERIFY(rig);
        auto const set = [&](char const* key, char const* value) {
            return rig_set_conf(rig.get(), rig_token_lookup(rig.get(), key), value);
        };
        auto const get = [&](char const* key) {
            char text[64] {};
            int const rc = rig_get_conf2(rig.get(), rig_token_lookup(rig.get(), key),
                                         text, sizeof text);
            return rc == RIG_OK ? QByteArray(text) : QByteArray();
        };

        // Ubuntu 24.04 still has Hamlib 4.5.5, which knows nothing of it. The packages
        // are built with 4.7.
        if (rig_token_lookup(rig.get(), "timeout_retry") == RIG_CONF_END)
            QSKIP("this Hamlib has no timeout_retry");

        decodium::cat::IcomStartupRead startup;
        QVERIFY(!startup.active());
        QCOMPARE(set("retry", "1"), RIG_OK);
        QCOMPARE(set("timeout_retry", "0"), RIG_OK);
        startup.prepare("700", "1", "0");
        // Simulate the model timeout overwriting the configured one in
        // Hamlib 4.7.0 rig_open, without ever opening the serial port.
        QCOMPARE(set("timeout", "1000"), RIG_OK);
        QCOMPARE(startup.restoreTimeout(rig.get()), RIG_OK);
        QCOMPARE(get("timeout"), QByteArray("700"));

        for (int result : {0, -RIG_ETIMEOUT, -RIG_ENAVAIL}) {
            int calls = 0;
            QByteArray retry;
            int const rc = startup.read(rig.get(), [&] {
                ++calls;
                retry = get("retry");
                return result;
            });
            QCOMPARE(rc, result);
            QCOMPARE(calls, 1);
            QCOMPARE(retry, QByteArray("2"));
            QCOMPARE(get("retry"), QByteArray("1"));
            QCOMPARE(get("timeout_retry"), QByteArray("0"));
        }

        startup.stop();
        QVERIFY(!startup.active());
        QCOMPARE(startup.read(rig.get(), [&] { return get("retry").toInt(); }), 1);

        // A custom timeout and retry count survive the same reset.
        startup.prepare("890", "3", "0");
        QCOMPARE(set("retry", "3"), RIG_OK);
        QCOMPARE(set("timeout", "1000"), RIG_OK);
        QCOMPARE(startup.restoreTimeout(rig.get()), RIG_OK);
        QCOMPARE(get("timeout"), QByteArray("890"));
        QVERIFY(!startup.active());
        QCOMPARE(startup.read(rig.get(), [&] { return get("retry").toInt(); }), 3);
    }
};

QTEST_APPLESS_MAIN(TestHamlibReleaseContract)
#include "test_hamlib_release_contract.moc"
