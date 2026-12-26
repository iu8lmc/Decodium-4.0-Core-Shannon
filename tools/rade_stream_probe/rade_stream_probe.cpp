#include "rade_api.h"
#include "rade_speech.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {
constexpr double kPi = 3.14159265358979323846;
struct WavInput {
    std::uint32_t rate{0};
    std::uint16_t channels{0};
    std::uint16_t bits{0};
    std::vector<float> mono;
};

std::uint16_t u16(const unsigned char* p)
{
    return static_cast<std::uint16_t>(p[0] | (std::uint16_t(p[1]) << 8));
}

std::uint32_t u32(const unsigned char* p)
{
    return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8)
         | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}

bool readWav(const std::string& path, WavInput* out, std::string* error)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) { *error = "cannot open input WAV"; return false; }
    std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(file)), {});
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0
            || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        *error = "input is not a RIFF/WAVE file"; return false;
    }
    bool haveFmt = false, haveData = false;
    std::uint16_t format = 0;
    std::uint32_t dataSize = 0;
    std::size_t dataOffset = 0;
    for (std::size_t pos = 12; pos + 8 <= bytes.size();) {
        const std::uint32_t size = u32(bytes.data() + pos + 4);
        const std::size_t start = pos + 8;
        if (start + size > bytes.size()) { *error = "truncated WAV chunk"; return false; }
        if (std::memcmp(bytes.data() + pos, "fmt ", 4) == 0) {
            if (size < 16) { *error = "short WAV fmt chunk"; return false; }
            format = u16(bytes.data() + start);
            out->channels = u16(bytes.data() + start + 2);
            out->rate = u32(bytes.data() + start + 4);
            out->bits = u16(bytes.data() + start + 14);
            haveFmt = true;
        } else if (std::memcmp(bytes.data() + pos, "data", 4) == 0) {
            dataOffset = start;
            dataSize = size;
            haveData = true;
        }
        pos = start + size + (size & 1u);
    }
    if (!haveFmt || !haveData) { *error = "WAV is missing fmt or data chunk"; return false; }
    if (format != 1 || out->channels < 1 || out->channels > 2 || out->bits != 16
            || out->rate < 8000 || out->rate > 192000) {
        *error = "expected mono/stereo 16-bit PCM WAV between 8 and 192 kHz";
        return false;
    }
    const std::size_t frameBytes = std::size_t(out->channels) * 2;
    if (dataSize % frameBytes != 0) { *error = "incomplete PCM frame"; return false; }
    const std::size_t frames = dataSize / frameBytes;
    out->mono.resize(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        int sum = 0;
        for (std::size_t channel = 0; channel < out->channels; ++channel)
            sum += static_cast<std::int16_t>(u16(bytes.data() + dataOffset + i * frameBytes + channel * 2));
        out->mono[i] = float(sum) / (float(out->channels) * 32768.0f);
    }
    return true;
}

