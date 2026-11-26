#include "erase/EraseEngine.h"
#include "logging/Logger.h"

#include <iostream>

int main() {
    static_assert(!ssdw::EraseEngine::Enabled());
    ssdw::Logger logger;
    bool progressCalled = false;
    for (const auto method : {ssdw::EraseMethod::AtaSanitizeBlockErase,
        ssdw::EraseMethod::AtaSanitizeCryptoScramble, ssdw::EraseMethod::AtaSanitizeOverwrite,
        ssdw::EraseMethod::AtaSecurityErase, ssdw::EraseMethod::AtaEnhancedSecurityErase,
        ssdw::EraseMethod::NvmeSanitizeBlockErase, ssdw::EraseMethod::NvmeSanitizeCryptoErase,
        ssdw::EraseMethod::NvmeSanitizeOverwrite, ssdw::EraseMethod::NvmeFormatSecureErase}) {
        ssdw::EraseRequest request;
        request.confirmation = L"ERASE";
        request.method = method;
        const auto result = ssdw::EraseEngine::Run(request, logger,
            [&](const std::wstring&) { progressCalled = true; });
        if (result.succeeded || result.commandMayBeRunning || result.recoveryRequired ||
            progressCalled || result.message.find(L"SAFE/TEST") == std::wstring::npos) return 1;
    }
    std::cout << "Safe/Test build blocks every hardware erase method before any device access.\n";
    return 0;
}
