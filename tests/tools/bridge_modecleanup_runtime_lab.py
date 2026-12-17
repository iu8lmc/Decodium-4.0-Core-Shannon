#!/usr/bin/env python3
"""A/B-check QSO/TX cleanup across application-mode changes in isolated apps."""
import json
import os
import secrets
import shutil
import socket
import subprocess
import tempfile
from pathlib import Path


root = Path(__file__).resolve().parents[2]
main = root / "src/bridge/DecodiumBridge.cpp"
sstv = root / "src/bridge/DecodiumBridgeSstv.cpp"
module = root / "src/bridge/DecodiumBridgeMode.cpp"
qml = root / "build/qml/decodium/Main.qml"
main_original = main.read_text()
sstv_original = sstv.read_text()
module_current = module.read_text()
qml_original = qml.read_text()
old_mode = (root / "tests/bridge_refactor_fixtures/setmode_before.inc").read_text()
mode_mark = "void DecodiumBridge::setMode(const QString& v)"
module_head = module_current.split(mode_mark, 1)[0]
module_tail = (
    "#undef canonicalApplicationDecodeMode\n"
    "#undef isFt2LinkApplicationMode\n"
    "#undef isStreamingKeyboardMode\n"
    "#undef isNativePcmKeyboardMode\n"
    "#undef isRadioOnlyModeLabel\n"
    "#undef rxInputGainFromLevel\n"
    "#undef bridgeLog\n"
    "\n"
    + (root / "tests/bridge_refactor_fixtures/mode_period_before.inc").read_text()
)
probe_anchor = "QVariantMap DecodiumBridge::logSstvQso(const QVariantMap& values)\n{"
assert sstv_original.count(probe_anchor) == 1
assert main_original.count("// BRIDGE_RX_MONITORING_INSERTION_POINT") == 1

probe_body = r'''
#if DECODIUM_HAS_SSTV
 {Q_UNUSED(values);
  m_callsign=QStringLiteral("9H1SR");m_grid=QStringLiteral("JM75");
  const QList<QPair<QString,QString>> transitions={
   {QStringLiteral("FT8"),QStringLiteral("FT2")},
   {QStringLiteral("FT2"),QStringLiteral("FT8")},
   {QStringLiteral("FT4"),QStringLiteral("FT2")},
   {QStringLiteral("JT65"),QStringLiteral("FT4")},
   {QStringLiteral("Q65-60A"),QStringLiteral("FT8")},
   {QStringLiteral("MSK144"),QStringLiteral("FT2")},
   {QStringLiteral("WSPR"),QStringLiteral("FT4")},
   {QStringLiteral("CW"),QStringLiteral("FT8")},
   {QStringLiteral("SSB"),QStringLiteral("FT4")},
   {QStringLiteral("RTTY"),QStringLiteral("FT8")},
   {QStringLiteral("JTTY"),QStringLiteral("FT2")}};
  QVariantList cases;bool allReset=true;int index=0;
  for(const auto& transition:transitions){
   const QString from=transition.first;const QString to=transition.second;
   setMode(from);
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
   setMode(to);
   disconnect(txMessagesConnection);disconnect(currentTxMessageConnection);
   const bool reset=m_dxCall.isEmpty()&&m_dxGrid.isEmpty()&&m_tx1.isEmpty()&&m_tx2.isEmpty()
      &&m_tx3.isEmpty()&&m_tx4.isEmpty()&&m_tx5.isEmpty()&&!m_txEnabled
      &&m_currentTx==6&&m_qsoProgress==0&&m_reportSent==QStringLiteral("-10")
      &&m_reportReceived==QStringLiteral("-10")&&!m_autoCqRepeat&&!m_multiAnswerMode
      &&!m_autoCallEnabled&&!m_targetCallActive&&!m_manualTxHold
      &&m_pendingAutoSeqTxAfterActiveTx==0&&m_pendingAutoSeqPartnerBase.isEmpty()
      &&m_pendingAutoSeqMessage.isEmpty()&&m_pendingAutoSeqMode.isEmpty()
      &&m_activeTxNumber==0&&m_activeTxMessage.isEmpty()&&m_lastTransmittedMessage.isEmpty()
      &&m_resumeTargetCall.isEmpty()&&m_resumeArmedMs==0&&m_customCqMessage.isEmpty()
      &&m_tx6.contains(m_callsign)&&!m_tx6.contains(staleCall,Qt::CaseInsensitive);
   allReset=allReset&&reset;
   cases.append(QVariantMap{{QStringLiteral("from"),from},{QStringLiteral("to"),to},
                            {QStringLiteral("reset"),reset},{QStringLiteral("tx6"),m_tx6},
                            {QStringLiteral("txMessagesSignals"),txMessagesSignals},
                            {QStringLiteral("currentTxMessageSignals"),currentTxMessageSignals}});
   ++index;
  }
  return {{QStringLiteral("allReset"),allReset},{QStringLiteral("cases"),cases},
          {QStringLiteral("cat"),m_catConnected},{QStringLiteral("tx"),m_transmitting}};}
#endif
'''
qml_probe = '''
 Timer {interval:10000;running:true;repeat:false;onTriggered:{bridge.callsign="9H1SR";console.log('[MODE-TX-RESET] '+JSON.stringify(bridge.logSstvQso({})));Qt.quit();}}
'''

