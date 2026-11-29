// SPDX-License-Identifier: GPL-3.0-or-later
// Offline Windows transport-independent bring-up component. No device I/O.
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include "vendor/nvt_touch_core.hpp"
#include "vendor/touch-thp-packet.hpp"

namespace {
using Packet = std::array<std::uint8_t, uke_touch::frame_size>;
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// Only the already-inspected O82 CSOT calibration is admitted here. This does
// not establish that the currently connected tablet is using this panel.
nvt::Geometry read_geometry(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::string data(36228, '\0');
    require(bool(input.read(data.data(), data.size())) && input.peek() == EOF,
            "Unqualified O82 configuration size");
    std::array<unsigned char, 32> digest{};
    BCRYPT_ALG_HANDLE provider{};
    require(BCryptOpenAlgorithmProvider(&provider, BCRYPT_SHA256_ALGORITHM,
                                       nullptr, 0) >= 0, "SHA256 provider unavailable");
    const auto status = BCryptHash(provider, nullptr, 0,
        reinterpret_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()),
        digest.data(), static_cast<ULONG>(digest.size()));
    BCryptCloseAlgorithmProvider(provider, 0);
    require(status >= 0, "SHA256 failed");
    constexpr std::array<unsigned char, 32> expected{
        0xc0,0x2d,0x19,0x56,0xda,0x37,0x14,0xbb,0xd9,0xa1,0x9f,0x14,0xca,0x81,0x47,0x31,
        0xcf,0xfd,0x4e,0x24,0x42,0x67,0x7a,0x83,0xd5,0xe0,0x71,0xea,0x54,0x7a,0x06,0x16};
    require(digest == expected, "O82 configuration digest mismatch");
    nvt::Geometry geometry;
    geometry.width = 32000;
    geometry.height = 21360;
    for (unsigned axis = 0; axis < 2; ++axis) {
        const std::string key = axis ? "default_mapping_y={" : "default_mapping_x={";
        auto begin = data.find(key);
        require(begin != std::string::npos, "OEM mapping missing");
        begin += key.size();
        const auto end = data.find('}', begin);
        require(end != std::string::npos && end - begin <= 20000, "OEM mapping size invalid");
        auto numbers = data.substr(begin, end - begin);
        for (char& character : numbers)
            if (character == ',' || character == '\\') character = ' ';
        std::istringstream values(numbers);
        for (unsigned node = 0; node < 2400; ++node) {
            int value{};
            require(bool(values >> value) && value > 0 && value < (axis ? 3200 : 2136),
                    "OEM mapping value invalid");
            const auto row = node / 60, column = node % 60;
            if (axis) {
                if (!row) geometry.columns[column] = value;
                else require(geometry.columns[column] == value, "Nonseparable column mapping");
            } else {
                if (!column) geometry.rows[row] = value;
                else require(geometry.rows[row] == value, "Nonseparable row mapping");
            }
        }
        int extra{};
        require(!(values >> extra) && values.eof(), "Unexpected mapping tail");
    }
    require(std::is_sorted(geometry.rows.begin(), geometry.rows.end()) &&
            std::is_sorted(geometry.columns.begin(), geometry.columns.end()),
            "Unordered OEM mapping");
    return geometry;
}

Packet read_reference(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    Packet result{};
    require(bool(input.read(reinterpret_cast<char*>(result.data()), result.size())) &&
            input.peek() == EOF, "Reference must be exactly one 5432-byte THP frame");
    require(uke_touch::decode(result).has_value(), "Invalid reference frame");
    return result;
}

void validate_slots(const std::vector<nvt::Slot>& slots, const nvt::Geometry& geometry) {
    require(slots.size() <= nvt::kFingerSlots, "Contact count exceeds slot bounds");
    std::array<bool, nvt::kFingerSlots> used{};
    for (const auto& slot : slots) {
        require(slot.number >= 0 && slot.number < nvt::kFingerSlots && !used[slot.number],
                "Invalid or duplicate slot");
        used[slot.number] = true;
        require(slot.tracking_id >= 0 && slot.contact.x >= 0 && slot.contact.x < geometry.width &&
                slot.contact.y >= 0 && slot.contact.y < geometry.height, "Contact outside admitted bounds");
    }
}

// Synthetic packets are used only to test rejection/bounds and host processing.
// They do not prove that any real firmware capture matches this protocol.
Packet synthetic_packet(const nvt::Matrix& matrix, unsigned counter) {
    Packet packet{};
    auto* h = packet.data() + 256;
    const auto put16 = [](std::uint8_t* p, unsigned v) {p[0] = v & 255; p[1] = (v >> 8) & 255;};
    const auto put32 = [](std::uint8_t* p, unsigned v) {
        for (unsigned i = 0; i < 4; ++i) p[i] = (v >> (8 * i)) & 255;
    };
    h[0] = 0xa5; h[1] = 0x61;
    put16(h + 2, counter); put16(h + 12, 65535);
    put32(h + 8, 0x4bf); put32(h + 16, ~0x4bfU);
    h[24] = 4; h[48] = 60; h[49] = 40; h[56] = 3;
    for (unsigned i = 0; i < matrix.size(); ++i)
        put16(h + 64 + i * 2, static_cast<std::uint16_t>(matrix[i]));
    unsigned sum{};
    for (unsigned i = 0; i < 0x4bf * 4; i += 2) sum += uke_touch::le16(h + 20 + i);
    put16(h + 20 + 0x4bf * 4 - 2, 0U - sum);
    return packet;
}

