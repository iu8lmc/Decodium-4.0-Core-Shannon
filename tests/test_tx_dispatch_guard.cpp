#include <QFile>
#include <QRegularExpression>
#include <QtTest>

namespace {

QString readSource(const QString& relativePath)
{
    QFile file(QStringLiteral(DECODIUM_SOURCE_DIR "/") + relativePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    QString source = QString::fromUtf8(file.readAll());
    if (relativePath == QStringLiteral("src/bridge/DecodiumBridge.cpp")) {
        const QString startTxSource = readSource(QStringLiteral("src/bridge/DecodiumBridgeStartTx.cpp"));
        const int startPoint = source.indexOf(QStringLiteral("// BRIDGE_START_TX_INSERTION_POINT"));
        if (startTxSource.isEmpty() || startPoint < 0) return {};
        source.insert(startPoint, startTxSource);
        const QString autoSequence = readSource(QStringLiteral("src/bridge/DecodiumBridgeAutoSequence.cpp"));
        const int sequencePoint = source.indexOf(QStringLiteral("// BRIDGE_LAB_INSERTION_POINT"));
        if (autoSequence.isEmpty() || sequencePoint < 0) return {};
        source.insert(sequencePoint, autoSequence);

        const QString completeTxSource = readSource(QStringLiteral("src/bridge/DecodiumBridgeCompleteTxPlayback.cpp"));
        const int completePoint = source.indexOf(QStringLiteral("// BRIDGE_COMPLETE_TX_INSERTION_POINT"));
        if (completeTxSource.isEmpty() || completePoint < 0) return {};
        source.insert(completePoint, completeTxSource);
        const QString tuneSource = readSource(QStringLiteral("src/bridge/DecodiumBridgeTune.cpp"));
        const int tunePoint = source.indexOf(QStringLiteral("// BRIDGE_TUNE_INSERTION_POINT"));
        if (tuneSource.isEmpty() || tunePoint < 0) return {};
        source.insert(tunePoint, tuneSource);
        const QString stopTxSource = readSource(QStringLiteral("src/bridge/DecodiumBridgeStopTx.cpp"));
        const int stopPoint = source.indexOf(QStringLiteral("// BRIDGE_STOP_TX_INSERTION_POINT"));
        if (stopTxSource.isEmpty() || stopPoint < 0) return {};
        source.insert(stopPoint, stopTxSource);
        const QString periodic = readSource(QStringLiteral("src/bridge/DecodiumBridgePeriodicTx.cpp"));
        const int periodicPosition = source.indexOf(QStringLiteral("void DecodiumBridge::autoSequenceStep("));
        if (periodic.isEmpty() || periodicPosition < 0) return {};
        source.insert(periodicPosition, periodic);
        const QString sendTx = readSource(QStringLiteral("src/bridge/DecodiumBridgeSendTx.cpp"));
        const int txPosition = source.indexOf(QStringLiteral("void DecodiumBridge::stopTx()"));
        if (sendTx.isEmpty() || txPosition < 0) return {};
        source.insert(txPosition, sendTx);
        const QString monitoring = readSource(QStringLiteral("src/bridge/DecodiumBridgeRxMonitoring.cpp"));
        if (monitoring.isEmpty()) return {};
        source.append(monitoring);
        const QString mode = readSource(QStringLiteral("src/bridge/DecodiumBridgeMode.cpp"));
        const int at = source.indexOf(QStringLiteral("void DecodiumBridge::setMonitoring(bool v)"));
        if (mode.isEmpty() || at < 0) return {};
        source.insert(at, mode);
    }
    return source;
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

class TestTxDispatchGuard final : public QObject
{
    Q_OBJECT

private slots:
    void commonGuardIsWiredIntoTxEntryPoints();
    void staleTx6RequiresAutoOrExplicitManualAuthority();
    void lifecycleTransitionsInvalidateDeferredRequests();
    void deferredCallbacksCheckRequestGeneration();
    void jttyUsesNativeManualDispatchAndBlocksGenericStart();
    void modeResetBatchesListAndTxRefreshes();
    void modeSelectorDefersClickWorkAndLabelsItsDelegate();
    void txPowerWheelUsesHeldRightButtonState();
    void enteringCwPreservesTheOperatorDial();
    void cwExitVerifiesRadioModeAfterStartupCw();
    void automaticCallsUseTheAudioFrequency();
    void listOnlyRowsLeaveNoTrace();
    void recognisedMessagesCallNobody();
    void aCallWithoutLocatorIsAnswered();
};

void TestTxDispatchGuard::commonGuardIsWiredIntoTxEntryPoints()
{
    const QString header = readSource(QStringLiteral("src/bridge/DecodiumBridge.h"));
    const QString cpp = readSource(QStringLiteral("src/bridge/DecodiumBridge.cpp"));
    QVERIFY(!header.isEmpty());
    QVERIFY(!cpp.isEmpty());

    QVERIFY(header.contains(QStringLiteral("void invalidateDeferredTxRequests(const QString& reason);")));
    QVERIFY(header.contains(QStringLiteral("bool txDispatchGuardAllows(const QString& reason);")));
    QVERIFY(header.contains(QStringLiteral("quint64 m_txRequestGeneration {0};")));
    QVERIFY(header.contains(QStringLiteral("int m_explicitManualTxRequest {0};")));

    const QString txEnableSource = readSource(QStringLiteral("src/bridge/DecodiumBridgeTxEnable.cpp"));
    const QString setTxEnabled = functionBody(
        txEnableSource,
        QStringLiteral("void DecodiumBridge::setTxEnabled(bool v)"),
        QStringLiteral("bool DecodiumBridge::txEnabled() const"));
    const QString startTx = functionBody(
        cpp,
        QStringLiteral("void DecodiumBridge::startTx()"),
        QStringLiteral("void DecodiumBridge::sendTx(int n)"));
    const QString periodicTx = functionBody(
        cpp,
        QStringLiteral("void DecodiumBridge::checkAndStartPeriodicTx()"),
        QStringLiteral("bool DecodiumBridge::isAutoCqBurstPureCq"));

    QVERIFY(setTxEnabled.contains(QStringLiteral("txDispatchGuardAllows")));
    QVERIFY(startTx.contains(QStringLiteral("txDispatchGuardAllows")));
    QVERIFY(periodicTx.contains(QStringLiteral("txDispatchGuardAllows")));
    QVERIFY(cpp.contains(QStringLiteral("armExplicitManualTxRequest(n, QStringLiteral(\"TX panel\"))")));
    const QString decodeClick = readSource(QStringLiteral("src/bridge/DecodiumBridgeDecodeClick.cpp"));
    QVERIFY(decodeClick.contains(QStringLiteral("armExplicitManualTxRequest(newCurrentTx")));
}

void TestTxDispatchGuard::staleTx6RequiresAutoOrExplicitManualAuthority()
{
    const QString cpp = readSource(QStringLiteral("src/bridge/DecodiumBridgeTxDispatchGuard.cpp"));
    QVERIFY(!cpp.isEmpty());

    const QString guard = functionBody(
        cpp,
        QStringLiteral("bool DecodiumBridge::txDispatchGuardAllows"),
        QStringLiteral("void DecodiumBridge::invalidateDeferredTxRequests"));
    QVERIFY(!guard.isEmpty());
    QVERIFY(guard.contains(QStringLiteral("m_currentTx == 6")));
    QVERIFY(guard.contains(QStringLiteral("!m_autoCqRepeat")));
    QVERIFY(guard.contains(QStringLiteral("!m_multiAnswerMode")));
    QVERIFY(guard.contains(QStringLiteral("explicitManual")));
    QVERIFY(guard.contains(QStringLiteral("m_txEnabled = false")));
    QVERIFY(guard.contains(QStringLiteral("blocked stale TX6")));
}

void TestTxDispatchGuard::lifecycleTransitionsInvalidateDeferredRequests()
{
    const QString cpp = readSource(QStringLiteral("src/bridge/DecodiumBridge.cpp"));
    QVERIFY(!cpp.isEmpty());

    const QString autoCq = functionBody(
        readSource(QStringLiteral("src/bridge/DecodiumBridgeAutoCqRepeat.cpp")),
        QStringLiteral("void DecodiumBridge::setAutoCqRepeat(bool v)"),
        QStringLiteral("bool DecodiumBridge::autoCallModeSupported() const"));
    const QString halt = functionBody(
        readSource(QStringLiteral("src/bridge/DecodiumBridgeHalt.cpp")),
        QStringLiteral("void DecodiumBridge::haltWithReason(const QString& reason)"),
        QStringLiteral("void DecodiumBridge::setTune(bool v)"));
    const QString resetQso = functionBody(
        readSource(QStringLiteral("src/bridge/DecodiumBridgeQsoReset.cpp")),
        QStringLiteral("void DecodiumBridge::resetQsoStateForNextSequence(bool preserveAutoTx)"),
        QStringLiteral("bool DecodiumBridge::finishAutoSequenceQsoFromCompletedSignoff"));
    const QString completedQso = functionBody(
        readSource(QStringLiteral("src/bridge/DecodiumBridgeQsoCompletion.cpp")),
        QStringLiteral("void DecodiumBridge::clearTxArmedAfterCompletedQso"),
        QStringLiteral("void DecodiumBridge::logQsoNow()"));

    QVERIFY(autoCq.contains(QStringLiteral("invalidateDeferredTxRequests")));
    QVERIFY(halt.contains(QStringLiteral("invalidateDeferredTxRequests")));
    QVERIFY(resetQso.contains(QStringLiteral("invalidateDeferredTxRequests")));
    QVERIFY(completedQso.contains(QStringLiteral("invalidateDeferredTxRequests")));
    const QString guardSource = readSource(QStringLiteral("src/bridge/DecodiumBridgeTxDispatchGuard.cpp"));
    QVERIFY(guardSource.contains(QStringLiteral("++m_txRequestGeneration")));
    QVERIFY(guardSource.contains(QStringLiteral("m_periodicTxCheckScheduled = false")));
    QVERIFY(guardSource.contains(QStringLiteral("m_syncTxRetryScheduled = false")));
}

void TestTxDispatchGuard::deferredCallbacksCheckRequestGeneration()
{
    const QString cpp = readSource(QStringLiteral("src/bridge/DecodiumBridge.cpp"));
    QVERIFY(!cpp.isEmpty());

    // Every timer-backed TX scheduler must capture the lifecycle generation
    // and drop its callback after HALT/QSO completion invalidates it.
    const QString rendezvous = readSource(QStringLiteral("src/bridge/DecodiumBridgeDecodeTxRendezvous.cpp"));
    QVERIFY(!rendezvous.isEmpty());
    const QString smartFt2 = readSource(QStringLiteral("src/bridge/DecodiumBridgeSmartFt2Scheduler.cpp"));
    QVERIFY(!smartFt2.isEmpty());
    QVERIFY(smartFt2.contains(QStringLiteral("requestGeneration != m_txRequestGeneration")));
    const QString syncSchedule = readSource(QStringLiteral("src/bridge/DecodiumBridgeSyncSchedule.cpp"));
    const QString txEnable = readSource(QStringLiteral("src/bridge/DecodiumBridgeTxEnable.cpp"));
    QVERIFY(!syncSchedule.isEmpty());
    QVERIFY(!txEnable.isEmpty());
    const int generationChecks = (cpp + rendezvous + smartFt2 + syncSchedule + txEnable).count(
        QStringLiteral("requestGeneration != m_txRequestGeneration"));
    QVERIFY2(generationChecks >= 8,
             qPrintable(QStringLiteral("only %1 deferred TX generation checks found")
                            .arg(generationChecks)));
    QVERIFY((cpp + syncSchedule + txEnable).contains(QStringLiteral("tryStartDeferredManualSyncTx")));
    QVERIFY(cpp.contains(QStringLiteral("TX guard")));
}

void TestTxDispatchGuard::jttyUsesNativeManualDispatchAndBlocksGenericStart()
{
    const QString header = readSource(QStringLiteral("src/bridge/DecodiumBridge.h"));
    const QString bridge = readSource(QStringLiteral("src/bridge/DecodiumBridge.cpp"));
    const QString app = readSource(QStringLiteral("src/app/main_qml.cpp"));
    QVERIFY(!header.isEmpty());
    QVERIFY(!bridge.isEmpty());
    QVERIFY(!app.isEmpty());

    QVERIFY(header.contains(QStringLiteral("void jttyPanelTransmitRequested(const QString& text);")));
    QVERIFY(header.contains(QStringLiteral("void jttyAbortRequested();")));
    QVERIFY(header.contains(QStringLiteral("void reportJttyPanelTransmitResult(bool accepted")));

    const QString startTx = functionBody(
        bridge,
        QStringLiteral("void DecodiumBridge::startTx()"),
        QStringLiteral("void DecodiumBridge::reportJttyPanelTransmitResult"));
    const QString sendTx = functionBody(
        bridge,
        QStringLiteral("void DecodiumBridge::sendTx(int n)"),
        QStringLiteral("QString DecodiumBridge::txMessage(int n) const"));
    const QString stopTx = functionBody(
        bridge,
        QStringLiteral("void DecodiumBridge::stopTx()"),
        QStringLiteral("void DecodiumBridge::startTune()"));
    const QString setMode = functionBody(
        bridge,
        QStringLiteral("void DecodiumBridge::setMode(const QString& v)"),
        QStringLiteral("void DecodiumBridge::setMonitoring(bool v)"));

    const QString preflight = readSource(QStringLiteral("src/bridge/DecodiumBridgeStartTxPreflight.cpp"));
    QVERIFY(startTx.contains(QStringLiteral("if (!startTxPreflight()) return;")));
    QVERIFY(preflight.contains(QStringLiteral("blocked generic JTTY TX path")));
    QVERIFY(sendTx.contains(QStringLiteral("forwarding explicit TX%1 to native controller")));
    QVERIFY(sendTx.contains(QStringLiteral("emit jttyPanelTransmitRequested(message);")));
    QVERIFY(sendTx.indexOf(QStringLiteral("emit jttyPanelTransmitRequested(message);"))
             < sendTx.indexOf(QStringLiteral("armExplicitManualTxRequest(n")));
    QVERIFY(stopTx.contains(QStringLiteral("emit jttyAbortRequested();")));
    QVERIFY(setMode.contains(QStringLiteral("application mode changed %1->%2")));

    QVERIFY(app.contains(QStringLiteral("&DecodiumBridge::jttyPanelTransmitRequested")));
    QVERIFY(app.contains(QStringLiteral("jtty.send (text)")));
    QVERIFY(app.contains(QStringLiteral("&DecodiumBridge::jttyAbortRequested")));
}

void TestTxDispatchGuard::modeResetBatchesListAndTxRefreshes()
{
    const QString header = readSource(QStringLiteral("src/bridge/DecodiumBridge.h"));
    const QString bridge = readSource(QStringLiteral("src/bridge/DecodiumBridge.cpp"));
    QVERIFY(!header.isEmpty());
    QVERIFY(!bridge.isEmpty());
    QVERIFY(header.contains(QStringLiteral("bool m_modeTransitionResetBatch {false};")));

    const QString setMode = functionBody(
        bridge,
        QStringLiteral("void DecodiumBridge::setMode(const QString& v)"),
        QStringLiteral("void DecodiumBridge::setMonitoring(bool v)"));
    QVERIFY(!setMode.isEmpty());
    const int batchBegin = setMode.indexOf(QStringLiteral("m_modeTransitionResetBatch = true;"));
    const int batchEnd = setMode.indexOf(
        QStringLiteral("profileModeStage(QStringLiteral(\"clear_tx_and_caller_models\"))"));
    const int decodeReset = setMode.indexOf(QStringLiteral("clearDecodeWindowsForModeChange"));
    const int finalTxRefresh = setMode.lastIndexOf(QStringLiteral("regenerateTxMessages();"));
    QVERIFY(batchBegin >= 0);
    QVERIFY(batchEnd > batchBegin);
    QVERIFY(decodeReset > batchEnd);
    QVERIFY(finalTxRefresh > decodeReset);

    const QString dxCallSource = readSource(QStringLiteral("src/bridge/DecodiumBridgeDxCall.cpp"));
    const QString dxCall = functionBody(
        dxCallSource,
        QStringLiteral("void DecodiumBridge::setDxCall(const QString& v)"),
        QStringLiteral("#undef bridgeDiagnosticOneLine"));
    QVERIFY(dxCall.contains(QStringLiteral("if (!m_modeTransitionResetBatch)")));
    QVERIFY(dxCall.contains(QStringLiteral("for (int i = 0; i < m_decodeList.size(); ++i)")));
    QVERIFY(dxCall.contains(QStringLiteral("regenerateTxMessages();")));

    const QString txSource = readSource(QStringLiteral("src/bridge/DecodiumBridgeTxMessages.cpp"));
    const QStringList txSignatures {
        QStringLiteral("void DecodiumBridge::setTx1("),
        QStringLiteral("void DecodiumBridge::setTx2("),
        QStringLiteral("void DecodiumBridge::setTx3("),
        QStringLiteral("void DecodiumBridge::setTx4("),
        QStringLiteral("void DecodiumBridge::setTx5("),
        QStringLiteral("void DecodiumBridge::setTx6(")};
    for (qsizetype i = 0; i < txSignatures.size(); ++i) {
        const QString nextSignature = i + 1 < txSignatures.size()
            ? txSignatures.at(i + 1)
            : QStringLiteral("QString DecodiumBridge::txMessage(int n) const");
        const QString setter = functionBody(txSource, txSignatures.at(i), nextSignature);
        QVERIFY2(setter.contains(QStringLiteral("if (!m_modeTransitionResetBatch)")),
                 qPrintable(txSignatures.at(i)));
        QVERIFY(setter.contains(QStringLiteral("invalidateTxAudioCache();")));
        QVERIFY(setter.contains(QStringLiteral("scheduleTxAudioPrecompute();")));
    }
}

void TestTxDispatchGuard::modeSelectorDefersClickWorkAndLabelsItsDelegate()
{
    const QString txPanel = readSource(QStringLiteral("qml/decodium/components/TxPanel.qml"));
    const QString combo = readSource(QStringLiteral("qml/decodium/components/StyledComboBox.qml"));
    QVERIFY(!txPanel.isEmpty());
    QVERIFY(!combo.isEmpty());

    const int applyStart = txPanel.indexOf(QStringLiteral("function scheduleModeSelection(mode)"));
    const int applyEnd = txPanel.indexOf(QStringLiteral("function scheduleModeUiRefresh()"), applyStart);
    QVERIFY(applyStart >= 0);
    QVERIFY(applyEnd > applyStart);
    const QString applyMode = txPanel.mid(applyStart, applyEnd - applyStart);
    QVERIFY(applyMode.contains(QStringLiteral("Qt.callLater")));
    QVERIFY(applyMode.contains(QStringLiteral("txPanel.engine.mode = mode")));

    const int selectorStart = txPanel.indexOf(QStringLiteral("StyledComboBox {\n                                id: modeSelector"));
    const int selectorEnd = txPanel.indexOf(QStringLiteral("font.bold: true"), selectorStart);
    QVERIFY(selectorStart >= 0);
    QVERIFY(selectorEnd > selectorStart);
    const QString selector = txPanel.mid(selectorStart, selectorEnd - selectorStart);
    QVERIFY(selector.contains(QStringLiteral("txPanel.scheduleModeSelection(selectedMode)")));
    QVERIFY(!selector.contains(QStringLiteral("engine.mode = selectedMode")));
    QVERIFY(selector.contains(QStringLiteral("txPanel.scheduleModeUiRefresh()")));

    QVERIFY(combo.contains(QStringLiteral("control.objectName + \".item.\" + index")));
}

void TestTxDispatchGuard::txPowerWheelUsesHeldRightButtonState()
{
    const QString txPanel = readSource(QStringLiteral("qml/decodium/components/TxPanel.qml"));
    QVERIFY(!txPanel.isEmpty());
    QVERIFY(txPanel.contains(QStringLiteral("property bool rightButtonHeld: false")));
    QVERIFY(txPanel.contains(QStringLiteral("rightButtonHeld = true")));
    QVERIFY(txPanel.contains(QStringLiteral("rightButtonHeld = false")));
    QVERIFY(txPanel.contains(QStringLiteral("|| (pressedButtons & Qt.RightButton)")));
    QVERIFY(txPanel.contains(QStringLiteral("|| (wheel.buttons & Qt.RightButton)")));
    QVERIFY(txPanel.contains(QStringLiteral("txPanel.nudgeTxPwr(deltaY > 0)")));
}

void TestTxDispatchGuard::enteringCwPreservesTheOperatorDial()
{
    const QString bridge = readSource(QStringLiteral("src/bridge/DecodiumBridge.cpp"));
    QVERIFY(!bridge.isEmpty());

    const QString setMode = functionBody(
        bridge,
        QStringLiteral("void DecodiumBridge::setMode(const QString& v)"),
        QStringLiteral("void DecodiumBridge::setMonitoring(bool v)"));
    QVERIFY(!setMode.isEmpty());

    // Switching application mode to CW changes the radio mode but must not
    // select the band's QRP/calling frequency.  Those frequencies are still
    // used by an explicit band change performed while CW is active.
    const int preservePolicy = setMode.indexOf(QStringLiteral("bool const preserveOperatorDial"));
    const int preserveCw = setMode.indexOf(
        QStringLiteral("normalizedMode == QStringLiteral(\"CW\")"), preservePolicy);
    const int preserveFrequency = setMode.indexOf(
        QStringLiteral("m_bandManager->updateFromFrequency(m_frequency)"), preservePolicy);
    const int automaticQsy = setMode.indexOf(
        QStringLiteral("m_bandManager->updateForMode(bandMode)"), preservePolicy);
    QVERIFY(preservePolicy >= 0);
    QVERIFY(preserveCw > preservePolicy);
    QVERIFY(preserveFrequency > preserveCw);
    QVERIFY(automaticQsy > preserveFrequency);
}

void TestTxDispatchGuard::cwExitVerifiesRadioModeAfterStartupCw()
{
    const QString bridge = readSource(QStringLiteral("src/bridge/DecodiumBridge.cpp"));
    const QString manager = readSource(QStringLiteral("src/radio/DecodiumTransceiverManager.cpp"));
    QVERIFY(!bridge.isEmpty());
    QVERIFY(!manager.isEmpty());

    const QString setMode = functionBody(
        bridge,
        QStringLiteral("void DecodiumBridge::setMode(const QString& v)"),
        QStringLiteral("void DecodiumBridge::setMonitoring(bool v)"));
    QVERIFY(!setMode.isEmpty());

    // A mode restored from the physical rig at startup has no earlier local
    // CW entry snapshot. Its return target must still be verified, otherwise
    // a delayed CAT state report can put the desired state back to CW.
    QVERIFY(setMode.contains(QStringLiteral("reportedCatModeBeforeChange")));
    QVERIFY(setMode.contains(QStringLiteral("leavingReportedRigCw")));
    QVERIFY(setMode.contains(QStringLiteral("leavingCw || leavingReportedRigCw")));
    QVERIFY(setMode.contains(QStringLiteral("reportedCatModeBeforeChange == QStringLiteral(\"CW\")")));
    QVERIFY(setMode.contains(QStringLiteral("reportedCatModeBeforeChange == QStringLiteral(\"CW-R\")")));
    QVERIFY(setMode.contains(QStringLiteral("QString cwExitVerifyMode;")));
    QVERIFY(setMode.contains(QStringLiteral("cwExitVerifyMode = cwExitRestoreMode;")));
    QVERIFY(setMode.contains(QStringLiteral("kCwExitVerifyDelaysMs[] = {700, 1700}")));
    QVERIFY(setMode.contains(QStringLiteral("mode-change/cw-exit-verify")));
    QVERIFY(setMode.contains(QStringLiteral("setRigMode() always writes desired PTT=false")));

    // A CAT update emitted before the mode request may be delivered to the
    // GUI afterwards. Its physical values remain observable, but its old CW
    // mode must not replace the newer desired DATA-U/USB transaction.
    QVERIFY(manager.contains(QStringLiteral(
        "latestRequestedSequence =\n                    d->seqNum.load(std::memory_order_acquire)")));
    QVERIFY(manager.contains(QStringLiteral(
        "crossedInTransit = sequence < latestRequestedSequence")));
    const int guardedMerge = manager.indexOf(QStringLiteral("if (!crossedInTransit)"));
    const int desiredMerge = manager.indexOf(QStringLiteral("d->desired = state;"));
    QVERIFY(guardedMerge >= 0);
    QVERIFY(desiredMerge > guardedMerge);
    QVERIFY(manager.contains(QStringLiteral(
        "Crossed CAT update kept for telemetry; desired state preserved")));
}

void TestTxDispatchGuard::automaticCallsUseTheAudioFrequency()
{
    // Field 3 of a parsed row counts from the bottom of the decode range, 200 Hz
    // by default. RX must go where the station is, like after a double click: field 7.
    const QRegularExpression relative(
        QStringLiteral("\\bf(ields)?(\\[3\\]|\\.(at|value)\\(3\\))"));
    for (const char* name : {"AutoCallSelect", "ResumeReply", "TargetCallSettings"}) {
        const QString source = readSource(
            QStringLiteral("src/bridge/DecodiumBridge%1.cpp").arg(QLatin1String(name)));
        QVERIFY2(source.contains(QStringLiteral("processDecodeDoubleClick(")), name);
        QVERIFY2(source.contains(QStringLiteral("value(7).toInt()")), name);
        QVERIFY2(!relative.match(source).hasMatch(), name);
    }
}

void TestTxDispatchGuard::listOnlyRowsLeaveNoTrace()
{
    // Rows of the second search are drawn and nothing else: they must not change
    // what the application does with the ordinary decodes that follow.
    const QString ft8Ready = readSource(QStringLiteral("src/bridge/DecodiumBridgeFt8Ready.cpp"));
    const QString ft2Ready = readSource(QStringLiteral("src/bridge/DecodiumBridgeFt2AsyncReady.cpp"));
    QVERIFY(ft8Ready.contains(QRegularExpression(QStringLiteral(
        "\"ft8-ui\"\\),\\s*&reportConflictReason,\\s*!rowListOnly\\)"))));
    QVERIFY(ft2Ready.contains(QRegularExpression(QStringLiteral(
        "\"ft2-ui\"\\),\\s*&reportConflictReason,\\s*!rowListOnly\\)"))));

    const QString ghostFilter = readSource(QStringLiteral("src/bridge/DecodiumBridgeGhostFilter.cpp"));
    QVERIFY(ghostFilter.contains(QStringLiteral("isListOnly(entry) ? listOnly : ordinary;")));
    QVERIFY(ghostFilter.contains(QStringLiteral("own.add(")) && !ghostFilter.contains(QStringLiteral("ordinary.add(")));

    // Once the message has been read the row counts, also when a filter hides the new ones.
    const QString dedup = readSource(QStringLiteral("src/bridge/DecodiumBridgeDecodeDedup.cpp"));
    QVERIFY(dedup.contains(QRegularExpression(QStringLiteral(
        "    if \\(NativeDecodeSecondaryWork::promote\\(m_decodeList, [^{]*\\{[^}]*\\} else if \\(visible\\)"))));

    const QString worldMap = readSource(QStringLiteral("src/bridge/DecodiumBridgeWorldMapEntry.cpp"));
    QVERIFY(worldMap.contains(QStringLiteral("if (!entryGrid.isEmpty() && !listOnly)")));

    // A slow FT4 second search is not a late decode.
    const QString backlog = functionBody(
        readSource(QStringLiteral("src/bridge/DecodiumBridgeDecodeBacklog.cpp")),
        QStringLiteral("bool DecodiumBridge::ft4LiveDecodeBacklogActive("), QStringLiteral("\n}\n"));
    QVERIFY(backlog.contains(QStringLiteral("m_ft8DeepInTxSerials.contains(serial)")));
    QCOMPARE(ft8Ready.count(QStringLiteral("if (ft4LiveCallback && elapsedMs")), qsizetype(3));
}

void TestTxDispatchGuard::recognisedMessagesCallNobody()
{
    // A message that was recognised from memory proves that the station is still there. It must
    // not start a call, open a slot or close a QSO: each way into a transmission asks first.
    const QString rule = QStringLiteral("isRecognisedDecode(");
    const struct { const char* file; const char* function; const char* before; } ways[] = {
        {"AutoCallSelect", "bool DecodiumBridge::tryAutoCallFromRows(", "fields.at(4)"},
        {"ResumeReply", "bool DecodiumBridge::tryResumeQsoOnReply(", "f[4]"},
        {"TargetCallSettings", "bool DecodiumBridge::targetCallRowsContainTarget(", "f[4]"},
        {"MamCaller", "void DecodiumBridge::maybeEnqueueMamCallerFromDecode(", "enqueue"},
        {"MamIngest", "void DecodiumBridge::mamIngestDecode(", "mayFeedRescuedDecodeToSequencer("},
        {"AutoSequence", "void DecodiumBridge::autoSequenceStep(", "mayFeedRescuedDecodeToSequencer("},
        {"WaitPounce", "bool DecodiumBridge::tryStartWaitPounceFromEntry(", "return false;"},
    };
    for (auto const& way : ways) {
        const QString source = readSource(
            QStringLiteral("src/bridge/DecodiumBridge%1.cpp").arg(QLatin1String(way.file)));
        const qsizetype start = source.indexOf(QLatin1String(way.function));
        QVERIFY2(start >= 0, way.file);
        const qsizetype asked = source.indexOf(rule, start);
        const qsizetype used = source.indexOf(QLatin1String(way.before), start);
        QVERIFY2(asked > start && used > start, way.file);
        QVERIFY2(asked < used || QLatin1String(way.file) == QLatin1String("WaitPounce"), way.file);
    }
    // Nor may it prepare one: to the rest of the bridge it is a list-only row, in every pass,
    // and only a message that the sequencer has used wakes the transmitter.
    for (const char* name : {"Ft8Ready", "Ft2AsyncReady"}) {
        const QString source = readSource(
            QStringLiteral("src/bridge/DecodiumBridge%1.cpp").arg(QLatin1String(name)));
        QVERIFY2(source.contains(QRegularExpression(QStringLiteral(
            "bool const rowListOnly = \\w+ \\|\\| (recognised|isRecognisedDecode\\(f\\.value\\(5\\)\\));"))), name);
        QVERIFY2(source.contains(QStringLiteral("recognisedMessageCounts(")), name);
    }
    QVERIFY(readSource(QStringLiteral("src/bridge/DecodiumBridgeMamIngest.cpp")).contains(
        QRegularExpression(QStringLiteral("s\\.lastHeardMs = nowMs;\\s*if \\(recognised\\) return;"))));
    QVERIFY(functionBody(readSource(QStringLiteral("src/bridge/DecodiumBridgePskReporter.cpp")),
                         QStringLiteral("void DecodiumBridge::maybeQueuePskReporterSpot("),
                         QStringLiteral("\n}\n")).contains(QStringLiteral("isListOnly(entry)")));

    const QString rules = readSource(QStringLiteral("src/bridge/DecodeValidationRules.cpp"));
    QVERIFY(rules.contains(QStringLiteral("QLatin1String(\"8\")")) && rules.contains(QStringLiteral("QLatin1String(\"9\")")));
    // The old window, which decodes FT4 on macOS, takes every row as read.
    QVERIFY(functionBody(readSource(QStringLiteral("widgets/mainwindow.cpp")),
                         QStringLiteral("void MainWindow::processFt4DecodedRows ("), QStringLiteral("readFromStdout"))
                .contains(QStringLiteral("!row.endsWith (QStringLiteral (\" a8\"))")));
}

void TestTxDispatchGuard::aCallWithoutLocatorIsAnswered()
{
    // "<K1ABC> II8IHBC" has no room for the locator, and FT8 and FT4 bring it without brackets.
    // The list shows it, the sequence, MAM and a double click answer with the report.
    QVERIFY(readSource(QStringLiteral("src/bridge/DecodiumBridgeDecodeSemantic.cpp")).contains(
        QStringLiteral("callAlone = tokens.size() == 2 && (hashedCallInMessage || tokenIsMine(0));")));
    QVERIFY(functionBody(readSource(QStringLiteral("src/bridge/DecodiumBridgeAutoSequence.cpp")),
                         QStringLiteral("} else if (calledWithoutLocator && "), QStringLiteral("} else"))
                .contains(QStringLiteral("nextTx = 2;")));
    QVERIFY(readSource(QStringLiteral("src/bridge/DecodiumBridgeMamIngest.cpp")).contains(
        QStringLiteral("if (!hasGrid && !plainReportReply && tokens.size() > 2) {")));
    QVERIFY(readSource(QStringLiteral("src/bridge/DecodiumBridgeDecodeClick.cpp")).contains(
        QStringLiteral("if (parts.size() == 2 && incomingDirectedToMe) newCurrentTx = 2;")));
}

QTEST_MAIN(TestTxDispatchGuard)
#include "test_tx_dispatch_guard.moc"
