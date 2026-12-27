#include "ApplicationConfig.hpp"
#include "Panel.hpp"
#include "Remote.hpp"
//

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <kvasir/StartUp/StartUp.hpp>
#include <kvasir/Util/Periodic.hpp>
#include <kvasir/Util/Rollover.hpp>
#include <kvasir/Util/using_literals.hpp>
#include <span>
#include <string_view>

namespace {

/// The LED current, IREFALL: 2 mA (code 20 at 2.2 k; PCA9956B 7.3.13.1). Every LED is on +12 V,
/// so a lit channel burns ~10 V x 2 mA in U3 - 0.5 W with all 24 at full PWM.
constexpr auto ledCurrent = Kvasir::Units::milliAmp(2);

/// The bring-up ping on CAN: a frame to CanPingId is answered on CanPongId with its own data.
constexpr std::uint32_t canPingId = 0x7F0;
constexpr std::uint32_t canPongId = 0x7F1;

/// CLRERR this long after each bring-up: until the PWM values are in, every channel is in PWM
/// mode at IREF 0 and reports itself open (Pca9956b::Status::error()).
constexpr std::chrono::seconds clearErrorsAfter{1};

std::string_view name(auto type) {
    using T = decltype(type);
    switch(type) {
    case T::hit:          return "down";
    case T::releaseShort: return "up (short)";
    case T::longPress:    return "held";
    case T::releaseLong:  return "up (after long press)";
    }
    return "?";
}

/// The PCA9956B outputs named in `mask` (bit n: LEDn), by the LED and colour they drive.
void logChannels(std::string_view what,
                 std::uint32_t    mask) {
    for(auto const& led : Panel::map) {
        for(auto [ch, colour] :
            {
              std::pair{led.r,   std::string_view{"red"}},
              std::pair{led.g, std::string_view{"green"}},
              std::pair{led.b,  std::string_view{"blue"}}
        })
        {
            if((mask >> ch) & 1U) {
                UC_LOG_W("PCA9956B: LED{} ({} {}) {}", ch, led.name, colour, what);
            }
        }
    }
}

}   // namespace

int main() {
    // the boot line (version, reset cause, what the run before ended in) came from Boot::Report before main

    // the whole image once before the outputs come up; the main loop goes on in chunks
    [[maybe_unused]] auto const dsuStart = Clock::now();
    ImageCheck::runPass();
    [[maybe_unused]] auto const dsuTime
      = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - dsuStart);
#ifndef PSU_HMI_IMAGE_PANIC
    {
        // bench variants: the DSU against the CPU over the same bytes (the backend's check on the board)
        using Software    = Kvasir::ImageCheck::Checker<Kvasir::ImageCheck::Software<>>;
        auto const start  = Clock::now();
        auto const result = Software::runPass();
        UC_LOG_I(
          "image check: dsu 0x{:08x} ({}, {}), software 0x{:08x} ({}, {}), descriptor 0x{:08x}",
          ImageCheck::lastCrc(),
          Kvasir::ImageCheck::name(ImageCheck::lastResult()),
          dsuTime,
          Software::lastCrc(),
          Kvasir::ImageCheck::name(result),
          std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start),
          static_cast<std::uint32_t>(ImageCheck::descriptor().crc));
    }
