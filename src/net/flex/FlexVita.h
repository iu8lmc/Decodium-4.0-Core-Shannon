// FlexRadio nativo: pacchetti VITA-49 (ANSI/VITA 49.2).
//
// Viene da DecoRTTY (src/flex/VitaPacket), tolto con la 1.0.601 e qui ripreso
// per il FlexRadio come radio di Decodium.
//
// Una parola d'intestazione da 32 bit, poi i campi facoltativi che dichiara,
// nell'ordine fisso dello standard: identificativo del flusso, class ID,
// timestamp intero, timestamp frazionario; poi il carico utile e una parola di
// coda facoltativa. Si legge lo standard, non "28 byte e poi i dati": un
// pacchetto che omette un campo, o un firmware che ne aggiunge uno, si legge lo
// stesso.
//
// Nei FlexRadio il class ID ha OUI 0x001C2D e classe informativa 0x534C; quello
// che distingue l'audio dai meter e dalla scoperta e' la classe del pacchetto.
// Il tipo di pacchetto conta anche lui: l'audio DAX e l'IQ viaggiano come
// IF Data (tipo 1), FFT, meter, Opus e scoperta come Extension Data (tipo 3).
#pragma once

#include <QByteArray>

#include <cstdint>

namespace decodium::flex {

enum class VitaPacketType : uint8_t {
    IfData             = 0,
    IfDataWithStream   = 1,
    ExtData            = 2,
    ExtDataWithStream  = 3,
    IfContext          = 4,
    ExtContext         = 5,
    Command            = 6,
    ExtCommand         = 7,
};

enum class Tsi : uint8_t { None = 0, Utc = 1, Gps = 2, Other = 3 };
enum class Tsf : uint8_t { None = 0, SampleCount = 1, RealTime = 2, FreeRunning = 3 };

inline constexpr uint32_t kFlexOui = 0x00001C2D;
inline constexpr uint16_t kFlexInformationClass = 0x534C;

// La classe del pacchetto: dice che cosa porta il carico utile.
enum class FlexClass : uint16_t {
    Unknown            = 0x0000,
    // int16 mono big-endian a 24 kHz: DAX "a banda ridotta", chiesto con
    // `client set send_reduced_bw_dax=1`.
    DaxAudioReducedBw  = 0x0123,
    // float32 stereo big-endian a 24 kHz: l'audio DAX non compresso, in
    // ricezione e in trasmissione.
    DaxAudio           = 0x03E3,
    Meter              = 0x8002,   // coppie (uint16 id, int16 valore)
    Fft                = 0x8003,
    Waterfall          = 0x8004,
    Opus               = 0x8005,
    Discovery          = 0xFFFF,   // annuncio della radio, testo ASCII chiave=valore
};

struct VitaClassId {
    uint32_t oui{0};
    uint16_t informationClass{0};
    uint16_t packetClass{0};

    bool isFlex() const { return oui == kFlexOui; }
    FlexClass flexClass() const { return static_cast<FlexClass>(packetClass); }
};

// Un pacchetto letto. `payload` punta dentro il buffer di chi chiama: vale
// finche' vale il datagramma.
struct VitaPacket {
    VitaPacketType type{VitaPacketType::ExtDataWithStream};
    bool           hasClassId{false};
    bool           hasTrailer{false};
    Tsi            tsi{Tsi::None};
    Tsf            tsf{Tsf::None};
    uint8_t        packetCount{0};    // contatore modulo 16
    uint16_t       sizeWords{0};      // pacchetto intero, in parole da 32 bit

    uint32_t       streamId{0};
    VitaClassId    classId;
    uint32_t       integerTimestamp{0};
    uint64_t       fractionalTimestamp{0};

    const uint8_t* payload{nullptr};
    int            payloadBytes{0};
    uint32_t       trailer{0};

    bool hasStreamId() const
    {
        return type == VitaPacketType::IfDataWithStream
            || type == VitaPacketType::ExtDataWithStream
            || type >= VitaPacketType::IfContext;
    }
};

// False se il buffer e' corto o l'intestazione dichiara piu' di quello che c'e'.
bool parseVitaPacket(const uint8_t* data, int size, VitaPacket& out);
inline bool parseVitaPacket(const QByteArray& data, VitaPacket& out)
{
    return parseVitaPacket(reinterpret_cast<const uint8_t*>(data.constData()), data.size(), out);
}

// Un pacchetto dati con flusso e class ID FlexRadio, TSI=Other e
// TSF=SampleCount: la forma che mandano i client della radio. Per l'audio DAX
// il tipo e' IfDataWithStream, come in FlexLib e nDAX; il carico va cosi' com'e'.
//
// `sampleCount` e' il timestamp frazionario: il numero d'ordine del primo
// campione del pacchetto dentro il flusso.
QByteArray buildFlexDataPacket(VitaPacketType type,
                               uint32_t       streamId,
                               FlexClass      packetClass,
                               const char*    payload,
                               int            payloadBytes,
                               uint8_t        packetCount,
                               uint64_t       sampleCount = 0);

} // namespace decodium::flex
