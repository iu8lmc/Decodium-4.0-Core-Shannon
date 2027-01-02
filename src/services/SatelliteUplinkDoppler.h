// Correzione Doppler in trasmissione (uplink) per i satelliti.
//
// Il servizio di tracciamento (SatelliteTrackingService) calcola il Doppler in
// ricezione: f_ricevuta = f + (-v_radiale / c) * f. In trasmissione la stazione
// deve fare il contrario: mandare la frequenza che, dopo lo spostamento del
// viaggio fino al satellite, arriva proprio sulla frequenza voluta da lui.
//
// Con v_radiale negativa (satellite che si avvicina) la frequenza ricevuta sale,
// quindi la stazione trasmette piu' in basso. La formula esatta e':
//     f_tx = f_target / (1 - v_radiale / c)
// e a queste velocita' coincide con f_target * (1 + v_radiale / c) entro frazioni
// di Hz.
//
// Questa funzione non tocca la radio: calcola soltanto la frequenza. Chi la usa
// decide quando applicarla (prima di premere il PTT, mai durante la trasmissione
// in corso, salvo che il CAT della radio lo garantisca).
#pragma once

#include <cmath>

namespace decodium::satellite {

constexpr double kSpeedOfLightKmPerSecond = 299792.458;

// Frequenza da trasmettere perche' il satellite riceva targetHz, con velocita'
// radiale rangeRateKmPerSecond (positiva se il satellite si allontana).
// Restituisce 0 se i dati non sono validi.
inline double uplinkTransmitFrequencyHz(double targetHz, double rangeRateKmPerSecond)
{
    if (!(targetHz > 0.0) || !std::isfinite(rangeRateKmPerSecond))
        return 0.0;
    double const factor = 1.0 - rangeRateKmPerSecond / kSpeedOfLightKmPerSecond;
    if (!(factor > 0.0))
        return 0.0;
    return targetHz / factor;
}

// Correzione da applicare alla frequenza di trasmissione: differenza rispetto a
// quella nominale, in Hz (negativa quando il satellite si avvicina).
inline double uplinkCorrectionHz(double nominalHz, double rangeRateKmPerSecond)
{
    double const tx = uplinkTransmitFrequencyHz(nominalHz, rangeRateKmPerSecond);
    return tx > 0.0 ? tx - nominalHz : 0.0;
}

} // namespace decodium::satellite
