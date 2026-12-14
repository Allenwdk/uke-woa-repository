/* SPDX-License-Identifier: MIT */
/*
 * Portable Focus Pen auto-pair policy core (no WinRT, no OS calls).
 *
 * The WinRT executable feeds BLE advertisements, charger/presence events and
 * pairing/HID results into AutoPairCore; the core decides whether a
 * sighting belongs to the Xiaomi Focus Pen and which operation is due.
 * Everything here is synchronous and clock-injected so the host test can drive
 * the full state machine deterministically.
 *
 * Identity evidence (2026-11-30 hardening):
 *   - A local-name match ("Xiaomi Focus Pen", ASCII case-insensitive,
 *     whitespace-normalized) is accepted only together with advertised HID
 *     (0x1812) or battery (0x180F) service UUIDs, or Xiaomi manufacturer data.
 *     Name-only matching requires the explicit allowNameOnlyMatch policy
 *     (test harness only).
 *   - A configured-address match is accepted with the same service evidence,
 *     when Windows resolved that BLE address directly (device-resolve poll),
 *     or with the explicit allowAddressOnlyMatch policy.
 *   - A trusted charger attach event (PEN_HALL3/4 + PEN_MAC from uke_battery,
 *     HANDOVER-PEN-2026-11-30 section 6) is the strongest evidence and is
 *     accepted for the configured address without radio evidence.
 * Anything else is ignored and can never reach a pair attempt.
 *
 * Success is not "IsPaired": after PairAsync the bond must report at least
 * unauthenticated encryption and the expected HID collection (VID 0022 /
 * PID 4D80, usage page 0x07 / usage 0x57) must enumerate.  Existing and new OS bonds
 * are retained independently of verification.
 */
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace ukepen {
namespace autopair {

inline constexpr char kDefaultPenName[] = "Xiaomi Focus Pen";
inline constexpr char kDefaultPenProName[] = "Xiaomi Focus Pen Pro";
inline constexpr char kDefaultPenAddress[] = "";

inline constexpr std::uint16_t kHidServiceShortId = 0x1812;
inline constexpr std::uint16_t kBatteryServiceShortId = 0x180F;
/* Xiaomi Focus Pen Pro (P81c) primary BLE advertising service UUID (0xFEF5). */
inline constexpr std::uint16_t kXiaomiPenServiceShortId = 0xFEF5;
/* Xiaomi Inc. Bluetooth SIG company identifier (MiBeacon). */
inline constexpr std::uint16_t kXiaomiCompanyId = 0x02E0;

/* Strict 48-bit BLE address parser.  Accepts "70:61:EE:DD:50:32",
 * "70-61-ee-dd-50-32" and "7061EEDD5032"; rejects malformed input. */
bool ParseBluetoothAddress(std::string_view text, std::uint64_t* address);
std::string FormatBluetoothAddress(std::uint64_t address);

/* Trim ASCII whitespace/NULs and collapse internal whitespace runs. */
std::string NormalizeName(std::string_view name);
bool EqualsCaseInsensitiveAscii(std::string_view lhs, std::string_view rhs);

struct ChargerPenState {
    bool available{false};
    bool attachKnown{false};
    bool attached{false};
    bool macValid{false};
    std::uint64_t mac{0};
    bool hall3Known{false};
    bool hall4Known{false};
    std::uint32_t hall3{0};
    std::uint32_t hall4{0};
    bool chargeConnectKnown{false};
    std::uint32_t chargeConnect{0};
    bool socKnown{false};
    std::uint32_t soc{0};

    bool HasDockIdentity() const {
        return available && attachKnown && attached && hall3Known && hall4Known &&
               hall3 == 0 && hall4 == 1 && macValid && mac != 0 &&
               (!chargeConnectKnown || chargeConnect != 0);
    }

    bool MatchesDock(std::uint64_t target) const {
        return HasDockIdentity() && mac == target;
    }
};

struct PenIdentity {
    std::string name{kDefaultPenName};
    std::string secondaryName{kDefaultPenProName};
    std::uint64_t address{0};
    /* Explicit test-harness escape hatches; both default to off. */
    bool allowNameOnlyMatch{false};
    bool allowAddressOnlyMatch{false};
};

enum class MatchKind : std::uint8_t {
    None = 0,
    Name,                /* verified name + service/manufacturer evidence */
    Address,             /* configured address + service evidence */
    NameRotatedAddress,  /* verified name + evidence, different address */
    NameOnly,            /* name without evidence (allowNameOnlyMatch) */
    AddressResolved,     /* configured address resolved by Windows */
    AddressOnly,         /* address without evidence (allowAddressOnlyMatch) */
    AttachAddress,       /* trusted charger hall + PEN_MAC for configured MAC */
    NameUnverified,      /* name seen but rejected: no corroborating evidence */
    AddressUnverified    /* address seen but rejected: no evidence */
};

struct Advertisement {
    std::uint64_t address{0};
    std::string localName;
    std::int16_t rssi{0};
    std::int64_t timestampMs{0};
    bool hasHidService{false};             /* 0x1812 advertised */
    bool hasBatteryService{false};         /* 0x180F advertised */
    bool hasXiaomiPenService{false};       /* 0xFEF5 P81c service advertised */
    bool hasXiaomiManufacturerData{false}; /* company id 0x02E0 present */
    bool fromDeviceResolve{false};         /* resolved by Windows via address */
    bool trustedAttach{false};             /* charger PEN_MAC/HALL attestation */
};

struct MatchResult {
    MatchKind kind{MatchKind::None};
    bool acceptable{false};
    bool rotated{false};
};

MatchResult MatchAdvertisement(const PenIdentity& identity,
                               const Advertisement& ad);

/* A dock event or an address lookup can find a pen without an advertisement. */
struct Presence {
    std::uint64_t address{0};
    std::int64_t timestampMs{0};
    bool addressResolved{true};  /* Windows resolved the configured BLE address */
    bool trustedAttach{false};   /* charger hall + PEN_MAC confirmed this MAC */
    bool attachReported{false};  /* a charger pen source reported state */
    bool attached{false};        /* charger says the pen is docked/charging */
    std::uint32_t reserved{0};
};

MatchResult MatchPresence(const PenIdentity& identity, const Presence& presence);

enum class Action : std::uint8_t {
    None = 0,
    ProbePairingState,  /* read IsPaired, then report OnPairingState() */
    Pair,               /* call PairAsync now */
    VerifyHid,          /* wait for the expected HID child, then OnHidVerification */
};


enum class Phase : std::uint8_t {
    Idle = 0,
    Probing,
    Pairing,
    Verifying,
    WaitingRetry,
    Paired,
    Exhausted
};

struct RetryPolicy {
    std::uint32_t maxAttempts{5};
    std::uint32_t initialDelayMs{1000};
    std::uint32_t maxDelayMs{30000};
    std::uint32_t cooldownMs{60000};
};

struct CoreConfig {
    PenIdentity identity{};
    RetryPolicy retry{};
    std::uint32_t dedupeWindowMs{1500};
    std::uint32_t probeTimeoutMs{15000};
    std::uint32_t pairedRecheckMs{300000};
    std::uint32_t verifyTimeoutMs{15000};
    std::uint32_t unusableRecheckMs{60000};
};

struct Decision {
    std::int64_t retryDueInMs{0};
    std::uint32_t attempt{0};
    Action action{Action::None};
    MatchKind match{MatchKind::None};
    bool firstSighting{false};
    bool rotatedAddress{false};
    bool accepted{false};
    bool degraded{false};  /* paired, awaiting security or HID qualification */
    std::uint16_t reserved{0};
};

struct Counters {
    std::uint64_t advertisements{0};
    std::uint64_t presenceEvents{0};
    std::uint64_t ignored{0};
    std::uint64_t rejectedEvidence{0};
    std::uint64_t matched{0};
    std::uint64_t rotated{0};
    std::uint64_t probes{0};
    std::uint64_t probeFailures{0};
    std::uint64_t pairRequests{0};
    std::uint64_t pairBonds{0};
    std::uint64_t pairSuccesses{0};  /* bond + HID child verified */
    std::uint64_t alreadyPaired{0};
    std::uint64_t pairFailures{0};
    std::uint64_t protectionFailures{0};
    std::uint64_t hidVerifications{0};
    std::uint64_t hidVerificationFailures{0};
    std::uint64_t unusablePairedChecks{0};
    std::uint64_t exhaustions{0};
};

class AutoPairCore {
public:
    AutoPairCore();
    explicit AutoPairCore(CoreConfig config);

    Decision OnAdvertisement(const Advertisement& ad);
    Decision OnPresence(const Presence& presence);
    Decision OnPairingState(bool alreadyPaired, std::int64_t nowMs, bool protectionSufficient = false);
    Decision OnProbeFailed(std::int64_t nowMs);
    Decision OnPairResult(bool paired, bool protectionSufficient,
                          std::int64_t nowMs);
    Decision OnHidVerification(bool found, std::int64_t nowMs);
    /* Safety valve: the scheduled operation was not started (for example the
     * single in-flight slot was busy).  Rolls the state machine back instead
     * of leaving it wedged in an operation phase with no operation. */
    Decision OnActionDropped(std::int64_t nowMs);
    bool SetTargetAddress(std::uint64_t newAddress);
    void Reset();

    // Check before starting WinRT resolution as well as when it completes.
    bool WaitingForRecheck(std::int64_t nowMs) const {
        return phase_ == Phase::Paired && nowMs < nextActionAtMs_;
    }
    Phase phase() const { return phase_; }
    std::uint32_t attempts() const { return attempts_; }
    std::int64_t nextRetryAtMs() const { return nextActionAtMs_; }
    std::uint32_t unusableChecks() const { return unusablePairedChecks_; }
    const Counters& counters() const { return counters_; }
    const CoreConfig& config() const { return config_; }

    std::uint32_t BackoffDelayMs(std::uint32_t failedAttempts) const;

private:
    Decision HandleMatch(const MatchResult& match, std::int64_t nowMs);
    Decision BeginProbe(std::int64_t nowMs, bool firstSighting,
                        MatchKind match, bool rotated);
    Decision BeginPair(std::int64_t nowMs);
    Decision BeginVerify(std::int64_t nowMs, bool afterPair);
    Decision SchedulePairRetry(std::int64_t nowMs);

    CoreConfig config_{};
    Phase phase_{Phase::Idle};
    std::uint32_t attempts_{0};
    std::int64_t nextActionAtMs_{0};
    std::int64_t probeStartedAtMs_{0};
    std::int64_t earliestProbeAtMs_{0};
    std::int64_t verifyStartedAtMs_{0};
    bool probeFromPaired_{false};
    bool verifyAfterPair_{false};
    bool protectionSufficient_{false};
    std::uint32_t unusablePairedChecks_{0};
    Counters counters_{};
};

}  // namespace autopair
}  // namespace ukepen