rigs = []
results = []
try:
    sstv.write_text(sstv_original.replace(probe_anchor, probe_anchor + probe_body, 1))
    for label in ("before", "after"):
        if label == "before":
            marker = "// BRIDGE_RX_MONITORING_INSERTION_POINT"
            baseline_insert = "#undef bridgeLog\n" + module_head + old_mode + marker
            main.write_text(main_original.replace(marker, baseline_insert, 1))
            module.write_text(module_head + module_tail)
        else:
            main.write_text(main_original)
            module.write_text(module_current)

        build = subprocess.run(
            ["cmake", "--build", "build", "--target", "decodium_qml", "-j", "2"],
            cwd=root,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
        )
        if build.returncode:
            raise RuntimeError(build.stdout[-12000:])
        qml.write_text(qml_original.replace("GlassApplicationWindow {", "GlassApplicationWindow {" + qml_probe, 1))
        rig = "ModeTxReset" + secrets.token_hex(5)
        rigs.append(rig)
        with tempfile.TemporaryDirectory(prefix="decodium-mode-tx-reset-") as temp_dir:
            env = os.environ.copy()
            env.update(
                DECODIUM_LAB_SETTINGS_DIR=temp_dir,
                DECODIUM_DISABLE_QML_CACHE="1",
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
                command,
                cwd=root,
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                timeout=45,
            )
            rows = [
                line.split("[MODE-TX-RESET] ", 1)[1]
                for line in process.stdout.splitlines()
                if "[MODE-TX-RESET] " in line
            ]
            if process.returncode or len(rows) != 1:
                raise RuntimeError(process.stdout[-6000:])
            value = json.loads(rows[0])
            expected = label == "after"
            assert value["allReset"] is expected, value
            assert len(value["cases"]) == 11, value
            assert all(case["reset"] is expected for case in value["cases"]), value
            assert not value["cat"] and not value["tx"], value
            results.append(value)
            print(
                f"{label}: allReset={value['allReset']} transitions={len(value['cases'])} "
                f"cat={value['cat']} transmitting={value['tx']} "
                f"txMessagesSignals={sum(case['txMessagesSignals'] for case in value['cases'])} "
                f"currentTxMessageSignals={sum(case['currentTxMessageSignals'] for case in value['cases'])}",
                flush=True,
            )
            sockets.clear()
    assert results[0]["allReset"] is False and results[1]["allReset"] is True
finally:
    main.write_text(main_original)
    sstv.write_text(sstv_original)
    module.write_text(module_current)
    qml.write_text(qml_original)
    for rig in rigs:
        for parent in (
            Path.home() / ".qttest/Library/Application Support/IU8LMC",
            Path.home() / ".qttest/Library/Caches/IU8LMC",
        ):
            data_dir = parent / ("Decodium - " + rig + " - test")
            if data_dir.is_dir():
                shutil.rmtree(data_dir)
    restore_build = subprocess.run(
        ["cmake", "--build", "build", "--target", "decodium_qml", "-j", "2"],
        cwd=root,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    if restore_build.returncode:
        print(restore_build.stdout[-12000:])
