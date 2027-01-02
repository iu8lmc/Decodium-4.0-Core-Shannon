#pragma once

#include <QRegularExpression>
#include <QString>

namespace Radio
{
// ARRL America250 uses the call area and two-letter state after a US call
// (W1AW/0NE, W1MA/1MA). Match the pair as a unit: 7AZ alone, for example,
// would otherwise be looked up under the Indonesian prefix 7A.
inline bool hasUsStateSuffix(QString const& call)
{
    if (call.size() < 7 || call.at(call.size() - 4) != QLatin1Char('/'))
        return false;

    static const QRegularExpression pattern {
        QStringLiteral(R"(\A(?:[KNW][A-Z]?|A[A-L])[0-9][A-Z]{1,3}/(?:)"
                       R"(0(?:CO|IA|KS|MN|MO|ND|NE|SD)|1(?:CT|MA|ME|NH|RI|VT)|)"
                       R"(2(?:NJ|NY)|3(?:DC|DE|MD|PA)|4(?:AL|FL|GA|KY|NC|SC|TN|VA)|)"
                       R"(5(?:AR|LA|MS|NM|OK|TX)|6CA|7(?:AZ|ID|MT|NV|OR|UT|WA|WY)|)"
                       R"(8(?:MI|OH|WV)|9(?:IL|IN|WI))\z)"),
        QRegularExpression::CaseInsensitiveOption
    };
    return pattern.match(call).hasMatch();
}
}
