/* SPDX-License-Identifier: MIT */
/*
 * UkePenAutoPair.exe - resident BLE auto-pair helper for the Xiaomi Focus Pen
 * (Xiaomi Pad 7 / "uke", Windows on ARM).
 *
 * Pairing is automatic and is driven by three sighting sources:
 *   1. a charger attach/presence source (PEN_HALL3/4 + PEN_MAC published by
 *      uke_battery under its service Parameters key, see README);
 *   2. a periodic device poll and a device watcher for the configured BLE
 *      address (BluetoothLEDevice.FromBluetoothAddressAsync and
 *      DeviceInformation.FindAllAsync), so a docked pen that is not actively
 *      advertising is still found;
 *   3. active BLE advertisements, kept as a fast path only.
 *
 * Identity policy (2026-11-30 hardening): a local-name match or an
 * advertisement address match must also carry advertised HID (0x1812) /
 * battery (0x180F) service UUIDs or Xiaomi manufacturer data.  A bare name or
 * bare advertisement address is rejected unless the explicit
 * --allow-name-only / --allow-address-only test-harness flags are given.  A
 * direct Windows device resolve for the configured address and a trusted
 * charger PEN_MAC/hall attach are accepted.  When the charger source is
 * available, pairing is only allowed while the pen is attached and the
 * charger-reported MAC matches the configured address.
 *
 * For a matching, unpaired pen the helper calls
 *   DeviceInformation.Pairing.Custom.PairAsync(
 *       DevicePairingKinds.ConfirmOnly, DevicePairingProtectionLevel.Encryption)
 * and answers a ConfirmOnly ceremony with Accept().  The Android capture shows
 * LE legacy pairing with PairingAlgorithm NONE and no MITM/PIN, i.e.
 * unauthenticated Encryption, so no PIN is requested and none is ever guessed.
 * After PairAsync the result must report ProtectionLevelUsed() at least
 * Encryption for security qualification. The helper retains every OS bond.
 *
 * PairAsync success is not final success either: the expected HID collection
 * (VID 0022 / PID 4D80 or 5081, usage page 0x07 / usage 0x57) must enumerate within a
 * bounded verification window.  A fresh bond that fails verification is
 * retained, with protection and native HID qualification reported separately.
 *
 * Log: UkePenAutoPair.log (timestamped, one line per event).
 * No UI, no tray icon.
 *
 * TEST HARNESS: this executable pairs a physical device.  Do not run it on a
 * tablet that is not explicitly cleared for a supervised hardware test.
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _WIN32_WINNT 0x0A00

#include <windows.h>
#include <appmodel.h>

#if defined(_MSC_VER) && !defined(UKE_CONSOLE_BUILD)
#pragma comment(linker, "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup")
#endif
#include <cfgmgr32.h>
#include <setupapi.h>
#include <hidsdi.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Devices.HumanInterfaceDevice.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "autopair_core.h"
#include "../../bridge/uke_bridge_core.h"

using namespace ukepen::autopair;
using winrt::Windows::Devices::Bluetooth::BluetoothAddressType;
using winrt::Windows::Devices::Bluetooth::BluetoothLEDevice;
using winrt::Windows::Devices::Bluetooth::BluetoothUuidHelper;
using winrt::Windows::Devices::Bluetooth::Advertisement::
    BluetoothLEAdvertisementReceivedEventArgs;
using winrt::Windows::Devices::Bluetooth::Advertisement::
    BluetoothLEAdvertisementWatcher;
using winrt::Windows::Devices::Bluetooth::Advertisement::
    BluetoothLEAdvertisementWatcherStatus;
using winrt::Windows::Devices::Bluetooth::Advertisement::
    BluetoothLEAdvertisementWatcherStoppedEventArgs;
using winrt::Windows::Devices::Bluetooth::Advertisement::
    BluetoothLEScanningMode;
using winrt::Windows::Devices::Enumeration::DeviceInformation;
using winrt::Windows::Devices::Enumeration::DeviceInformationCustomPairing;
using winrt::Windows::Devices::Enumeration::DeviceInformationUpdate;
using winrt::Windows::Devices::Enumeration::DevicePairingKinds;
using winrt::Windows::Devices::Enumeration::DevicePairingProtectionLevel;
using winrt::Windows::Devices::Enumeration::DevicePairingRequestedEventArgs;
using winrt::Windows::Devices::Enumeration::DevicePairingResultStatus;
using winrt::Windows::Devices::Enumeration::DeviceWatcher;
using winrt::Windows::Devices::HumanInterfaceDevice::HidDevice;

namespace {

constexpr char kVersion[] = "1.2.5";
constexpr wchar_t kDefaultLogPath[] =
    L"UkePenAutoPair.log";
constexpr std::uint32_t kPairTimeoutMs = 45000;
constexpr std::uint32_t kProbeTimeoutMs = 30000;
constexpr std::uint32_t kOperationCancelGraceMs = 5000;
constexpr std::uint32_t kVerifyTimeoutMs = 15000;
constexpr std::uint32_t kVerifyPollMs = 500;
constexpr std::uint32_t kChargerRefreshMs = 5000;

HANDLE g_stopEvent = nullptr;

#if defined(_M_ARM64)
constexpr const char* kArchitecture = "arm64";
#elif defined(_M_X64)
constexpr const char* kArchitecture = "x64";
#else
constexpr const char* kArchitecture = "unknown";
#endif

struct Options {
    bool dryRun = false;
    bool once = false;
    bool help = false;
    bool allowNameOnly = false;
    bool allowAddressOnly = false;
    bool requireAttach = false;
    bool explicitAddress = false;
    bool probeAddressTest = false;
    std::uint32_t durationSeconds = 0;
    std::uint32_t pollSeconds = 10;
    std::string name = kDefaultPenName;
    std::string addressText = kDefaultPenAddress;
    std::uint64_t address = 0;
    std::wstring logPath = kDefaultLogPath;
};

void PrintUsage() {
    std::printf(
        "UkePenAutoPair %s (%s) - Focus Pen BLE auto-pair helper (TEST "
        "HARNESS)\n\n"
        "Usage: UkePenAutoPair.exe [options]\n\n"
        "  --dry-run             Watch and log only; never pair or unpair\n"
        "  --once                Exit after the first pairing/verify outcome\n"
        "  --duration <sec>      Exit after N seconds (0 or omitted = run on)\n"
        "  --poll-seconds <sec>  Presence poll interval (default 10, 0 = off)\n"
        "  --address <addr>      Pen BLE address (default %s)\n"
        "  --name <name>         Pen local name (default \"%s\")\n"
        "  --log <path>          Log file (default %ls)\n"
        "  --allow-name-only     TEST ONLY: accept name without service UUIDs\n"
        "  --allow-address-only  TEST ONLY: accept address without evidence\n"
        "  --require-attach      Require charger hall/PEN_MAC attach evidence\n"
        "  --probe-address-test  Test one --address read by the PMIC probe. Requires --once\n"
        "  --help                Show this help\n\n"
        "Runs until Ctrl+C, --once, or --duration.  No UI and no tray icon.\n",
        kVersion, kArchitecture,
        (kDefaultPenAddress[0] != '\0') ? kDefaultPenAddress : "auto-from-dock",
        kDefaultPenName,
        kDefaultLogPath);
}

bool ParseUnsigned(const char* text, std::uint32_t* value) {
    if (text == nullptr || *text == '\0') return false;
    char* end = nullptr;
    const unsigned long parsed = std::strtoul(text, &end, 10);
    if (end == text || *end != '\0' || parsed > 86400UL) return false;
    *value = static_cast<std::uint32_t>(parsed);
    return true;
}

bool ParseOptions(int argc, char** argv, Options* options) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            options->help = true;
        } else if (arg == "--dry-run") {
            options->dryRun = true;
        } else if (arg == "--once") {
            options->once = true;
        } else if (arg == "--allow-name-only") {
            options->allowNameOnly = true;
        } else if (arg == "--allow-address-only") {
            options->allowAddressOnly = true;
        } else if (arg == "--repair") {
            std::fprintf(stderr, "--repair is retired; existing bonds are preserved\n");
            return false;
        } else if (arg == "--require-attach") {
            options->requireAttach = true;
        } else if (arg == "--probe-address-test") {
            options->probeAddressTest = true;
        } else if (arg == "--duration") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "invalid --duration\n");
                return false;
            }
            ++i;
            if (!ParseUnsigned(argv[i], &options->durationSeconds)) {
                std::fprintf(stderr, "invalid --duration\n");
                return false;
            }
        } else if (arg == "--poll-seconds") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "invalid --poll-seconds\n");
                return false;
            }
            ++i;
            if (!ParseUnsigned(argv[i], &options->pollSeconds)) {
                std::fprintf(stderr, "invalid --poll-seconds\n");
                return false;
            }
        } else if (arg == "--address") {
            options->explicitAddress = true;
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing --address value\n");
                return false;
            }
            options->addressText = argv[++i];
        } else if (arg == "--name") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing --name value\n");
                return false;
            }
            options->name = argv[++i];
        } else if (arg == "--log") {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "missing --log value\n");
                return false;
            }
            const char* path = argv[++i];
            options->logPath.assign(path, path + ::strnlen(path, 4096));
        } else {
            std::fprintf(stderr, "unknown option: %s\n", arg.c_str());
            return false;
        }
    }
    return true;
}

std::int64_t NowMs() {
    using clock = std::chrono::steady_clock;
    static const clock::time_point start = clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               clock::now() - start)
        .count();
}

std::string UtcTimestamp() {
    FILETIME fileTime;
    GetSystemTimePreciseAsFileTime(&fileTime);
    ULARGE_INTEGER ticks;
    ticks.LowPart = fileTime.dwLowDateTime;
    ticks.HighPart = fileTime.dwHighDateTime;

    SYSTEMTIME st{};
    if (!FileTimeToSystemTime(&fileTime, &st)) {
        GetSystemTime(&st);
    }
    const unsigned milliseconds =
        static_cast<unsigned>((ticks.QuadPart / 10000ULL) % 1000ULL);

    char text[40];
    std::snprintf(text, sizeof(text),
                  "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                  static_cast<unsigned>(st.wYear),
                  static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay),
                  static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute),
                  static_cast<unsigned>(st.wSecond), milliseconds);
    return std::string(text);
}

std::string SanitizeLogText(std::string text) {
    for (char& ch : text) {
        if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
        else if (static_cast<unsigned char>(ch) < 0x20) ch = '?';
    }
    if (text.size() > 2000) text.resize(2000);
    return text;
}

std::string Quote(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\') {
            out.push_back('\\');
            out.push_back(ch);
        } else if (c < 0x20) {
            out.push_back('?');
        } else {
            out.push_back(ch);
        }
    }
    out.push_back('"');
    return out;
}

std::string NarrowUtf8(const std::wstring& text) {
    if (text.empty()) return std::string();
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                                         static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    if (size <= 0) return std::string();
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
                        static_cast<int>(text.size()), out.data(), size,
                        nullptr, nullptr);
    return out;
}

class Logger {
public:
    bool Open(const std::wstring& path) {
        std::error_code error;
        const std::filesystem::path filePath(path);
        if (!filePath.parent_path().empty()) {
            std::filesystem::create_directories(filePath.parent_path(), error);
        }
        file_.open(filePath, std::ios::out | std::ios::app | std::ios::binary);
        path_ = path;
        return file_.is_open();
    }

    void Info(const std::string& message) { Write("INFO", message); }
    void Warn(const std::string& message) { Write("WARN", message); }
    void Error(const std::string& message) { Write("ERROR", message); }

    const std::wstring& path() const { return path_; }

    void Close() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (file_.is_open()) {
            file_.flush();
            file_.close();
        }
    }

private:
    void Write(const char* level, const std::string& message) {
        const std::string timestamp = UtcTimestamp();
        std::string safeLine;
        safeLine.reserve(std::min<std::size_t>(message.size(), 2000) + 48);
        safeLine += timestamp;
        safeLine.push_back(' ');
        safeLine += (level != nullptr) ? level : "INFO";
        safeLine.push_back(' ');
        std::size_t count = 0;
        for (const char ch : message) {
            if (count++ >= 2000) break;
            const auto uc = static_cast<unsigned char>(ch);
            safeLine.push_back((uc >= 0x20 && uc <= 0x7E) ? ch : ' ');
        }
        safeLine.push_back('\n');
        std::lock_guard<std::mutex> lock(mutex_);
        if (file_.is_open()) {
            file_.write(safeLine.data(), static_cast<std::streamsize>(safeLine.size()));
            file_.flush();
        }
        std::fwrite(safeLine.data(), 1, safeLine.size(), stdout);
        std::fflush(stdout);
    }

    std::mutex mutex_;
    std::ofstream file_;
    std::wstring path_;
};

/* Optional charger pen-property source.  uke_battery publishes DWORD
 * telemetry under HKLM\SYSTEM\CurrentControlSet\Services\uke_battery\
 * Parameters.  The pen extension is expected to publish (see README):
 *   PenHall3, PenHall4, PenChargeConnect, PenSoc  REG_DWORD
 *   PenMac REG_SZ (canonical "70:61:EE:DD:50:32"), or
 *   PenMacHi / PenMacLo REG_DWORD (Hi = bits 47..32, Lo = bits 31..0).
 * Values are read-only.  Until uke_battery publishes them the helper falls
 * back to the address poll/device watcher, and --require-attach hard-fails
 * pairing with a clear remediation log. */
