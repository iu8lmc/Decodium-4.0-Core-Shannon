#ifndef DECODIUM_THREAD_OBJECT_HPP
#define DECODIUM_THREAD_OBJECT_HPP

// Per-thread object of a type that owns memory: DECODIUM_THREAD_OBJECT (Type, name, {args}).
//
// On Linux it is released with the thread. Elsewhere it is leaked on purpose:
// with emulated TLS (MSYS2 mingw64) the thread's TLS block is already freed when
// the destructor runs inside LdrShutdownThread, and the heap gets corrupted.
#if defined(__linux__)
#define DECODIUM_THREAD_OBJECT(Type, name, ...) thread_local Type name __VA_ARGS__
#else
#define DECODIUM_THREAD_OBJECT(Type, name, ...) thread_local Type& name = *new Type __VA_ARGS__
#endif

#endif
