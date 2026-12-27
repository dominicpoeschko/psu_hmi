#pragma once
// Shared by the firmware (Remote.hpp) and the host (tui/): what goes over uc_log's "control"
// duplex channel. Nothing but the standard library and aglio in here, so that both sides can
// include it. The messages are aglio-serialised variants in aglio::Packager frames.

#include <aglio/packager.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <variant>

namespace Protocol {

inline constexpr std::size_t leds     = 8;    ///< Panel::Map: knobs 1..3, then buttons 1..5
inline constexpr std::size_t channels = 24;   ///< the PCA9956B's outputs LED0..LED23

// ---- host -> panel -----------------------------------------------------------------------

/// One RGB LED (an index into Panel::Map) to this colour. The first Set takes the LEDs over from
/// the panel test, starting from what it showed.
struct SetLed {
    std::uint8_t led{};
    std::uint8_t r{};
    std::uint8_t g{};
    std::uint8_t b{};
};

/// One PCA9956B output (LEDn) to this PWM value, whatever LED it is wired to. Takes over as SetLed.
struct SetChannel {
    std::uint8_t channel{};
    std::uint8_t pwm{};
};

/// `remote` false: the knobs and buttons drive their LEDs again (the panel test); true: the
/// host's colours, starting from what is shown.
struct Mode {
    bool remote{};
};

/// Asks for a State.
struct Get {
    bool state{true};
};

using Command = std::variant<SetLed, SetChannel, Mode, Get>;

// ---- panel -> host -------------------------------------------------------------------------

/// Sent when asked for, and whenever anything in it changes.
struct State {
    bool                               remote{};   ///< the LEDs show the host's colours
    bool                               ledsUp{};   ///< the PCA9956B answers
    std::array<std::uint8_t, channels> pwm{};      ///< what each output is set to
    std::uint32_t                      open{};     ///< the PCA9956B's error flags, bit n: LEDn
    std::uint32_t                      shorted{};
    std::array<std::int32_t, 3>        knobs{};     ///< detents since boot
    std::uint8_t                       pressed{};   ///< bit 0..4: button 1..5, bit 5..7: knob 1..3

    [[nodiscard]] constexpr bool operator==(State const&) const = default;
};

using Report = std::variant<State>;

// ---- framing -------------------------------------------------------------------------------

/// CRC-16/CCITT-FALSE, in software on both sides so that they cannot disagree.
struct Crc {
    using type = std::uint16_t;

    static constexpr type calc(std::span<std::byte const> data) {
        std::uint32_t crc = 0xFFFF;
        for(auto const byte : data) {
            crc ^= static_cast<std::uint32_t>(byte) << 8U;
            for(int bit = 0; bit < 8; ++bit) {
                crc = ((crc & 0x8000U) != 0 ? (crc << 1U) ^ 0x1021U : crc << 1U) & 0xFFFFU;
            }
        }
        return static_cast<type>(crc);
    }
};

struct PackagerConfig {
    using Crc                                   = Protocol::Crc;
    using Size_t                                = std::uint8_t;
    static constexpr std::uint16_t packageStart = 0x55AA;
    static constexpr Size_t        maxSize      = 80;
};

using Packager = aglio::Packager<PackagerConfig>;

}   // namespace Protocol
