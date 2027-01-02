#pragma once

#include <QRegularExpression>
#include <QString>

namespace decodium::cat {

// Match the complete model written by the device. Tolerate spelling
// differences such as FTDX-10 / FT-DX10, never a prefix of another model.
inline bool mentionsModel(QString const& text, QString model)
{
    model.remove(QRegularExpression(QStringLiteral("[-_ ]")));
    if (model.isEmpty())
        return false;
    QString pattern = QStringLiteral("(?<![A-Za-z0-9])");
    for (qsizetype i = 0; i < model.size(); ++i) {
        if (i > 0 && !(model[i].isDigit() && model[i - 1].isDigit()))
            pattern += QStringLiteral("[-_ ]?");
        pattern += QRegularExpression::escape(QString(model[i]));
    }
    pattern += QStringLiteral("(?![A-Za-z0-9])");
    return QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption)
        .match(text).hasMatch();
}

} // namespace decodium::cat
