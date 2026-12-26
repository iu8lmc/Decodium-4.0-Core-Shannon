#include "AdifDocumentInternal.h"
#include "AdifExportSanitizer.h"
#include <QByteArray>
#include <QByteArrayView>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSaveFile>
#include <QTextStream>

namespace decodium::adif_document {
constexpr int kMaxAdifFieldBytes = 65536;
constexpr int kMaxAdifFieldsPerRecord = 128;

bool visitAdifRecordBytes(QByteArrayView bodyBytes, AdifRecordVisitor const& visit)
{
    // Both the tag views and the dictionary live only as long as this read.
    // Bound the dictionary for logs containing many user-defined tags.
    QHash<QByteArrayView, QString> fieldNames;
    int recordCount = 0;
    qsizetype lastBoundary = 0;
    ParsedAdifRecord record;
    int fieldsInRecord = 0;
    qsizetype cursor = 0;
    while (cursor < bodyBytes.size()) {
        if (recordCount >= kMaxAdifRecords) {
            qWarning().noquote() << "[ADIF] record cap reached while parsing log:" << kMaxAdifRecords;
            break;
        }

        auto const tagStart = bodyBytes.indexOf('<', cursor);
        if (tagStart < 0) {
            break;
        }
        auto const tagEnd = bodyBytes.indexOf('>', tagStart + 1);
        if (tagEnd < 0) {
            break;
        }

        auto const spec = bodyBytes.mid(tagStart + 1, tagEnd - tagStart - 1).trimmed();
        if (spec.compare("eor", Qt::CaseInsensitive) == 0) {
            if (!record.fields.isEmpty()) {
                visit(record);
                ++recordCount;
                record = ParsedAdifRecord {};
                fieldsInRecord = 0;
            }
            cursor = tagEnd + 1;
            lastBoundary = cursor;
            continue;
        }
        if (spec.compare("eoh", Qt::CaseInsensitive) == 0) {
            record = ParsedAdifRecord {};
            fieldsInRecord = 0;
            cursor = tagEnd + 1;
            continue;
        }

        auto const lengthSeparator = spec.indexOf(':');
        if (lengthSeparator <= 0) {
            cursor = tagEnd + 1;
            continue;
        }

        auto const fieldNameBytes = spec.left(lengthSeparator).trimmed();
        auto lengthBytes = spec.mid(lengthSeparator + 1);
        auto const typeSeparator = lengthBytes.indexOf(':');
        if (typeSeparator >= 0) {
            lengthBytes = lengthBytes.left(typeSeparator);
        }
        lengthBytes = lengthBytes.trimmed();

        bool ok = false;
        int const valueLength = lengthBytes.toInt(&ok);
        if (!ok || valueLength < 0) {
            cursor = tagEnd + 1;
            continue;
        }

        auto const valueStart = tagEnd + 1;
        if (valueStart > bodyBytes.size()) {
            break;
        }

        auto const available = bodyBytes.size() - valueStart;
        if (valueLength > available) {
            qWarning().noquote() << "[ADIF] truncated field discarded at byte" << valueStart;
            break;
        }
        if (valueLength > kMaxAdifFieldBytes) {
            qWarning().noquote() << "[ADIF] oversized field discarded at byte" << valueStart
                                 << "length" << valueLength;
            cursor = valueStart + valueLength;
            continue;
        }
        if (fieldsInRecord >= kMaxAdifFieldsPerRecord) {
            cursor = valueStart + valueLength;
            continue;
        }

        auto const found = fieldNames.constFind(fieldNameBytes);
        QString fieldName;
        if (found != fieldNames.cend()) {
            fieldName = found.value();
        } else {
            fieldName = QString::fromLatin1(fieldNameBytes.toByteArray().toUpper()).trimmed().toUpper();
            if (fieldNames.size() < 256) {
                fieldNames.insert(fieldNameBytes, fieldName);
            }
        }
        QString const value = QString::fromUtf8(bodyBytes.mid(valueStart, valueLength)).trimmed();
        if (!fieldName.isEmpty()) {
            record.fields.insert(fieldName, value);
            ++fieldsInRecord;
        }
        cursor = valueStart + valueLength;
    }

    if (!record.fields.isEmpty() && recordCount < kMaxAdifRecords) {
        visit(record);
    }
    return recordCount < kMaxAdifRecords && bodyBytes.mid(lastBoundary).trimmed().isEmpty();
}

QList<ParsedAdifRecord> parseAdifRecordsBytes(QByteArray const& bodyBytes)
{
    QList<ParsedAdifRecord> records;
    visitAdifRecordBytes(bodyBytes, [&](ParsedAdifRecord const& record) { records.append(record); });
    return records;
}

enum class ReadResult { Failed, Incomplete, Complete };

static ReadResult readAdif(QString const& path, QString* header, AdifRecordVisitor const& visit)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return ReadResult::Failed;
    }

    QByteArray const raw = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        return ReadResult::Failed;
    }
    file.close();
    QByteArrayView body(raw);
    if (body.startsWith("\xEF\xBB\xBF")) {
        body = body.mid(3);
    }

    auto const eohStart = QLatin1StringView(body).indexOf(QLatin1StringView("<eoh>"), 0, Qt::CaseInsensitive);
    if (header) {
        *header = eohStart >= 0
            ? QString::fromUtf8(body.left(eohStart + 5)).trimmed() + QLatin1Char('\n')
            : QStringLiteral("Decodium4 ADIF Log\n<EOH>\n");
    }
    if (eohStart >= 0) {
        body = body.mid(eohStart + 5);
    }
    return visitAdifRecordBytes(body, visit) ? ReadResult::Complete : ReadResult::Incomplete;
}

