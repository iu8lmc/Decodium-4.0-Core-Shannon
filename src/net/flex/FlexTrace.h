// FlexRadio nativo: il registro del dialogo con la radio.
//
// Viene da DecoRTTY. Ogni comando che parte, ogni riga che torna e ogni
// decisione presa per conto nostro finiscono in un file di testo con l'ora al
// millesimo, `decodium-flex.log` nella cartella dati dell'utente. La prima
// prova su una radio vera sara' a casa di qualcun altro, in una sessione che
// non si ripete: senza registro se ne torna con un ricordo ("non si sentiva
// niente"), con il registro con un posto dove guardare.
//
// Il file si apre alla prima riga, cioe' solo se il FlexRadio si usa davvero,
// si tronca a ogni avvio e si ferma a 4 MB dicendolo.
#pragma once

#include <QFile>
#include <QMutex>
#include <QString>
#include <QTextStream>

namespace decodium::flex {

class FlexTrace {
public:
    static FlexTrace& instance();

    void sent(const QString& command);
    void received(const QString& line);
    void note(const QString& text);

    QString path() const { return m_path; }

private:
    FlexTrace();
    ~FlexTrace();
    FlexTrace(const FlexTrace&)            = delete;
    FlexTrace& operator=(const FlexTrace&) = delete;

    void write(QChar mark, const QString& text);

    static constexpr qint64 kMaxBytes = 4 * 1024 * 1024;

    QMutex      m_mutex;   // il thread che trasmette scrive anche lui
    QFile       m_file;
    QTextStream m_out;
    QString     m_path;
    qint64      m_written{0};
    bool        m_full{false};
};

inline void traceSent(const QString& command)  { FlexTrace::instance().sent(command); }
inline void traceRecv(const QString& line)     { FlexTrace::instance().received(line); }
inline void traceNote(const QString& text)     { FlexTrace::instance().note(text); }

} // namespace decodium::flex