#endif

    // out of reset (held there since the pin configuration); the part wants 1.5 ms before the
    // first transaction (section 7.5), the driver waits its StartupDelay
    apply(set(HW::Pin::pca_reset{}));

    LedBus bus{};
    auto&  leds = bus.get<Leds>();
    leds.set<Pca::IrefAll>(Pca::iref(ledCurrent));

    Panel::State panel{};
    // tui/ over the "control" duplex channel: colours set from the PC, and what the panel reads
    Remote<HW::ComBackend::DuplexChannel<0>> remote{};
    std::uint8_t                             pressed{};   // Protocol::State::pressed
    auto const                               holdBit = [&](unsigned bit, auto type) {
        using T         = decltype(type);
        auto const mask = static_cast<std::uint8_t>(1U << bit);
        if(type == T::hit) { pressed = static_cast<std::uint8_t>(pressed | mask); }
        if(type == T::releaseShort || type == T::releaseLong) {
            pressed = static_cast<std::uint8_t>(pressed & ~mask);
        }
    };

    std::array<std::uint32_t, Panel::knobs> knobCounts{Knob1::cnt.load(),
                                                       Knob2::cnt.load(),
                                                       Knob3::cnt.load()};
    for(std::size_t i = 0; i < Panel::knobs; ++i) {
        panel.knob(i, knobCounts[i]);
        panel.resetKnob(i);
    }

    std::uint16_t           bringUp{};
    Kvasir::Deadline<Clock> clearErrors{};
    Pca::Status::Sample     lastStatus{};
    bool                    statusSeen{};
    std::uint32_t           lastOpen{};
    std::uint32_t           lastShorted{};
    std::uint32_t           lastSkipped{};

    while(true) {
        auto const now = Clock::now();

        auto const knob = [&](std::size_t i, std::uint32_t count) {
            if(count == knobCounts[i]) { return; }
            using Count      = Kvasir::Rollover<std::uint32_t>;
            auto const delta = Count{count} - Count{knobCounts[i]};
            knobCounts[i]    = count;
            panel.knob(i, count);
            // signed: a knob turned back past its start reads -1, not 4294967295
            UC_LOG_D("knob {}: {} detent(s), count {}",
                     i + 1,
                     delta,
                     static_cast<std::int32_t>(count));
        };
        knob(0, Knob1::cnt.load());
        knob(1, Knob2::cnt.load());
        knob(2, Knob3::cnt.load());

        // changes of both lines of a knob at once: an edge the EIC interrupt was too late for
        auto const skipped = Knob1::skipped.load() + Knob2::skipped.load() + Knob3::skipped.load();
        if(skipped != lastSkipped) {
            UC_LOG_W("knobs: {} edge(s) skipped so far ({} {} {})",
                     skipped,
                     Knob1::skipped.load(),
                     Knob2::skipped.load(),
                     Knob3::skipped.load());
            lastSkipped = skipped;
        }

        auto const knobButton = [&](std::size_t i) {
            return [&, i](auto type) {
                UC_LOG_D("knob {} switch: {}", i + 1, name(type));
                holdBit(static_cast<unsigned>(Panel::buttons + i), type);
                using T = decltype(type);
                if(type == T::releaseShort) { panel.toggleKnob(i); }
                if(type == T::longPress) { panel.resetKnob(i); }
            };
        };
        KnobButton1::handler(knobButton(0));
        KnobButton2::handler(knobButton(1));
        KnobButton3::handler(knobButton(2));

        auto const button = [&](std::size_t i) {
            return [&, i](auto type) {
                UC_LOG_D("button {}: {}", i + 1, name(type));
                holdBit(static_cast<unsigned>(i), type);
                using T = decltype(type);
                if(type == T::releaseShort) { panel.stepButton(i); }
                if(type == T::longPress) { panel.resetButton(i); }
            };
        };
        Button1::handler(button(0));
        Button2::handler(button(1));
        Button3::handler(button(2));
        Button4::handler(button(3));
        Button5::handler(button(4));

        // the whole frame every turn: set() sends nothing for a value the driver already holds
        auto const frame = remote.active() ? remote.frame() : panel.frame();
        leds.set<Pca::Pwm>(frame);

        if(leds.broughtUp(bringUp)) {
            UC_LOG_I("PCA9956B: up (bring-up {})", bringUp);
            clearErrors.restart(clearErrorsAfter, now);
        }
        if(leds.answering() && clearErrors.expired(now)) {
            leds.set<Pca::Mode2>(Pca::clrErr);
            clearErrors.stop();
        }
        if(leds.fresh<Pca::Status>()) {
            auto const& s = leds.latest<Pca::Status>();
            if(!statusSeen || s.mode2 != lastStatus.mode2) {
                statusSeen = true;
                lastStatus = s;
                if(s.overTemperature()) { UC_LOG_E("PCA9956B: over temperature, outputs off"); }
                UC_LOG_D("PCA9956B: MODE2 {:#04x}, error {}", s.mode2, s.error());
            }
        }
        // which outputs the ERROR flag is about, once the CLRERR has made it mean something
        if(leds.fresh<Pca::Errors>() && clearErrors.isStopped()) {
            auto const& e = leds.latest<Pca::Errors>();
            if(e.open() != lastOpen || e.shorted() != lastShorted) {
                lastOpen    = e.open();
                lastShorted = e.shorted();
                logChannels("open", lastOpen);
                logChannels("shorted", lastShorted);
            }
        }

        // Nothing is spoken on the bus yet - the PSU channel module (psu302) has no CAN protocol.
        // Frames are logged so the bus can be seen during bring-up, and a ping is answered: a
        // frame to CanPingId comes back on CanPongId with the same data (`cansend can0 7F0#...`).
        if(auto const msg = Can::recv(); msg) {
            UC_LOG_D(
              "can: id {:#x}, {} byte(s) {}",
              msg->id(),
              msg->size(),
              std::span{msg->data.data(), std::min<std::size_t>(msg->size(), msg->data.size())});
            if(msg->id() == canPingId) {
                auto pong = *msg;
                pong.setId(canPongId);
                // only the DLC: the rest of the received R1 word (timestamp, filter index) has no
                // meaning in a TX element
                pong.setSize(static_cast<std::uint8_t>(msg->size()));
                if(!Can::send(pong)) { UC_LOG_W("can: tx queue full, pong dropped"); }
            }
        }

        remote.turn(Protocol::State{
          .remote  = remote.active(),
          .ledsUp  = leds.answering(),
          .pwm     = frame,
          .open    = lastOpen,
          .shorted = lastShorted,
          .knobs   = {static_cast<std::int32_t>(knobCounts[0]),
                      static_cast<std::int32_t>(knobCounts[1]),
                      static_cast<std::int32_t>(knobCounts[2])},
          .pressed = pressed
        });

        // the queued master's own turn, before the parts' (kvasir_devices I2C/Bus.hpp turn()): it starts what was
        // queued during a NAK's settle (else it waits for the engine's 2 s in-flight timeout) and runs the transfer
        // timeout, the stuck-SDA recovery and the dead-bus watch. This loop runs no Hook::MainLoop, where the master's
        // Extends would put it.
        I2C::turn();
        bus.turn();
        ImageCheck::turn();
        Runtime::StackProtector::turn();
        Runtime::Guard::turn();   // the boot guard: a run this long is healthy
    }
}

template struct Kvasir::Startup::Start<Startup>;
