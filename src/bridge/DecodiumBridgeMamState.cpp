#include "DecodiumBridge.h"
#include "DecodiumLegacyBackend.h"
#include "DecodiumProfileSettings.h"
#include "FtxMessageHelpers.h"
#include "MamTxPayloadPolicy.h"

void decodiumBridgeWriteProfileSettingsAsync(QString profileName, QVariantMap values);

void decodiumBridgeMamQueueLog(const QString&);

bool DecodiumBridge::multiStreamActive() const
{
    return decodium::mamtx::multiStreamPayloadIsActive(
        mamMultiStreamSequencerActive(), m_mamMessages, m_mamF0sHz);
}

// 1.0.365+ — modi ammessi al MAM multi-stream. FT8 (path sync), FT4 (path
// sync via onFt4DecodeReady->onFt8DecodeReady), FT2 (path async: i decode
// arrivano da onFt2AsyncDecodeReady, il TX dal boundary di onPeriodTimer ->
// checkAndStartPeriodicTx -> mamDispatchPeriod). Default OFF resta byte-
// identico: il gate scatta solo se anche m_mamMultiStream e' true.
bool DecodiumBridge::isMamMultiStreamMode() const
{
    QString const m = m_mode.trimmed().toUpper();
    return m == QStringLiteral("FT8")
        || m == QStringLiteral("FT4")
        || m == QStringLiteral("FT2");
}

void DecodiumBridge::setMamMultiStream(bool on)
{
    setMamMultiStreamState(on, true, true);
}

bool DecodiumBridge::setMamMultiStreamState(bool on,
                                            bool persistSettings,
                                            bool notifyDigiPileup)
{
    if (m_mamMultiStream == on) {
        return false;
    }
    QString const profileName = persistSettings
        ? decodium::activeSettingsProfileName() : QString();
    m_mamMultiStream = on;
    if (!on) {
        // OFF: smonta tutto lo stato multi-stream. m_mamMessages/m_mamF0sHz
        // vuoti -> multiStreamActive() torna false -> seam TX mono invariato.
        m_mamSlots.clear();
        m_mamLateReportRecoveries.clear();
        clearMamPendingTxPayload(QStringLiteral("multi-stream-disabled"));
    }
    if (persistSettings) {
        decodiumBridgeWriteProfileSettingsAsync(
            profileName, {{QStringLiteral("MamMultiStream"), on}});
    }
    // A running AutoCQ session may have armed legacy AutoCQ before this toggle
    // changed. Reapply it so macOS releases the legacy mono sequencer.
    if (usingLegacyBackendForTx() && legacyBackendAvailable()) {
        m_legacyBackend->setAutoCq(on ? false : m_autoCqRepeat);
        m_legacyBackend->setTxEnabled(on ? false : m_txEnabled);
        // The regular legacy state timer will observe these two direct
        // commands. Starting a refresh burst here adds an immediate full
        // bridge/UI reconciliation to the PILEUP click.
        if (!m_legacyStateTimer || !m_legacyStateTimer->isActive()) {
            scheduleLegacyStateRefreshBurst();
        }
    }
    if (on && m_monitoring && (m_autoCqRepeat || m_multiAnswerMode)) {
        quint64 const sessionId = ++m_periodTimerSessionId;
        armPeriodTimerForCurrentMode(sessionId, QStringLiteral("MAM multi-stream enabled"));
    }
    emit mamMultiStreamChanged();
    if (notifyDigiPileup) {
        emit digiPileupChanged();
    }
    emit mamActiveSlotsChanged();
    decodiumBridgeMamQueueLog(QStringLiteral("MAM multi-stream sequencer toggled: %1").arg(on ? 1 : 0));
    return true;
}

QString DecodiumBridge::mamBuildSlotMessage(MamQsoSlot& s)
{
    return standardFtxQsoMessage(s.currentTx, s.callFull, m_callsign,
                                 m_grid.left(4), s.reportSent,
                                 m_sendRR73, m_quickQsoEnabled,
                                 m_mode);
}


void DecodiumBridge::setMultiAnswerMode(bool v)
{
    if (v && m_autoCallEnabled) {
        setAutoCallEnabled(false);
    }
    if (m_multiAnswerMode == v) {
        return;
    }

    m_multiAnswerMode = v;
    if (m_multiAnswerMode) {
        clearManualTxHold(QStringLiteral("mam-enabled"));
    } else if (!m_autoCqRepeat) {
        clearCallerQueue();
        clearAutoCqPartnerLock();
        clearPendingAutoLogSnapshot();
        clearLateAutoLogSnapshot();
        clearPendingAutoSeqTx(QStringLiteral("mam-disabled"));
        clearMamPendingTxPayload(QStringLiteral("mam-disabled"));
    }
    decodiumBridgeMamQueueLog(QStringLiteral("MultiAnswerMode: %1").arg(m_multiAnswerMode ? 1 : 0));
    emit multiAnswerModeChanged();
}

