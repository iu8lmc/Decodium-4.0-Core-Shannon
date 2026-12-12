// Prova della correzione Doppler in uplink (src/services/SatelliteUplinkDoppler.h).
// Compilazione senza Qt: g++ -std=c++17 -I src/services satellite_uplink_doppler_test.cpp
#include "SatelliteUplinkDoppler.h"

#include <cmath>
#include <cstdio>

using decodium::satellite::uplinkCorrectionHz;
using decodium::satellite::uplinkTransmitFrequencyHz;

static int failures = 0;

static void check(bool ok, const char* what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}

int main()
{
    // Nessuna velocita' radiale: nessuna correzione.
    check(uplinkTransmitFrequencyHz(145900000.0, 0.0) == 145900000.0, "fermo: frequenza invariata");

    // Satellite LEO a circa 7 km/s, in avvicinamento (radiale -7): il satellite
    // riceve piu' in alto di quanto si trasmette, quindi si trasmette piu' in
    // basso: correzione di circa -3,4 kHz a 145,9 MHz.
    double const tx = uplinkTransmitFrequencyHz(145900000.0, -7.0);
    double const received = tx * (1.0 - (-7.0) / decodium::satellite::kSpeedOfLightKmPerSecond);
    check(std::fabs(received - 145900000.0) < 1e-3, "il satellite riceve esattamente il target");
    check(std::fabs(uplinkCorrectionHz(145900000.0, -7.0) + 3400.0) < 60.0,
          "in avvicinamento a 7 km/s: circa -3,4 kHz di correzione");

    // In allontanamento la correzione e' positiva (si trasmette piu' in alto).
    check(uplinkCorrectionHz(145900000.0, 7.0) > 0.0, "in allontanamento: correzione positiva");

    // Simmetria approssimata: +v e -v danno correzioni opposte entro pochi Hz.
    double const plus = uplinkCorrectionHz(145900000.0, 5.0);
    double const minus = uplinkCorrectionHz(145900000.0, -5.0);
    check(std::fabs(plus + minus) < 5.0, "simmetria: +v e -v danno correzioni opposte");

    // Dati non validi: zero, mai una frequenza inventata.
    check(uplinkTransmitFrequencyHz(0.0, -7.0) == 0.0, "frequenza nominale nulla: zero");
    check(uplinkTransmitFrequencyHz(145900000.0, NAN) == 0.0, "velocita' NaN: zero");
    check(uplinkTransmitFrequencyHz(145900000.0, 300000.0) == 0.0,
          "velocita' pari a c: zero, niente divisione per zero");

    std::printf("%d fallimenti\n", failures);
    return failures == 0 ? 0 : 1;
}