bool ReadRegDword(HKEY key, const wchar_t* name, std::uint32_t* value) {
    DWORD type = 0;
    DWORD size = sizeof(DWORD);
    DWORD data = 0;
    if (RegQueryValueExW(key, name, nullptr, &type,
                         reinterpret_cast<LPBYTE>(&data), &size) !=
        ERROR_SUCCESS) {
        return false;
    }
    if (type != REG_DWORD || size != sizeof(DWORD)) return false;
    *value = data;
    return true;
}

bool ReadRegString(HKEY key, const wchar_t* name, std::wstring* value) {
    DWORD type = 0;
    DWORD size = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &size) !=
        ERROR_SUCCESS) {
        return false;
    }
    if (type != REG_SZ || size == 0 || size > 4096) return false;
    std::wstring buffer(size / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(key, name, nullptr, &type,
                         reinterpret_cast<LPBYTE>(buffer.data()), &size) !=
        ERROR_SUCCESS) {
        return false;
    }
    while (!buffer.empty() && buffer.back() == L'\0') buffer.pop_back();
    *value = buffer;
    return true;
}

// One complete polling round, atomically published in the battery owner's volatile subkey.
struct DockSnapshot {
    std::uint32_t version, size, valid, macLow, macHigh, soc, hall3, hall4;
    std::uint64_t sequence, interruptTime;
};
static_assert(sizeof(DockSnapshot) == 48 && offsetof(DockSnapshot, sequence) == 32);

bool ReadDockSnapshot(HKEY key, ChargerPenState* state) {
    DockSnapshot sample{};
    DWORD bytes = sizeof(sample);
    if (RegGetValueW(key, L"PenDockLive", L"PenDockSnapshot", RRF_RT_REG_BINARY,
                     nullptr, &sample, &bytes) != ERROR_SUCCESS ||
        bytes != sizeof(sample) || sample.version != 1 || sample.size != sizeof(sample) ||
        !sample.sequence || !sample.interruptTime) return false;
    ULONGLONG now = 0;
    QueryInterruptTime(&now);
    if (sample.interruptTime > now || now - sample.interruptTime > 100000000ULL) return false;
    if ((sample.valid & 3U) == 3U && sample.macHigh <= 0xffffU) {
        state->mac = (static_cast<std::uint64_t>(sample.macHigh) << 32) | sample.macLow;
        state->macValid = state->mac != 0 && (state->mac >> 24) != 0xffffff;
    }
    state->socKnown = (sample.valid & 4U) != 0 && sample.soc <= 100;
    state->soc = sample.soc;
    state->hall3Known = (sample.valid & 8U) != 0 && sample.hall3 <= 1;
    state->hall4Known = (sample.valid & 16U) != 0 && sample.hall4 <= 1;
    state->hall3 = sample.hall3;
    state->hall4 = sample.hall4;
    state->attachKnown = state->hall3Known && state->hall4Known;
    state->attached = state->attachKnown && sample.hall3 == 0 && sample.hall4 == 1;
    state->available = state->macValid || state->attachKnown || state->socKnown;
    return state->available;
}

bool ReadChargerPenState(ChargerPenState* state) {
    *state = ChargerPenState{};
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_LOCAL_MACHINE,
            L"SYSTEM\\CurrentControlSet\\Services\\uke_battery\\Parameters", 0,
            KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }

    DWORD publisher = 0, type = 0, bytes = sizeof(publisher);
    const LSTATUS marker = RegQueryValueExW(key, L"PenDockPublisherVersion", nullptr, &type,
                                           reinterpret_cast<BYTE*>(&publisher), &bytes);
    if (marker != ERROR_FILE_NOT_FOUND) {
        const bool ok = marker == ERROR_SUCCESS && type == REG_DWORD && bytes == sizeof(publisher) &&
                        publisher == 1 && ReadDockSnapshot(key, state);
        RegCloseKey(key);
        return ok;
    }

    bool any = false;
    std::uint32_t value = 0;
    if (ReadRegDword(key, L"PenHall3", &value)) {
        state->hall3 = value;
        state->hall3Known = true;
        any = true;
    }
    if (ReadRegDword(key, L"PenHall4", &value)) {
        state->hall4 = value;
        state->hall4Known = true;
        any = true;
    }
    if (ReadRegDword(key, L"PenChargeConnect", &value)) {
        state->chargeConnect = value;
        state->chargeConnectKnown = true;
        any = true;
    }
    if (ReadRegDword(key, L"PenSoc", &value)) {
        state->soc = value;
        state->socKnown = true;
        any = true;
    } else if (ReadRegDword(key, L"ReversePenSoc", &value)) {
        state->soc = value;
        state->socKnown = true;
        any = true;
    }

    std::uint32_t low = 0, high = 0, valid = 0;
    const bool hasLow = ReadRegDword(key, L"PenMacLo", &low);
    const bool hasHigh = ReadRegDword(key, L"PenMacHi", &high);
    const bool hasMask = ReadRegDword(key, L"PenPropsValid", &valid);
    if (hasMask) {
        // uke_battery/penprops publishes MAC halves in bits 0/1 and halls in 3/4.
        state->hall3Known &= (valid & 0x08u) != 0;
        state->hall4Known &= (valid & 0x10u) != 0;
    }
    if (hasLow && hasHigh && high <= 0xffff && (!hasMask || (valid & 3u) == 3u)) {
        state->mac = (static_cast<std::uint64_t>(high) << 32) | low;
    } else if (!hasLow && !hasHigh && !hasMask) {
        // Legacy producers may expose a complete string instead of the pair.
        std::wstring macText;
        if (ReadRegString(key, L"PenMac", &macText)) {
            ParseBluetoothAddress(NarrowUtf8(macText), &state->mac);
        }
    }
    state->macValid = state->mac != 0 && (state->mac >> 24) != 0xffffff;
    any |= state->macValid;

    state->attachKnown =
        state->chargeConnectKnown || (state->hall3Known && state->hall4Known);
    if (state->attachKnown) {
        if (state->chargeConnectKnown) {
            state->attached = state->chargeConnect != 0;
        } else {
            /* Android dmesg with the pen attached: PEN_HALL3=0, PEN_HALL4=1. */
            state->attached = state->hall3 == 0 && state->hall4 == 1;
        }
    }

    RegCloseKey(key);
    state->available = any;
    return any;
}

struct OperationGate {
    std::atomic<bool> finished{false};
    std::uint64_t epoch{0};
    DeviceInformationCustomPairing custom{nullptr};
    winrt::event_token pairingRequestedToken{};
    bool handlerRegistered{false};
};

struct AppState {
    explicit AppState(Options opts);

    Options options;
    Logger logger;
    AutoPairCore core;
    BluetoothLEAdvertisementWatcher watcher{nullptr};
    winrt::event_token receivedToken{};
    winrt::event_token stoppedToken{};
    DeviceWatcher deviceWatcher{nullptr};
    winrt::event_token deviceAddedToken{};
    winrt::event_token deviceUpdatedToken{};
    bool deviceWatcherStarted{false};
    std::mutex coreMutex;
    std::mutex attachMutex;
    std::atomic<bool> operationInFlight{false};
    std::atomic<bool> presenceInFlight{false};
    std::atomic<bool> shuttingDown{false};
    std::atomic<bool> hidVerified{false};
    std::atomic<bool> bondRetained{false};
    std::atomic<bool> protectionOk{false};
    std::atomic<std::uint64_t> operationEpoch{0};
    std::atomic<std::int64_t> lastMatchLogMs{-30000};
    std::atomic<std::int64_t> lastBusyLogMs{-30000};
    std::atomic<std::int64_t> lastPresenceLogMs{-30000};
    std::atomic<std::int64_t> lastAttachBlockLogMs{-30000};
    ChargerPenState charger{};
    bool chargerLogged{false};
};

