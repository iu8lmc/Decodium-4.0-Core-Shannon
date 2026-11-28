#include "FlexTrace.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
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

    m_file.setFileName(m_path);
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return;

    const QString version = QCoreApplication::applicationVersion();
    m_out.setDevice(&m_file);
    m_out << QStringLiteral("# Decodium%1 - registro del dialogo con il FlexRadio\n")
                 .arg(version.isEmpty() ? QString() : QLatin1Char(' ') + version)
          << QStringLiteral("# %1\n").arg(QDateTime::currentDateTime().toString(Qt::ISODate))
          << QStringLiteral("#   >  comando mandato alla radio\n")
          << QStringLiteral("#   <  riga arrivata dalla radio\n")
          << QStringLiteral("#   .  decisione presa da Decodium\n\n");
    m_out.flush();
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
    if (!m_file.isOpen() || m_full)
        return;

    if (m_written > kMaxBytes) {
        m_full = true;
        m_out << QStringLiteral("\n# il registro ha raggiunto il tetto e si ferma qui\n");
        m_out.flush();
        return;
    }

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
