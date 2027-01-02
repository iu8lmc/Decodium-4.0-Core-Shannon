#include "CwCatText.h"
#include "CwKeyer.h"
#include "CwProsign.h"
#include <QTest>

using namespace decodium::cw;

class TestCwCatText : public QObject {
    Q_OBJECT
private slots:
    void limitsOnlyChangeTheIcomPath()
    {
        QCOMPARE(catMorseTextLimit("Icom", false), 30);
        QCOMPARE(catMorseTextLimit(" icom ", false), 30);
        QCOMPARE(catMorseTextLimit("Yaesu", true), 49);
        QCOMPARE(catMorseTextLimit("Yaesu", false), 0);
        QCOMPARE(catMorseTextLimit("Kenwood", false), 0);
        QCOMPARE(catMorseTextLimit("Hamlib", false), 0); // NET rigctl
        QCOMPARE(catMorseTextLimit({}, false), 0);
    }

    void singleLettersAndDigitsAreLiteralMessages()
    {
        QCOMPARE(ft991MorsePayload("v"), QStringLiteral("V}"));
        QCOMPARE(ft991MorsePayload("2"), QStringLiteral("2}"));
        QCOMPARE(ft991MorsePayload("V}"), QStringLiteral("V}"));
        QCOMPARE(ft991MorsePayload(" K "), QStringLiteral(" K }"));
    }

    void ic7100JoinedLettersProduceTheRequestedMorse()
    {
        const QString symbols = QStringLiteral("&$!_;") + errorProsign;
        const QStringList expected{".-...", "...-..-", "-.-.--", "..--.-", "-.-.-.", "........"};
        for (int i = 0; i < symbols.size(); ++i) {
            const QString wire = icomMorsePayload(symbols.mid(i, 1));
            QCOMPARE(wire.size(), 3);
            QCOMPARE(wire.at(0), QLatin1Char('^'));
            const auto joined = CwKeyer::morseOf(wire.at(1)) + CwKeyer::morseOf(wire.at(2));
            QCOMPARE(joined, expected.at(i));
            QCOMPARE(joined, CwKeyer::morseOf(symbols.at(i)));
        }
        const QString plain = QStringLiteral("YI1CW /?.,=+-@:'()\" 599 HH");
        QCOMPARE(icomMorsePayload(plain), plain);
        QCOMPARE(icomMorseChunkLength(QString(31, 'E')), 30);
    }

    void ic7100JoinsNeverCrossHamlibOrCivBoundaries()
    {
        for (int prefix = 0; prefix <= 61; ++prefix) {
            const QString letters(prefix, 'E');
            QString remaining = letters + errorProsign + QStringLiteral("&$!_;A & $ ! _ ; K");
            QString wire;
            while (!remaining.isEmpty()) {
                const int count = icomMorseChunkLength(remaining);
                QVERIFY(count > 0 && count <= remaining.size());
                const auto part = icomMorsePayload(remaining.left(count));
                QVERIFY(part.size() <= icomTextLimit);
                for (int i = 0; i < part.size(); ++i) {
                    if (part.at(i) != '^') continue;
                    QVERIFY(i + 2 < part.size() && i + 2 < 20);
                    QVERIFY(i + 3 == part.size() || part.at(i + 3) == ' ');
                }
                wire += part;
                remaining.remove(0, count);
            }
            QCOMPARE(wire, letters + QStringLiteral("^HH^AS^SX^KW^UK^KRA ^AS ^SX ^KW ^UK ^KR K"));
        }
    }
    void memoryLimitReservesTheEndMarker()
    {
        const QString text(49, QLatin1Char('E'));
        QCOMPARE(ft991MorsePayload(text).size(), 50);
        QVERIFY(ft991MorsePayload(text).endsWith('}'));
        QVERIFY(ft991MorsePayload(QString(50, QLatin1Char('E'))).isEmpty());
    }
    void invalidCatDelimitersAreRejectedBeforeTransmission()
    {
        QVERIFY(ft991MorsePayload(QString(errorProsign)).isEmpty());
        QVERIFY(ft991MorsePayload(" ").isEmpty());
        QVERIFY(ft991MorsePayload("V;TX1;").isEmpty());
        QVERIFY(ft991MorsePayload("V}E").isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestCwCatText)
#include "test_cw_cat_text.moc"