CoreConfig MakeCoreConfig(const Options& options) {
    CoreConfig config;
    config.identity.name = options.name;
    config.identity.address = options.address;
    config.identity.allowNameOnlyMatch = options.allowNameOnly;
    config.identity.allowAddressOnlyMatch = options.allowAddressOnly;
    config.verifyTimeoutMs = kVerifyTimeoutMs;
    return config;
}

AppState::AppState(Options opts)
    : options(std::move(opts)), logger(), core(MakeCoreConfig(options)) {}

const char* MatchKindName(MatchKind kind) {
    switch (kind) {
    case MatchKind::Name: return "Name";
    case MatchKind::Address: return "Address";
    case MatchKind::NameRotatedAddress: return "NameRotatedAddress";
    case MatchKind::NameOnly: return "NameOnly";
    case MatchKind::AddressResolved: return "AddressResolved";
    case MatchKind::AddressOnly: return "AddressOnly";
    case MatchKind::AttachAddress: return "AttachAddress";
    case MatchKind::NameUnverified: return "NameUnverified";
    case MatchKind::AddressUnverified: return "AddressUnverified";
    case MatchKind::None: break;
    }
    return "None";
}

const char* ActionName(Action action) {
    switch (action) {
    case Action::ProbePairingState: return "ProbePairingState";
    case Action::Pair: return "Pair";
    case Action::VerifyHid: return "VerifyHid";
    case Action::None: break;
    }
    return "None";
}

const char* AddressTypeName(BluetoothAddressType type) {
    switch (type) {
    case BluetoothAddressType::Public: return "Public";
    case BluetoothAddressType::Random: return "Random";
    case BluetoothAddressType::Unspecified: break;
    }
    return "Unspecified";
}

std::string PairStatusName(DevicePairingResultStatus status) {
    switch (status) {
    case DevicePairingResultStatus::Paired: return "Paired";
    case DevicePairingResultStatus::AlreadyPaired: return "AlreadyPaired";
    case DevicePairingResultStatus::NotReadyToPair: return "NotReadyToPair";
    case DevicePairingResultStatus::NotPaired: return "NotPaired";
    case DevicePairingResultStatus::ConnectionRejected:
        return "ConnectionRejected";
    case DevicePairingResultStatus::TooManyConnections:
        return "TooManyConnections";
    case DevicePairingResultStatus::HardwareFailure: return "HardwareFailure";
    case DevicePairingResultStatus::AuthenticationTimeout:
        return "AuthenticationTimeout";
    case DevicePairingResultStatus::AuthenticationNotAllowed:
        return "AuthenticationNotAllowed";
    case DevicePairingResultStatus::AuthenticationFailure:
        return "AuthenticationFailure";
    case DevicePairingResultStatus::NoSupportedProfiles:
        return "NoSupportedProfiles";
    case DevicePairingResultStatus::ProtectionLevelCouldNotBeMet:
        return "ProtectionLevelCouldNotBeMet";
    case DevicePairingResultStatus::AccessDenied: return "AccessDenied";
    case DevicePairingResultStatus::InvalidCeremonyData:
        return "InvalidCeremonyData";
    case DevicePairingResultStatus::PairingCanceled: return "PairingCanceled";
    case DevicePairingResultStatus::OperationAlreadyInProgress:
        return "OperationAlreadyInProgress";
    case DevicePairingResultStatus::RequiredHandlerNotRegistered:
        return "RequiredHandlerNotRegistered";
    case DevicePairingResultStatus::RejectedByHandler:
        return "RejectedByHandler";
    case DevicePairingResultStatus::RemoteDeviceHasAssociation:
        return "RemoteDeviceHasAssociation";
    case DevicePairingResultStatus::Failed: break;
    }
    return "Failed(" + std::to_string(static_cast<int>(status)) + ")";
}

const char* ProtectionLevelName(DevicePairingProtectionLevel level) {
    switch (level) {
    case DevicePairingProtectionLevel::Default: return "Default";
    case DevicePairingProtectionLevel::None: return "None";
    case DevicePairingProtectionLevel::Encryption: return "Encryption";
    case DevicePairingProtectionLevel::EncryptionAndAuthentication:
        return "EncryptionAndAuthentication";
    }
    return "Unknown";
}

const char* PairingKindName(DevicePairingKinds kind) {
    switch (kind) {
    case DevicePairingKinds::ConfirmOnly: return "ConfirmOnly";
    case DevicePairingKinds::DisplayPin: return "DisplayPin";
    case DevicePairingKinds::ProvidePin: return "ProvidePin";
    case DevicePairingKinds::ConfirmPinMatch: return "ConfirmPinMatch";
    case DevicePairingKinds::ProvidePasswordCredential:
        return "ProvidePasswordCredential";
    case DevicePairingKinds::ProvideAddress: return "ProvideAddress";
    case DevicePairingKinds::None: break;
    }
    return "None";
}

const char* WatcherStatusName(BluetoothLEAdvertisementWatcherStatus status) {
    switch (status) {
    case BluetoothLEAdvertisementWatcherStatus::Created: return "Created";
    case BluetoothLEAdvertisementWatcherStatus::Started: return "Started";
    case BluetoothLEAdvertisementWatcherStatus::Stopping: return "Stopping";
    case BluetoothLEAdvertisementWatcherStatus::Stopped: return "Stopped";
    case BluetoothLEAdvertisementWatcherStatus::Aborted: return "Aborted";
    }
    return "Unknown";
}

bool AcquireOperationSlot(AppState& app, std::uint32_t timeoutMs) {
    const std::int64_t deadline =
        NowMs() + static_cast<std::int64_t>(timeoutMs);
    for (;;) {
        bool expected = false;
        if (app.operationInFlight.compare_exchange_strong(expected, true)) {
            return true;
        }
        if (NowMs() >= deadline) return false;
        Sleep(10);
    }
}

void ReleaseOperationSlot(AppState& app) {
    app.operationInFlight.store(false);
}

bool IsSessionZero() {
    DWORD sessionId = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &sessionId)) return false;
    return sessionId == 0;
}

/* Watchdog threads may complete an operation and launch the next WinRT call;
 * give them an MTA so a fire-and-forget continuation never runs without an
 * apartment.  S_FALSE / RPC_E_CHANGED_MODE are harmless here. */
void EnsureThreadApartment() {
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {
    }
}

void StopIfOnce(AppState& app) {
    if (app.options.once) {
        if (g_stopEvent != nullptr) SetEvent(g_stopEvent);
    }
}

/* Refresh the optional charger pen-property source and log transitions. */
void RefreshChargerState(AppState& app) {
    ChargerPenState state;
    std::uint64_t previous = 0;
    bool changedTarget = false;
    {
        // Poll, device notifications and the pairing path all refresh this
        // snapshot. Never publish an older read after a newer dock change.
        std::lock_guard<std::mutex> lock(app.attachMutex);
        state.available = ReadChargerPenState(&state);
        const bool changed =
            !app.chargerLogged || state.available != app.charger.available ||
            state.attachKnown != app.charger.attachKnown ||
            state.attached != app.charger.attached ||
            state.macValid != app.charger.macValid ||
            state.mac != app.charger.mac ||
            state.HasDockIdentity() != app.charger.HasDockIdentity();
        app.charger = state;
        if (!changed) return;
        app.chargerLogged = true;
        if (!app.options.explicitAddress && state.available && state.attached &&
            state.macValid && (!app.options.requireAttach || state.HasDockIdentity()) &&
            state.mac != app.options.address) {
            std::lock_guard<std::mutex> coreLock(app.coreMutex);
            previous = app.options.address;
            app.options.address = state.mac;
            (void)app.core.SetTargetAddress(state.mac);
            app.hidVerified.store(false);
            changedTarget = true;
        }
    }
    if (changedTarget) {
        app.logger.Info("event=dock_mac_updated old=" +
                        FormatBluetoothAddress(previous) + " new=" +
                        FormatBluetoothAddress(state.mac));
    }

    std::string line = "event=charger_pen_source available=" +
                       std::string(state.available ? "1" : "0") +
                       " attach_known=" +
                       (state.attachKnown ? "1" : "0") +
                       " attached=" + (state.attached ? "1" : "0") +
                       " mac=" +
                       (state.macValid ? FormatBluetoothAddress(state.mac)
                                       : std::string("none")) +
                       " hall3_known=" + (state.hall3Known ? "1" : "0") +
                       " hall3=" + std::to_string(state.hall3) +
                       " hall4_known=" + (state.hall4Known ? "1" : "0") +
                       " hall4=" + std::to_string(state.hall4) +
                       " charge_connect_known=" +
                       (state.chargeConnectKnown ? "1" : "0") +
                       " charge_connect=" +
                       std::to_string(state.chargeConnect) +
                       " soc_known=" + (state.socKnown ? "1" : "0") +
                       " soc=" + std::to_string(state.soc);
    if (state.available) {
        app.logger.Info(line);
    } else {
        app.logger.Warn(line + (app.options.requireAttach
            ? " action=wait_for_dock" : " action=address_watch"));
    }
}

bool ShouldScan(AppState& app) {
    std::lock_guard<std::mutex> lock(app.attachMutex);
    return !app.options.requireAttach || app.charger.MatchesDock(app.options.address);
}

/* Returns true when pairing is allowed.  The charger attach gate is enforced
 * whenever uke_battery publishes pen values. */
bool AttachGateAllowsPair(AppState& app, std::uint64_t candidate, const char* trigger) {
    std::string reason;
    {
        std::lock_guard<std::mutex> lock(app.attachMutex);
        const ChargerPenState& state = app.charger;
        if (app.options.probeAddressTest && candidate != app.options.address) {
            reason = "probe_address_mismatch";
        } else if (app.options.requireAttach && !state.available) {
            reason = "attach_source_missing";
        } else if (app.options.requireAttach && !state.HasDockIdentity()) {
            reason = "dock_identity_incomplete";
        } else if (state.available && state.attachKnown && !state.attached) {
            reason = "pen_not_attached";
        } else if (state.available && state.macValid &&
                   (state.mac != candidate || state.mac != app.options.address)) {
            reason = "pen_mac_mismatch";
        }
    }

    if (reason.empty()) return true;

    const std::int64_t now = NowMs();
    if (now - app.lastAttachBlockLogMs.load() >= 30000) {
        app.lastAttachBlockLogMs.store(now);
        app.logger.Warn("event=pair_suppressed reason=" + reason +
                        " trigger=" + std::string(trigger) +
                        " address=" + FormatBluetoothAddress(candidate));
    }
    return false;
}

/* The Android capture shows LE legacy pairing with PairingAlgorithm NONE and
 * no MITM bit, so ConfirmOnly is the whole ceremony.  ProvidePin is not
 * requested; if the platform ever delivers it, refuse to guess. */
