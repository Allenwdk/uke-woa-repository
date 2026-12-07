/* SPDX-License-Identifier: MIT */
#include "autopair_core.h"

#include <cstdio>
#include <utility>

namespace ukepen {
namespace autopair {
namespace {

int HexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

char LowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool IsAsciiSpace(unsigned char c) {
    return c == 0 || c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
           c == '\v' || c == '\f';
}

CoreConfig MakeDefaultConfig() {
    CoreConfig config;
    if (!ParseBluetoothAddress(kDefaultPenAddress, &config.identity.address)) {
        config.identity.address = 0;
    }
    return config;
}

bool HasServiceEvidence(const Advertisement& ad) {
    return ad.hasHidService || ad.hasBatteryService ||
           ad.hasXiaomiPenService || ad.hasXiaomiManufacturerData;
}

}  // namespace

bool ParseBluetoothAddress(std::string_view text, std::uint64_t* address) {
    if (address == nullptr) return false;

    std::uint64_t value = 0;
    int digits = 0;
    char separator = 0;
    bool lastWasSeparator = false;

    for (char c : text) {
        if (c == ':' || c == '-') {
            /* Separators are allowed only between complete octets, only one
             * at a time and never a mixed style: no leading, trailing or
             * doubled separators. */
            if (digits == 0 || (digits & 1) != 0 || digits >= 12) return false;
            if (lastWasSeparator) return false;
            if (separator != 0 && separator != c) return false;
            separator = c;
            lastWasSeparator = true;
            continue;
        }
        const int nibble = HexNibble(c);
        if (nibble < 0 || digits >= 12) return false;
        value = (value << 4) | static_cast<std::uint64_t>(nibble);
        ++digits;
        lastWasSeparator = false;
    }

    if (digits != 12) return false;
    *address = value;
    return true;
}

std::string FormatBluetoothAddress(std::uint64_t address) {
    char text[18];
    std::snprintf(text, sizeof(text), "%02X:%02X:%02X:%02X:%02X:%02X",
                  static_cast<unsigned>((address >> 40) & 0xFFu),
                  static_cast<unsigned>((address >> 32) & 0xFFu),
                  static_cast<unsigned>((address >> 24) & 0xFFu),
                  static_cast<unsigned>((address >> 16) & 0xFFu),
                  static_cast<unsigned>((address >> 8) & 0xFFu),
                  static_cast<unsigned>(address & 0xFFu));
    return std::string(text);
}

std::string NormalizeName(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    bool pendingSpace = false;
    for (const char raw : name) {
        const auto c = static_cast<unsigned char>(raw);
        if (IsAsciiSpace(c)) {
            if (!out.empty()) pendingSpace = true;
            continue;
        }
        if (pendingSpace) {
            out.push_back(' ');
            pendingSpace = false;
        }
        out.push_back(static_cast<char>(c));
    }
    return out;
}

bool EqualsCaseInsensitiveAscii(std::string_view lhs, std::string_view rhs) {
    if (lhs.size() != rhs.size()) return false;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (LowerAscii(lhs[i]) != LowerAscii(rhs[i])) return false;
    }
    return true;
}

MatchResult MatchAdvertisement(const PenIdentity& identity,
                               const Advertisement& ad) {
    MatchResult result;

    /* 00:00:00:00:00:00 is not a usable BLE identity; never act on it even
     * if the name looks right, because it cannot be resolved or paired. */
    if (ad.address == 0) return result;

    const std::string adName = NormalizeName(ad.localName);
    const std::string penName = NormalizeName(identity.name);
    const std::string penProName = NormalizeName(identity.secondaryName);
    const bool primaryMatch =
        !penName.empty() && EqualsCaseInsensitiveAscii(adName, penName);
    const bool secondaryMatch =
        !penProName.empty() && EqualsCaseInsensitiveAscii(adName, penProName);
    const bool nameMatches = primaryMatch || secondaryMatch;
    const bool addressMatches =
        identity.address != 0 && ad.address == identity.address;
    const bool evidence = HasServiceEvidence(ad);

    /* Charger hall + PEN_MAC is the trusted attach source: it is accepted for
     * the configured address without relying on advertisement content. */
    if (ad.trustedAttach) {
        if (addressMatches) {
            result.acceptable = true;
            result.kind = MatchKind::AttachAddress;
        } else {
            result.kind = MatchKind::AddressUnverified;
        }
        return result;
    }

    if (nameMatches) {
        if (evidence) {
            result.acceptable = true;
            if (identity.address == 0 || ad.address == identity.address) {
                result.kind = MatchKind::Name;
            } else {
                /* The pen rotated its LE address but still advertises its
                 * verified name: accept and let the WinRT layer pair the
                 * current address. */
                result.kind = MatchKind::NameRotatedAddress;
                result.rotated = true;
            }
        } else if (identity.allowNameOnlyMatch) {
            result.acceptable = true;
            result.kind = MatchKind::NameOnly;
        } else {
            /* A bare spoofable name is not identity. */
            result.kind = MatchKind::NameUnverified;
        }
        return result;
    }

    if (addressMatches) {
        if (evidence) {
            result.acceptable = true;
            result.kind = MatchKind::Address;
        } else if (ad.fromDeviceResolve) {
            /* Windows resolved the configured address directly; the poll is a
             * presence trigger rather than advertisement content. */
            result.acceptable = true;
            result.kind = MatchKind::AddressResolved;
        } else if (identity.allowAddressOnlyMatch) {
            result.acceptable = true;
            result.kind = MatchKind::AddressOnly;
        } else {
            result.kind = MatchKind::AddressUnverified;
        }
        return result;
    }

    return result;
}

MatchResult MatchPresence(const PenIdentity& identity,
                          const Presence& presence) {
    MatchResult result;

    if (presence.address == 0 || identity.address == 0 ||
        presence.address != identity.address) {
        return result;
    }

    if (presence.trustedAttach) {
        result.acceptable = true;
        result.kind = MatchKind::AttachAddress;
        return result;
    }

    /* With a charger pen source present, only an attached pen may trigger a
     * pairing probe.  This is the hall gate from HANDOVER section 6. */
    if (presence.attachReported && !presence.attached) {
        return result;
    }

    if (presence.addressResolved) {
        result.acceptable = true;
        result.kind = MatchKind::AddressResolved;
    }
    return result;
}

AutoPairCore::AutoPairCore() : AutoPairCore(MakeDefaultConfig()) {}

AutoPairCore::AutoPairCore(CoreConfig config)
    : config_(std::move(config)) {
    /* Sanitize policy so a zero/odd configuration cannot wedge the machine. */
    if (config_.retry.maxAttempts == 0) config_.retry.maxAttempts = 1;
    if (config_.retry.initialDelayMs == 0) config_.retry.initialDelayMs = 1;
    if (config_.retry.maxDelayMs < config_.retry.initialDelayMs) {
        config_.retry.maxDelayMs = config_.retry.initialDelayMs;
    }
    if (config_.dedupeWindowMs == 0) config_.dedupeWindowMs = 1;
    if (config_.probeTimeoutMs == 0) config_.probeTimeoutMs = 1;
    if (config_.pairedRecheckMs == 0) config_.pairedRecheckMs = 1;
    if (config_.verifyTimeoutMs == 0) config_.verifyTimeoutMs = 1;
    if (config_.unusableRecheckMs == 0) config_.unusableRecheckMs = 1;
}

std::uint32_t AutoPairCore::BackoffDelayMs(
    std::uint32_t failedAttempts) const {
    if (failedAttempts == 0) failedAttempts = 1;
    const std::uint32_t shift =
        (failedAttempts > 32) ? 31 : failedAttempts - 1;
    std::uint64_t delay =
        static_cast<std::uint64_t>(config_.retry.initialDelayMs) << shift;
    if (delay > config_.retry.maxDelayMs) {
        delay = config_.retry.maxDelayMs;
    }
    return static_cast<std::uint32_t>(delay);
}

Decision AutoPairCore::BeginProbe(std::int64_t nowMs, bool firstSighting,
                                  MatchKind match, bool rotated) {
    /* A probe started while already paired (or while re-probing after a
     * paired recheck timed out) is a recheck: "already paired" must not be
     * counted twice. */
    probeFromPaired_ = (phase_ == Phase::Paired) ||
                       (phase_ == Phase::Probing && probeFromPaired_);
    phase_ = Phase::Probing;
    probeStartedAtMs_ = nowMs;
    ++counters_.probes;

    Decision decision;
    decision.action = Action::ProbePairingState;
    decision.match = match;
    decision.attempt = attempts_ + 1;
    decision.firstSighting = firstSighting;
    decision.rotatedAddress = rotated;
    decision.accepted = true;
    return decision;
}

Decision AutoPairCore::BeginPair(std::int64_t /*nowMs*/) {
    phase_ = Phase::Pairing;
    ++attempts_;
    ++counters_.pairRequests;

    Decision decision;
    decision.action = Action::Pair;
    decision.attempt = attempts_;
    decision.accepted = true;
    return decision;
}

Decision AutoPairCore::BeginVerify(std::int64_t nowMs, bool afterPair) {
    phase_ = Phase::Verifying;
    verifyStartedAtMs_ = nowMs;
    verifyAfterPair_ = afterPair;

    Decision decision;
    decision.action = Action::VerifyHid;
    decision.attempt = attempts_;
    decision.accepted = true;
    return decision;
}

Decision AutoPairCore::SchedulePairRetry(std::int64_t nowMs) {
    Decision decision;
    if (attempts_ >= config_.retry.maxAttempts) {
        phase_ = Phase::Exhausted;
        nextActionAtMs_ =
            nowMs + static_cast<std::int64_t>(config_.retry.cooldownMs);
        ++counters_.exhaustions;
        return decision;
    }

    phase_ = Phase::WaitingRetry;
    nextActionAtMs_ =
        nowMs + static_cast<std::int64_t>(BackoffDelayMs(attempts_));
    return decision;
}

Decision AutoPairCore::HandleMatch(const MatchResult& match,
                                   std::int64_t nowMs) {
    Decision idle;
    idle.match = match.kind;
    idle.accepted = match.acceptable;
    idle.rotatedAddress = match.rotated;

    if (!match.acceptable) {
        ++counters_.ignored;
        if (match.kind != MatchKind::None) ++counters_.rejectedEvidence;
        return idle;
    }

    ++counters_.matched;
    if (match.rotated) ++counters_.rotated;

    switch (phase_) {
    case Phase::Idle:
        if (nowMs < earliestProbeAtMs_) return idle;
        return BeginProbe(nowMs, true, match.kind, match.rotated);

    case Phase::Probing:
        if (nowMs - probeStartedAtMs_ >=
            static_cast<std::int64_t>(config_.probeTimeoutMs)) {
            /* The pairing-state probe never came back (device vanished or the
             * API hung); probe again from the same sighting. */
            return BeginProbe(nowMs, false, match.kind, match.rotated);
        }
        return idle;

    case Phase::Pairing:
        /* A pairing operation is in flight; ignore duplicates. */
        return idle;

    case Phase::Verifying:
        /* Verification is a host operation bounded by its own watchdog; a
         * sighting must never race that operation. */
        return idle;


    case Phase::WaitingRetry:
        if (nowMs >= nextActionAtMs_) {
            Decision decision = BeginPair(nowMs);
            decision.match = match.kind;
            decision.rotatedAddress = match.rotated;
            return decision;
        }
        idle.retryDueInMs = nextActionAtMs_ - nowMs;
        return idle;

    case Phase::Paired:
        if (nowMs >= nextActionAtMs_) {
            return BeginProbe(nowMs, false, match.kind, match.rotated);
        }
        return idle;

    case Phase::Exhausted:
        if (nowMs >= nextActionAtMs_) {
            /* Cooldown elapsed: a fresh bounded episode starts. */
            attempts_ = 0;
            return BeginProbe(nowMs, true, match.kind, match.rotated);
        }
        idle.retryDueInMs = nextActionAtMs_ - nowMs;
        return idle;
    }

    return idle;
}

Decision AutoPairCore::OnAdvertisement(const Advertisement& ad) {
    ++counters_.advertisements;
    return HandleMatch(MatchAdvertisement(config_.identity, ad),
                       ad.timestampMs);
}

Decision AutoPairCore::OnPresence(const Presence& presence) {
    ++counters_.presenceEvents;
    return HandleMatch(MatchPresence(config_.identity, presence),
                       presence.timestampMs);
}

Decision AutoPairCore::OnPairingState(bool alreadyPaired,
                                      std::int64_t nowMs, bool protectionSufficient) {
    Decision decision;
    if (phase_ != Phase::Probing && phase_ != Phase::Paired) {
        /* Stale probe result: a pair attempt already started or the state was
         * reset.  Ignore it rather than starting an unexpected pair. */
        return decision;
    }
    if (phase_ == Phase::Paired && !probeFromPaired_) {
        /* Duplicate delivery of a probe result that already completed. */
        return decision;
    }

    if (alreadyPaired) {
        protectionSufficient_ = protectionSufficient;
        const bool recheck = probeFromPaired_;
        probeFromPaired_ = false;
        if (!recheck) ++counters_.alreadyPaired;
        /* IsPaired alone is not success: require the HID child to enumerate. */
        return BeginVerify(nowMs, false);
    }

    /* Not paired (or unpaired since the last check): pair immediately. */
    if (probeFromPaired_) attempts_ = 0;
    probeFromPaired_ = false;
    return BeginPair(nowMs);
}

Decision AutoPairCore::OnProbeFailed(std::int64_t nowMs) {
    Decision decision;
    if (phase_ != Phase::Probing) return decision;

    ++counters_.probeFailures;
    phase_ = Phase::Idle;
    probeFromPaired_ = false;
    earliestProbeAtMs_ =
        nowMs + static_cast<std::int64_t>(config_.dedupeWindowMs);
    return decision;
}

Decision AutoPairCore::OnPairResult(bool paired, bool protectionSufficient,
                                    std::int64_t nowMs) {
    Decision decision;
    if (phase_ != Phase::Pairing) return decision;

    if (!paired) {
        ++counters_.pairFailures;
        return SchedulePairRetry(nowMs);
    }

    ++counters_.pairBonds;
    protectionSufficient_ = protectionSufficient;
    if (!protectionSufficient_) ++counters_.protectionFailures;
    return BeginVerify(nowMs, true);
}

Decision AutoPairCore::OnHidVerification(bool found, std::int64_t nowMs) {
    Decision decision;
    if (phase_ != Phase::Verifying) return decision;
    ++counters_.hidVerifications;
    if (!found) ++counters_.hidVerificationFailures;
    decision.degraded = !found || !protectionSufficient_;
    if (decision.degraded) {
        ++unusablePairedChecks_;
        ++counters_.unusablePairedChecks;
    } else {
        if (verifyAfterPair_) ++counters_.pairSuccesses;
        unusablePairedChecks_ = 0;
    }
    verifyAfterPair_ = false;
    attempts_ = 0;
    phase_ = Phase::Paired;
    nextActionAtMs_ = nowMs + static_cast<std::int64_t>(
        decision.degraded ? config_.unusableRecheckMs : config_.pairedRecheckMs);
    return decision;
}

Decision AutoPairCore::OnActionDropped(std::int64_t nowMs) {
    Decision decision;

    switch (phase_) {
    case Phase::Probing:
        /* The probe never started; do not leave the core waiting for a result
         * that can never arrive. */
        if (counters_.probes > 0) --counters_.probes;
        phase_ = Phase::Idle;
        probeFromPaired_ = false;
        earliestProbeAtMs_ =
            nowMs + static_cast<std::int64_t>(config_.dedupeWindowMs);
        break;

    case Phase::Pairing:
        /* Roll the never-started attempt back so it does not consume the
         * bounded episode, and let a later sighting retry. */
        if (attempts_ > 0) --attempts_;
        if (counters_.pairRequests > 0) --counters_.pairRequests;
        phase_ = Phase::WaitingRetry;
        nextActionAtMs_ =
            nowMs + static_cast<std::int64_t>(BackoffDelayMs(attempts_));
        break;

    case Phase::Verifying:
        verifyAfterPair_ = false;
        phase_ = Phase::Paired;
        nextActionAtMs_ = nowMs + static_cast<std::int64_t>(config_.unusableRecheckMs);
        break;


    default:
        break;
    }

    return decision;
}

bool AutoPairCore::SetTargetAddress(std::uint64_t newAddress) {
    if (newAddress == 0 || newAddress == config_.identity.address) {
        return false;
    }
    config_.identity.address = newAddress;
    Reset();
    return true;
}

void AutoPairCore::Reset() {
    phase_ = Phase::Idle;
    attempts_ = 0;
    nextActionAtMs_ = 0;
    probeStartedAtMs_ = 0;
    earliestProbeAtMs_ = 0;
    verifyStartedAtMs_ = 0;
    probeFromPaired_ = false;
    verifyAfterPair_ = false;
    unusablePairedChecks_ = 0;
    /* Counters intentionally survive a reset so a long-running log keeps its
     * totals. */
}

}  // namespace autopair
}  // namespace ukepen
