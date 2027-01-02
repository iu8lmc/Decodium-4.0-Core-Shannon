#!/usr/bin/env python3
"""Exercise the production watchdog predicate without opening audio devices."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
source = (root / 'src/bridge/DecodiumBridgeSpectrumTimer.cpp').read_text()
start = source.index('        if (m_monitorRequested && usingLegacyBackendForRx()', source.index('hasNewLegacyWaterfallPcm'))
end = source.index(') {\n            m_lastSpectrumRecoveryMs', start)
condition = source[start + len('        if ('):end]
program = '''
#include <cassert>
#include <iostream>
long long nowMs, m_lastLegacyPcmSampleMs, m_audioWatchdogIgnoreUntilMs, m_lastSpectrumRecoveryMs;
bool m_monitorRequested, legacy;
bool usingLegacyBackendForRx() { return legacy; }
bool due() { return CONDITION; }
int main() {
 nowMs=20000; m_lastLegacyPcmSampleMs=13000; m_lastSpectrumRecoveryMs=0;
 m_audioWatchdogIgnoreUntilMs=0; m_monitorRequested=true; legacy=true;
 assert(due());
 m_lastLegacyPcmSampleMs=14000; assert(!due());
 m_lastLegacyPcmSampleMs=13999; assert(due());
 m_monitorRequested=false; assert(!due()); m_monitorRequested=true;
 legacy=false; assert(!due()); legacy=true;
 m_audioWatchdogIgnoreUntilMs=20001; assert(!due()); m_audioWatchdogIgnoreUntilMs=20000; assert(due());
 m_lastSpectrumRecoveryMs=8000; assert(!due());
 m_lastSpectrumRecoveryMs=7999; assert(due());
 m_lastLegacyPcmSampleMs=0; assert(!due());
 std::cout << "PASS recovery after six seconds, RX gates and twelve-second rate limit\\n";
}
'''.replace('CONDITION', condition)
with tempfile.TemporaryDirectory(prefix='decodium-wf-watchdog-') as tmp:
    cpp = Path(tmp) / 'test.cpp'
    executable = Path(tmp) / 'test'
    cpp.write_text(program)
    subprocess.run(['c++', '-std=c++17', str(cpp), '-o', str(executable)], check=True)
    subprocess.run([executable], check=True)
