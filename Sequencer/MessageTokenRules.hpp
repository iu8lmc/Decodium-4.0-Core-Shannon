#ifndef DECODIUM_MESSAGE_TOKEN_RULES_HPP
#define DECODIUM_MESSAGE_TOKEN_RULES_HPP

// Fase 1 port mobile — step A3 strangler: famiglia PURA di parsing token e
// messaggi FT2/FT4/FT8 (call normalization, base-call, token match, payload
// 73/RR73, peer diretto) spostata VERBATIM da DecodiumBridge.cpp e condivisa
// tra desktop e decodium-core mobile. Nessuno stato, nessun side effect.

#include <QString>
#include <QStringList>

namespace decodium
{
namespace seq
{

bool isGridTokenStrict(QString const& token);

QString normalizeCallToken(QString token);

bool isPlaceholderCallToken(QString const& token);

// Un nominativo hashato CON contenuto ("<IU8LMC>"), da distinguere dal
// segnaposto "<...>" di un hash non ancora risolvibile.
bool isHashedCallToken(QString const& token);

// Il messaggio e' nella forma canonica del tipo 4, quella dei nominativi non
// standard: "<IU8LMC> II8IHBC", due soli elementi, uno hashato e uno per
// esteso, senza coda. Significa "il secondo chiama il primo" ed e' COMPLETO.
//
// Va interrogata sul messaggio GREZZO: normalizeCallToken() toglie le
// parentesi angolari, quindi sui token normalizzati un hash e' ormai
// indistinguibile da un nominativo qualsiasi. E' esattamente l'errore che ha
// reso inerte la prima correzione dell'11/9/2026.
bool isNonStandardDirectedForm(QString const& message);

// Come sopra, ma restituisce anche i due nominativi: in *hashedOut quello che
// sta fra le parentesi angolari (il DESTINATARIO, gia' risolto dal decoder) e
// in *plainOut quello per esteso (il MITTENTE, non standard). Entrambi senza
// parentesi e in maiuscolo. Torna false se il messaggio non e' di tipo 4.
//
// Serve al sequencer: quando il destinatario e' esplicito non c'e' bisogno di
// indovinare dal QSO in corso, basta confrontarlo col proprio nominativo.
bool splitNonStandardDirected(QString const& message,
                              QString* hashedOut,
                              QString* plainOut);

bool isDirectedCqModifierToken(QString const& token);

// FT8, FT4 and FT2 also allow arbitrary four-letter tags, in a complete CQ message only.
bool isFourLetterCq(QString const& mode, QString const& message);

bool isStrictAmateurCallsignToken(QString const& token);

bool isSpecialEventStyleCallsignToken(QString const& token);

bool isPlausibleDecodedCallsignToken(QString const& token);

QString normalizedUsableCallToken(QString const& token);

QString normalizedBaseCall(QString token);

bool tokenMatchesCall(QString const& token,

                             QString const& fullCall,

                             QString const& baseCall);

QStringList normalizedMessageTokens(QString const& message);

QString decodedDxCallToken(QString const& message);
QStringList foxCombinedClickTokens(QString const& message, QString const& localCall);

bool messageContainsCallToken(QString const& message,

                                     QString const& fullCall,

                                     QString const& baseCall);

// Il messaggio e' stato trasmesso da questo nominativo: nella forma standard
// "<destinatario> <mittente> <info>" il mittente e' il secondo elemento. Serve a
// scartare l'eco della propria trasmissione, che contiene il proprio nominativo
// ma non e' diretta a se' stessi (il destinatario e' l'altra stazione).
bool messageIsSentByCall(QString const& message,

                         QString const& fullCall,

                         QString const& baseCall);

QString directedPeerTokenFromMessage(QString const& message,

                                            QString const& myFullCall,

                                            QString const& myBaseCall);

QString signalReportFromMessage(QString const& message);

// Only for directed FT2 clicks. A rejected TU must never fall back to TX1.
enum class Ft2TuClick { Other, Ignore, ReplyRR73 };
Ft2TuClick ft2TuClick(QStringList const& parts, bool activePartner);

bool messageCarries73Payload(QString const& message);

bool isInferredLocalSignoff(QString const& original, QString const& resolved, QString const& localCall);

bool messageCarries73PayloadForCall(QString const& message,

                                           QString const& fullCall,

                                           QString const& baseCall);

}
}

#endif
