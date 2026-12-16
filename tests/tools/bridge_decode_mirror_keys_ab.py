#!/usr/bin/env python3
"""Compare mirror keys, callback inputs and delta insertion against the original code."""
from pathlib import Path
import shlex
import subprocess
import tempfile


root = Path(__file__).resolve().parents[2]
bridge = root / 'src/bridge'
fixtures = root / 'tests/bridge_refactor_fixtures'
fixture = (fixtures / 'decode_mirror_keys_before.inc').read_text()
module = (bridge / 'DecodiumBridgeDecodeMirrorKeys.cpp').read_text()
legacy = (bridge / 'DecodiumBridgeLegacySync.cpp').read_text()
original = (fixtures / 'legacy_sync_before.inc').read_text()


def append_code(source):
    begin = source.index('    auto appendUniqueEntries = ')
    return source[begin:source.index('    auto updateActiveStationsFromEntries = ', begin)]


flags = shlex.split(subprocess.check_output(
    ['pkg-config', '--cflags', '--libs', 'Qt6Core'], text=True))
harness=r'''
#include "DecodeMessageNormalization.h"
#include <QCoreApplication>
#include <algorithm>
#include <utility>
#include <QSet>
#include <QTextStream>
#include <QVariantList>
#include <QVariantMap>
using decodium::decode_message::canonicalDecodeMessage;
QString decodiumBridgeNormalizedVisualTxTimeToken(const QString&,const QString&);
#include "keys.inc"
void decodiumBridgeCoalesceRxPaneTxRows(QVariantList&, const QString&);

static bool checkDelta() {
#include "append.inc"
    auto row = [](const QString& text, int freq, bool tx = false) {
        return QVariantMap{{"time","100001"},{"mode","FT8"},{"freq",freq},
                           {"message",text},{"isTx",tx}};
    };
    auto const a = row("CQ K1ABC FN42", 1500);
    auto const b = row("CQ K2ABC FN42", 1600);
    auto const bAp = row("CQ  K2ABC FN42 a3", 1600);
    auto const c = row("CQ K3ABC FN42", 1700);
    auto const tx = row("K1ABC K4ABC RR73", 1500, true);
    auto txLocal = row("K1ABC K4ABC RR73", 1540, true);
    txLocal["localTxMirror"] = true;
    auto run = [&](QVariantList target, QVariantList delta, int callback,
                   QVariantList expectedFeed, QVariantList expectedAppend,
                   QVariantList expectedTarget) {
        QVariantList previous = target;
        auto const feed = decodeEntriesNotInPrevious(delta, previous);
        if (feed != expectedFeed) return false;
        QVariantList ui = feed;
        if (callback == 1) target[0] = b;  // In-place replacement, same size.
        if (callback == 2) target.append(b);
        if (callback == 3) target.clear();
        if (callback == 4) ui.removeFirst();
        if (callback == 5) ui.clear();
        decodiumBridgeCoalesceRxPaneTxRows(ui, QStringLiteral("FT8"));
#ifdef ORIGINAL
        auto const appended = appendUniqueEntries(target, ui);
#else
        auto const appended = appendUniqueEntries(target, ui, std::move(previous));
#endif
        return appended == expectedAppend && target == expectedTarget;
    };
    return run({a}, {}, 0, {}, {}, {a})
        && run({a}, {a}, 0, {}, {}, {a})
        && run({}, {a,b}, 0, {a,b}, {a,b}, {a,b})
        && run({a}, {b,a,bAp,c}, 0, {b,bAp,c}, {b,c}, {a,b,c})
        && run({a}, {b,c}, 1, {b,c}, {c}, {b,c})
        && run({a}, {b,c}, 2, {b,c}, {c}, {a,b,c})
        && run({a}, {b,c}, 3, {b,c}, {b,c}, {b,c})
        && run({a}, {b,c}, 4, {b,c}, {c}, {a,c})
        && run({a}, {b,c}, 5, {b,c}, {}, {a})
        && run({a}, {b,tx,c,txLocal}, 0, {b,tx,c,txLocal}, {b,txLocal,c}, {a,b,txLocal,c});
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
#ifndef ORIGINAL
    for (QString const& time : {QString(), QStringLiteral("  "), QStringLiteral("120001"),
                                QStringLiteral(" 120001 ")}) {
        for (qulonglong timestamp : {qulonglong(0), qulonglong(123), qulonglong(4294967296ULL)}) {
            for (bool tx : {false, true}) {
                for (QString const& message : {QString(), QStringLiteral(" CQ  K1ABC FN42 a3 "),
                                               QString::fromUtf8("CQ Å1ABC FN42")}) {
                    QVariantMap entry{{"time",time},{"timestamp",timestamp},{"mode","FT8"},
                                      {"freq"," 1500 "},{"message",message},{"isTx",tx}};
                    QString const mirror = decodeMirrorEntryKey(entry);
                    QString expected = mirror;
                    if (time.trimmed().isEmpty() && timestamp > 0)
                        expected += QStringLiteral("|ts=") + QString::number(timestamp);
                    if (expected != decodiumBridgeDecodeRxClearEntryKeyFromMirror(entry, mirror)) return 3;
                    // An empty TX time is derived from the current clock; two
                    // separate calls can cross a slot boundary.
                    if ((!tx || !time.trimmed().isEmpty()) &&
                        expected != decodeRxClearEntryKey(entry)) return 4;
                }
            }
        }
    }
#endif
    QVariantMap a{{"time","100001"},{"mode","FT8"},{"freq","1500"},
                  {"message","CQ K1ABC FN42"},{"isTx",true},{"db","-10"},{"dt","0.1"}};
    auto b = a;
    b["time"] = "100014";
    bool const same = decodeMirrorEntryKey(a) == decodeMirrorEntryKey(b);
    b["message"] = "CQ K2XYZ FN31";
    bool const changed = decodeMirrorEntryKey(a) != decodeMirrorEntryKey(b)
                      && decodeMirrorSemanticKey(a) != decodeMirrorSemanticKey(b);
    QVariantList const added = decodeEntriesNotInPrevious({a,b}, {a});
    bool const diff = added.size() == 1 && added[0].toMap().value("message") == b.value("message");
    auto missing = a;
    missing["time"] = "";
    missing["timestamp"] = qulonglong(123);
    bool const clear = decodeRxClearEntryKey(missing).endsWith("|ts=123");
    bool const loose = decodeMirrorLooseKey(a).contains("-10|0.1|1500|");
    bool const delta = checkDelta();
    // Existing keys intentionally omit the date when a time is present.
    // Expiring a key by age would change suppression for a later identical row.
    QVariantMap day1{{"time","120001"},{"timestamp",qulonglong(1796126401000ULL)},
                     {"mode","FT8"},{"freq","1500"},{"message","CQ K1ABC FN42"},{"isTx",false}};
    QVariantMap day2 = day1;
    day2["timestamp"] = day1.value("timestamp").toULongLong() + 86400000ULL;
    bool const sameAcrossDays = decodeMirrorEntryKey(day1) == decodeMirrorEntryKey(day2)
        && decodeRxClearEntryKey(day1) == decodeRxClearEntryKey(day2);
    if (!sameAcrossDays) return 5;
    QTextStream(stdout) << "same=" << same << " changed=" << changed << " diff=" << diff
                        << " clear=" << clear << " loose=" << loose << " delta=" << delta << Qt::endl;
    return same && changed && diff && clear && loose && delta ? 0 : 1;
}
'''
with tempfile.TemporaryDirectory(prefix='decodium-mirror-keys-ab-') as tmp:
    d = Path(tmp)
    (d / 'main.cpp').write_text(harness)
    outputs = []
    for label, body, sync in [('before', '#define ORIGINAL\n' + fixture, original),
                              ('after', module, legacy)]:
        (d / 'append.inc').write_text(append_code(sync))
        (d / 'keys.inc').write_text(body)
        exe = d / label
        subprocess.run(['c++', '-std=c++17', '-Wno-deprecated-declarations', '-I', bridge,
                        d / 'main.cpp', bridge / 'DecodeMessageNormalization.cpp',
                        bridge / 'DecodeUtcTime.cpp', bridge / 'DecodiumBridgeVisualTxCoalesce.cpp',
                        *flags, '-o', exe], check=True)
        result = subprocess.run([exe], capture_output=True, text=True, check=True)
        print(label, result.stdout.strip(), flush=True)
        outputs.append(result.stdout)
    assert outputs[0] == outputs[1]