void HandlePairingRequested(AppState& app,
                            const DevicePairingRequestedEventArgs& args) {
    const auto kind = args.PairingKind();
    const std::string kindName = PairingKindName(kind);
    if (kind == DevicePairingKinds::ConfirmOnly) {
        app.logger.Info("event=pair_requested kind=" + kindName +
                        " action=accept");
        args.Accept();
        return;
    }
    if (kind == DevicePairingKinds::ProvidePin) {
        app.logger.Error("event=pair_requested kind=ProvidePin "
                         "action=declined reason=pin_not_proven");
        return;
    }
    app.logger.Error("event=pair_requested kind=" + kindName +
                     " action=unsupported");
}

winrt::Windows::Foundation::IAsyncOperation<DeviceInformation>
ResolveDeviceInfoAsync(
    std::uint64_t address, BluetoothAddressType addressType) {
    try {
        BluetoothLEDevice device{nullptr};
        if (addressType == BluetoothAddressType::Unspecified) {
            device = co_await BluetoothLEDevice::FromBluetoothAddressAsync(
                address);
        } else {
            device = co_await BluetoothLEDevice::FromBluetoothAddressAsync(
                address, addressType);
        }
        if (device) {
            DeviceInformation info = device.DeviceInformation();
            if (info) co_return info;
        }
    } catch (winrt::hresult_error const&) {
        /* Fall through to the selector lookup. */
    }

    try {
        winrt::hstring selector;
        if (addressType == BluetoothAddressType::Unspecified) {
            selector = BluetoothLEDevice::GetDeviceSelectorFromBluetoothAddress(
                address);
        } else {
            selector = BluetoothLEDevice::GetDeviceSelectorFromBluetoothAddress(
                address, addressType);
        }
        const auto devices = co_await DeviceInformation::FindAllAsync(selector);
        if (devices.Size() > 0) co_return devices.GetAt(0);
    } catch (winrt::hresult_error const&) {
    }
    co_return DeviceInformation{nullptr};
}

void LaunchVerification(AppState& app, std::uint64_t address,
                        std::uint32_t attempt);
void FinishVerification(AppState& app,
                        const std::shared_ptr<OperationGate>& gate,
                        std::uint64_t address, std::uint32_t attempt,
                        bool found, std::uint32_t count,
                        std::uint32_t enabled, const std::string& firstId,
                        const std::string& errorText);
void StartVerification(AppState& app, std::uint64_t address,
                       std::uint32_t attempt);
void RequestPresenceCheck(AppState& app, const char* trigger);

void FinishPair(AppState& app, const std::shared_ptr<OperationGate>& gate,
                std::uint64_t address, std::uint32_t attempt, bool paired,
                bool protectionSufficient, const std::string& status,
                const std::string& protectionText,
                const std::string& errorText);

void FinishPair(AppState& app, const std::shared_ptr<OperationGate>& gate,
                std::uint64_t address, std::uint32_t attempt, bool paired,
                bool protectionSufficient, const std::string& status,
                const std::string& protectionText,
                const std::string& errorText) {
    if (gate->finished.exchange(true)) return;
    if (gate->handlerRegistered) {
        try {
            gate->custom.PairingRequested(gate->pairingRequestedToken);
        } catch (...) {
        }
        gate->handlerRegistered = false;
    }

    Decision next;
    {
        std::lock_guard<std::mutex> lock(app.coreMutex);
        app.bondRetained.store(paired);
        app.protectionOk.store(paired && protectionSufficient);
        next = app.core.OnPairResult(paired, protectionSufficient, NowMs());
    }
    /* Release the single-operation slot immediately after state accounting and
     * before any logging or HID enumeration. */
    ReleaseOperationSlot(app);

    if (paired && protectionSufficient) {
        app.logger.Info("event=pair_result status=" + status +
                        " protection_used=" + protectionText +
                        " attempt=" + std::to_string(attempt) +
                        " address=" + FormatBluetoothAddress(address) +
                        " paired=1 protection_ok=1 next=" +
                        ActionName(next.action));
    } else {
        Phase phase;
        {
            std::lock_guard<std::mutex> lock(app.coreMutex);
            phase = app.core.phase();
        }
        app.logger.Error(
            "event=pair_result status=" + status +
            " protection_used=" + protectionText +
            " protection_ok=" + (protectionSufficient ? "1" : "0") +
            " attempt=" + std::to_string(attempt) +
            " address=" + FormatBluetoothAddress(address) +
            " paired=" + (paired ? "1" : "0") +
            " error=" + Quote(errorText) +
            " next=" + ActionName(next.action) +
            " phase=" + std::to_string(static_cast<int>(phase)));
    }

    if (next.action == Action::VerifyHid) {
        StartVerification(app, address, next.attempt);
        return;
    }
    StopIfOnce(app);
}

winrt::Windows::Foundation::IAsyncOperation<std::uint32_t>
UnpairConflictingFocusPensAsync(AppState& app, std::uint64_t targetAddress) {
    /* Xiaomi Focus Pen (M80p) and Focus Pen Pro (P81c) distribute the same
     * hardcoded BLE IRK. Windows BthMini (Event ID 35) rejects pairing a new
     * pen with DevicePairingResultStatus::Failed while another Xiaomi Focus
     * Pen bond holds that IRK. When PairAsync hits Failed, unpair any other
     * paired Xiaomi Focus Pen so the newly docked pen can bond cleanly. */
    std::uint32_t unpaired = 0;
    try {
        const auto selector = BluetoothLEDevice::GetDeviceSelectorFromPairingState(true);
        const auto devices = co_await DeviceInformation::FindAllAsync(selector);
        for (const auto& di : devices) {
            const std::string name = winrt::to_string(di.Name());
            if (name.find("Focus Pen") == std::string::npos) continue;
            std::uint64_t otherAddr = 0;
            try {
                auto ble = co_await BluetoothLEDevice::FromIdAsync(di.Id());
                if (ble) {
                    otherAddr = ble.BluetoothAddress();
                    ble.Close();
                }
            } catch (...) {
                continue;
            }
            if (otherAddr == 0 || otherAddr == targetAddress) continue;
            RefreshChargerState(app);
            if (!AttachGateAllowsPair(app, targetAddress, "conflict_resolution")) break;
            app.logger.Warn(
                "event=irk_conflict_unpair target=" +
                FormatBluetoothAddress(targetAddress) +
                " conflicting=" + FormatBluetoothAddress(otherAddr) +
                " name=" + Quote(name));
            try {
                const auto ures = co_await di.Pairing().UnpairAsync();
                app.logger.Info(
                    "event=irk_conflict_unpair_done conflicting=" +
                    FormatBluetoothAddress(otherAddr) +
                    " status=" + std::to_string(static_cast<int>(ures.Status())));
                ++unpaired;
            } catch (winrt::hresult_error const& err) {
                app.logger.Error(
                    "event=irk_conflict_unpair_failed conflicting=" +
                    FormatBluetoothAddress(otherAddr) +
                    " error=" + Quote(winrt::to_string(err.message())));
            }
        }
    } catch (...) {
    }
    co_return unpaired;
}

winrt::fire_and_forget PairDeviceAsync(AppState& app, DeviceInformation info,
                                       std::uint64_t address,
                                       std::uint32_t attempt) {
    // Re-read after resolving the device. The pen can detach during WinRT awaits.
    RefreshChargerState(app);
    if (!AttachGateAllowsPair(app, address, "before_pair")) {
        {
            std::lock_guard<std::mutex> lock(app.coreMutex);
            (void)app.core.OnActionDropped(NowMs());
        }
        ReleaseOperationSlot(app);
        co_return;
    }
    auto gate = std::make_shared<OperationGate>();
    gate->epoch = ++app.operationEpoch;

    bool paired = false;
    bool protectionSufficient = false;
    std::string status = "Exception";
    std::string protectionText = "None";
    std::string errorText;

    try {
        const auto pairing = info.Pairing();
        gate->custom = pairing.Custom();
        gate->pairingRequestedToken = gate->custom.PairingRequested(
            [&app, gate](const DeviceInformationCustomPairing&,
                         const DevicePairingRequestedEventArgs& args) {
                try {
                    if (gate->finished.load()) {
                        app.logger.Warn(
                            "event=pair_requested_stale action=ignored");
                        return;
                    }
                    HandlePairingRequested(app, args);
                } catch (winrt::hresult_error const& error) {
                    app.logger.Error(
                        "event=pair_requested_error error=" +
                        Quote(winrt::to_string(error.message())));
                } catch (...) {
                    app.logger.Error(
                        "event=pair_requested_error error=\"unknown\"");
                }
            });
        gate->handlerRegistered = true;

        app.logger.Info(
            "event=pair_request attempt=" + std::to_string(attempt) +
            " address=" + FormatBluetoothAddress(address) +
            " kinds=ConfirmOnly protection=Encryption");
        const auto operation = gate->custom.PairAsync(
            DevicePairingKinds::ConfirmOnly,
            DevicePairingProtectionLevel::Encryption);

        /* Independent watchdog: Cancel() is best effort, so after a grace
         * period it forces the state machine forward itself.  FinishPair is
         * single-shot via gate->finished, which also ignores a late result
         * from the wedged operation. */
        std::thread([&app, gate, operation, address, attempt]() {
            EnsureThreadApartment();
            Sleep(kPairTimeoutMs);
            if (gate->finished.load()) return;
            try {
                operation.Cancel();
            } catch (...) {
            }
            const ULONGLONG deadline =
                GetTickCount64() + kOperationCancelGraceMs;
            while (!gate->finished.load() && GetTickCount64() < deadline) {
                Sleep(50);
            }
            if (!gate->finished.load()) {
                FinishPair(app, gate, address, attempt, false, false,
                           "Timeout", "None", "operation_watchdog_timeout");
            }
        }).detach();

        auto result = co_await operation;
        if (result.Status() == DevicePairingResultStatus::Failed &&
            !gate->finished.load()) {
            RefreshChargerState(app);
            if (!AttachGateAllowsPair(app, address, "conflict_check"))
                throw winrt::hresult_canceled();
            const std::uint32_t cleared =
                co_await UnpairConflictingFocusPensAsync(app, address);
            if (cleared > 0 && !gate->finished.load()) {
                RefreshChargerState(app);
                if (!AttachGateAllowsPair(app, address, "conflict_retry"))
                    throw winrt::hresult_canceled();
                app.logger.Info(
                    "event=pair_retry_after_irk_clear address=" +
                    FormatBluetoothAddress(address) +
                    " cleared=" + std::to_string(cleared));
                result = co_await gate->custom.PairAsync(
                    DevicePairingKinds::ConfirmOnly,
                    DevicePairingProtectionLevel::Encryption);
            }
        }
        status = PairStatusName(result.Status());
        const auto level = result.ProtectionLevelUsed();
        protectionText = ProtectionLevelName(level);
        protectionSufficient =
            static_cast<int>(level) >=
            static_cast<int>(DevicePairingProtectionLevel::Encryption);
        paired = result.Status() == DevicePairingResultStatus::Paired ||
                 result.Status() == DevicePairingResultStatus::AlreadyPaired;
    } catch (winrt::hresult_canceled const&) {
        status = "Canceled";
        errorText = "operation_canceled";
    } catch (winrt::hresult_error const& error) {
        errorText = winrt::to_string(error.message());
    } catch (...) {
        errorText = "unknown exception";
    }

    if (gate->finished.load()) co_return;
    FinishPair(app, gate, address, attempt, paired, protectionSufficient,
               status, protectionText, errorText);
}

