// Corpi spostati VERBATIM da DecodiumBridge.cpp (erano static a file scope,
// step A3 strangler). Qualsiasi modifica alla logica va fatta QUI.
#include "Sequencer/MessageTokenRules.hpp"
#include "Sequencer/HoundExchange.hpp"
#include "src/radio/UsStateSuffix.hpp"

#include <QRegularExpression>

#include "Radio.hpp"

namespace decodium
{
namespace seq
{

bool isGridTokenStrict(QString const& token)

{

    static const QRegularExpression gridPattern {

        R"(\A(?![Rr]{2}73)[A-Ra-r]{2}[0-9]{2}(?:[A-Xa-x]{2})?\z)"

    };

    return gridPattern.match(token.trimmed()).hasMatch();

}


QString normalizeCallToken(QString token)

{

    token = token.trimmed();

    token.remove(QChar('<'));

    token.remove(QChar('>'));

    if (token.endsWith(QChar(';'))) {

        token.chop(1);

    }

    return token.trimmed();

}


bool isPlaceholderCallToken(QString const& token)

{

    QString const upper = normalizeCallToken(token).trimmed().toUpper();

    return upper == QStringLiteral("...")

        || upper == QStringLiteral("<...>");

}


bool isHashedCallToken(QString const& token)

{

    QString const t = token.trimmed();

    if (t.size() < 3

        || !t.startsWith(QLatin1Char('<'))

        || !t.endsWith(QLatin1Char('>'))) {

        return false;

    }

    QString const inner = t.mid(1, t.size() - 2).trimmed();

    return !inner.isEmpty() && inner != QStringLiteral("...");

}


bool isNonStandardDirectedForm(QString const& message)

{

    // GREZZO di proposito: le parentesi angolari sopravvivono solo qui.

    QStringList const raw = message.trimmed().toUpper().simplified()

        .split(QLatin1Char(' '), Qt::SkipEmptyParts);

    if (raw.size() < 2) {

        return false;

    }

    // Uno dei due nominativi e' un hash vero: e' il tipo 4. La coda ammessa e'

    // solo il marcatore "?" di bassa confidenza, che non e' payload.

    if (!isHashedCallToken(raw.at(0)) && !isHashedCallToken(raw.at(1))) {

        return false;

    }

    for (int i = 2; i < raw.size(); ++i) {

        if (raw.at(i) != QStringLiteral("?")) {

            return false;

        }

    }

    return true;

}


bool splitNonStandardDirected(QString const& message,

                              QString* hashedOut,

                              QString* plainOut)

{

    if (hashedOut) hashedOut->clear();

    if (plainOut) plainOut->clear();

    if (!isNonStandardDirectedForm(message)) {

        return false;

    }

    QStringList const raw = message.trimmed().toUpper().simplified()

        .split(QLatin1Char(' '), Qt::SkipEmptyParts);

    int const idxHash = isHashedCallToken(raw.at(0)) ? 0 : 1;

    QString const hashed = normalizeCallToken(raw.at(idxHash));

    QString const plain = normalizeCallToken(raw.at(1 - idxHash));

    if (hashed.isEmpty() || plain.isEmpty()) {

        return false;

    }

    if (hashedOut) *hashedOut = hashed;

    if (plainOut) *plainOut = plain;

    return true;

}


bool isDirectedCqModifierToken(QString const& token)

{

    QString const upper = normalizeCallToken(token).trimmed().toUpper();

    if (upper.isEmpty()) {

        return false;

    }



    static const QSet<QString> knownModifiers {

        QStringLiteral("DX"), QStringLiteral("NA"), QStringLiteral("SA"),

        QStringLiteral("EU"), QStringLiteral("AF"), QStringLiteral("AS"),

        QStringLiteral("OC"), QStringLiteral("TEST"), QStringLiteral("FD"),

        QStringLiteral("WW"), QStringLiteral("POTA"), QStringLiteral("SOTA"),

        QStringLiteral("IOTA"), QStringLiteral("BOTA"), QStringLiteral("QRP")

    };

    if (knownModifiers.contains(upper)) {

        return true;

    }



    // FT software commonly allows short directed-CQ tags. Do not classify

    // digit-bearing tokens as modifiers, otherwise unusual calls can be hidden.

    if (upper.size() <= 3) {

        for (QChar const& ch : upper) {

            if (ch.isDigit()) {

                return false;

            }

        }

        return true;

    }

    return false;

}


bool isFourLetterCq(QString const& mode, QString const& message)
{
    // FT4 and FT2 send the same 77 bits as FT8: "CQ WWDX" in a contest is as real there.
    if (mode != QStringLiteral("FT8") && mode != QStringLiteral("FT4") && mode != QStringLiteral("FT2"))
        return false;

    // Type 1/2 permits any four A-Z letters after CQ. Check the raw
    // message so that "<YOTA>" or a malformed tail cannot become a tag
    // through call normalisation. The optional ? and AP suffix are local.
    static const QRegularExpression form {
        QStringLiteral(R"(\ACQ [A-Z]{4} ([A-Z0-9/]+|<[A-Z0-9/]+>)(?: ([A-R]{2}[0-9]{2}))?(?: \?)?(?: A[0-9])?\z)")
    };
    auto const match = form.match(message.simplified().toUpper());
    return match.hasMatch()
        && isPlausibleDecodedCallsignToken(match.captured(1))
        && (match.capturedLength(2) == 0 || isGridTokenStrict(match.captured(2)));
}

// Forma ITU del nominativo standard: prefisso (1-2 lettere, lettera+cifra o

// cifra 2-9 + lettera), UNA cifra, suffisso di 1-4 lettere. Condivisa dai due

// rami di isStrictAmateurCallsignToken.

static QRegularExpression const& strictAmateurCallsignPattern()

{

    static const QRegularExpression pattern {

        QStringLiteral(R"(^(?:[A-Z]{1,2}|[A-Z][0-9]|[2-9][A-Z])[0-9][A-Z]{1,4}$)")

    };

    return pattern;

}


bool isStrictAmateurCallsignToken(QString const& token)

{

    QString t = normalizeCallToken(token).trimmed().toUpper();

    if (t.isEmpty()) {

        return false;

    }

    int const slashIdx = t.indexOf(QLatin1Char('/'));

    if (slashIdx > 0) {

        QString const suffix = t.mid(slashIdx + 1);

        QString const prefix = t.left(slashIdx);

        static const QSet<QString> portableSuffixes {

            QStringLiteral("P"), QStringLiteral("M"), QStringLiteral("MM"),

            QStringLiteral("AM"), QStringLiteral("A"), QStringLiteral("R"),

            QStringLiteral("QRP"), QStringLiteral("PM"), QStringLiteral("MA"),

            QStringLiteral("LH"),

            QStringLiteral("0"), QStringLiteral("1"), QStringLiteral("2"),

            QStringLiteral("3"), QStringLiteral("4"), QStringLiteral("5"),

            QStringLiteral("6"), QStringLiteral("7"), QStringLiteral("8"),

            QStringLiteral("9")

        };

        if (portableSuffixes.contains(suffix)) {

            t = prefix;

        } else if (portableSuffixes.contains(prefix)

                   || (prefix.size() <= 3

                       && !prefix.contains(QRegularExpression(QStringLiteral(R"([0-9])"))))) {

            t = suffix;

        } else {

            // Forma PREFISSO/CALL con il prefisso di paese che porta la cifra

            // d'area: IH9/IT9JUI, SV8/F6BLP, P4/PE1AZX, EA8/G6MXL, TA1/TF1OL.

            // Il ramo sopra gestisce solo prefissi senza cifre, cioe' quasi

            // nessuno: in aria il 9/9/2026 questo scartava come "ghost" il 3%

            // delle decodifiche, tutte stazioni vere e quasi tutte DX. Vale il

            // pezzo che ha la forma di un nominativo; se ce l'hanno entrambi,

            // il piu' lungo (come Radio::base_callsign). Il pezzo che resta

            // deve avere l'aria di un prefisso: 1-4 alfanumerici con almeno

            // una lettera, non i prefissi impossibili che iniziano per 0 o 1.

            auto const looksLikeCallPart = [](QString const& part) {

                return part.size() >= 3 && part.size() <= 7

                    && strictAmateurCallsignPattern().match(part).hasMatch();

            };

            auto const looksLikePrefixPart = [](QString const& part) {

                if (part.isEmpty() || part.size() > 4) {

                    return false;

                }

                bool letter = false;

                for (QChar const& ch : part) {

                    if (!ch.isLetterOrNumber()) {

                        return false;

                    }

                    letter = letter || ch.isLetter();

                }

                if (!letter) {

                    return false;

                }

                QChar const first = part.at(0);

                if (first == QLatin1Char('0')) {

                    return false;

                }

                if (first == QLatin1Char('1') && !part.startsWith(QStringLiteral("1A"))) {

                    return false;

                }

                return true;

            };

            bool const prefixIsCall = looksLikeCallPart(prefix);

            bool const suffixIsCall = looksLikeCallPart(suffix);

            if (prefixIsCall && suffixIsCall) {

                t = prefix.size() >= suffix.size() ? prefix : suffix;

            } else if (suffixIsCall && looksLikePrefixPart(prefix)) {

                t = suffix;

            } else if (prefixIsCall && (looksLikePrefixPart(suffix) || Radio::hasUsStateSuffix(t))) {

                t = prefix;

            }

        }

    }

    if (t.size() < 3 || t.size() > 7) {

        return false;

    }

    return strictAmateurCallsignPattern().match(t).hasMatch();

}


bool isSpecialEventStyleCallsignToken(QString const& token)

{

    QString const t = normalizeCallToken(token).trimmed().toUpper();

    if (t.isEmpty() || isPlaceholderCallToken(t)) {

        return false;

    }

    QString const base = Radio::base_callsign(t).trimmed().toUpper();

    if (base.size() < 4 || base.size() > 10) {

        return false;

    }

    bool hasLetter = false;

    bool hasDigit = false;

    bool digitSeen = false;

    bool hasLetterBeforeDigit = false;

    bool hasLetterAfterDigit = false;

    bool const hasDigitLetterPrefix = base.size() >= 2

        && base.at(0).isDigit()

        && base.at(1).isLetter();

    bool allHex = true;

    int digitCount = 0;

    for (QChar const& ch : base) {

        if (ch.isLetter()) {

            hasLetter = true;

            hasLetterBeforeDigit = hasLetterBeforeDigit || !digitSeen;

            hasLetterAfterDigit = hasLetterAfterDigit || digitSeen;

            if (ch < QLatin1Char('A') || ch > QLatin1Char('F')) {

                allHex = false;

            }

        } else if (ch.isDigit()) {

            hasDigit = true;

            digitSeen = true;

            ++digitCount;

        } else {

            return false;

        }

    }

    // A special event call can also spell a word after its only digit (II8IHBC, AM3MERCE,
    // PC6REMOTE). No more than six letters and nothing around the call: the noise that passes
    // for a type 4 message has eleven random characters there.
    static const QRegularExpression wordAfterDigit {R"(\A[A-Z]{1,2}[0-9][A-Z]{4,6}\z)"};
    if (!hasLetter || !hasDigit || (digitCount < 2 && !wordAfterDigit.match(t).hasMatch())

        || (!hasLetterBeforeDigit && !hasDigitLetterPrefix)

        || !hasLetterAfterDigit) {

        return false;

    }

    // Seven-character all-hex strings are ambiguous with telemetry, but they

    // can also be valid allocated calls (for example Indonesian 8B/8D special

    // events). The strict amateur-call pattern remains authoritative here.

    if (allHex && base.size() >= 7 && !isStrictAmateurCallsignToken(t)) {

        return false;

    }

    return Radio::is_callsign(base);

}


bool isPlausibleDecodedCallsignToken(QString const& token)

{

    return isStrictAmateurCallsignToken(token)

        || isSpecialEventStyleCallsignToken(token);

}


QString normalizedUsableCallToken(QString const& token)

{

    QString const upper = normalizeCallToken(token).trimmed().toUpper();

    if (upper.isEmpty()

        || isPlaceholderCallToken(upper)) {

        return {};

    }

    // Scarta grid 4-char (es. JN54). Non scartare grid 6-char ambigui:

    // call special-event come RP81AS, RA82BX matchano il pattern Maidenhead

    // esteso ma sono callsign reali. I grid 6-char non compaiono mai in

    // posizione callsign nei messaggi FT/CW standard.

    if (upper.size() == 4 && isGridTokenStrict(upper)) {

        return {};

    }

    if (upper == QStringLiteral("CQ")

        || isDirectedCqModifierToken(upper)

        || upper == QStringLiteral("QRZ")

        || upper == QStringLiteral("DE")

        || upper == QStringLiteral("TU")

        || upper == QStringLiteral("73")

        || upper == QStringLiteral("RR73")

        || upper == QStringLiteral("RRR")) {

        return {};

    }

    if (upper.size() < 3 || upper.size() > 15) {

        return {};

    }



    bool hasLetter = false;

    bool hasDigit = false;

    for (QChar const& ch : upper) {

        if (ch.isLetter()) {

            hasLetter = true;

        } else if (ch.isDigit()) {

            hasDigit = true;

        } else if (ch != QLatin1Char('/') && ch != QLatin1Char('-')) {

            return {};

        }

    }

    if (!hasLetter || !hasDigit) {

        return {};

    }



    QString const base = Radio::base_callsign(upper).trimmed().toUpper();

    if (base.isEmpty() || !Radio::is_callsign(base)) {

        return {};

    }

    return upper;

}


QString normalizedBaseCall(QString token)

{

    token = normalizeCallToken(token).toUpper();

    if (token.isEmpty()) {

        return {};

    }

    return Radio::base_callsign(token).trimmed().toUpper();

}


bool tokenMatchesCall(QString const& token,

                             QString const& fullCall,

                             QString const& baseCall)

{

    QString const upper = normalizeCallToken(token).toUpper();

    if (upper.isEmpty()) {

        return false;

    }



    QString const fullUpper = normalizeCallToken(fullCall).toUpper();

    QString const baseUpper = normalizeCallToken(baseCall).toUpper();

    QString const tokenBase = normalizedBaseCall(upper);



    return (!fullUpper.isEmpty() && (upper == fullUpper || tokenBase == fullUpper))

        || (!baseUpper.isEmpty() && (upper == baseUpper || tokenBase == baseUpper));

}


QStringList normalizedMessageTokens(QString const& message)
{
    // This runs for every decoded row, often several times per row.  A temporary
    // QRegularExpression forces PCRE compilation/JIT work in the main thread at
    // every decode burst.  simplified() has the same whitespace semantics for
    // FTx payloads and the character split does not compile a regex.
    QStringList const rawTokens = message.toUpper().simplified().split(QLatin1Char(' '),
                                                                       Qt::SkipEmptyParts);
    QStringList normalized;

    normalized.reserve(rawTokens.size());

    for (QString const& token : rawTokens) {

        QString const cleaned = normalizeCallToken(token);

        if (!cleaned.isEmpty()) {

            normalized.push_back(cleaned);

        }

    }

    return normalized;

}


QStringList foxCombinedClickTokens(QString const& message, QString const& localCall)
{
    auto const reply = parseFoxCombinedReply(message);
    QString const localBase = normalizedBaseCall(localCall);
    // A historical RR73 for us must never reopen the contact. Nor should
    // we call ourselves or either recipient when the Fox is unresolved.
    if (normalizedUsableCallToken(reply.sender).isEmpty()
        || tokenMatchesCall(reply.sender, localCall, localBase)
        || tokenMatchesCall(reply.signoffTo, localCall, localBase)) return {};
    return {reply.reportTo, reply.sender, reply.report};
}

QString decodedDxCallToken(QString const& message)

{
    if (hasFoxCombinedMarker(message))
        return parseFoxCombinedReply(message).sender;

    QStringList const tokens = normalizedMessageTokens(message);

    if (tokens.isEmpty()) {

        return {};

    }

    QString const firstToken = tokens.constFirst();

    if (firstToken == QStringLiteral("CQ")

        || firstToken == QStringLiteral("QRZ")

        || firstToken == QStringLiteral("DE")) {

        for (int i = 1; i < tokens.size(); ++i) {

            QString const token = tokens.at(i);

            if (isDirectedCqModifierToken(token) || isGridTokenStrict(token)) {

                continue;

            }

            QString const call = normalizedUsableCallToken(token);

            if (!call.isEmpty()) {

                return call;

            }

        }

        return {};

    }

    QString const firstCall = normalizedUsableCallToken(firstToken);

    if (tokens.size() == 1) {

        return firstCall;

    }

    QString const secondToken = tokens.at(1);

    QString const secondCall = normalizedUsableCallToken(secondToken);

    if (!secondCall.isEmpty()) {

        return secondCall;

    }

    // Single-station payloads such as WSPR use CALL GRID POWER. Preserve that

    // case, but never substitute the left-hand station when a directed row's

    // right-hand callsign is unrecognised.

    if (!firstCall.isEmpty() && isGridTokenStrict(secondToken)) {

        return firstCall;

    }

    return {};

}


bool messageContainsCallToken(QString const& message,

                                     QString const& fullCall,

                                     QString const& baseCall)

{

    if (normalizeCallToken(fullCall).isEmpty() && normalizeCallToken(baseCall).isEmpty()) {

        return false;

    }



    QStringList const tokens = normalizedMessageTokens(message);

    for (QString const& token : tokens) {

        if (tokenMatchesCall(token, fullCall, baseCall)) {

            return true;

        }

    }

    return false;

}


bool messageIsSentByCall(QString const& message,

                         QString const& fullCall,

                         QString const& baseCall)

{

    if (hasFoxCombinedMarker(message)) {
        auto const reply = parseFoxCombinedReply(message);
        return !reply.sender.isEmpty() && tokenMatchesCall(reply.sender, fullCall, baseCall);
    }
    QStringList const tokens = normalizedMessageTokens(message);

    return tokens.size() >= 2

        && !tokenMatchesCall(tokens.at(0), fullCall, baseCall)

        && tokenMatchesCall(tokens.at(1), fullCall, baseCall);

}



QString directedPeerTokenFromMessage(QString const& message,

                                            QString const& myFullCall,

                                            QString const& myBaseCall)

{

    if (hasFoxCombinedMarker(message)) {
        auto const reply = parseFoxCombinedReply(message);
        if (tokenMatchesCall(reply.signoffTo, myFullCall, myBaseCall)
            || tokenMatchesCall(reply.reportTo, myFullCall, myBaseCall)) return reply.sender;
        return {};
    }
    QStringList const tokens = normalizedMessageTokens(message);

    if (tokens.size() < 2) {

        return {};

    }



    bool const firstIsMine = tokenMatchesCall(tokens.at(0), myFullCall, myBaseCall);

    bool const secondIsMine = tokenMatchesCall(tokens.at(1), myFullCall, myBaseCall);

    if (firstIsMine == secondIsMine) {

        return {};

    }

    return firstIsMine ? tokens.at(1) : tokens.at(0);

}

Ft2TuClick ft2TuClick(QStringList const& parts, bool activePartner)
{
    if (parts.size() < 4 || (parts.at(3).compare(QStringLiteral("TU"), Qt::CaseInsensitive) != 0
        && parts.at(3).compare(QStringLiteral("TU?"), Qt::CaseInsensitive) != 0))
        return Ft2TuClick::Other;

    // Reject uncertainty markers and any extra payload, including "? a8".
    static const QRegularExpression roger(QStringLiteral("^[Rr][+-][0-9]{2}$"));
    if (!activePartner || parts.size() != 4 || parts.at(3).endsWith(QLatin1Char('?'))
        || !roger.match(parts.at(2)).hasMatch())
        return Ft2TuClick::Ignore;
    return Ft2TuClick::ReplyRR73;
}

QString signalReportFromMessage(QString const& message)
{
    static const QRegularExpression reportPattern {
        QStringLiteral(R"(\A(?:R)?([+-]\d{2})\z)")
    };

    QStringList const tokens = message.toUpper().simplified().split(
        QLatin1Char(' '), Qt::SkipEmptyParts);
    for (auto it = tokens.crbegin(); it != tokens.crend(); ++it) {
        QRegularExpressionMatch const match = reportPattern.match(it->trimmed());
        if (match.hasMatch()) {
            return match.captured(1);
        }
    }
    return {};
}


bool messageCarries73Payload(QString const& message)

{

    QStringList const parts = message.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (QString const& token : parts) {

        QString const upper = token.trimmed().toUpper();

        if (upper == QStringLiteral("73")

            || upper == QStringLiteral("RR73")

            || upper == QStringLiteral("RRR")) {

            return true;

        }

    }

    return false;

}


// ALL.TXT has no payload bits. A time/frequency match cannot prove that
// the recipient left unresolved by the decoder was the local station.
bool isInferredLocalSignoff(QString const& original, QString const& resolved, QString const& localCall)
{
    if (localCall.isEmpty() || !original.trimmed().startsWith(QStringLiteral("<...>"))
        || !messageCarries73Payload(original)) {
        return false;
    }
    QString const recipient = resolved.simplified().section(QLatin1Char(' '), 0, 0);
    return tokenMatchesCall(recipient, localCall, normalizedBaseCall(localCall));
}

bool messageCarries73PayloadForCall(QString const& message,

                                           QString const& fullCall,

                                           QString const& baseCall)

{

    if (!messageCarries73Payload(message)) {

        return false;

    }



    QString const normalizedFull = normalizeCallToken(fullCall);

    QString const normalizedBase = normalizeCallToken(baseCall);

    if (normalizedFull.isEmpty() && normalizedBase.isEmpty()) {

        return true;

    }



    return messageContainsCallToken(message, normalizedFull, normalizedBase);

}


}
}
