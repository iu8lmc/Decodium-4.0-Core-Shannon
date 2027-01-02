#pragma once

#include "DecodeListModel.h"
#include <QPointer>
#include <QSet>
#include <QTimer>

// Full Spectrum can replace a provisional pass, trim the history or prepend
// a late result. Keep only the identities seen in the latest RX sequence.
class DecodeSequenceCounter : public QObject
{
    Q_OBJECT
    Q_PROPERTY(DecodeListModel* model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(QString mode READ mode WRITE setMode NOTIFY modeChanged)
    Q_PROPERTY(int periodMs READ periodMs WRITE setPeriodMs NOTIFY periodMsChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    explicit DecodeSequenceCounter(QObject* parent = nullptr);
    DecodeListModel* model() const { return m_model; }
    QString mode() const { return m_mode; }
    int periodMs() const { return m_periodMs; }
    int count() const { return m_count; }
    void setModel(DecodeListModel* model);
    void setMode(QString mode);
    void setPeriodMs(int ms);
    Q_INVOKABLE void observeRows(QVariantList const& rows); // Non-native list fallback.

signals:
    void modelChanged();
    void modeChanged();
    void periodMsChanged();
    void countChanged();

private:
    void observeRange(int first, int last);
    void observe(QVariantMap const& row);
    void publish();
    void reset();
    void refresh();
    QPointer<DecodeListModel> m_model;
    QString m_mode;
    int m_periodMs {15000};
    qint64 m_slot {-1};
    QSet<QString> m_seen;
    QTimer m_expiry;
    bool m_changed {false};
    int m_count {0};
};
