// YaMusic C++ - PS5 compatibility shims.
//
// libc++/OpenSSL reference the underscore-prefixed dl* entry points and the
// PS5 payload libc leaves kernel_mprotect for the payload to provide. None of
// these features are required for a self-contained homebrew title, so provide
// deterministic fallbacks that keep the dynamic import table resolvable.

#include <cstddef>
#include <cstdint>
#include <sys/types.h>

extern "C" {
void* __dlopen(const char*, int) { return nullptr; }
void* __dlsym(void*, const char*) { return nullptr; }
int __dlclose(void*) { return -1; }
char* __dlerror() { return nullptr; }
void* __dladdr(const void*, void*) { return nullptr; }
int kernel_mprotect(pid_t, intptr_t, std::size_t, int) { return -1; }
}