std::vector<std::int16_t> resampleToModemRate(const WavInput& input)
{
    if (input.rate == RADE_MODEM_SAMPLE_RATE) {
        std::vector<std::int16_t> output;
        output.reserve(input.mono.size());
        for (float sample : input.mono) {
            const double clipped = std::clamp(double(sample) * 32768.0, -32768.0, 32767.0);
            output.push_back(static_cast<std::int16_t>(std::lround(clipped)));
        }
        return output;
    }
    constexpr int halfTaps = 24;
    const double ratio = double(input.rate) / double(RADE_MODEM_SAMPLE_RATE);
    const double cutoff = 0.47 * std::min(1.0, 1.0 / ratio);
    const std::size_t outputCount = static_cast<std::size_t>(std::llround(input.mono.size() / ratio));
    std::vector<std::int16_t> output(outputCount);
    for (std::size_t outIndex = 0; outIndex < outputCount; ++outIndex) {
        const double center = double(outIndex) * ratio;
        const int first = int(std::floor(center)) - halfTaps + 1;
        double weighted = 0.0, weightSum = 0.0;
        for (int tap = 0; tap < halfTaps * 2; ++tap) {
            const int sourceIndex = first + tap;
            if (sourceIndex < 0 || sourceIndex >= int(input.mono.size()))
                continue;
            const double distance = double(sourceIndex) - center;
            const double normalized = distance / halfTaps;
            if (std::abs(normalized) >= 1.0)
                continue;
            const double window = 0.42 + 0.5 * std::cos(kPi * normalized)
                                + 0.08 * std::cos(2.0 * kPi * normalized);
            const double x = 2.0 * cutoff * distance;
            const double sinc = std::abs(x) < 1e-12 ? 1.0 : std::sin(kPi * x) / (kPi * x);
            const double weight = 2.0 * cutoff * sinc * window;
            weighted += double(input.mono[static_cast<std::size_t>(sourceIndex)]) * weight;
            weightSum += weight;
        }
        const double sample = std::abs(weightSum) > 1e-12 ? weighted / weightSum : 0.0;
        output[outIndex] = static_cast<std::int16_t>(std::lround(
            std::clamp(sample * 32768.0, -32768.0, 32767.0)));
    }
    return output;
}

bool writeWav(const std::string& path, const std::vector<std::int16_t>& pcm)
{
    if (pcm.size() > (0xffffffffu - 36u) / 2u) return false;
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    const std::uint32_t dataBytes = static_cast<std::uint32_t>(pcm.size() * 2u);
    const std::uint32_t sampleRate = RADE_SPEECH_SAMPLE_RATE;
    const std::uint32_t byteRate = sampleRate * 2u;
    const std::uint16_t blockAlign = 2, bits = 16;
    out.write("RIFF", 4);
    auto put16 = [&out](std::uint16_t v) { char b[2]{char(v), char(v >> 8)}; out.write(b, 2); };
    auto put32 = [&out](std::uint32_t v) { char b[4]{char(v), char(v >> 8), char(v >> 16), char(v >> 24)}; out.write(b, 4); };
    put32(36u + dataBytes); out.write("WAVEfmt ", 8); put32(16); put16(1); put16(1);
    put32(sampleRate); put32(byteRate); put16(blockAlign); put16(bits); out.write("data", 4); put32(dataBytes);
    for (const std::int16_t sample : pcm) put16(static_cast<std::uint16_t>(sample));
    return bool(out);
}

bool writeFeatures(const std::string& path, const std::vector<float>& features)
{
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(features.data()),
              static_cast<std::streamsize>(features.size() * sizeof(float)));
    return bool(out);
}
}

