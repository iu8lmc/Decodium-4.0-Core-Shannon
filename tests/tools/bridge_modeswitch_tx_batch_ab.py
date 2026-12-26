#!/usr/bin/env python3
"""A/B-test mode-change TX notification batching using the same local code."""
import json
import os
import secrets
import shutil
import socket
import statistics
import subprocess
import tempfile
from pathlib import Path


root = Path(__file__).resolve().parents[2]
module = root / "src/bridge/DecodiumBridgeMode.cpp"
sstv = root / "src/bridge/DecodiumBridgeSstv.cpp"
qml = root / "build/qml/decodium/Main.qml"
module_original = module.read_text()
sstv_original = sstv.read_text()
qml_original = qml.read_text()
batch_assignment = "m_modeTransitionResetBatch = true;"
assert module_original.count(batch_assignment) == 1
probe_anchor = "QVariantMap DecodiumBridge::logSstvQso(const QVariantMap& values)\n{"
assert sstv_original.count(probe_anchor) == 1

probe_body = r'''
#if DECODIUM_HAS_SSTV
 {Q_UNUSED(values);
  m_callsign=QStringLiteral("9H1SR");m_grid=QStringLiteral("JM75");
  const QList<QPair<QString,QString>> cycle={
   {QStringLiteral("FT8"),QStringLiteral("FT4")},
   {QStringLiteral("FT4"),QStringLiteral("FT2")},
   {QStringLiteral("FT2"),QStringLiteral("FT8")},
   {QStringLiteral("FT8"),QStringLiteral("FT2")},
   {QStringLiteral("FT2"),QStringLiteral("FT4")},
   {QStringLiteral("FT4"),QStringLiteral("FT8")}};
  QVariantList cases;bool allReset=true;int index=0;
  for(int round=0;round<3;++round)for(const auto& transition:cycle){
   const QString from=transition.first;const QString to=transition.second;
   if(m_mode!=from)setMode(from);
   const QString staleCall=QStringLiteral("F4LOU");
   m_dxCall=staleCall;m_dxGrid=QStringLiteral("JN25");m_qsoProgress=3;
   m_reportSent=QStringLiteral("-03");m_reportReceived=QStringLiteral("-07");
   m_tx1=QStringLiteral("F4LOU 9H1SR JM75");m_tx2=QStringLiteral("F4LOU 9H1SR -03");
   m_tx3=QStringLiteral("F4LOU 9H1SR R-03");m_tx4=QStringLiteral("F4LOU 9H1SR RR73");
   m_tx5=QStringLiteral("F4LOU 9H1SR 73");m_tx6=QStringLiteral("F4LOU 9H1SR JM75");
   m_customCqPrefix=QStringLiteral("CQ F4LOU");m_customCqMessage=m_tx6;
   m_currentTx=2;m_txEnabled=true;m_autoCqRepeat=false;m_multiAnswerMode=false;
   m_autoCallEnabled=false;m_targetCallActive=false;m_manualTxHold=true;
   m_pendingAutoSeqTxAfterActiveTx=3;m_pendingAutoSeqPartnerBase=staleCall;
   m_pendingAutoSeqMessage=m_tx3;m_pendingAutoSeqMode=from;
   m_activeTxNumber=2;m_activeTxMessage=m_tx2;m_lastTransmittedMessage=m_tx2;
   m_resumeTargetCall=staleCall;m_resumeArmedMs=QDateTime::currentMSecsSinceEpoch();
   m_resumeArmedMode=from;m_resumeArmedTx=2;m_resumeArmedProgress=3;
   if(index%4==0)m_autoCqRepeat=true;
   else if(index%4==1)m_multiAnswerMode=true;
   else if(index%4==2){m_autoCallEnabled=true;m_autoCallCurrentCandidate=staleCall;}
   else {m_targetCallActive=true;m_targetCallSign=staleCall;m_targetCallSavedDxCall=QString();}
   int txMessagesSignals=0,currentTxMessageSignals=0;
   auto txMessagesConnection=connect(this,&DecodiumBridge::txMessagesChanged,this,[&](){++txMessagesSignals;});
   auto currentTxMessageConnection=connect(this,&DecodiumBridge::currentTxMessageChanged,this,[&](){++currentTxMessageSignals;});
   QElapsedTimer modeTimer;modeTimer.start();
   setMode(to);
   const qint64 setModeUs=modeTimer.nsecsElapsed()/1000;
   disconnect(txMessagesConnection);disconnect(currentTxMessageConnection);
   const bool reset=m_mode==to&&m_dxCall.isEmpty()&&m_dxGrid.isEmpty()
      &&m_tx1.isEmpty()&&m_tx2.isEmpty()&&m_tx3.isEmpty()&&m_tx4.isEmpty()&&m_tx5.isEmpty()
      &&!m_txEnabled&&m_currentTx==6&&m_qsoProgress==0
      &&m_reportSent==QStringLiteral("-10")&&m_reportReceived==QStringLiteral("-10")
      &&!m_autoCqRepeat&&!m_multiAnswerMode&&!m_autoCallEnabled&&!m_targetCallActive
      &&!m_manualTxHold&&m_pendingAutoSeqTxAfterActiveTx==0
      &&m_pendingAutoSeqPartnerBase.isEmpty()&&m_pendingAutoSeqMessage.isEmpty()
      &&m_pendingAutoSeqMode.isEmpty()&&m_activeTxNumber==0&&m_activeTxMessage.isEmpty()
      &&m_lastTransmittedMessage.isEmpty()&&m_resumeTargetCall.isEmpty()
      &&m_resumeArmedMs==0&&m_customCqMessage.isEmpty()
      &&m_tx6.contains(m_callsign)&&!m_tx6.contains(staleCall,Qt::CaseInsensitive);
   allReset=allReset&&reset;
   cases.append(QVariantMap{{QStringLiteral("from"),from},{QStringLiteral("to"),to},
                            {QStringLiteral("reset"),reset},
                            {QStringLiteral("txMessagesSignals"),txMessagesSignals},
                            {QStringLiteral("currentTxMessageSignals"),currentTxMessageSignals},
                            {QStringLiteral("setModeUs"),setModeUs}});
   ++index;
  }
  return {{QStringLiteral("allReset"),allReset},{QStringLiteral("cases"),cases},
          {QStringLiteral("cat"),m_catConnected},{QStringLiteral("tx"),m_transmitting},
          {QStringLiteral("monitoring"),m_monitoring}};}
#endif
'''
qml_probe = '''
 Timer {interval:10000;running:true;repeat:false;onTriggered:{bridge.callsign="9H1SR";console.log('[MODE-TX-BATCH] '+JSON.stringify(bridge.logSstvQso({})));Qt.quit();}}
'''

