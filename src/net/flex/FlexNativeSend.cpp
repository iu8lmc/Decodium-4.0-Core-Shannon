// FlexRadio nativo: invio di un datagramma dalla socket VITA-49 gia' aperta,
// dal thread della trasmissione.
//
// Una QUdpSocket appartiene al thread che l'ha creata; il descrittore che c'e'
// sotto no, e il sistema operativo accetta sendto da un thread mentre un altro
// legge. Si trasmette cosi' dalla stessa porta da cui si riceve, come FlexLib e
// nDAX, senza toccare l'oggetto Qt da fuori del suo thread.
//
// In un file a parte perche' winsock2.h va incluso prima di qualunque
// windows.h, e qui non c'e' nient'altro.
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#endif

#include <cstdint>
#include <cstring>

namespace decodium::flex {

bool nativeSendTo(std::intptr_t descriptor, std::uint32_t ipv4, std::uint16_t port,
                  const char* data, int length)
{
    if (descriptor < 0 || !data || length <= 0)
        return false;
    sockaddr_in addr;
    std::memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(ipv4);
#ifdef _WIN32
    const int sent = ::sendto(static_cast<SOCKET>(descriptor), data, length, 0,
                              reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
#else
    const auto sent = ::sendto(static_cast<int>(descriptor), data, static_cast<size_t>(length), 0,
                               reinterpret_cast<const sockaddr*>(&addr), sizeof addr);
#endif
    return sent == length;
}

} // namespace decodium::flex
