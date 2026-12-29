#pragma once

#include <QString>
#include <QStringList>
#include <utility>

namespace decodium::seq {

struct HoundExchange {
    enum Kind { Ignore, Report, Complete };
    Kind kind = Ignore;
    QString report;
};

namespace hound_detail {

inline bool digit(QChar ch)
{
    return ch >= QLatin1Char('0') && ch <= QLatin1Char('9');
}

inline bool validReport(QString const& text)
{
    if (text.size() != 3 || !digit(text[1]) || !digit(text[2])) return false;
    int const value = 10 * text[1].digitValue() + text[2].digitValue();
    return (text[0] == QLatin1Char('+') && value <= 49)
        || (text[0] == QLatin1Char('-') && value <= 50);
}

// Prefer the longer side, breaking ties in favour of the right-hand call
// (e.g. KH1/K8R). A portable suffix is never the base of a short call.
inline QString base(QString const& call)
{
    int const slash = call.indexOf(QLatin1Char('/'));
    if (slash < 0) return call;
    if (call.endsWith(QStringLiteral("/QRP")) || call.size() - slash - 1 < slash)
        return call.left(slash);
    return call.mid(slash + 1);
}

inline QString resolved(QString call)
{
    if (call.startsWith(QLatin1Char('<')) && call.endsWith(QLatin1Char('>')))
        call = call.mid(1, call.size() - 2);
    if (call.size() < 3 || call.size() > 11) return {};
    bool slash = false;
    for (QChar ch : std::as_const(call)) {
        if (ch == QLatin1Char('/')) {
            if (slash || call.front() == ch || call.back() == ch) return {};
            slash = true;
        } else if (!digit(ch) && !(ch >= QLatin1Char('A') && ch <= QLatin1Char('Z'))) {
            return {};
        }
    }

    // Require a prefix, a call area digit and a suffix. A locator or RR73
    // must not stand in for the second station of a combined reply.
    QString const stem = base(call);
    if (stem == QStringLiteral("QU1RKS")) return {};
    bool prefix = false, area = false;
    for (QChar ch : stem) {
        if (digit(ch)) {
            if (prefix) area = true;
        } else {
            if (area) return call;
            prefix = true;
        }
    }
    return {};
}

inline bool matches(QString const& received, QString const& configured)
{
    return !received.isEmpty() && (received == configured || received == base(configured));
}

inline QStringList fields(QString const& message)
{
    QStringList words = message.simplified().toUpper().split(QLatin1Char(' '));
    // AP metadata is not payload. Never strip a low-confidence marker.
    QString const& tail = words.constLast();
    if (tail.size() == 2 && (tail[0] == QLatin1Char('A') || tail[0] == QLatin1Char('Q'))
        && digit(tail[1]))
        words.removeLast();
    return words;
}

inline bool combined(QStringList const& words)
{
    if (words.size() != 5 || words[1] != QStringLiteral("RR73;") || !validReport(words[4]))
        return false;
    // Type 0.1 carries a five-bit report in steps of 2 dB.
    int const report = words[4].toInt();
    if (report < -30 || report > 32 || report % 2 || words[4] == QStringLiteral("-00"))
        return false;
    QString const first = resolved(words[0]), second = resolved(words[2]), fox = resolved(words[3]);
    return !first.isEmpty() && !second.isEmpty() && !fox.isEmpty()
        && base(first) != base(second) && base(first) != base(fox) && base(second) != base(fox);
}

} // namespace hound_detail

// Catch incomplete replies as well, so callers never fall back to treating
// one of the recipients as the sender. Leave contest "TU;" messages alone.
inline bool hasFoxCombinedMarker(QString const& message)
{
    return message.contains(QLatin1Char(';'))
        && message.contains(QStringLiteral("RR73;"), Qt::CaseInsensitive);
}

// FT8 type 0.1 is one transmission with two independent recipients.
// The Fox is the sender even when the receiving station is not a Hound.
struct FoxCombinedReply {
    QString sender;
    QString signoffTo;
    QString reportTo;
    QString report;
};

inline FoxCombinedReply parseFoxCombinedReply(QString const& message)
{
    if (!message.contains(QLatin1Char(';'))) return {};
    using namespace hound_detail;
    auto const words = fields(message);
    if (!combined(words)) return {};
    return {resolved(words[3]), resolved(words[0]), resolved(words[2]), words[4]};
}

inline bool isFoxCombinedMessage(QString const& message)
{
    return message.contains(QLatin1Char(';')) && hound_detail::combined(hound_detail::fields(message));
}

inline HoundExchange houndExchange(QString const& message, QString const& local, QString const& fox)
{
    using namespace hound_detail;
    QStringList const words = fields(message);
    bool const dual = words.size() == 5;
    if (dual ? !combined(words) : words.size() != 3) return {};

    QString const me = resolved(local.trimmed().toUpper());
    QString const partner = resolved(fox.trimmed().toUpper());
    if (me.isEmpty() || base(me) == base(partner)
        || !matches(resolved(words[dual ? 3 : 1]), partner)) return {};

    // MY RR73; OTHER <FOX> -10 is terminal for MY only. The numeric
    // report belongs exclusively to OTHER, even on a repeated decode.
    if (matches(resolved(words[0]), me)) {
        if (dual || words[2] == QStringLiteral("RR73")) return {HoundExchange::Complete, {}};
    } else if (!dual || !matches(resolved(words[2]), me)) {
        return {};
    }
    if (validReport(words.constLast())) return {HoundExchange::Report, words.constLast()};
    return {};
}

inline bool houndSentReport(QString const& lastTx, QString const& local, QString const& fox)
{
    using namespace hound_detail;
    QStringList const words = lastTx.simplified().toUpper().split(QLatin1Char(' '));
    if (words.size() != 3 || words[2].size() != 4 || !words[2].startsWith(QLatin1Char('R'))
        || !validReport(words[2].mid(1))) return false;
    QString const me = resolved(local.trimmed().toUpper());
    QString const partner = resolved(fox.trimmed().toUpper());
    return base(me) != base(partner)
        && matches(resolved(words[0]), partner) && matches(resolved(words[1]), me);
}

} // namespace decodium::seq
