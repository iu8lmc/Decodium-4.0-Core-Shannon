#include <QFile>
#include <QJSEngine>
#include <QJSValue>
#include <QtTest>

namespace {

QString readSource(const QString& relativePath)
{
    QFile file(QStringLiteral(DECODIUM_SOURCE_DIR "/") + relativePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(file.readAll());
}

QString functionBody(const QString& source, const QString& signature,
                     const QString& nextSignature)
{
    const int start = source.indexOf(signature);
    if (start < 0)
        return {};
    const int end = source.indexOf(nextSignature, start + signature.size());
    return source.mid(start, end > start ? end - start : -1);
}

} // namespace

class TestWaterfallSignalSelection final : public QObject
{
    Q_OBJECT

private slots:
    void cwRightClickSelectsTheActualDecoderTone();
    void cwSelectionCanReturnToAutomaticSearch();
    void markerAndOperatorHintRemainVisible();
    void cwHidesTheTransmitMarkerWithoutHidingTheReceiveMarker();
    void cwHoldOverridesOnlyTheAudioReceiveMarker();
    void cwHoldReusesTheReceiveLineAndLabelInBothRenderers();
    void cwStationsUseGreenAndRespectCustomColours();
};

void TestWaterfallSignalSelection::cwRightClickSelectsTheActualDecoderTone()
{
    const QString waterfall = readSource(QStringLiteral("qml/decodium/components/Waterfall.qml"));
    QVERIFY(!waterfall.isEmpty());

    const QString select = functionBody(
        waterfall,
        QStringLiteral("function selectReceiveSignal(freq)"),
        QStringLiteral("function clearCwSignalSelection()"));
    QVERIFY(select.contains(QStringLiteral("bridge.setRxAudioFreqFromClick(clean)")));
    QVERIFY(select.contains(QStringLiteral("cwModule.ensureStarted()")));
    QVERIFY(select.contains(QStringLiteral("cwModule.decoderToneLock = clean")));
    QVERIFY(select.indexOf(QStringLiteral("cwModule.ensureStarted()"))
             < select.indexOf(QStringLiteral("cwModule.decoderToneLock = clean")));
    QVERIFY(waterfall.contains(QStringLiteral("waterfallPanel.selectReceiveSignal(freq)")));
}

void TestWaterfallSignalSelection::cwSelectionCanReturnToAutomaticSearch()
{
    const QString waterfall = readSource(QStringLiteral("qml/decodium/components/Waterfall.qml"));
    const QString clear = functionBody(
        waterfall,
        QStringLiteral("function clearCwSignalSelection()"),
        QStringLiteral("function setPaletteIndex("));
    QVERIFY(clear.contains(QStringLiteral("cwModule.decoderToneLock = 0")));
    QVERIFY(waterfall.contains(QStringLiteral("waterfallPanel.clearCwSignalSelection()")));
}

void TestWaterfallSignalSelection::markerAndOperatorHintRemainVisible()
{
    const QString waterfall = readSource(QStringLiteral("qml/decodium/components/Waterfall.qml"));
    QVERIFY(waterfall.contains(QStringLiteral("id: cwDecoderLockMarker")));
    QVERIFY(waterfall.contains(QStringLiteral("id: cwSignalSelectionControl")));
    QVERIFY(waterfall.contains(QStringLiteral("CW: right-click signal")));
    QVERIFY(waterfall.contains(QStringLiteral("This does not retune the radio.")));
}

void TestWaterfallSignalSelection::cwHidesTheTransmitMarkerWithoutHidingTheReceiveMarker()
{
    const QString qml = readSource(QStringLiteral("qml/decodium/components/Waterfall.qml"));
    const QString source = readSource(QStringLiteral("src/ui/PanadapterItem.cpp"));
    const QString header = readSource(QStringLiteral("src/ui/PanadapterItem.hpp"));
    QVERIFY(qml.contains(QStringLiteral("showTxMarker:   !waterfallPanel.cwModeActive")));
    QVERIFY(qml.contains(QStringLiteral("waterfallPanel.selectReceiveSignal(freq)")));
    QVERIFY(header.contains(QStringLiteral("bool  m_showTxMarker = true")));
    QCOMPARE(source.count(QStringLiteral("bool const txVisible = m_showTxMarker && txX >= 0 && txX < w")), 2);
    QVERIFY(source.contains(QStringLiteral("ev->button() == Qt::LeftButton && m_showTxMarker")));
    QVERIFY(source.contains(QStringLiteral("ev->button() == Qt::RightButton")));
}

void TestWaterfallSignalSelection::cwHoldOverridesOnlyTheAudioReceiveMarker()
{
    const QString qml = readSource(QStringLiteral("qml/decodium/components/Waterfall.qml"));
    // Evaluate the actual QML bindings with independent RX and decoder values.
    const auto binding = [&](const QString& key, const QString& next) {
        return functionBody(qml, key, next).mid(key.size()).trimmed();
    };
    const QString hzKey = QStringLiteral("readonly property int rxMarkerHz:");
    const QString colorKey = QStringLiteral("readonly property color rxMarkerColor:");
    const QString heldKey = QStringLiteral("cwHeldToneHz:");
    const QString autoKey = QStringLiteral("cwAutoToneHz:");
    const QString audio = binding(QStringLiteral("readonly property bool cwAudioView:"), heldKey);
    const QString held = binding(heldKey, autoKey);
    const QString automatic = binding(autoKey, hzKey);
    const QString hz = binding(hzKey, colorKey);
    const QString color = binding(colorKey, QStringLiteral("rxFreq:"));
    QVERIFY(!audio.isEmpty() && !held.isEmpty() && !automatic.isEmpty() && !hz.isEmpty() && !color.isEmpty());
    QJSEngine engine;
    const auto setup = engine.evaluate(QStringLiteral(
        "var waterfallPanel = { cwModeActive: true };"
        "var bridge = { rtlSdrRfView: false, rxFrequency: 1500, txFrequency: 1800 };"
        "var cwModule = { heldDecoderTone: 0, autoDecoderTone: 0 };"
        "function marker(rxFreq) {"
        "  var cwAudioView = (%1);"
        "  var cwHeldToneHz = (%2);"
        "  var cwAutoToneHz = (%3);"
        "  return [(%4), (%5)].join(',');"
        "}").arg(audio, held, automatic, hz, color));
    QVERIFY2(!setup.isError(), qPrintable(setup.toString()));
    QCOMPARE(engine.evaluate("marker(bridge.rxFrequency)").toString(), QStringLiteral("1500,#00e5ff"));
    QCOMPARE(engine.evaluate("cwModule.autoDecoderTone = 617; marker(bridge.rxFrequency)").toString(),
             QStringLiteral("617,#00e5ff"));
    QCOMPARE(engine.evaluate("cwModule.heldDecoderTone = 617; marker(bridge.rxFrequency)").toString(),
             QStringLiteral("617,#ffff00"));
    QCOMPARE(engine.evaluate("cwModule.heldDecoderTone = 0; cwModule.autoDecoderTone = 617;"
                             "marker(bridge.rxFrequency)").toString(), QStringLiteral("617,#00e5ff"));
    QCOMPARE(engine.evaluate("cwModule.autoDecoderTone = 875; marker(bridge.rxFrequency)").toString(),
             QStringLiteral("875,#00e5ff"));
    QCOMPARE(engine.evaluate("bridge.rxFrequency + ',' + bridge.txFrequency").toString(),
             QStringLiteral("1500,1800"));
    QCOMPARE(engine.evaluate("bridge.rtlSdrRfView = true; marker(14025000)").toString(),
             QStringLiteral("14025000,#00e5ff"));
    QCOMPARE(engine.evaluate("bridge.rtlSdrRfView = false; waterfallPanel.cwModeActive = false; marker(1500)").toString(),
             QStringLiteral("1500,#00e5ff"));
    QCOMPARE(engine.evaluate("waterfallPanel.cwModeActive = true; marker(1700)").toString(),
             QStringLiteral("875,#00e5ff"));
    QCOMPARE(engine.evaluate("cwModule.autoDecoderTone = 0; marker(1700)").toString(),
             QStringLiteral("1700,#00e5ff"));
    QCOMPARE(engine.evaluate("cwModule.heldDecoderTone = 875; marker(1700)").toString(),
             QStringLiteral("875,#ffff00"));
    QCOMPARE(engine.evaluate("bridge.rtlSdrRfView = true; marker(14025000)").toString(),
             QStringLiteral("14025000,#00e5ff"));

    const auto manual = functionBody(qml, QStringLiteral("id: cwDecoderLockMarker"), QStringLiteral("id: txMarkerLine"));
    QVERIFY(manual.contains(QStringLiteral("waterfallDisplay.cwHeldToneHz <= 0 && toneHz > 0")));
    QCOMPARE(qml.count(QStringLiteral("xForFreq(waterfallDisplay.rxMarkerHz)")), 2);
    QVERIFY(qml.contains(QStringLiteral("text: \"RX \" + waterfallDisplay.rxMarkerHz")));
}

void TestWaterfallSignalSelection::cwHoldReusesTheReceiveLineAndLabelInBothRenderers()
{
    const auto source = readSource(QStringLiteral("src/ui/PanadapterItem.cpp"));
    QVERIFY(source.contains(QStringLiteral("return {heldToneHz, QColor(255, 255, 0)")));
    QVERIFY(source.contains(QStringLiteral("autoToneHz > 0 ? autoToneHz : rxFreq, QColor(0, 229, 255)")));
    QCOMPARE(source.count(QStringLiteral("rxMarkerFor(m_rxFreq, m_cwHeldToneHz, m_cwAutoToneHz)")), 2);
    QCOMPARE(source.count(QStringLiteral("rxX = fToX(rx.hz)")), 2);
    QCOMPARE(source.count(QStringLiteral("rx.drawLine(p, rxX, h)")), 2);
    QCOMPARE(source.count(QStringLiteral("QStringLiteral(\"RX %1\").arg(rx.hz), rx.color")), 2);
}

void TestWaterfallSignalSelection::cwStationsUseGreenAndRespectCustomColours()
{
    const QString qml = readSource(QStringLiteral("qml/decodium/components/Waterfall.qml"));
    const QString station = functionBody(qml, QStringLiteral("function onDecodedStation(call, audioHz)"),
                                         QStringLiteral("function onDecodedStationsCleared()"));
    const QString color = functionBody(qml, QStringLiteral("function decodeColor(label)"),
                                       QStringLiteral("property var cachedFrequencyGridModel"));
    QVERIFY(!station.isEmpty() && !color.isEmpty());
    QJSEngine engine;
    QJSValue setup = engine.evaluate(QStringLiteral(
        "var waterfallPanel = { cwModeActive: true, cwDecodeLabels: [], "
        "isValidClickableAudioFreq: function(f) { return f >= 200 && f <= 3200; }, "
        "refreshDecodeLabels: function() {} };"
        "var waterfallDisplay = { labelUseCustomColor: false, labelColor: '#ffffff' };"));
    QVERIFY2(!setup.isError(), qPrintable(setup.toString()));
    QJSValue declared = engine.evaluate(station + QLatin1Char('\n') + color);
    QVERIFY2(!declared.isError(), qPrintable(declared.toString()));
    QJSValue result = engine.evaluate(QStringLiteral(
        "onDecodedStation('YI1CW', 600);"
        "decodeColor(waterfallPanel.cwDecodeLabels[0]);"));
    QVERIFY2(!result.isError(), qPrintable(result.toString()));
    QCOMPARE(result.toString(), QStringLiteral("#00e664"));
    result = engine.evaluate(QStringLiteral(
        "onDecodedStation('YI1CW', 800);"
        "[waterfallPanel.cwDecodeLabels.length, waterfallPanel.cwDecodeLabels[0].freq,"
        "decodeColor(waterfallPanel.cwDecodeLabels[0])].join(',');"));
    QCOMPARE(result.toString(), QStringLiteral("1,800,#00e664"));
    QCOMPARE(engine.evaluate(QStringLiteral(
        "waterfallDisplay.labelUseCustomColor=true;"
        "decodeColor(waterfallPanel.cwDecodeLabels[0]);")).toString(), QStringLiteral("#ffffff"));
    QCOMPARE(engine.evaluate(QStringLiteral(
        "waterfallDisplay.labelUseCustomColor=false;"
        "decodeColor({call:'K1ABC'});")).toString(), QStringLiteral("#00c8ff"));
    QCOMPARE(engine.evaluate(QStringLiteral(
        "waterfallPanel.cwModeActive=false; onDecodedStation('K1ABC', 1000);"
        "waterfallPanel.cwDecodeLabels.length;")).toInt(), 1);
}

QTEST_GUILESS_MAIN(TestWaterfallSignalSelection)
#include "test_waterfall_signal_selection.moc"
