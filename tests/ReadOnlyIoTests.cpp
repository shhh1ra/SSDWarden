// Integration uses only a generated temporary fixture file, never a disk.
#include "benchmark/LinearReadDisk.h"
#include "common/WinStorageUtils.h"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <vector>

namespace {
int failures = 0;
void Check(bool ok, const char* message) { if (!ok) { ++failures; std::cerr << "FAIL: " << message << '\n'; } }
}

int main() {
    using namespace ssdw;
    const auto path = std::filesystem::temp_directory_path() /
        (L"ssdw-read-fixture-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L".bin");
    struct RemoveFixture { std::filesystem::path path; bool owned = false; ~RemoveFixture() {
        if (owned) { std::error_code error; std::filesystem::remove(path, error); }
    } } cleanup{path};
    constexpr DWORD block = 65536;
    std::vector<unsigned char> fixture(block * 33);
    for (std::size_t i = 0; i < fixture.size(); ++i) fixture[i] = static_cast<unsigned char>((i / block + i * 17) % 251);
    {
        UniqueHandle output(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!output.IsValid()) { std::cerr << "Cannot create generated fixture file\n"; return 1; }
        cleanup.owned = true;
        DWORD written = 0;
        if (!WriteFile(output.Get(), fixture.data(), static_cast<DWORD>(fixture.size()), &written, nullptr) || written != fixture.size()) return 1;
    }
    void* allocation = VirtualAlloc(nullptr, block, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!allocation) return 1;
    struct FreeBuffer { void* p; ~FreeBuffer() { SecureZeroMemory(p, block); VirtualFree(p, 0, MEM_RELEASE); } } buffer{allocation};
    std::atomic<bool> stop{false};
    {
        UniqueHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED, nullptr));
        if (!file.IsValid()) { std::cerr << "Cannot open generated fixture read-only\n"; return 1; }
        for (const std::uint64_t offset : {0ull, 65536ull, 16ull*65536, 32ull*65536}) {
            const auto read = ReadOnlyBlock(file.Get(), allocation, offset, block, stop);
            Check(read.ok && read.bytes == block && !read.stopped, "Uncached overlapped read completes with exact length");
            Check(std::equal(fixture.begin() + static_cast<std::ptrdiff_t>(offset),
                fixture.begin() + static_cast<std::ptrdiff_t>(offset + block), static_cast<unsigned char*>(allocation)),
                "Overlapped offsets read the requested fixture bytes");
        }
        const auto eof = ReadOnlyBlock(file.Get(), allocation, fixture.size(), block, stop);
        Check(!eof.ok || eof.bytes != block, "EOF cannot pretend to be a full block");
    }
    stop.store(true);
    const auto cancelled = ReadOnlyBlock(INVALID_HANDLE_VALUE, allocation, 0, block, stop);
    Check(cancelled.stopped && !cancelled.ok, "Cancellation before submission never accesses even an invalid handle");
    stop.store(false);
    const auto invalid = ReadOnlyBlock(INVALID_HANDLE_VALUE, allocation, 0, block, stop);
    Check(!invalid.ok && !invalid.stopped, "Invalid/disappeared handle returns an error");
    {
        UniqueHandle input(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
        std::vector<unsigned char> after(fixture.size());
        DWORD read = 0;
        Check(input.IsValid() && ReadFile(input.Get(), after.data(), static_cast<DWORD>(after.size()), &read, nullptr) &&
            read == fixture.size() && after == fixture, "Fixture bytes remain unchanged after all benchmark reads");
    }
    if (failures) return 1;
    std::cout << "All Windows read-only I/O tests passed (generated fixture file only).\n";
    return 0;
}
