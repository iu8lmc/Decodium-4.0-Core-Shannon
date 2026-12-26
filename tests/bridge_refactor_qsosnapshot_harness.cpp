#include <QtCore>
#include <algorithm>
#include "AdifDocumentInternal.h"
#include "DecodiumBridgeQsoCacheInternal.h"
using namespace decodium::adif_document;
#include "DecodiumLogging.hpp"
#include "helper_functions.h"

GeoDistanceInfo geo_distance(const QString& a, const QString& b, double)
{
    GeoDistanceInfo result;
    result.km = a == "JM75" && b == "FN42" ? 7000 : 0;
    return result;
}
void DecodiumLogging::diag(DiagCategory, const QString&) {}
#include "bridge_refactor_under_test.inc"

static QVariantMap materialize(const QsoLogSnapshot& snapshot, qsizetype i)
{
#ifdef QSO_LEGACY_ROWS
    return snapshot.rows.at(i).toMap();
#else
    return snapshot.rows.at(i).toMap(snapshot.path);
#endif
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir d;
    QString const path = d.filePath("test.adi");
    QFile file(path);
    if (!d.isValid() || !file.open(QIODevice::WriteOnly)) return 1;
    file.write("TEST\n<EOH>\n<CALL:5>K1ABC<GRIDSQUARE:4>FN42<QSO_DATE:8>20261106<TIME_ON:6>120000<BAND:3>20M<MODE:3>FT8<EOR>\n"
               "<CALL:5>K2XYZ<QSO_DATE:8>20261107<TIME_ON:6>120000<BAND:3>40M<MODE:3>FT4<EOR>\n");
    file.close();
    auto const snap = buildQsoLogSnapshot(path, "JM75");
    if (snap.rows.size() != 2) return 2;
    QTextStream out(stdout);
    out << "rows|" << snap.rows.size() << '|' << materialize(snap, 0).value("call").toString()
        << '|' << materialize(snap, 1).value("call").toString() << '\n';
    out << "stats|" << snap.stats.value("totalQsos").toInt() << '|' << snap.stats.value("uniqueCalls").toInt()
        << '|' << snap.stats.value("maxDistance").toInt() << '|' << snap.stats.value("farthestCall").toString() << '\n';
    out << "export|" << (materialize(snap, 0).value("exportFingerprint").toString().size() == 64)
        << '|' << (materialize(snap, 1).value("exportLogPath").toString() == path) << '\n';
    auto const missing = buildQsoLogSnapshot(d.filePath("missing"), "JM75");
    out << "missing|" << missing.rows.size() << '|' << missing.stats.value("totalQsos").toInt() << '\n';

    // Repeated timestamps, repeated grids, UTF-8 comments and partial records.
    if (!file.open(QIODevice::Append)) return 3;
    for (int i = 0; i < 250; ++i) {
        file.write("<CALL:5>K" + QByteArray::number(1000+i) + "<GRIDSQUARE:4>FN42"
                   "<QSO_DATE:8>20261106<TIME_ON:6>12000" + QByteArray::number(i%5)
                   + "<COMMENT:6>citt\xc3\xa0<EOR>\r\n");
    }
    file.write("<CALL:5>AB1CD");
    file.close();
    auto const many = buildQsoLogSnapshot(path, " jm75 ");
    if (many.rows.size() != 253) return 4;
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream << many.stats;
    for (qsizetype i = 0; i < many.rows.size(); ++i) {
        auto row = materialize(many, i);
        if (row.take("exportLogPath").toString() != path) return 5;
        stream << row;
    }
    out << "sha256|" << QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex() << '\n';
}