void FinishVerification(AppState& app,
                        const std::shared_ptr<OperationGate>& gate,
                        std::uint64_t address, std::uint32_t attempt,
                        bool found, std::uint32_t count,
                        std::uint32_t enabled, const std::string& firstId,
                        const std::string& errorText) {
    if (gate->finished.exchange(true)) return;

    Decision next;
    const bool shutdownRollback = !found && app.shuttingDown.load();
    {
        std::lock_guard<std::mutex> lock(app.coreMutex);
        if (shutdownRollback) {
            /* Release the outstanding operation during shutdown. */
            next = app.core.OnActionDropped(NowMs());
        } else {
            next = app.core.OnHidVerification(found, NowMs());
        }
    }
    /* Release before logging/dispatching so a slow HID enumeration never holds
     * the operation slot. */
    ReleaseOperationSlot(app);

    if (found) {
        app.hidVerified.store(app.protectionOk.load());
        app.logger.Info(
            "event=native_hid_present protection_ok=" + std::to_string(app.protectionOk.load()) + " address=" + FormatBluetoothAddress(address) +
            " attempt=" + std::to_string(attempt) +
            " vid=0022 collection=pressure count=" +
            std::to_string(count) + " enabled=" + std::to_string(enabled) +
            " id=" + Quote(firstId));
    } else {
        app.logger.Error(
            "event=hid_verify_failed address=" + FormatBluetoothAddress(address) +
            " attempt=" + std::to_string(attempt) +
            " vid=0022 pids=4D80,5081 collection=pressure count=" +
            std::to_string(count) + " enabled=" + std::to_string(enabled) +
            " error=" + Quote(errorText) +
            (shutdownRollback ? " reason=shutdown action=none" : "") +
            " next=" + ActionName(next.action) +
            (next.degraded
                 ? " bond=retained qualification=pending"
                 : ""));
    }

    StopIfOnce(app);
}

