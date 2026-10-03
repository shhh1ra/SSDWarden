#include "endurance/EnduranceMatcher.h"

#include "common/Text.h"

#include <algorithm>
#include <vector>

namespace ssdw {
namespace {

bool CapacityMatches(const DeviceIdentity& identity, const EnduranceEntry& entry) {
    return identity.capacityBytes >= entry.capacityMinBytes &&
           identity.capacityBytes <= entry.capacityMaxBytes;
}

bool ExactValueMatch(const std::wstring& candidate, const std::vector<std::wstring>& values) {
    if (candidate.empty()) return false;
    const auto normalized = NormalizeIdentity(candidate);
    return std::any_of(values.begin(), values.end(), [&](const auto& value) {
        return normalized == NormalizeIdentity(value);
    });
}

bool ExactIdentityMatch(const DeviceIdentity& identity, const std::vector<std::wstring>& values) {
    return ExactValueMatch(identity.model, values) ||
           ExactValueMatch(identity.hardwareModelOrSku, values);
}

bool VendorMatchesIfKnown(const DeviceIdentity& identity, const EnduranceEntry& entry) {
    if (identity.vendor.empty() || entry.vendor.empty()) return true;
    return NormalizeIdentity(identity.vendor) == NormalizeIdentity(entry.vendor);
}

EnduranceInfo ToInfo(const EnduranceEntry& entry, const MatchConfidence confidence) {
    EnduranceInfo info;
    info.ratedTbw = entry.ratedTbw;
    if (entry.warrantyYears != 0) info.warrantyYears = entry.warrantyYears;
    info.family = entry.family;
    info.confidence = confidence;
    info.source = entry.source;
    return info;
}

EnduranceInfo ResolveUnique(const std::vector<const EnduranceEntry*>& matches,
                            const MatchConfidence confidence) {
    if (matches.empty()) return {};
    if (matches.size() != 1) {
        EnduranceInfo ambiguous;
        ambiguous.confidence = MatchConfidence::Ambiguous;
        return ambiguous;
    }
    return ToInfo(*matches.front(), confidence);
}

}  // namespace

EnduranceInfo MatchEndurance(const DeviceIdentity& identity,
                             const EnduranceDatabase& database) {
    std::vector<const EnduranceEntry*> exact;
    std::vector<const EnduranceEntry*> alias;
    for (const auto& entry : database.Entries()) {
        if (entry.interfaceType != identity.interfaceType || !CapacityMatches(identity, entry)) {
            continue;
        }
        if (ExactIdentityMatch(identity, entry.skus) || ExactIdentityMatch(identity, entry.exactModels)) {
            exact.push_back(&entry);
            continue;
        }
        if (VendorMatchesIfKnown(identity, entry) && ExactIdentityMatch(identity, entry.aliases)) {
            alias.push_back(&entry);
        }
    }

    if (!exact.empty()) return ResolveUnique(exact, MatchConfidence::ExactModel);
    if (!alias.empty()) return ResolveUnique(alias, MatchConfidence::ModelAlias);
    // Family+capacity matching is deliberately disabled until each family record
    // can carry an explicit, curated discriminator. A substring-only family match
    // could silently confuse similarly named products, which is worse than Unknown.
    return {};
}

}  // namespace ssdw