bool visitAdifRecords(QString const& path, AdifRecordVisitor const& visit)
{
    return readAdif(path, nullptr, visit) == ReadResult::Complete;
}

ParsedAdifDocument loadAdifDocument(QString const& path)
{
    ParsedAdifDocument doc;
    if (!QFile::exists(path)) {
        doc.header = QStringLiteral("Decodium4 ADIF Log\n<EOH>\n");
        return doc;
    }
    doc.loaded = readAdif(path, &doc.header, [&](ParsedAdifRecord const& record) {
        doc.records.append(record);
    }) != ReadResult::Failed;
    return doc;
}

bool writeAdifDocument(QString const& path, ParsedAdifDocument const& doc)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
        return false;
    }

    QTextStream ts(&file);
    ts << (doc.header.isEmpty() ? QStringLiteral("Decodium4 ADIF Log\n<EOH>\n") : doc.header);
    if (!doc.header.endsWith(QLatin1Char('\n'))) {
        ts << '\n';
    }

    auto writeField = [&ts](QString const& tag, QString const& value) {
        if (!tag.isEmpty() && !value.isNull() && !value.isEmpty()
            && !decodium::adif::isInvalidUnsetValue(tag, value)) {
            ts << '<' << tag << ':' << value.toUtf8().size() << '>' << value << ' ';
        }
    };

    for (ParsedAdifRecord const& record : doc.records) {
        for (auto it = record.fields.cbegin(); it != record.fields.cend(); ++it) {
            writeField(it.key(), it.value());
        }
        ts << "<EOR>\n";
    }
    ts.flush();
    if (ts.status() != QTextStream::Ok) {
        return false;
    }
    return file.commit();
}


QString adifDigitsOnly(QString const& value)
{
    QString digits;
    digits.reserve(value.size());
    for (QChar const& ch : value.trimmed()) {
        if (ch.isDigit()) {
            digits.append(ch);
        }
    }
    return digits;
}

QString normalizedAdifDateToken(QString const& value)
{
    QString const digits = adifDigitsOnly(value);
    return digits.size() >= 8 ? digits.left(8) : QString {};
}

QString normalizedAdifTimeToken(QString const& value)
{
    QString const digits = adifDigitsOnly(value);
    if (digits.isEmpty()) {
        return {};
    }
    return digits.leftJustified(6, QLatin1Char('0')).left(6);
}

QString normalizeAdifModeForDisplay(QMap<QString, QString> const& fields)
{
    QString const submode = fields.value(QStringLiteral("SUBMODE")).trimmed().toUpper();
    if (!submode.isEmpty()) {
        return submode;
    }
    return fields.value(QStringLiteral("MODE")).trimmed().toUpper();
}

QString normalizedAdifDateTime(QMap<QString, QString> const& fields)
{
    QString const date = normalizedAdifDateToken(fields.value(QStringLiteral("QSO_DATE")));
    if (date.size() != 8) {
        return {};
    }
    QString time = normalizedAdifTimeToken(fields.value(QStringLiteral("TIME_ON")));
    if (time.isEmpty()) {
        time = normalizedAdifTimeToken(fields.value(QStringLiteral("TIME_OFF")));
    }
    QDate const parsedDate = QDate::fromString(date, QStringLiteral("yyyyMMdd"));
    QTime const parsedTime = QTime::fromString(time, QStringLiteral("HHmmss"));
    if (!parsedDate.isValid() || !parsedTime.isValid()) {
        return {};
    }
    return parsedDate.toString(QStringLiteral("yyyy-MM-dd")) + QLatin1Char(' ')
        + parsedTime.toString(QStringLiteral("HH:mm:ss"));
}

quint64 adifFrequencyHzFromFields(QMap<QString, QString> const& fields)
{
    QString freqMhzText = fields.value(QStringLiteral("FREQ")).trimmed();
    if (freqMhzText.isEmpty()) {
        freqMhzText = fields.value(QStringLiteral("FREQ_RX")).trimmed();
    }
    if (freqMhzText.isEmpty()) {
        return 0;
    }

    freqMhzText.replace(QLatin1Char(','), QLatin1Char('.'));
    bool ok = false;
    double const freqMhz = freqMhzText.toDouble(&ok);
    if (!ok || freqMhz <= 0.0) {
        return 0;
    }
    return static_cast<quint64>(freqMhz * 1'000'000.0 + 0.5);
}

