// Reference only. Native pipeline uses a clean loopback and performs the
// handshake in memory. The reported duration includes audio ACKs.
#include "lib/ft2link/FT2LinkAudio.hpp"
#include <iostream>
#include <random>
#include <stdexcept>

using namespace decodium::ft2link;

int main()
{
    std::cout << "profile,bytes,frames,acks,session_ms,effective_bps\n";
    for (auto profile : {Profile::Wide500, Profile::Wide2300}) {
        for (auto n : {200u, 4096u}) {
            std::mt19937 rng(3492);
            std::vector<std::uint8_t> data(n);
            for (auto& b : data)
                b = static_cast<std::uint8_t>(rng());
            WideAudioPipelineOptions opts;
            opts.profile = profile;
            opts.initiatorCapabilities.preferredProfile = profile;
            opts.initiatorCapabilities.supportsW2300 = profile == Profile::Wide2300;
            opts.responderCapabilities = opts.initiatorCapabilities;
            opts.performHandshake = true;
            opts.modelAckAudio = true;
            opts.maxIterations = n;
            auto run = runWideAudioPipeline(data, 4331, opts);
            if (!run.handshakeAccepted || run.negotiatedLink.profile != profile
                || !run.complete || run.failed || run.receivedMessage != data
                || run.ackBursts.empty())
                throw std::runtime_error("native pipeline failed " + run.error);
            auto const& rate = run.throughput;
            std::cout << profileName(profile) << ',' << n << ',' << run.bursts.size()
                      << ',' << run.ackBursts.size() << ',' << rate.sessionDurationMs
                      << ',' << rate.effectivePayloadBitsPerSecond << std::endl;
        }
    }
}
