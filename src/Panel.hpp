#pragma once
// What the panel shows: one RGB LED per knob and per button, on the PCA9956B's 24 channels.
// Nothing here touches hardware - main() hands the frame to the driver - so it is plain constexpr.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Panel {

struct Rgb {
    std::uint8_t r{};
    std::uint8_t g{};
    std::uint8_t b{};

    [[nodiscard]] constexpr bool operator==(Rgb const&) const = default;
};

/// One RGB LED and the PCA9956B outputs (LEDn) its cathodes are on.
struct Led {
    std::string_view name;
    std::uint8_t     r;
    std::uint8_t     g;
    std::uint8_t     b;
};

inline constexpr std::size_t knobs   = 3;
inline constexpr std::size_t buttons = 5;

/// Board rev 3.0 (old_bare/214_psu_hmi, read from the PCB's nets): U3 pad -> net, and pad ->
/// LEDn from the PCA9956B data sheet, Fig 2 "Pin configuration for HTSSOP38" (md l.200: LED0..7
/// on pads 6..13, LED8..10 on 15..17, LED11/12 on 19/20, LED13..15 on 22..24, LED16..23 on
/// 26..33). The 2021 firmware drove knob 1, knob 2, button 1 and button 2 on the same channels.
/// The names are the panel's labels (front panel, 2026-10-13) where it has them.
inline constexpr std::array<Led, knobs + buttons> map{
  {
   {"VOLTAGE", 9, 10, 11},   // knob 1
    {"CURRENT", 6, 7, 8},     // knob 2
    {"knob 3", 3, 4, 5},
   {"CH1", 15, 16, 17},   // button 1, J4 (nets BU1_*)
    {"CH2", 0, 1, 2},      // button 2, J5 (nets BU2_*)
    {"button 3", 12, 13, 14},
   {"button 4", 21, 22, 23},
   {"button 5", 18, 19, 20},
   }
};

inline constexpr std::size_t channels = 24;

static_assert(
  [] {
      std::array<int, channels> uses{};
      for(auto const& led : map) {
          for(auto const ch : {led.r, led.g, led.b}) {
              if(ch >= channels) { return false; }
              ++uses[ch];
          }
      }
      for(auto const u : uses) {
          if(u != 1) { return false; }
      }
      return true;
  }(),
  "every PCA9956B output drives exactly one LED colour");

/// The colour wheel at `degrees`, full saturation and value.
[[nodiscard]] constexpr Rgb wheel(std::uint32_t degrees) {
    degrees %= 360;
    auto const rise = static_cast<std::uint8_t>((degrees % 60) * 255 / 60);
    auto const fall = static_cast<std::uint8_t>(255 - rise);
    switch(degrees / 60) {
    case 0:  return {255, rise, 0};
    case 1:  return {fall, 255, 0};
    case 2:  return {0, 255, rise};
    case 3:  return {0, fall, 255};
    case 4:  return {rise, 0, 255};
    default: return {255, 0, fall};
    }
}

static_assert(wheel(0)
                == Rgb{255,
                       0,
                       0}
              && wheel(120)
                   == Rgb{0,
                          255,
                          0}
              && wheel(240)
                   == Rgb{0,
                          0,
                          255}
              && wheel(360) == wheel(0));

/// The panel test the firmware does until the PSU has a protocol: a knob's LED walks round the
/// colour wheel as it is turned (a whole circle per 24 detents), its push switch turns the LED
/// off and on; a button steps its LED through off, red, green, blue, white; a long press on
/// either puts it back to the start.
class State {
public:
    static constexpr std::uint32_t degreesPerDetent = 15;

    static constexpr std::array<Rgb, 5> buttonColours{
      {
       {0, 0, 0},
       {255, 0, 0},
       {0, 255, 0},
       {0, 0, 255},
       {255, 255, 255},
       }
    };

    /// The knob's count as its encoder keeps it (wrapping).
    constexpr void knob(std::size_t   i,
                        std::uint32_t count) {
        knobs_[i].count = count;
    }

    constexpr void toggleKnob(std::size_t i) { knobs_[i].lit = !knobs_[i].lit; }

    constexpr void resetKnob(std::size_t i) {
        knobs_[i].zero = knobs_[i].count;
        knobs_[i].lit  = true;
    }

    constexpr void stepButton(std::size_t i) {
        buttons_[i] = static_cast<std::uint8_t>((buttons_[i] + 1) % buttonColours.size());
    }

    constexpr void resetButton(std::size_t i) { buttons_[i] = 0; }

    [[nodiscard]] constexpr Rgb knobColour(std::size_t i) const {
        auto const& k = knobs_[i];
        if(!k.lit) { return {}; }
        return wheel((k.count - k.zero) * degreesPerDetent);
    }

    [[nodiscard]] constexpr Rgb buttonColour(std::size_t i) const {
        return buttonColours[buttons_[i]];
    }

    /// The PWM values of all 24 channels, PWM0 first.
    [[nodiscard]] constexpr std::array<std::uint8_t,
                                       channels>
    frame() const {
        std::array<std::uint8_t, channels> out{};
        for(std::size_t i = 0; i < map.size(); ++i) {
            auto const c  = i < knobs ? knobColour(i) : buttonColour(i - knobs);
            out[map[i].r] = c.r;
            out[map[i].g] = c.g;
            out[map[i].b] = c.b;
        }
        return out;
    }

private:
    struct Knob {
        std::uint32_t count{};
        std::uint32_t zero{};
        bool          lit{true};
    };

    std::array<Knob, knobs>           knobs_{};
    std::array<std::uint8_t, buttons> buttons_{};
};

static_assert(
  [] {
      State s{};
      s.knob(0, 8);   // 120 degrees: green
      s.stepButton(1);
      auto const f = s.frame();
      return f[map[0].g] == 255 && f[map[0].r] == 0 && f[map[4].r] == 255
          && f[map[1].r] == 255;   // knob 2 still at 0: red
  }(),
  "knob 1 green, button 2 red, knob 2 red");

}   // namespace Panel
