# FT2 ordered worker replay

This laboratory helper compares the FT2 worker on the same recorded requests.
It invokes the synchronous and asynchronous worker paths in the recorded order,
retains each request's captured parameters and reports each emitted row. It does
not connect to a radio, transmit, drive the GUI, or reproduce scheduling delays.

The corpus is local test data. Its files can contain audio, callsigns and AP
history and should not be committed without checking their contents. It uses
Qt's default `QDataStream` format, so capture and replay must use compatible Qt
versions. Each event is a file named `async-NNNNNN.dat` or `sync-NNNNNN.dat`;
numbering starts at 1 and includes both types in one sequence. Fields, in
serialization order, are the corresponding request's `audio`, `nutc`,
`nqsoprogress`, `nfqso`, `nfa`, `nfb`, `ndepth`, `threadCount`, `ncontest`,
`mycall`, `hiscall`, `apHashCache`; async files then contain `ibLo`, `ibHi`,
`expectF`, `expectLo`, `expectHi`, `audioEnd`, and sync files contain `serial`.
Empty, missing, duplicate and truncated events cause a nonzero exit.

The build helper requires an existing CMake Makefile build of
`decodium_rx_terminal` for each source version. It links a separate temporary
copy of the message-history implementation whose clock follows the captured
asynchronous audio position at 12 kHz. A sync event uses the preceding clock
value. This makes accelerated replays comparable, but is not an exact recording
of real elapsed time. The ordinary application and its sources are untouched.

Example from the current source checkout (supply your own baseline paths and
corpus):

```sh
cmake --build build --parallel 4 --target decodium_rx_terminal
python3 tests/tools/ft2_ordered_replay_build.py --source . --build build --output /tmp/ft2-replay-current
python3 tests/tools/ft2_ordered_replay_build.py --source /path/to/baseline --build /path/to/baseline-build --output /tmp/ft2-replay-baseline
/tmp/ft2-replay-baseline /path/to/corpus > /tmp/ft2-baseline.log
/tmp/ft2-replay-current /path/to/corpus > /tmp/ft2-current.log
```

Compare only lines beginning `RESULT ` and `FINISHED `; other logging may be
interspersed. Each `RESULT` contains the event number, path and a JSON array of
complete rows. Compare a repeated baseline too. Identical offline results do not
prove timing, device behaviour, GUI behaviour or physical transmission.
