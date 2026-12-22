// Loop back native FT2-Link envelopes through the external test modem.
// Each line exchanged with the Python harness is a complete frame in hex.
#include "lib/ft2link/FT2LinkHandshake.hpp"
#include "lib/ft2link/FT2LinkSession.hpp"

#include <iomanip>
#include <iostream>
#include <stdexcept>

using namespace decodium::ft2link;

static Frame viaAudio(Frame const& sent)
{
    auto wire = serializeFrame(sent);
    if (wire.empty())
        throw std::runtime_error("invalid outbound frame");
    for (auto byte : wire)
        std::cout << std::hex << std::setw(2) << std::setfill('0') << unsigned(byte);
    std::cout << std::endl;
    std::string hex;
    if (!std::getline(std::cin, hex) || hex.size() != 2 * wire.size())
        throw std::runtime_error("missing modem reply");
    std::vector<std::uint8_t> bytes;
    for (std::size_t i = 0; i < hex.size(); i += 2)
        bytes.push_back(static_cast<std::uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
    Frame received;
    if (bytes != wire || !parseFrame(bytes, &received))
        throw std::runtime_error("incorrect frame");
    return received;
}

int main()
{
    constexpr auto id = 1782;
    LinkCapabilities caps;
    caps.preferredProfile = Profile::Wide500;
    caps.supportsW2300 = false;
    auto hello = viaAudio(makeHelloFrame(id, caps, {"TEST1", "AA00"}));
    Frame reply;
    NegotiatedLink chosen;
    if (!answerHelloFrame(hello, caps, &reply, &chosen))
        return 1;
    LinkCapabilities peer;
    NegotiatedLink agreed;
    if (!parseHelloAckFrame(viaAudio(reply), &peer, &agreed)
        || !agreed.accepted || agreed.profile != Profile::Wide500)
        return 2;

    std::vector<std::uint8_t> text(200);
    for (unsigned i = 0; i < text.size(); ++i)
        text[i] = static_cast<std::uint8_t>(i * 197 + 11);
    OutboundTransfer sender(agreed.profile, id, text);
    InboundTransfer receiver(agreed.profile, id);
    sender.setWindowSize(1);
    for (std::size_t i = 0; i < sender.frameCount(); ++i) {
        auto due = sender.framesToSend(0);
        if (due.size() != 1 || !receiver.receive(viaAudio(due.front())))
            return 3;
        sender.handleAckFrame(viaAudio(receiver.makeAckFrame()));
    }
    return sender.complete() && receiver.complete() && receiver.message() == text ? 0 : 4;
}