void self_test(const nvt::Geometry& geometry) {
    nvt::Matrix matrix{};
    matrix[0] = -123; matrix[2399] = 32767;
    auto packet = synthetic_packet(matrix, 65535);
    auto frame = uke_touch::decode(packet);
    require(frame && frame->matrix == matrix && frame->counter == 65535, "Signed matrix roundtrip failed");
    for (const std::size_t length : {0U, 824U, 5431U}) {
        bool rejected{};
        try { (void)uke_touch::decode(std::span(packet).first(length)); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "Truncated/wrong-format packet accepted");
    }
    for (const std::size_t index : {256U, 264U, 268U, 272U, 280U, 304U, 305U, 312U, 320U}) {
        auto damaged = packet;
        damaged[index] ^= 0x80;
        require(!uke_touch::decode(damaged), "Corrupt packet accepted");
    }
    uke_touch::Watchdog watchdog;
    packet.fill(0xfd);
    for (unsigned i = 0; i < 10; ++i) require(!watchdog.observe(packet), "Early watchdog trigger");
    require(watchdog.observe(packet) == 0xfd, "Watchdog threshold failed");
    packet[0] = 0;
    require(!watchdog.observe(packet) && watchdog.consecutive == 0, "Watchdog reset failed");
    require(uke_touch::display_y(0, geometry.height) == geometry.height - 1 &&
            uke_touch::display_y(geometry.height - 1, geometry.height) == 0, "Y transform failed");
    nvt::TouchCore core(geometry);
    matrix.fill(0);
    require(core.process(matrix, std::uint16_t{0}, 4).slots.empty(), "Reference generated contacts");
    std::size_t peak_slots{};
    for (unsigned iteration = 0; iteration < 24; ++iteration) {
        for (int row = 0; row < nvt::kRows; ++row)
            for (int column = 0; column < nvt::kColumns; ++column) {
                const double r = row - 20., c = column - 30.;
                matrix[row * nvt::kColumns + column] = static_cast<int>(1800 * std::exp(-(r*r+c*c)/3.));
            }
        const auto result = core.process(matrix, static_cast<std::uint16_t>(iteration), 4);
        validate_slots(result.slots, geometry);
        peak_slots = std::max(peak_slots, result.slots.size());
    }
    require(peak_slots > 0, "Synthetic contact was never detected");
    matrix.fill(0);
    for (unsigned i = 0; i < 30; ++i) (void)core.process(matrix, static_cast<std::uint16_t>(i + 30), 4);
    require(core.process(matrix, std::uint16_t{61}, 4).slots.empty(), "Synthetic release did not clear contacts");
    std::cout << "PASS: protocol corruption/length rejection, signed matrix, watchdog, calibrated geometry, "
                 "synthetic contact/release and slot bounds; physical device UNVERIFIED\n";
}

int replay(const nvt::Geometry& geometry, const std::filesystem::path& reference_path,
           const std::filesystem::path& capture_path) {
    const auto reference = *uke_touch::decode(read_reference(reference_path));
    nvt::TouchCore core(geometry);
    const auto reset = [&] {core.reset(); (void)core.process(reference.matrix, reference.counter, reference.scan_mode);};
    reset();
    std::ifstream capture(capture_path, std::ios::binary);
    require(capture.is_open(), "Cannot open capture file");
    Packet packet{};
    unsigned long long index{}, rejected{};
    for (;;) {
        capture.read(reinterpret_cast<char*>(packet.data()), packet.size());
        const auto count = capture.gcount();
        if (!count) {require(capture.eof(), "Capture read failed"); break;}
        require(count == static_cast<std::streamsize>(packet.size()), "Truncated final capture frame");
        const auto frame = uke_touch::decode(packet);
        std::cout << "{\"frame\":" << index++ << ",\"valid\":" << (frame ? "true" : "false");
        if (!frame) {++rejected; reset(); std::cout << ",\"contacts\":[]}\n"; continue;}
        const auto result = core.process(frame->matrix, frame->counter, frame->scan_mode);
        validate_slots(result.slots, geometry);
        std::cout << ",\"counter\":" << frame->counter << ",\"contacts\":[";
        bool first = true;
        for (const auto& slot : result.slots) {
            if (!first) std::cout << ',';
            first = false;
            std::cout << "{\"slot\":" << slot.number << ",\"id\":" << slot.tracking_id
                      << ",\"x\":" << slot.contact.x << ",\"y\":"
                      << uke_touch::display_y(slot.contact.y, geometry.height) << '}';
        }
        std::cout << "]}\n";
    }
    std::cerr << "Offline replay frames=" << index << ", rejected=" << rejected
              << "; no hardware or Windows input injection performed\n";
    return rejected ? 2 : 0;
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 3 && std::wstring(argv[1]) == L"--self-test") {
            self_test(read_geometry(argv[2])); return 0;
        }
        if (argc != 4) {
            std::cerr << "Usage: uke-thp-replay.exe CONFIG REFERENCE_5432_BYTES CAPTURE_RAW_FRAMES\n"
                         "       uke-thp-replay.exe --self-test CONFIG\n";
            return 1;
        }
        return replay(read_geometry(argv[1]), argv[2], argv[3]);
    } catch (const std::exception& error) {
        std::cerr << "ERROR: " << error.what() << '\n'; return 1;
    }
}