bool PenAncestor(DEVINST node, std::uint64_t address) {
    wchar_t deviceId[MAX_DEVICE_ID_LEN], target[40];
    swprintf_s(target, L"BTHLE\\DEV_%012llX\\", static_cast<unsigned long long>(address));
    for (unsigned depth = 0; depth < 32; ++depth) {
        if (CM_Get_Device_IDW(node, deviceId, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) break;
        if (_wcsnicmp(deviceId, target, ::wcsnlen(target, _countof(target))) == 0) return true;
        DEVINST parent;
        if (CM_Get_Parent(&parent, node, 0) != CR_SUCCESS) break;
        node = parent;
    }
    return false;
}

// HOGP can expose system-owned keyboard/mouse collections. SetupAPI sees
// these independently of WinRT HID access. Match the BLE parent and VID/PID.
void EnumerateNativePen(AppState& app, std::uint64_t address, std::uint32_t& count,
                        std::uint32_t& enabled, std::string& firstId) {
    GUID hid;
    HidD_GetHidGuid(&hid);
    HDEVINFO set = SetupDiGetClassDevsW(&hid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return;
    for (DWORD index = 0;; ++index) {
        SP_DEVICE_INTERFACE_DATA iface{};
        iface.cbSize = sizeof(iface);
        if (!SetupDiEnumDeviceInterfaces(set, nullptr, &hid, index, &iface)) break;
        DWORD required = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &iface, nullptr, 0, &required, nullptr);
        if (required < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
        std::vector<BYTE> buffer(required);
        auto detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(buffer.data());
        detail->cbSize = sizeof(*detail);
        SP_DEVINFO_DATA node{};
        node.cbSize = sizeof(node);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &iface, detail, required, nullptr, &node) ||
            !PenAncestor(node.DevInst, address)) continue;
        HANDLE handle = CreateFileW(detail->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, 0, nullptr);
        if (handle == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES attr{};
        attr.Size = sizeof(attr);
        PHIDP_PREPARSED_DATA data = nullptr;
        HIDP_CAPS caps{};
        const bool knownPen = HidD_GetAttributes(handle, &attr) && attr.VendorID == UKE_PEN_VID &&
                              (attr.ProductID == UKE_PEN_PID_FOCUS || attr.ProductID == UKE_PEN_PID_FOCUS_PRO);
        if (knownPen && HidD_GetPreparsedData(handle, &data)) {
            if (HidP_GetCaps(data, &caps) == HIDP_STATUS_SUCCESS) {
                ++count;
                ULONG status = 0, problem = 0;
                const bool pressure = UkeBridgeClassifyHid(attr.VendorID, attr.ProductID, caps.UsagePage,
                    caps.Usage, caps.InputReportByteLength) == KIND_BLE_PRESSURE;
                const bool legacyFocus = attr.ProductID == UKE_PEN_PID_FOCUS && caps.UsagePage == 1 &&
                    caps.Usage == 0x57 && caps.InputReportByteLength == UKE_PEN_BLE_BODY_LEN_PRESSURE + 1U;
                if ((pressure || legacyFocus) &&
                    CM_Get_DevNode_Status(&status, &problem, node.DevInst, 0) == CR_SUCCESS &&
                    (status & DN_STARTED) && !problem) {
                    ++enabled;
                    firstId = NarrowUtf8(detail->DevicePath);
                    app.logger.Info(std::string("event=native_pen_collection pid=") +
                                    (attr.ProductID == UKE_PEN_PID_FOCUS_PRO ? "5081" : "4D80") +
                                    " page=" + std::to_string(caps.UsagePage) +
                                    " usage=" + std::to_string(caps.Usage) + " input_bytes=" +
                                    std::to_string(caps.InputReportByteLength) + " input_observed=0");
                }
            }
            HidD_FreePreparsedData(data);
        }
        CloseHandle(handle);
        if (enabled > 0) break;
    }
    SetupDiDestroyDeviceInfoList(set);
}

winrt::fire_and_forget VerifyHidAsync(
    AppState& app, std::shared_ptr<OperationGate> gate,
    std::uint64_t address, std::uint32_t attempt) {
    bool found = false;
    std::uint32_t count = 0;
    std::uint32_t enabled = 0;
    std::string firstId;
    std::string errorText;
    const std::int64_t deadline =
        NowMs() + static_cast<std::int64_t>(kVerifyTimeoutMs);

    co_await winrt::resume_background();
    for (;;) {
        if (app.shuttingDown.load()) break;
        try {
            count = 0;
            enabled = 0;
            EnumerateNativePen(app, address, count, enabled, firstId);
            if (enabled > 0) {
                found = true;
                break;
            }
        } catch (winrt::hresult_error const& error) {
            errorText = winrt::to_string(error.message());
        } catch (...) {
            errorText = "unknown exception";
        }
        if (NowMs() >= deadline) break;
        co_await winrt::resume_after(std::chrono::milliseconds(kVerifyPollMs));
    }

    if (gate->finished.load()) co_return;
    FinishVerification(app, gate, address, attempt, found, count, enabled,
                       firstId, errorText);
}

void LaunchVerification(AppState& app, std::uint64_t address,
                        std::uint32_t attempt) {
    /* Assumes the caller holds the operation slot.  A watchdog covers a
     * slow native HID enumeration so verification cannot wedge the
     * resident helper. */
    auto gate = std::make_shared<OperationGate>();
    gate->epoch = ++app.operationEpoch;
    std::thread([&app, gate, address, attempt]() {
        EnsureThreadApartment();
        Sleep(kVerifyTimeoutMs + kOperationCancelGraceMs);
        if (!gate->finished.load()) {
            FinishVerification(app, gate, address, attempt, false, 0, 0,
                               std::string(),
                               "verification_watchdog_timeout");
        }
    }).detach();
    VerifyHidAsync(app, gate, address, attempt);
}

void StartVerification(AppState& app, std::uint64_t address,
                       std::uint32_t attempt) {
    if (!AcquireOperationSlot(app, 2000)) {
        std::lock_guard<std::mutex> lock(app.coreMutex);
        (void)app.core.OnActionDropped(NowMs());
        app.logger.Error("event=verify_start_failed reason=slot_busy");
        return;
    }
    LaunchVerification(app, address, attempt);
}

void FinishProbeFailure(AppState& app,
                        const std::shared_ptr<OperationGate>& gate,
                        std::uint64_t address, const std::string& errorText) {
    if (gate->finished.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lock(app.coreMutex);
        (void)app.core.OnProbeFailed(NowMs());
    }
    ReleaseOperationSlot(app);
    app.logger.Error("event=probe_failed address=" +
                     FormatBluetoothAddress(address) +
                     " error=" + Quote(errorText));
    StopIfOnce(app);
}

void ProbeWithInfo(AppState& app,
                   const std::shared_ptr<OperationGate>& gate,
                   const DeviceInformation& info,
                   std::uint64_t address, BluetoothAddressType addressType,
                   std::uint32_t attempt) {
    /* The operation slot is held by the caller.  A non-null gate belongs to
     * the probe coroutine: taking it over here stops the probe watchdog from
     * firing after the next operation has been launched. */
    if (gate && gate->finished.exchange(true)) {
        /* The probe watchdog already rolled the operation back. */
        return;
    }
    bool isPaired = false;
    try {
        isPaired = info.Pairing().IsPaired();
    } catch (winrt::hresult_error const&) {
        /* Treat an unreadable pairing state as unpaired and let the pair
         * attempt report the real error. */
        isPaired = false;
    }

    bool protectedBond = false;
    if (isPaired) {
        try {
            protectedBond = info.Pairing().ProtectionLevel() >= DevicePairingProtectionLevel::Encryption;
        } catch (winrt::hresult_error const&) { /* Existing OS bond with unknown protection. */ }
    }

    Decision next;
    {
        std::lock_guard<std::mutex> lock(app.coreMutex);
        app.bondRetained.store(isPaired);
        app.protectionOk.store(protectedBond);
        next = app.core.OnPairingState(isPaired, NowMs(), protectedBond);
    }
    /* The finding is explicit: clear the in-flight slot immediately after
     * OnPairingState and before logging.  The core is now in Pairing/
     * Verifying/Paired, so a racing sighting is ignored; reacquire below
     * before launching the next WinRT operation. */
    ReleaseOperationSlot(app);

    app.logger.Info(
        "event=probe address=" + FormatBluetoothAddress(address) +
        " type=" + AddressTypeName(addressType) +
        " paired=" + (isPaired ? "1" : "0") +
        " attempt=" + std::to_string(attempt) +
        " next=" + ActionName(next.action));

    if (next.action == Action::None) {
        StopIfOnce(app);
        return;
    }

    if (next.action == Action::Pair &&
        !AttachGateAllowsPair(app, address, "probe")) {
        {
            std::lock_guard<std::mutex> lock(app.coreMutex);
            (void)app.core.OnActionDropped(NowMs());
        }
        return;
    }

    if (next.action == Action::VerifyHid) {
        StartVerification(app, address, next.attempt);
        return;
    }


    if (app.options.dryRun) {
        app.logger.Info("event=pair_skipped reason=dry_run attempt=" +
                        std::to_string(next.attempt));
        {
            std::lock_guard<std::mutex> lock(app.coreMutex);
            (void)app.core.OnPairResult(false, true, NowMs());
        }
        StopIfOnce(app);
        return;
    }

    if (!AcquireOperationSlot(app, 2000)) {
        {
            std::lock_guard<std::mutex> lock(app.coreMutex);
            (void)app.core.OnActionDropped(NowMs());
        }
        app.logger.Error("event=pair_start_failed reason=slot_busy");
        return;
    }
    PairDeviceAsync(app, info, address, next.attempt);
}

winrt::fire_and_forget ProbeAndMaybePairAsync(
    AppState& app, std::uint64_t address,
    BluetoothAddressType addressType, std::uint32_t attempt) {
    /* The operation slot is held by the caller. */
    auto gate = std::make_shared<OperationGate>();
    gate->epoch = ++app.operationEpoch;
    std::thread([&app, gate, address]() {
        EnsureThreadApartment();
        Sleep(kProbeTimeoutMs);
        if (!gate->finished.load()) {
            FinishProbeFailure(app, gate, address,
                               "probe_watchdog_timeout");
        }
    }).detach();

    try {
        const DeviceInformation info =
            co_await ResolveDeviceInfoAsync(address, addressType);
        if (!info) {
            throw winrt::hresult_error(E_FAIL,
                                       L"BluetoothLEDevice not resolvable");
        }
        ProbeWithInfo(app, gate, info, address, addressType, attempt);
    } catch (winrt::hresult_error const& error) {
        FinishProbeFailure(app, gate, address,
                           winrt::to_string(error.message()));
    } catch (...) {
        FinishProbeFailure(app, gate, address, "unknown");
    }
}

void FinishRetryFailure(AppState& app,
                        const std::shared_ptr<OperationGate>& gate,
                        std::uint64_t address, std::uint32_t attempt,
                        const std::string& errorText) {
    if (gate->finished.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lock(app.coreMutex);
        (void)app.core.OnPairResult(false, true, NowMs());
    }
    ReleaseOperationSlot(app);
    app.logger.Error("event=pair_failed address=" +
                     FormatBluetoothAddress(address) +
                     " error=" + Quote(errorText) +
                     " attempt=" + std::to_string(attempt));
    StopIfOnce(app);
}

winrt::fire_and_forget RetryPairAsync(AppState& app, std::uint64_t address,
                                      BluetoothAddressType addressType,
                                      std::uint32_t attempt) {
    /* The operation slot is held by the caller. */
    auto gate = std::make_shared<OperationGate>();
    gate->epoch = ++app.operationEpoch;
    std::thread([&app, gate, address, attempt]() {
        EnsureThreadApartment();
        Sleep(kProbeTimeoutMs);
        if (!gate->finished.load()) {
            FinishRetryFailure(app, gate, address, attempt,
                               "resolve_watchdog_timeout");
        }
    }).detach();

    try {
        const auto info = co_await ResolveDeviceInfoAsync(address, addressType);
        if (!info) {
            FinishRetryFailure(app, gate, address, attempt, "unresolvable");
            co_return;
        }

        if (app.options.dryRun) {
            if (gate->finished.exchange(true)) co_return;
            app.logger.Info("event=pair_skipped reason=dry_run attempt=" +
                            std::to_string(attempt));
            {
                std::lock_guard<std::mutex> lock(app.coreMutex);
                (void)app.core.OnPairResult(false, true, NowMs());
            }
            ReleaseOperationSlot(app);
            StopIfOnce(app);
            co_return;
        }

        if (!AttachGateAllowsPair(app, address, "advertisement_retry")) {
            if (gate->finished.exchange(true)) co_return;
            {
                std::lock_guard<std::mutex> lock(app.coreMutex);
                (void)app.core.OnActionDropped(NowMs());
            }
            ReleaseOperationSlot(app);
            co_return;
        }

        if (gate->finished.exchange(true)) co_return;
        PairDeviceAsync(app, info, address, attempt);
    } catch (winrt::hresult_error const& error) {
        FinishRetryFailure(app, gate, address, attempt,
                           winrt::to_string(error.message()));
    } catch (...) {
        FinishRetryFailure(app, gate, address, attempt, "unknown");
    }
}

void ExtractAdvertisementData(
    const BluetoothLEAdvertisementReceivedEventArgs& args,
    Advertisement* advertisement) {
    try {
        const auto payload = args.Advertisement();
        for (const auto& uuid : payload.ServiceUuids()) {
            const auto shortId = BluetoothUuidHelper::TryGetShortId(uuid);
            if (!shortId) continue;
            const std::uint32_t value = shortId.Value();
            if (value == kHidServiceShortId) {
                advertisement->hasHidService = true;
            } else if (value == kBatteryServiceShortId) {
                advertisement->hasBatteryService = true;
            } else if (value == kXiaomiPenServiceShortId) {
                advertisement->hasXiaomiPenService = true;
            }
        }
        for (const auto& manufacturer : payload.ManufacturerData()) {
            if (manufacturer.CompanyId() == kXiaomiCompanyId) {
                advertisement->hasXiaomiManufacturerData = true;
            }
        }
    } catch (winrt::hresult_error const&) {
    } catch (...) {
    }
}

void OnAdvertisementReceived(
    AppState& app,
    const BluetoothLEAdvertisementReceivedEventArgs& args) {
    std::uint64_t address = 0;
    BluetoothAddressType addressType = BluetoothAddressType::Unspecified;
    std::string localName;
    std::int16_t rssi = 0;

    try {
        address = args.BluetoothAddress();
        addressType = args.BluetoothAddressType();
        localName = winrt::to_string(args.Advertisement().LocalName());
        rssi = args.RawSignalStrengthInDBm();
    } catch (winrt::hresult_error const&) {
    } catch (...) {
    }

    const std::int64_t now = NowMs();
    Advertisement advertisement;
    advertisement.address = address;
    advertisement.localName = localName;
    advertisement.rssi = rssi;
    advertisement.timestampMs = now;
    ExtractAdvertisementData(args, &advertisement);
    if ((app.options.requireAttach || app.options.probeAddressTest) &&
        !AttachGateAllowsPair(app, address, "advertisement_candidate")) return;

    {
        std::lock_guard<std::mutex> lock(app.attachMutex);
        if (app.charger.available && app.charger.attached &&
            app.charger.macValid && app.charger.mac == address) {
            advertisement.trustedAttach = true;
        }
    }

    if (!AcquireOperationSlot(app, 0)) {
        if (now - app.lastBusyLogMs.load() >= 30000) {
            app.lastBusyLogMs.store(now);
            app.logger.Info(
                "event=advertisement_busy_dropped address=" +
                FormatBluetoothAddress(address) +
                " note=\"single operation in flight\"");
        }
        return;
    }

    Decision decision;
    {
        std::lock_guard<std::mutex> lock(app.coreMutex);
        decision = app.core.OnAdvertisement(advertisement);
    }

    if (decision.action == Action::None) {
        ReleaseOperationSlot(app);
    }

    if (decision.match != MatchKind::None &&
        (decision.action != Action::None || decision.firstSighting ||
         now - app.lastMatchLogMs.load() >= 30000)) {
        app.lastMatchLogMs.store(now);
        app.logger.Info(
            "event=advertisement match=" +
            std::string(MatchKindName(decision.match)) +
            " accepted=" + (decision.accepted ? "1" : "0") +
            " address=" + FormatBluetoothAddress(address) +
            " type=" + AddressTypeName(addressType) +
            " rssi=" + std::to_string(static_cast<int>(rssi)) +
            " services=hid:" + (advertisement.hasHidService ? "1" : "0") +
            ",batt:" + (advertisement.hasBatteryService ? "1" : "0") +
            ",fef5:" + (advertisement.hasXiaomiPenService ? "1" : "0") +
            ",xiaomi:" +
            (advertisement.hasXiaomiManufacturerData ? "1" : "0") +
            " trusted_attach=" + (advertisement.trustedAttach ? "1" : "0") +
            " name=" + Quote(localName) +
            " first=" + (decision.firstSighting ? "1" : "0") +
            " rotated=" + (decision.rotatedAddress ? "1" : "0") +
            " action=" + ActionName(decision.action));
    }

    if (decision.action == Action::None) return;

    RefreshChargerState(app);
    if ((decision.action == Action::Pair ||
         decision.action == Action::ProbePairingState) &&
        !AttachGateAllowsPair(app, address, "advertisement")) {
        {
            std::lock_guard<std::mutex> lock(app.coreMutex);
            (void)app.core.OnActionDropped(NowMs());
        }
        ReleaseOperationSlot(app);
        return;
    }

    app.logger.Info("event=operation_start action=" +
                    std::string(ActionName(decision.action)) +
                    " address=" + FormatBluetoothAddress(address) +
                    " attempt=" + std::to_string(decision.attempt));

    switch (decision.action) {
    case Action::ProbePairingState:
        ProbeAndMaybePairAsync(app, address, addressType, decision.attempt);
        return;
    case Action::Pair:
        RetryPairAsync(app, address, addressType, decision.attempt);
        return;
    case Action::VerifyHid:
        LaunchVerification(app, address, decision.attempt);
        return;
    case Action::None:
        break;
    }
}

/* Poll the configured address so a docked pen that is not advertising is still
 * found.  The charger source, when available, gates this with hall/PEN_MAC. */
winrt::fire_and_forget PresenceCheckAsync(AppState& app,
                                          std::string trigger) {
    struct PresenceGuard {
        AppState& state;
        ~PresenceGuard() { state.presenceInFlight.store(false); }
    } guard{app};

    if (app.shuttingDown.load()) co_return;

    RefreshChargerState(app);
    Presence presence;
    presence.timestampMs = NowMs();
    presence.addressResolved = false;
    {
        std::lock_guard<std::mutex> lock(app.attachMutex);
        presence.address = app.options.address;
        presence.attachReported = app.charger.available && app.charger.attachKnown;
        presence.attached = app.charger.attached;
        presence.trustedAttach = app.charger.MatchesDock(presence.address);
    }
    // Resolving is itself a BLE operation. An expired dock snapshot must
    // stop it before Windows is asked to look up the old device.
    if (!presence.address || !AttachGateAllowsPair(app, presence.address, "before_resolve"))
        co_return;

    DeviceInformation info{nullptr};
    try {
        info = co_await ResolveDeviceInfoAsync(
            presence.address, BluetoothAddressType::Unspecified);
    } catch (winrt::hresult_error const& error) {
        app.logger.Warn("event=presence_resolve_failed error=" +
                        Quote(winrt::to_string(error.message())));
    } catch (...) {
        app.logger.Warn("event=presence_resolve_failed error=\"unknown\"");
    }

    if (!info) {
        if (NowMs() - app.lastPresenceLogMs.load() >= 30000) {
            app.lastPresenceLogMs.store(NowMs());
            app.logger.Info(
                "event=presence_missing address=" +
                FormatBluetoothAddress(presence.address) +
                " trigger=" + trigger);
        }
        co_return;
    }
    if (app.shuttingDown.load()) co_return;
    RefreshChargerState(app);
    if (!AttachGateAllowsPair(app, presence.address, "after_resolve")) co_return;
    presence.addressResolved = true;

    if (!AcquireOperationSlot(app, 0)) {
        if (NowMs() - app.lastBusyLogMs.load() >= 30000) {
            app.lastBusyLogMs.store(NowMs());
            app.logger.Info("event=presence_busy_dropped trigger=" + trigger);
        }
        co_return;
    }

    Decision decision;
    {
        std::lock_guard<std::mutex> lock(app.coreMutex);
        decision = app.core.OnPresence(presence);
    }

    if (decision.action != Action::None ||
        NowMs() - app.lastPresenceLogMs.load() >= 30000) {
        app.lastPresenceLogMs.store(NowMs());
        app.logger.Info(
            "event=presence trigger=" + trigger +
            " address=" + FormatBluetoothAddress(presence.address) +
            " resolved=1 trusted_attach=" +
            (presence.trustedAttach ? "1" : "0") +
            " attach_reported=" + (presence.attachReported ? "1" : "0") +
            " attached=" + (presence.attached ? "1" : "0") +
            " match=" + MatchKindName(decision.match) +
            " accepted=" + (decision.accepted ? "1" : "0") +
            " action=" + ActionName(decision.action));
    }

    if (decision.action == Action::None) {
        ReleaseOperationSlot(app);
        co_return;
    }

    if (decision.action == Action::Pair &&
        !AttachGateAllowsPair(app, presence.address, "presence")) {
        {
            std::lock_guard<std::mutex> lock(app.coreMutex);
            (void)app.core.OnActionDropped(NowMs());
        }
        ReleaseOperationSlot(app);
        co_return;
    }

    switch (decision.action) {
    case Action::ProbePairingState:
        ProbeWithInfo(app, nullptr, info, presence.address,
                      BluetoothAddressType::Unspecified, decision.attempt);
        co_return;
    case Action::Pair:
        if (app.options.dryRun) {
            app.logger.Info("event=pair_skipped reason=dry_run attempt=" +
                            std::to_string(decision.attempt) +
                            " trigger=" + trigger);
            {
                std::lock_guard<std::mutex> lock(app.coreMutex);
                (void)app.core.OnPairResult(false, true, NowMs());
            }
            ReleaseOperationSlot(app);
            co_return;
        }
        PairDeviceAsync(app, info, presence.address, decision.attempt);
        co_return;
    case Action::VerifyHid:
        LaunchVerification(app, presence.address, decision.attempt);
        co_return;
    case Action::None:
        break;
    }
    ReleaseOperationSlot(app);
}

void RequestPresenceCheck(AppState& app, const char* trigger) {
    if (app.shuttingDown.load()) return;
    if (app.presenceInFlight.exchange(true)) return;
    try {
        PresenceCheckAsync(app, std::string(trigger));
    } catch (...) {
        app.presenceInFlight.store(false);
    }
}

// One registration is outstanding at a time. Re-arm before sampling so a
// detach or replacement during the read cannot disappear between waits.
class DockChanges {
    HKEY key = nullptr;
    winrt::handle changed;

public:
    DockChanges() = default;
    DockChanges(const DockChanges&) = delete;
    DockChanges& operator=(const DockChanges&) = delete;
    ~DockChanges() {
        if (key) RegCloseKey(key);
    }

    LSTATUS Arm() {
        if (key) {
            RegCloseKey(key);
            key = nullptr;
        }
        changed.attach(CreateEventW(nullptr, FALSE, FALSE, nullptr));
        if (!changed) return static_cast<LSTATUS>(GetLastError());
        // The volatile snapshot subkey may not have been created yet.
        for (auto path : {
                L"SYSTEM\\CurrentControlSet\\Services\\uke_battery\\Parameters\\PenDockLive",
                L"SYSTEM\\CurrentControlSet\\Services\\uke_battery\\Parameters",
                L"SYSTEM\\CurrentControlSet\\Services\\uke_battery"}) {
            auto status = RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_NOTIFY, &key);
            if (status == ERROR_FILE_NOT_FOUND) continue;
            if (status != ERROR_SUCCESS) return status;
            return RegNotifyChangeKeyValue(key, TRUE, REG_NOTIFY_CHANGE_NAME |
                                           REG_NOTIFY_CHANGE_LAST_SET, changed.get(), TRUE);
        }
        return ERROR_FILE_NOT_FOUND;
    }

    DWORD Wait(DWORD timeout) const {
        HANDLE events[] = {g_stopEvent, changed.get()};
        return WaitForMultipleObjects(changed ? 2 : 1, events, FALSE, timeout);
    }
};

