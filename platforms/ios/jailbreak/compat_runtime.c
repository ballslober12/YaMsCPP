// Back-deployment shims for the Swift runtime.
//
// Newer Swift toolchains emit calls to __isPlatformVersionAtLeast() and
// swift_coroFrameAlloc(), and normally link Apple's libswiftCompatibility*
// static libraries for them. Those libraries ship inside Xcode, not inside
// the iPhoneOS SDK, which is all we have on Linux. The replacements below
// use the kernel's reported OS version (so `if #available(iOS 17, *)`
// correctly evaluates to false on an iOS 16 device) and plain malloc.
//
// Platform values match dyld: 1 macOS, 2 iOS, 3 tvOS, 4 watchOS,
// 5 bridgeOS, 6 Mac Catalyst, 7 iOS Simulator, 8 tvOS Simulator,
// 9 watchOS Simulator, 10 DriverKit.

#include <stdio.h>
#include <stdlib.h>
#include <sys/sysctl.h>

// Swift 6.4 allocates typed coroutine frames through this runtime entry point.
// It is plain malloc (and the matching deallocation is swift_slowDealloc/free)
// in the Swift runtime source, but the symbol is not exported by the older
// Swift runtime shipped in the iPhoneOS SDK. Provide the same behaviour.
void *swift_coroFrameAlloc(size_t size) {
    return malloc(size == 0 ? 1 : size);
}

int __isPlatformVersionAtLeast(unsigned platform, unsigned major,
                               unsigned minor, unsigned patch) {
    if (platform != 2 && platform != 7) return 1;

    char version[64] = {0};
    size_t size = sizeof(version);
    if (sysctlbyname("kern.osproductversion", version, &size, NULL, 0) != 0) {
        // Unknown version: prefer the legacy code path rather than calling a
        // newer, possibly missing, symbol.
        return 0;
    }

    unsigned currentMajor = 0, currentMinor = 0, currentPatch = 0;
    if (sscanf(version, "%u.%u.%u", &currentMajor, &currentMinor,
               &currentPatch) < 1) {
        return 0;
    }
    if (currentMajor != major) return currentMajor > major;
    if (currentMinor != minor) return currentMinor > minor;
    return currentPatch >= patch;
}
