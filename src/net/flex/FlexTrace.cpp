#include "FlexTrace.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMutexLocker>
#include <QStandardPaths>

namespace decodium::flex {

FlexTrace& FlexTrace::instance()
{
    // Mai distrutto: puo' scrivere fino all'ultimo, anche dai distruttori.
    static auto* trace = new FlexTrace;
    return *trace;
}

FlexTrace::FlexTrace()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(dir);
    m_path = dir + QStringLiteral("/decodium-flex.log");
    // Quelli della sessione prima non devono mescolarsi a questa.
    QFile::remove(dir + QStringLiteral("/decodium-flex-recent.log"));
    QFile::remove(dir + QStringLiteral("/decodium-flex-recent.old.log"));
    // La revisione del modulo: la versione di Decodium da sola non distingue
    // due build di prova date allo stesso tester.
    openLocked(m_path, QStringLiteral("registro del dialogo con il FlexRadio (modulo Flex rev. 2: flussi in "
                                      "esadecimale, trasmissione DAX presa e resa, guardia del PTT)"));
}

QString FlexTrace::folder() const
{
    return QFileInfo(m_path).absolutePath();
}

bool FlexTrace::openLocked(const QString& path, const QString& headline)
{
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return false;
    const QString version = QCoreApplication::applicationVersion();
    m_out.setDevice(&m_file);
    m_out << QStringLiteral("# Decodium%1 - %2\n")
                 .arg(version.isEmpty() ? QString() : QLatin1Char(' ') + version, headline)
          << QStringLiteral("# %1\n").arg(QDateTime::currentDateTime().toString(Qt::ISODate))
          << QStringLiteral("#   >  comando mandato alla radio\n")
          << QStringLiteral("#   <  riga arrivata dalla radio\n")
          << QStringLiteral("#   .  decisione presa da Decodium\n\n");
    m_out.flush();
    m_written = 0;
    return true;
}

void FlexTrace::rotateLocked()
{
    const QString dir = folder();
    const QString recent = dir + QStringLiteral("/decodium-flex-recent.log");
    if (!m_inRecent) {
        // L'inizio della sessione resta com'e'.
        m_out << QStringLiteral("\n# il registro continua in decodium-flex-recent.log\n");
    } else {
        m_out << QStringLiteral("\n# continua in un nuovo decodium-flex-recent.log\n");
    }
    m_out.flush();
    m_out.setDevice(nullptr);
    m_file.close();
    if (m_inRecent) {
        const QString old = dir + QStringLiteral("/decodium-flex-recent.old.log");
        QFile::remove(old);
        QFile::rename(recent, old);
    }
    m_inRecent = true;
    openLocked(recent, QStringLiteral("seguito del registro FlexRadio (le righe piu' recenti; "
                                      "l'inizio sta in decodium-flex.log)"));
}

FlexTrace::~FlexTrace()
{
    if (m_file.isOpen()) {
        m_out.flush();
        m_file.close();
    }
}

void FlexTrace::write(QChar mark, const QString& text)
{
    QMutexLocker lock(&m_mutex);
    if (m_file.isOpen() && m_written > kMaxBytes)
        rotateLocked();
    if (!m_file.isOpen())
        return;

    const QString line = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz"))
                       + QLatin1Char(' ') + mark + QLatin1Char(' ') + text + QLatin1Char('\n');
    m_out << line;
    // Si versa a ogni riga: un programma che se ne va di traverso porterebbe
    // via proprio le ultime, le uniche che spiegano perche'.
    m_out.flush();
    m_written += line.size();
}

void FlexTrace::sent(const QString& command)  { write(QLatin1Char('>'), command); }
void FlexTrace::received(const QString& line) { write(QLatin1Char('<'), line); }
void FlexTrace::note(const QString& text)     { write(QLatin1Char('.'), text); }

} // namespace decodium::flex