int main(int argc, char** argv)
{
    bool useV2 = false;
    int arg = 1;
    if (arg < argc && std::string(argv[arg]) == "--v2") { useV2 = true; ++arg; }
    if (argc - arg != 3) {
        std::cerr << "usage: decodium_rade_stream_probe [--v2] input-8k-mono.wav decoded-speech.wav features.f32\n";
        return 2;
    }
    const std::string inputPath = argv[arg++];
    const std::string speechPath = argv[arg++];
    const std::string featurePath = argv[arg++];
    WavInput input;
    std::string error;
    if (!readWav(inputPath, &input, &error)) {
        std::cerr << "[RADE-LAB] " << error << '\n';
        return 2;
    }

    rade_initialize();
    char model[] = "";
    const int flags = RADE_VERBOSE_0 | (useV2 ? RADE_MODE_V2 : 0);
    struct rade* modem = rade_open(model, flags);
    rade_speech_dec* speech = rade_speech_dec_open();
    if (!modem || !speech) {
        std::cerr << "[RADE-LAB] RADE context allocation failed\n";
        if (speech) rade_speech_dec_close(speech);
        if (modem) rade_close(modem);
        rade_finalize();
        return 1;
    }

    const int maxInput = rade_nin_max(modem);
    const int featureCount = rade_n_features_in_out(modem);
    if (maxInput <= 0 || featureCount <= 0 || featureCount % RADE_SPEECH_NB_FEATURES != 0) {
        std::cerr << "[RADE-LAB] unsupported modem frame sizes\n";
        rade_speech_dec_close(speech); rade_close(modem); rade_finalize();
        return 1;
    }
    std::vector<RADE_COMP> inputFrame(static_cast<std::size_t>(maxInput));
    std::vector<float> featureFrame(static_cast<std::size_t>(featureCount));
    std::vector<float> eoo(static_cast<std::size_t>(std::max(0, rade_n_eoo_bits(modem))));
    const std::vector<std::int16_t> modemPcm = resampleToModemRate(input);
    std::vector<float> allFeatures;
    std::vector<std::int16_t> decodedPcm;
    std::size_t offset = 0;
    std::uint64_t modemCalls = 0;
    std::uint64_t validFeatureFloats = 0;
    while (offset < modemPcm.size()) {
        const int nin = rade_nin(modem);
        if (nin <= 0 || nin > maxInput) {
            std::cerr << "[RADE-LAB] invalid dynamic input block size\n";
            rade_speech_dec_close(speech); rade_close(modem); rade_finalize();
            return 1;
        }
        std::fill(inputFrame.begin(), inputFrame.end(), RADE_COMP{0.0f, 0.0f});
        const std::size_t take = std::min<std::size_t>(static_cast<std::size_t>(nin), modemPcm.size() - offset);
        for (std::size_t i = 0; i < take; ++i) {
            // Real-only SSB audio, scaled as specified by the public RADE API.
            inputFrame[i].real = static_cast<float>(modemPcm[offset + i]) * (2.0f / RADE_INT16_SCALE);
        }
        offset += take;
        int hasEoo = 0;
        const int nOut = rade_rx(modem, featureFrame.data(), &hasEoo,
                                 eoo.empty() ? nullptr : eoo.data(), inputFrame.data());
        ++modemCalls;
        if (nOut <= 0) continue;
        if (nOut > featureCount || nOut % RADE_SPEECH_NB_FEATURES != 0) {
            std::cerr << "[RADE-LAB] decoder returned an invalid feature count\n";
            rade_speech_dec_close(speech); rade_close(modem); rade_finalize();
            return 1;
        }
        allFeatures.insert(allFeatures.end(), featureFrame.begin(), featureFrame.begin() + nOut);
        validFeatureFloats += static_cast<std::uint64_t>(nOut);
        for (int pos = 0; pos < nOut; pos += RADE_SPEECH_NB_FEATURES) {
            float pcm[RADE_SPEECH_FRAME_SAMPLES]{};
            rade_speech_dec_frame(speech, featureFrame.data() + pos, pcm);
            for (float sample : pcm) {
                const double scaled = std::clamp(double(sample) * 32768.0, -32767.0, 32767.0);
                decodedPcm.push_back(static_cast<std::int16_t>(std::floor(0.5 + scaled)));
            }
        }
    }
    const bool speechOk = writeWav(speechPath, decodedPcm);
    const bool featuresOk = writeFeatures(featurePath, allFeatures);
    const double duration = double(input.mono.size()) / input.rate;
    const double outputDuration = double(decodedPcm.size()) / RADE_SPEECH_SAMPLE_RATE;
    std::cout << "[RADE-LAB] mode=" << (useV2 ? "V2" : "V1")
              << " input_s=" << duration << " calls=" << modemCalls
              << " valid_feature_frames=" << (validFeatureFloats / RADE_SPEECH_NB_FEATURES)
              << " speech_s=" << outputDuration << '\n';
    rade_speech_dec_close(speech);
    rade_close(modem);
    rade_finalize();
    return speechOk && featuresOk ? 0 : 1;
}