results = []
try:
    sstv_instrumented = sstv_original.replace(
        '#include "DecodiumBridge.h"',
        '#include "DecodiumBridge.h"\n#include <QElapsedTimer>',
        1,
    )
    sstv.write_text(sstv_instrumented.replace(probe_anchor, probe_anchor + probe_body, 1))
    for label in ("before", "after"):
        module_variant = (
            module_original.replace(batch_assignment, "m_modeTransitionResetBatch = false;", 1)
            if label == "before" else module_original
        )
        module.write_text(module_variant)
        build = subprocess.run(
            ["cmake", "--build", "build", "--target", "decodium_qml", "-j", "2"],
            cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        if build.returncode:
            raise RuntimeError(build.stdout[-12000:])
        qml.write_text(qml_original.replace("GlassApplicationWindow {", "GlassApplicationWindow {" + qml_probe, 1))
        rig = "ModeBatch" + secrets.token_hex(5)
        with tempfile.TemporaryDirectory(prefix="decodium-mode-batch-") as temp_dir:
            env = os.environ.copy()
            env.update(
                DECODIUM_LAB_SETTINGS_DIR=temp_dir,
                DECODIUM_DISABLE_QML_CACHE="1",
                DECODIUM_MODE_PROFILE="1",
                QT_QPA_PLATFORM="offscreen",
                QT_QPA_PLATFORM_PLUGIN_PATH="/opt/homebrew/share/qt/plugins/platforms",
                QT_QUICK_BACKEND="software",
            )
            sockets = []
            for port in (2237, 2239):
                sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                sock.bind(("127.0.0.1", port))
                sockets.append(sock)
            policy = (
                '(version 1)(allow default)(deny network*)'
                '(allow network-inbound (local ip "localhost:*"))'
                '(allow network-outbound (remote ip "localhost:2237"))'
                '(allow network-outbound (remote ip "localhost:2239"))'
            )
            command = [
                "sandbox-exec", "-p", policy, str(root / "build/decodium"),
                "--test-mode", "--rig-name", rig, "--lab-no-cat", "--lab-no-monitor",
                "--lab-quit-ms", "25000",
            ]
            process = subprocess.run(
                command, cwd=root, env=env, stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT, text=True, timeout=45,
            )
            rows = [
                line.split("[MODE-TX-BATCH] ", 1)[1]
                for line in process.stdout.splitlines()
                if "[MODE-TX-BATCH] " in line
            ]
            if process.returncode or len(rows) != 1:
                raise RuntimeError(process.stdout[-6000:])
            value = json.loads(rows[0])
            assert value["allReset"] is True, value
            assert len(value["cases"]) == 18, value
            assert not value["cat"] and not value["tx"] and not value["monitoring"], value
            times = sorted(int(case["setModeUs"]) for case in value["cases"])
            p90_index = min(len(times) - 1, (len(times) * 9 + 9) // 10 - 1)
            result = {
                "label": label,
                "txMessagesSignals": sum(case["txMessagesSignals"] for case in value["cases"]),
                "currentTxMessageSignals": sum(case["currentTxMessageSignals"] for case in value["cases"]),
                "medianUs": int(statistics.median(times)),
                "p90Us": times[p90_index],
                "maxUs": times[-1],
                "timesUs": times,
            }
            results.append(result)
            print(json.dumps(result, sort_keys=True), flush=True)
            sockets.clear()
    before, after = results
    assert before["txMessagesSignals"] > after["txMessagesSignals"], results
    assert before["currentTxMessageSignals"] > after["currentTxMessageSignals"], results
    median_delta = before["medianUs"] - after["medianUs"]
    print(json.dumps({
        "median_delta_us_before_minus_after": median_delta,
        "median_improvement_percent": round(100.0 * median_delta / before["medianUs"], 2)
            if before["medianUs"] else 0.0,
        "txMessages_signal_reduction": before["txMessagesSignals"] - after["txMessagesSignals"],
        "currentTxMessage_signal_reduction": before["currentTxMessageSignals"] - after["currentTxMessageSignals"],
    }, sort_keys=True), flush=True)
finally:
    module.write_text(module_original)
    sstv.write_text(sstv_original)
    qml.write_text(qml_original)
    restore_build = subprocess.run(
        ["cmake", "--build", "build", "--target", "decodium_qml", "-j", "2"],
        cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
    )
    if restore_build.returncode:
        print(restore_build.stdout[-12000:])