void StartDeviceWatcher(AppState& app) {
    std::uint64_t target;
    {
        std::lock_guard<std::mutex> lock(app.attachMutex);
        target = app.options.address;
    }
    if (!target) return;
    try {
        const auto selector =
            BluetoothLEDevice::GetDeviceSelectorFromBluetoothAddress(
                target);
        app.deviceWatcher = DeviceInformation::CreateWatcher(selector);
        app.deviceAddedToken = app.deviceWatcher.Added(
            [appPtr = &app](const DeviceWatcher&,
                            const DeviceInformation& info) {
                try {
                    appPtr->logger.Info(
                        "event=device_watch_added id=" +
                        Quote(winrt::to_string(info.Id())) +
                        " name=" + Quote(winrt::to_string(info.Name())));
                } catch (...) {
                }
                RequestPresenceCheck(*appPtr, "device_watcher_added");
            });
        app.deviceUpdatedToken = app.deviceWatcher.Updated(
            [appPtr = &app](const DeviceWatcher&,
                            const DeviceInformationUpdate&) {
                RequestPresenceCheck(*appPtr, "device_watcher_updated");
            });
        app.deviceWatcher.Start();
        app.deviceWatcherStarted = true;
        app.logger.Info(
            "event=device_watcher_started address=" +
            FormatBluetoothAddress(target) +
            " note=\"presence events for the configured BLE address\"");
    } catch (winrt::hresult_error const& error) {
        app.logger.Warn("event=device_watcher_start_failed error=" +
                        Quote(winrt::to_string(error.message())));
    } catch (...) {
        app.logger.Warn("event=device_watcher_start_failed error=\"unknown\"");
    }
}

