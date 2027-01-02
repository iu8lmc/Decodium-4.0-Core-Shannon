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
    put(QStringLiteral("WX"), context.wx);
    put(QStringLiteral("TEMP"), context.temp);
    static const QRegularExpression leftovers(QStringLiteral("\\{[A-Za-z#]+\\}"));
    out.remove(leftovers);
    return out.toUpper().simplified();
}

QList<Macro> defaultMacros()
{
    return {
        {QStringLiteral("F1 CQ"), QStringLiteral("CQ CQ CQ DE {MYCALL} {MYCALL} {MYCALL} K"), QStringLiteral("F1")},
        {QStringLiteral("F2 Start Paragraph"), QStringLiteral("{CALL} DE {MYCALL}"), QStringLiteral("F2")},
        {QStringLiteral("F3 Personal Info"), QString(), QStringLiteral("F3")},
        {QStringLiteral("F4 Send RST"), QStringLiteral("RST RST {RST} {RST}"), QStringLiteral("F4")},
        {QStringLiteral("F5 RIG Info"), QString(), QStringLiteral("F5")},
        {QStringLiteral("F6 End Paragraph"), QStringLiteral("{CALL} DE {MYCALL} KN"), QStringLiteral("F6")},
        {QStringLiteral("F7 Call Specific STN"), QStringLiteral("{CALL} {CALL} {CALL} DE {MYCALL} {MYCALL} {MYCALL} KN"), QStringLiteral("F7")},
        {QStringLiteral("F8 Weak Signal"), QStringLiteral("WEAK SIG PSE QRO DE {MYCALL} K"), QStringLiteral("F8")},
        {QStringLiteral("F9 QSB"), QStringLiteral("QSB PSE QSM"), QStringLiteral("F9")},
        {QStringLiteral("F10 73"), QStringLiteral("TU FER FB QSO HPE CUA GL 73 {CALL} DE {MYCALL} E E"), QStringLiteral("F10")},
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
