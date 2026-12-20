#include "CwMacros.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace decodium::cw {

QString expand(const QString& text, const Context& context)
{
    QString out = text;
    auto put = [&out](const QString& token, const QString& value) {
        out.replace(QStringLiteral("{") + token + QStringLiteral("}"), value, Qt::CaseInsensitive);
    };
    put(QStringLiteral("MYCALL"), context.myCall.toUpper());
    put(QStringLiteral("CALL"), context.call.toUpper());
    put(QStringLiteral("RST"), context.rst);
    put(QStringLiteral("NR"), context.nr);
    put(QStringLiteral("EXCH"), context.exch);
    put(QStringLiteral("NAME"), context.name);
    static const QRegularExpression leftovers(QStringLiteral("\\{[A-Za-z#]+\\}"));
    out.remove(leftovers);
    return out.toUpper().simplified();
}

QList<Macro> defaultMacros()
{
    return {
        {QStringLiteral("F1 CQ"),        QStringLiteral("CQ TEST {MYCALL} {MYCALL} TEST"), QStringLiteral("F1")},
        {QStringLiteral("F2 Call"),      QStringLiteral("{CALL}"), QStringLiteral("F2")},
        {QStringLiteral("F3 Exch"),      QStringLiteral("{CALL} 5NN {NR}"), QStringLiteral("F3")},
        {QStringLiteral("F4 TU"),        QStringLiteral("TU {MYCALL} TEST"), QStringLiteral("F4")},
        {QStringLiteral("F5 ?"),         QStringLiteral("?"), QStringLiteral("F5")},
        {QStringLiteral("F6 AGN"),       QStringLiteral("AGN"), QStringLiteral("F6")},
        {QStringLiteral("F7 NR?"),       QStringLiteral("NR?"), QStringLiteral("F7")},
        {QStringLiteral("F8 73"),        QStringLiteral("73 GL"), QStringLiteral("F8")},
        // F9-F12: quelle che servono in S&P e con l'ESM.
        {QStringLiteral("F9 My call"),   QStringLiteral("{MYCALL}"), QStringLiteral("F9")},
        {QStringLiteral("F10 S&P Exch"), QStringLiteral("5NN {NR}"), QStringLiteral("F10")},
        {QStringLiteral("F11 QRZ?"),     QStringLiteral("QRZ?"), QStringLiteral("F11")},
        {QStringLiteral("F12 QRL?"),     QStringLiteral("QRL?"), QStringLiteral("F12")},
    };
}

QString macrosToJson(const QList<Macro>& macros)
{
    QJsonArray array;
    for (const Macro& m : macros)
        array.append(QJsonObject{{QStringLiteral("label"), m.label},
                                 {QStringLiteral("text"), m.text},
                                 {QStringLiteral("shortcut"), m.shortcut}});
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

QList<Macro> macrosFromJson(const QString& json)
{
    const QJsonArray array = QJsonDocument::fromJson(json.toUtf8()).array();
    QList<Macro> out;
    for (const QJsonValue& value : array) {
        if (out.size() >= kMaxMacros)
            break;
        const QJsonObject o = value.toObject();
        int const index = out.size();
        QString shortcut;
        if (o.contains(QStringLiteral("shortcut"))) {
            shortcut = o.value(QStringLiteral("shortcut")).toString();
        } else if (index < 12) {
            // Legacy saved macros had no separate shortcut field. Preserve
            // their familiar F1-F12 bindings by position.
            shortcut = QStringLiteral("F%1").arg(index + 1);
        }
        out.append({o.value(QStringLiteral("label")).toString(),
                    o.value(QStringLiteral("text")).toString(), shortcut});
    }
    return out.isEmpty() ? defaultMacros() : out;
}

}  // namespace decodium::cw
