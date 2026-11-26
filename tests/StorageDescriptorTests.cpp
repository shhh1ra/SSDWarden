#include "common/StorageDescriptor.h"

#include <cstring>
#include <iostream>
#include <string_view>
#include <vector>

namespace {
int failures = 0;

void Check(bool condition, std::string_view message) {
    if (!condition) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}

struct Fixture {
    STORAGE_DEVICE_DESCRIPTOR header{};
    std::vector<std::byte> bytes{sizeof(STORAGE_DEVICE_DESCRIPTOR)};

    Fixture() { header.Version = sizeof(header); header.BusType = BusTypeNvme; }

    DWORD Add(std::string_view value) {
        const auto offset = static_cast<DWORD>(bytes.size());
        for (char ch : value) bytes.push_back(static_cast<std::byte>(ch));
        bytes.push_back(std::byte{0});
        return offset;
    }

    void Seal() {
        header.Size = static_cast<DWORD>(bytes.size());
        std::memcpy(bytes.data(), &header, sizeof(header));
    }
};

void TestValidDescriptors() {
    Fixture fixture;
    fixture.header.VendorIdOffset = fixture.Add(" Vendor ");
    fixture.header.ProductIdOffset = fixture.Add(" NVMe Model ");
    fixture.header.ProductRevisionOffset = fixture.Add(" FW1 ");
    fixture.header.SerialNumberOffset = fixture.Add(" SERIAL-001 ");
    fixture.Seal();
    ssdw::StorageDescriptorInfo info;
    std::wstring error = L"stale error";
    Check(ssdw::ParseStorageDescriptor(fixture.bytes, info, error), "Valid NVMe descriptor");
    Check(error.empty() && info.busType == BusTypeNvme && !info.removable,
          "Successful parse clears error and preserves bus/removable state");
    Check(info.vendor == L"Vendor" && info.model == L"NVMe Model" &&
          info.firmware == L"FW1" && info.serial == L"SERIAL-001", "Identity strings retain trimming");

    std::vector<std::byte> unaligned(fixture.bytes.size() + 1);
    std::memcpy(unaligned.data() + 1, fixture.bytes.data(), fixture.bytes.size());
    Check(ssdw::ParseStorageDescriptor(std::span<const std::byte>(unaligned).subspan(1), info, error) &&
          info.serial == L"SERIAL-001", "Parser accepts an unaligned response buffer");

    Fixture optional;
    optional.header.BusType = BusTypeSata;
    optional.header.RemovableMedia = TRUE;
    optional.Seal();
    Check(ssdw::ParseStorageDescriptor(optional.bytes, info, error) && info.busType == BusTypeSata &&
          info.removable && info.vendor.empty() && info.model.empty() && info.serial.empty() &&
          info.firmware.empty(), "Absent optional strings do not retain a previous identity");

    Fixture rawStart;
    rawStart.header.ProductIdOffset = offsetof(STORAGE_DEVICE_DESCRIPTOR, RawDeviceProperties);
    rawStart.Seal();
    const char model[] = "SSD";
    std::memcpy(rawStart.bytes.data() + rawStart.header.ProductIdOffset, model, sizeof(model));
    Check(ssdw::ParseStorageDescriptor(rawStart.bytes, info, error) && info.model == L"SSD",
          "String may begin at RawDeviceProperties, including structure tail padding");
}

void TestMalformedDescriptors() {
    ssdw::StorageDescriptorInfo info;
    std::wstring error;
    auto reject = [&](std::span<const std::byte> bytes, std::string_view message) {
        info.model = L"previous model"; info.serial = L"previous serial";
        Check(!ssdw::ParseStorageDescriptor(bytes, info, error) && !error.empty() &&
              info.model.empty() && info.serial.empty(), message);
    };
    Fixture fixture;
    fixture.header.VendorIdOffset = fixture.Add("Vendor");
    fixture.header.SerialNumberOffset = fixture.Add("Serial");
    fixture.Seal();
    reject(std::span<const std::byte>(fixture.bytes).first(sizeof(STORAGE_DEVICE_DESCRIPTOR) - 1),
           "Truncated fixed header is rejected");
    reject(std::span<const std::byte>(fixture.bytes).first(fixture.bytes.size() - 1),
           "Declared size beyond returned bytes is rejected");

    const auto valid = fixture;
    fixture.header.SerialNumberOffset = 1;
    fixture.Seal();
    reject(fixture.bytes, "String offset into fixed fields is rejected without partial identity");
    fixture = valid;
    fixture.header.SerialNumberOffset = static_cast<DWORD>(fixture.bytes.size());
    fixture.Seal();
    reject(fixture.bytes, "String offset at the response end is rejected");
    fixture = valid;
    fixture.bytes.back() = std::byte{'X'};
    reject(fixture.bytes, "Missing string terminator is rejected");
    fixture.bytes.push_back(std::byte{0}); // Outside the declared response, despite available capacity.
    reject(fixture.bytes, "Trailing capacity outside descriptor Size cannot terminate a string");
    fixture = valid;
    fixture.header.Size = sizeof(STORAGE_DEVICE_DESCRIPTOR) - 1;
    std::memcpy(fixture.bytes.data(), &fixture.header, sizeof(fixture.header));
    reject(fixture.bytes, "Declared size smaller than the fixed header is rejected");
}
} // namespace

int main() {
    TestValidDescriptors();
    TestMalformedDescriptors();
    if (failures) return 1;
    std::cout << "All storage descriptor tests passed (synthetic buffers only).\n";
    return 0;
}