BOOL WINAPI ConsoleCtrlHandler(DWORD type) {
    switch (type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        if (g_stopEvent != nullptr) SetEvent(g_stopEvent);
        return TRUE;
    default:
        return FALSE;
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN &&
        AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* fp = nullptr;
        freopen_s(&fp, "CONOUT$", "w", stdout);
        freopen_s(&fp, "CONOUT$", "w", stderr);
    }

    Options options;
    if (!ParseOptions(argc, argv, &options)) {
        PrintUsage();
        return 2;
    }
    if (options.help) {
        PrintUsage();
        return 0;
    }
    if (options.probeAddressTest && (!options.once || !options.explicitAddress ||
        options.requireAttach || !options.durationSeconds)) {
        std::fprintf(stderr, "--probe-address-test requires --once --address --duration and no --repair/--require-attach\n");
        return 2;
    }
    UINT32 packageNameLength = 0;
    const bool packaged = GetCurrentPackageFullName(&packageNameLength, nullptr) ==
                          ERROR_INSUFFICIENT_BUFFER;
    if (packaged) {
        options.requireAttach = !options.probeAddressTest;
        if (options.logPath == kDefaultLogPath) {
            const DWORD size = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
            if (!size) return 3;
            std::wstring local(size, L'\0');
            const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local.data(), size);
            if (!length || length >= size) return 3;
            local.resize(length);
            options.logPath = (std::filesystem::path(local) / L"UkePen" / L"AutoPair.log").wstring();
        }
    }
    if (!options.addressText.empty()) {
        if (!ParseBluetoothAddress(options.addressText, &options.address)) {
            std::fprintf(stderr, "invalid pen BLE address: %s\n",
                         options.addressText.c_str());
            return 2;
        }
    } else {
        options.address = 0;
    }

    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (winrt::hresult_error const& error) {
        std::fprintf(stderr, "WinRT init failed: %ls\n",
                     error.message().c_str());
        return 3;
    }

    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_stopEvent == nullptr) {
        std::fprintf(stderr, "CreateEvent failed: %lu\n", GetLastError());
        return 3;
    }
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);

    auto app = std::make_unique<AppState>(options);
    if (!app->logger.Open(options.logPath)) {
        std::fprintf(stderr, "cannot open log file: %ls\n",
                     options.logPath.c_str());
        return 3;
    }

    /* A SYSTEM/boot task runs in session 0, where PairAsync was observed to
     * return AccessDenied (HANDOVER-PEN-2026-11-30 section 4).  Fail loudly
     * instead of retrying forever with no chance of success. */
    if (IsSessionZero()) {
        app->logger.Error(
            "event=fatal_session0 session=0 remediation=\"PairAsync/"
            "Custom.PairAsync return AccessDenied in the SYSTEM/session-0 "
            "context (HANDOVER-PEN-2026-11-30 section 4); install with "
            "-Trigger AtLogOn and run in the interactive user session\"");
        app->logger.Close();
        CloseHandle(g_stopEvent);
        g_stopEvent = nullptr;
        return 4;
    }

    const std::int64_t startedAtMs = NowMs();
    auto remaining = [&]() -> DWORD {
        if (!options.durationSeconds) return INFINITE;
        const auto deadline = startedAtMs + static_cast<std::int64_t>(options.durationSeconds) * 1000;
        return static_cast<DWORD>(std::clamp<std::int64_t>(deadline - NowMs(), 0, INFINITE - 1));
    };
    DockChanges dock;
    auto armDock = [&]() {
        const LSTATUS status = dock.Arm();
        if (status == ERROR_SUCCESS) return true;
        app->logger.Error("event=dock_notification_failed error=" + std::to_string(status));
        return false;
    };
    if (options.requireAttach && !armDock()) return 3;
    if (options.requireAttach && !options.explicitAddress) {
        app->logger.Info("event=waiting_for_charger_identity");
        for (;;) {
            ChargerPenState pen;
            if (ReadChargerPenState(&pen) && pen.HasDockIdentity()) {
                // Pin this interactive run to the pen identified by the charger.
                // The attempt gate rechecks both the dock and this address.
                options.address = pen.mac;
                app->options = options;
                app->core = AutoPairCore(MakeCoreConfig(options));
                break;
            }
            const DWORD wait = dock.Wait(remaining());
            if (wait == WAIT_FAILED) {
                app->logger.Error("event=dock_wait_failed error=" + std::to_string(GetLastError()));
                return 3;
            }
            if (wait == WAIT_OBJECT_0 || (wait == WAIT_TIMEOUT && !remaining())) {
                app->logger.Info("event=stop_without_docked_pen");
                return options.once && !options.dryRun ? 5 : 0;
            }
            if (wait == WAIT_OBJECT_0 + 1 && !armDock()) return 3;
        }
    }
    app->logger.Info(std::string("event=start version=") + kVersion +
                     " arch=" + kArchitecture +
                     " name=" + Quote(options.name) +
                     " address=" + FormatBluetoothAddress(options.address) +
                     " dry_run=" + (options.dryRun ? "1" : "0") +
                     " once=" + (options.once ? "1" : "0") +
                     " duration_s=" + std::to_string(options.durationSeconds) +
                     " poll_s=" + std::to_string(options.pollSeconds) +
                     " allow_name_only=" +
                     (options.allowNameOnly ? "1" : "0") +
                     " allow_address_only=" +
                     (options.allowAddressOnly ? "1" : "0") +
                     " require_attach=" +
                     (options.requireAttach ? "1" : "0") +
                     " log=" + Quote(NarrowUtf8(options.logPath)));

    RefreshChargerState(*app);

    std::int64_t watcherRunningSinceMs = 0;
    try {
        app->watcher = BluetoothLEAdvertisementWatcher();
        app->watcher.ScanningMode(BluetoothLEScanningMode::Passive);
        app->receivedToken = app->watcher.Received(
            [appPtr = app.get()](
                const BluetoothLEAdvertisementWatcher&,
                const BluetoothLEAdvertisementReceivedEventArgs& args) {
                try {
                    OnAdvertisementReceived(*appPtr, args);
                } catch (winrt::hresult_error const& error) {
                    appPtr->logger.Error(
                        "event=advertisement_handler_error error=" +
                        Quote(winrt::to_string(error.message())));
                } catch (...) {
                    appPtr->logger.Error(
                        "event=advertisement_handler_error error=\"unknown\"");
                }
            });
        app->stoppedToken = app->watcher.Stopped(
            [appPtr = app.get()](
                const BluetoothLEAdvertisementWatcher& watcher,
                const BluetoothLEAdvertisementWatcherStoppedEventArgs& args) {
                appPtr->logger.Warn(
                    "event=watcher_stopped status=" +
                    std::string(WatcherStatusName(watcher.Status())) +
                    " error=" +
                    std::to_string(static_cast<int>(args.Error())));
            });
        if (ShouldScan(*app)) {
            app->watcher.Start();
            watcherRunningSinceMs = NowMs();
            app->logger.Info("event=watcher_started scanning=Passive");
        }
    } catch (winrt::hresult_error const& error) {
        app->logger.Error("event=watcher_start_failed error=" +
                          Quote(winrt::to_string(error.message())));
    }

    StartDeviceWatcher(*app);
    RequestPresenceCheck(*app, "startup");
    const auto pollMs = static_cast<std::int64_t>(options.pollSeconds) * 1000;
    auto nextPresenceMs = NowMs() + pollMs;

    std::int64_t nextWatcherStartMs = 0;
    std::int64_t nextChargerRefreshMs = NowMs() + kChargerRefreshMs;
    std::uint32_t watcherRestartDelayMs = 1000;
    bool waitFailed = false;
    bool active = ShouldScan(*app);
    for (;;) {
        // While detached only a dock change, explicit stop or CLI deadline
        // can wake this worker. No detached timer coroutine outlives AppState.
        const DWORD wait = dock.Wait(active ? std::min<DWORD>(remaining(), 1000) : remaining());
        if (wait == WAIT_OBJECT_0) break;
        if (wait == WAIT_FAILED) {
            app->logger.Error("event=worker_wait_failed error=" + std::to_string(GetLastError()));
            waitFailed = true;
            break;
        }
        if (!remaining()) {
            app->logger.Info("event=duration_elapsed seconds=" +
                             std::to_string(options.durationSeconds));
            break;
        }
        if (wait == WAIT_OBJECT_0 + 1 && !armDock()) {
            waitFailed = true;
            break;
        }
        if (wait == WAIT_OBJECT_0 + 1 || NowMs() >= nextChargerRefreshMs) {
            RefreshChargerState(*app);
            nextChargerRefreshMs = NowMs() + kChargerRefreshMs;
        }
        const bool wasActive = active;
        active = ShouldScan(*app);
        if (active && (!wasActive || (pollMs && NowMs() >= nextPresenceMs))) {
            RequestPresenceCheck(*app, wasActive ? "poll" : "dock");
            nextPresenceMs = NowMs() + pollMs;
        }

        /* Pause continuous BLE advertisement scanning while the pen is already
         * paired and healthy, avoiding unnecessary bthserv / 2.4 GHz radio churn. */
        bool penPairedHealthy = false;
        {
            std::lock_guard<std::mutex> lk(app->coreMutex);
            penPairedHealthy = (app->core.phase() == Phase::Paired) ||
                               app->hidVerified.load();
        }

        BluetoothLEAdvertisementWatcherStatus status;
        try {
            status = app->watcher.Status();
        } catch (...) {
            status = BluetoothLEAdvertisementWatcherStatus::Aborted;
        }
        if (penPairedHealthy || !active) {
            if (status == BluetoothLEAdvertisementWatcherStatus::Started) {
                try { app->watcher.Stop(); } catch (...) {}
                watcherRunningSinceMs = 0;
            }
            continue;
        }
        if (status == BluetoothLEAdvertisementWatcherStatus::Started) {
            if (watcherRunningSinceMs == 0) watcherRunningSinceMs = NowMs();
            if (NowMs() - watcherRunningSinceMs >= 60000) {
                /* Stable for a minute: reset the flapping backoff. */
                watcherRestartDelayMs = 1000;
            }
            continue;
        }
        watcherRunningSinceMs = 0;
        if (NowMs() < nextWatcherStartMs) continue;

        try {
            app->watcher.Start();
            watcherRunningSinceMs = NowMs();
            app->logger.Info("event=watcher_restarted previous_status=" +
                             std::string(WatcherStatusName(status)) +
                             " retry_ms=" +
                             std::to_string(watcherRestartDelayMs));
            nextWatcherStartMs =
                NowMs() + static_cast<std::int64_t>(watcherRestartDelayMs);
            watcherRestartDelayMs =
                std::min<std::uint32_t>(watcherRestartDelayMs * 2, 30000);
        } catch (winrt::hresult_error const& error) {
            app->logger.Error("event=watcher_restart_failed error=" +
                              Quote(winrt::to_string(error.message())) +
                              " retry_ms=" +
                              std::to_string(watcherRestartDelayMs));
            nextWatcherStartMs =
                NowMs() + static_cast<std::int64_t>(watcherRestartDelayMs);
            watcherRestartDelayMs =
                std::min<std::uint32_t>(watcherRestartDelayMs * 2, 30000);
        }
    }

    app->shuttingDown.store(true);
    app->logger.Info("event=stop");
    if (app->deviceWatcherStarted) {
        try {
            app->deviceWatcher.Added(app->deviceAddedToken);
            app->deviceWatcher.Updated(app->deviceUpdatedToken);
            app->deviceWatcher.Stop();
        } catch (...) {
        }
    }
    try {
        app->watcher.Received(app->receivedToken);
        app->watcher.Stopped(app->stoppedToken);
        app->watcher.Stop();
    } catch (...) {
    }

    /* Give an in-flight probe/pair/verify a bounded chance to finish before
     * the process goes away; pairing itself is never cancelled just to exit. */
    for (int i = 0; i < 100 && app->operationInFlight.load(); ++i) {
        Sleep(100);
    }
    if (app->operationInFlight.load()) {
        app->logger.Warn("event=shutdown_with_operation_in_flight");
    }

    {
        std::lock_guard<std::mutex> lock(app->coreMutex);
        const Counters& c = app->core.counters();
        app->logger.Info(
            "event=summary advertisements=" +
            std::to_string(c.advertisements) +
            " presence_events=" + std::to_string(c.presenceEvents) +
            " ignored=" + std::to_string(c.ignored) +
            " rejected_evidence=" + std::to_string(c.rejectedEvidence) +
            " matched=" + std::to_string(c.matched) +
            " rotated=" + std::to_string(c.rotated) +
            " probes=" + std::to_string(c.probes) +
            " probe_failures=" + std::to_string(c.probeFailures) +
            " pair_requests=" + std::to_string(c.pairRequests) +
            " pair_bonds=" + std::to_string(c.pairBonds) +
            " pair_successes=" + std::to_string(c.pairSuccesses) +
            " already_paired=" + std::to_string(c.alreadyPaired) +
            " pair_failures=" + std::to_string(c.pairFailures) +
            " protection_failures=" + std::to_string(c.protectionFailures) +
            " hid_verifications=" + std::to_string(c.hidVerifications) +
            " hid_verify_failures=" +
            std::to_string(c.hidVerificationFailures) +
            " unusable_paired_checks=" +
            std::to_string(c.unusablePairedChecks) +
            " exhaustions=" + std::to_string(c.exhaustions));
    }

    const int exitCode = options.once && !options.dryRun && !app->hidVerified.load()
        ? (app->bondRetained.load() ? 6 : 5) : 0;
    app->logger.Close();
    CloseHandle(g_stopEvent);
    g_stopEvent = nullptr;
    /* The process is about to exit; leak the WinRT state rather than risk a
     * late threadpool callback racing destruction. */
    (void)app.release();
    return waitFailed ? 3 : exitCode;
}
