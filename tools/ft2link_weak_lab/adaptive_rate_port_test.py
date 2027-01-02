"""Compare native policy with the Python experiment on paired action traces."""
import random
import subprocess
import sys
import burst

if len(sys.argv) != 2:
    sys.exit('usage: adaptive_rate_port_test.py /path/to/adaptive_rate_driver')

rng = random.Random(490021)
cases, expected = [], []
for case in range(2000):
    qam1024 = case >= 1000
    wide = rng.choice((False, True))
    recent = rng.randrange(17 if qam1024 else 16)
    size = rng.choice((1, 200, 201, 202, 215, 216, 217, 500, 64000) if not qam1024 else
                      (1, 221, 222, 939, 940, 1113, 1114, 1133, 1134, 2257, 2258, 4077, 4078, 64000))
    maximum = (16 if qam1024 else 15) if wide else 13
    ceiling = maximum
    recent = max(0, min(recent, ceiling))
    single = size <= 215
    if recent >= 12:
        single = (size <= 201 or 221 < size <= 1113 or
                  (1133 < size <= 4077 and (recent >= 14 or size > 2257)))
    elif recent >= 8:
        single = single or 235 < size <= 939
    chosen = recent if recent <= 5 or single else 5
    clean = 0
    cooldown = 3
    last_miss = None
    actions = []
    results = [chosen]
    for _ in range(30):
        retry = rng.randrange(4)
        opening = rng.randrange(6) == 0
        snr = rng.uniform(-30, 42 if qam1024 else 35)
        mode = (chosen, max(0, chosen-1), max(0, chosen-3), 0)[retry]
        if retry == 2 and chosen == 15:
            mode = 10
        if retry == 2 and chosen == 16:
            mode = 14
        if opening and retry:
            mode = 5 if retry == 1 and chosen > 5 else 0
        observed = 16 if maximum == 16 and snr >= 34 else burst.select(snr, wide)
        if not opening and retry:
            cooldown = (16 if last_miss == chosen else 3) if chosen >= 12 and mode >= 10 else 3
            last_miss = chosen
            ceiling, clean = mode, 0
            if mode == 0 and chosen >= 10:
                ceiling = max(0, min(10, observed-4))
        elif not opening and mode == ceiling:
            clean += 1
            if clean == cooldown:
                ceiling, clean = min(ceiling+1, maximum), 0
        chosen = min(ceiling, observed)
        actions.extend((retry, int(opening), repr(snr)))
        results.extend((mode, chosen))
    cases.append(' '.join(map(str, (int(wide), int(qam1024), recent, size, 30, *actions))))
    expected.append(results)
result = subprocess.run([sys.argv[1]], input='\n'.join(cases)+'\n', text=True, capture_output=True, check=True)
actual = [list(map(int, row.split())) for row in result.stdout.splitlines()]
assert actual == expected
print(f'{len(cases)} sessions, {len(cases)*30} confirmations matched')
