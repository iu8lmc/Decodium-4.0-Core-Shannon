#include "DecodiumBridge.h"
#include "BridgeConfigConstants.h"
#include <QRandomGenerator>

void decodiumBridgeHoundTxPrepareLog(const QString& message);

bool DecodiumBridge::prepareHoundTxSelectionForStart(const QString& reason)
{
    if (m_specialOperationActivity != kSpecialOpHound) {
        return true;
    }

    // Also enforce the second slot on the bridge-owned remote TX path.
    if (m_mode == QStringLiteral("FT8") && m_decoPortUseRemote) {
        setTxPeriod(0);
        setAlt12Enabled(false);
    }
    int const desiredTx = (m_currentTx == 3) ? 3 : 1;
    if (m_currentTx != desiredTx) {
        decodiumBridgeHoundTxPrepareLog(QStringLiteral("Hound TX: forcing TX%1 before %2 (requested TX%3)")
                      .arg(desiredTx)
                      .arg(reason)
                      .arg(m_currentTx));
        if (!selectCurrentTxIfAllowed(desiredTx, QStringLiteral("Hound TX prepare"))) {
            return false;
        }
    }

    auto payloadForTx = [this, desiredTx]() {
        return (desiredTx == 3 ? m_tx3 : m_tx1).trimmed();
    };

    QString payload = payloadForTx();
    bool badPayload = payload.contains(QStringLiteral("bad message"), Qt::CaseInsensitive);
    if ((payload.isEmpty() || badPayload) && !m_dxCall.trimmed().isEmpty()) {
        decodiumBridgeHoundTxPrepareLog(QStringLiteral("Hound TX: regenerating TX messages before %1 (tx=%2)")
                      .arg(reason)
                      .arg(desiredTx));
        regenerateTxMessages();
        payload = payloadForTx();
        badPayload = payload.contains(QStringLiteral("bad message"), Qt::CaseInsensitive);
    }
    if (!payload.isEmpty() && !badPayload) {
        // A previous classic Hound TX3 may have left us on the Fox frequency.
        if (m_decoPortUseRemote && m_mode == QStringLiteral("FT8") && desiredTx == 1
            && m_txFrequency < 1000 && !getSetting(QStringLiteral("SuperFox"), false).toBool()) {
            setTxFrequency(QRandomGenerator::global()->bounded(1000, 3000));
        }
        return true;
    }

    QString const text = m_dxCall.trimmed().isEmpty()
        ? QStringLiteral("Hound: seleziona prima la stazione Fox con doppio click o inserisci DX Call")
        : QStringLiteral("Hound: il messaggio TX%1 non e' pronto").arg(desiredTx);
    decodiumBridgeHoundTxPrepareLog(QStringLiteral("Hound TX blocked (%1): tx=%2 dx=[%3] tx1=[%4] tx3=[%5]")
                  .arg(reason)
                  .arg(desiredTx)
                  .arg(m_dxCall.trimmed())
                  .arg(m_tx1.trimmed())
                  .arg(m_tx3.trimmed()));
    emit errorMessage(text);
    emit statusMessage(text);
    return false;
}

