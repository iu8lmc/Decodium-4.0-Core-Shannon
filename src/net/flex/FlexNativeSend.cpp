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
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#endif

#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>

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

// ── attesa di precisione per il thread della trasmissione ───────────────────
//
// Un pacchetto DAX dura 5,33 ms. Su Windows una attesa di 2 ms su una
// condition_variable dura in pratica 15,6 ms (la risoluzione del timer di
// sistema, che timeBeginPeriod non garantisce piu' da Windows 10 2004 se la
// finestra non e' in primo piano): in laboratorio un pacchetto su cinque
// partiva dopo piu' di 15 ms e gli altri in raffica. Un timer ad alta
// risoluzione (Windows 10 1803 in poi) tiene l'attesa vicina a quella chiesta.

void* nativeCreatePrecisionTimer()
{
#ifdef _WIN32
    // CREATE_WAITABLE_TIMER_HIGH_RESOLUTION = 0x2; su un Windows che non lo
    // conosce la creazione fallisce e si ripiega sull'attesa normale.
    return CreateWaitableTimerExW(nullptr, nullptr, 0x00000002, TIMER_ALL_ACCESS);
#else
    return nullptr;
#endif
}

void nativePrecisionSleepUs(void* timer, int microseconds)
{
    if (microseconds < 50)
        microseconds = 50;
#ifdef _WIN32
    if (timer) {
        LARGE_INTEGER due;
        due.QuadPart = -static_cast<LONGLONG>(microseconds) * 10;   // 100 ns, relativo
        if (SetWaitableTimer(static_cast<HANDLE>(timer), &due, 0, nullptr, nullptr, FALSE)) {
            WaitForSingleObject(static_cast<HANDLE>(timer), 50);
            return;
        }
    }
#else
    (void)timer;
#endif
    std::this_thread::sleep_for(std::chrono::microseconds(microseconds));
}

void nativeDestroyPrecisionTimer(void* timer)
{
#ifdef _WIN32
    if (timer)
        CloseHandle(static_cast<HANDLE>(timer));
#else
    (void)timer;
#endif
}

// Il thread dorme quasi sempre e lavora pochi microsecondi per pacchetto: puo'
// stare sopra il normale senza togliere niente agli altri (con i trenta thread
// del decoder al massimo, un thread normale restava fermo anche 100 ms).
void nativeRaiseThreadPriority()
{
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
#endif
}

} // namespace decodium::flex
