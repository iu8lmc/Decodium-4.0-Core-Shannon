#include "FlexVita.h"

#include <QtEndian>

#include <cstring>

namespace decodium::flex {

namespace {

// Parola d'intestazione (VITA 49.2 §5.1.1), big-endian sul filo:
//   31..28 tipo   27 C (class ID)   26 T (coda)   25..24 riservati
//   23..22 TSI    21..20 TSF        19..16 contatore   15..0 dimensione in parole
constexpr uint32_t kClassIdPresentBit = 1u << 27;
constexpr uint32_t kTrailerPresentBit = 1u << 26;

uint32_t readU32(const uint8_t* p)
{
    return qFromBigEndian<quint32>(p);
}

} // namespace

bool parseVitaPacket(const uint8_t* data, int size, VitaPacket& out)
{
    if (!data || size < 4)
        return false;

    const uint32_t word0 = readU32(data);

    out = VitaPacket{};
    out.type        = static_cast<VitaPacketType>((word0 >> 28) & 0x0F);
    out.hasClassId  = (word0 & kClassIdPresentBit) != 0;
    out.hasTrailer  = (word0 & kTrailerPresentBit) != 0;
    out.tsi         = static_cast<Tsi>((word0 >> 22) & 0x03);
    out.tsf         = static_cast<Tsf>((word0 >> 20) & 0x03);
    out.packetCount = static_cast<uint8_t>((word0 >> 16) & 0x0F);
    out.sizeWords   = static_cast<uint16_t>(word0 & 0xFFFF);

    int offset = 4;

    if (out.hasStreamId()) {
        if (size < offset + 4)
            return false;
        out.streamId = readU32(data + offset);
        offset += 4;
    }

    if (out.hasClassId) {
        if (size < offset + 8)
            return false;
        // Parola 2: l'OUI nei 24 bit bassi. Parola 3: classe informativa sopra,
        // classe del pacchetto sotto.
        out.classId.oui              = readU32(data + offset) & 0x00FFFFFFu;
        const uint32_t classWord     = readU32(data + offset + 4);
        out.classId.informationClass = static_cast<uint16_t>(classWord >> 16);
        out.classId.packetClass      = static_cast<uint16_t>(classWord & 0xFFFFu);
        offset += 8;
    }

    if (out.tsi != Tsi::None) {
        if (size < offset + 4)
            return false;
        out.integerTimestamp = readU32(data + offset);
        offset += 4;
    }

    if (out.tsf != Tsf::None) {
        if (size < offset + 8)
            return false;
        out.fractionalTimestamp = (static_cast<uint64_t>(readU32(data + offset)) << 32)
                                | readU32(data + offset + 4);
        offset += 8;
    }

    int end = size;
    if (out.hasTrailer) {
        if (size < offset + 4)
            return false;
        end -= 4;
        out.trailer = readU32(data + end);
    }

    // La dimensione dichiarata comanda quando sta dentro il datagramma: uno
    // allungato dalla rete darebbe al decodificatore una coda di zeri. Una
    // dimensione piu' grande del datagramma vuol dire un pacchetto troncato, e
    // si rifiuta invece di leggere oltre.
    const int declared = static_cast<int>(out.sizeWords) * 4;
    if (declared > size)
        return false;
    if (declared >= offset && declared <= end)
        end = declared - (out.hasTrailer ? 4 : 0);

    if (end < offset)
        return false;

    out.payload      = data + offset;
    out.payloadBytes = end - offset;
    return true;
}

QByteArray buildFlexDataPacket(VitaPacketType type,
                               uint32_t       streamId,
                               FlexClass      packetClass,
                               const char*    payload,
                               int            payloadBytes,
                               uint8_t        packetCount,
                               uint64_t       sampleCount)
{
    constexpr int kHeaderBytes = 28;   // intestazione, flusso, class ID, timestamp

    const int packetBytes = kHeaderBytes + payloadBytes;
    const uint16_t sizeWords = static_cast<uint16_t>((packetBytes + 3) / 4);

    QByteArray out(sizeWords * 4, '\0');
    auto* w = reinterpret_cast<uchar*>(out.data());

    const uint32_t word0 = (static_cast<uint32_t>(type) << 28)
                         | kClassIdPresentBit
                         | (static_cast<uint32_t>(Tsi::Other) << 22)
                         | (static_cast<uint32_t>(Tsf::SampleCount) << 20)
                         | (static_cast<uint32_t>(packetCount & 0x0F) << 16)
                         | sizeWords;

    qToBigEndian<quint32>(word0, w);
    qToBigEndian<quint32>(streamId, w + 4);
    qToBigEndian<quint32>(kFlexOui, w + 8);
    qToBigEndian<quint32>((static_cast<uint32_t>(kFlexInformationClass) << 16)
                              | static_cast<uint32_t>(packetClass),
                          w + 12);
    // Timestamp intero: nessuno (TSI=Other). Frazionario: il conteggio dei
    // campioni, su due parole.
    qToBigEndian<quint32>(0u, w + 16);
    qToBigEndian<quint32>(static_cast<quint32>(sampleCount >> 32), w + 20);
    qToBigEndian<quint32>(static_cast<quint32>(sampleCount & 0xFFFFFFFFull), w + 24);

    if (payloadBytes > 0)
        std::memcpy(out.data() + kHeaderBytes, payload, static_cast<size_t>(payloadBytes));

    return out;
}

} // namespace decodium::flex
