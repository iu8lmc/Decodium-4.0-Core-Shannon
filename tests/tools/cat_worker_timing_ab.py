#!/usr/bin/env python3
"""Exercise the production slow-poll wrapper with a fake blocking CAT worker."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root / 'Transceiver/PollingTransceiver.cpp').read_text()
start = source.index('      {\n        QElapsedTimer pollTimer;', source.index('void PollingTransceiver::handle_timeout'))
end = source.index('      poll_failures_', start)
changed = source[start:end]
assert 'do_poll ();' in changed and '[CAT-WORKER] slow_poll' in changed
before = 'do_poll ();'
program = r'''
#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QScopeGuard>
#include <QThread>
#include <QTimer>
#include <QDebug>
#include <atomic>
#include <stdexcept>
#include <iostream>
std::atomic<int> traces {0};
void capture(QtMsgType, const QMessageLogContext&, const QString& text) {
 if (text.contains("[CAT-WORKER] slow_poll")) ++traces;
}
int main(int argc, char** argv) {
 QCoreApplication app(argc, argv); qInstallMessageHandler(capture);
 QThread thread; QObject worker; worker.moveToThread(&thread); thread.start();
 int delay = 0; bool throwing = false; bool returned = false;
 auto run = [&] {
   auto do_poll = [&] { QThread::msleep(static_cast<unsigned long>(delay)); if(throwing) throw std::runtime_error("fake"); };
   try { @PRODUCTION@ } catch (const std::exception&) { returned = true; }
 };
 delay=5; QMetaObject::invokeMethod(&worker,run,Qt::BlockingQueuedConnection);
 int const fast = traces.load();
 delay=280; QMetaObject::invokeMethod(&worker,run,Qt::BlockingQueuedConnection);
 int const slow = traces.load()-fast;
 throwing=true; QMetaObject::invokeMethod(&worker,run,Qt::BlockingQueuedConnection);
 int const exception = traces.load()-fast-slow;
 throwing=false; delay=320; std::atomic<int> order{0}; qint64 queueMs=0;
 QElapsedTimer time; time.start();
 QMetaObject::invokeMethod(&worker,[&] { run(); if (++order != 1) std::abort(); },Qt::QueuedConnection);
 QMetaObject::invokeMethod(&worker,[&] { queueMs=time.elapsed(); if (++order != 2) std::abort(); },Qt::BlockingQueuedConnection);
 thread.quit(); thread.wait();
 std::cout << "fast=" << fast << " slow=" << slow << " exception=" << exception
           << " caught=" << returned << " order=" << order.load() << " queue_ms=" << queueMs << '\n';
 return queueMs>=280 && order==2 && returned ? 0 : 1;
}
'''
flags = shlex.split(subprocess.check_output(['pkg-config','--cflags','--libs','Qt6Core'],text=True))
with tempfile.TemporaryDirectory(prefix='cat-timing-') as tmp:
    results = []
    for name, body in [('before', before),('after', changed)]:
        cpp=Path(tmp)/f'{name}.cpp'; binary=Path(tmp)/name
        cpp.write_text(program.replace('@PRODUCTION@', body))
        subprocess.run([*shlex.split(os.environ.get('CXX','c++')), '-std=c++17',str(cpp),*flags,'-o',str(binary)],check=True)
        result=subprocess.check_output([str(binary)],text=True).strip()
        print(name,result)
        results.append(result)
    assert 'fast=0 slow=0 exception=0 caught=1 order=2' in results[0]
    assert 'fast=0 slow=1 exception=1 caught=1 order=2' in results[1]
print('PASS slow polling diagnostics and queued operations preserve ordering without a radio')