QString adifBandFromFields(QMap<QString, QString> const& fields)
{
    QString const band = fields.value(QStringLiteral("BAND")).trimmed().toUpper();
    if (!band.isEmpty()) {
        return band;
    }

    quint64 const freqHz = adifFrequencyHzFromFields(fields);
    return freqHz > 0 ? freqHzToBandToken(freqHz).toUpper() : QString {};
}

ParsedAdifRecord normalizeImportedAdifRecord(ParsedAdifRecord record)
{
    auto normalizeUpperField = [&record](QString const& key) mutable {
        QString const value = record.fields.value(key).trimmed().toUpper();
        if (value.isEmpty()) {
            record.fields.remove(key);
        } else {
            record.fields.insert(key, value);
        }
    };

    normalizeUpperField(QStringLiteral("CALL"));
    normalizeUpperField(QStringLiteral("GRIDSQUARE"));
    normalizeUpperField(QStringLiteral("BAND"));
    normalizeUpperField(QStringLiteral("MODE"));
    normalizeUpperField(QStringLiteral("SUBMODE"));
    normalizeUpperField(QStringLiteral("RST_SENT"));
    normalizeUpperField(QStringLiteral("RST_RCVD"));

    QString const date = normalizedAdifDateToken(record.fields.value(QStringLiteral("QSO_DATE")));
    if (!date.isEmpty()) {
        record.fields.insert(QStringLiteral("QSO_DATE"), date);
    }

    QString time = normalizedAdifTimeToken(record.fields.value(QStringLiteral("TIME_ON")));
    if (time.isEmpty()) {
        time = normalizedAdifTimeToken(record.fields.value(QStringLiteral("TIME_OFF")));
    }
    if (!time.isEmpty()) {
        record.fields.insert(QStringLiteral("TIME_ON"), time);
    }

    QString const band = adifBandFromFields(record.fields);
    if (!band.isEmpty()) {
        record.fields.insert(QStringLiteral("BAND"), band);
    }

    return record;
}

QString adifRecordDedupeKey(QMap<QString, QString> const& fields)
{
    QString const call = fields.value(QStringLiteral("CALL")).trimmed().toUpper();
    if (call.isEmpty()) {
        return {};
    }

    QString const dateTime = normalizedAdifDateTime(fields);
    QString const mode = normalizeAdifModeForDisplay(fields);
    QString const band = adifBandFromFields(fields);
    if (!dateTime.isEmpty()) {
        return QStringList { call, dateTime, mode, band }.join(QLatin1Char('|'));
    }

    QString time = normalizedAdifTimeToken(fields.value(QStringLiteral("TIME_ON")));
    if (time.isEmpty()) {
        time = normalizedAdifTimeToken(fields.value(QStringLiteral("TIME_OFF")));
    }

    return QStringList {
        call,
        QStringLiteral("RAW"),
        normalizedAdifDateToken(fields.value(QStringLiteral("QSO_DATE"))),
        time,
        mode,
        band,
        fields.value(QStringLiteral("FREQ")).trimmed(),
        fields.value(QStringLiteral("RST_SENT")).trimmed().toUpper(),
        fields.value(QStringLiteral("RST_RCVD")).trimmed().toUpper(),
        fields.value(QStringLiteral("GRIDSQUARE")).trimmed().toUpper()
    }.join(QLatin1Char('|'));
}

// Map a frequency in Hz to the standard band token used by ADIF / WSJT-X
// (e.g. "20m"). Returns empty string for invalid/out-of-range frequencies.
QString freqHzToBandToken(quint64 freqHz)
{
    const double mhz = freqHz / 1'000'000.0;
    if      (mhz <  1.8)   return QString();
    else if (mhz <  2.0)   return QStringLiteral("160m");
    else if (mhz <  4.0)   return QStringLiteral("80m");
    else if (mhz <  6.0)   return QStringLiteral("60m");
    else if (mhz <  8.0)   return QStringLiteral("40m");
    else if (mhz < 11.0)   return QStringLiteral("30m");
    else if (mhz < 15.0)   return QStringLiteral("20m");
    else if (mhz < 19.0)   return QStringLiteral("17m");
    else if (mhz < 22.0)   return QStringLiteral("15m");
    else if (mhz < 25.0)   return QStringLiteral("12m");
    else if (mhz < 30.0)   return QStringLiteral("10m");
    else if (mhz < 52.0)   return QStringLiteral("6m");
    else if (mhz < 150.0)  return QStringLiteral("2m");
    else if (mhz < 440.0)  return QStringLiteral("70cm");
    else                    return QString();
}

} // namespace decodium::adif_document
