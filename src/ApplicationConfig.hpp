#pragma once
#include "HWConfig.hpp"

#include <chip/atsam_common/CAN.hpp>
#include <chip/atsam_common/EIC.hpp>
#include <chip/atsam_common/ImageCheck.hpp>
#include <chip/atsam_common/SamPushButton.hpp>
#include <chip/atsam_common/SamQuadratureEncoder.hpp>
#include <chip/atsam_common/Sercom_I2CQueued.hpp>
#include <chrono>
#include <kvasir/Devices/I2C/Bus.hpp>
#include <kvasir/Devices/I2C/Device.hpp>
#include <kvasir/Devices/I2C/chips/Pca9956b.hpp>
#include <kvasir/Runtime/ImageCheck.hpp>
#include <kvasir/Runtime/Standard.hpp>
#include <kvasir/StartUp/StartUp.hpp>

using Clock = HW::SystickClock;
// the fault handler, the stack protector, a boot-loop guard and the boot report (kvasir/Runtime/Standard.hpp)
using Runtime = Kvasir::Runtime::Standard<Clock>;

/// The NVIC priority of the EIC interrupt, which all encoders share (the switches are polled, debounced).
inline constexpr int eicPriorityValue = 2;

// Every switch on the board has a 10 nF capacitor on its line, but a contact still bounces for
// milliseconds: debounced by polling (PushButton's debouncePress / debounceRelease), with no EXTINT
// line (SamPushButton's debounced mode). The release time is longer than the
// longest drop-out the water_mix board's tactile switch showed (8 ms); not measured here yet.
template<bool ActiveLow>
struct ButtonConfig {
    static constexpr auto useHit          = true;
    static constexpr auto useShortRelease = true;
    static constexpr auto useLong         = true;
    static constexpr auto useLongRelease  = true;
    static constexpr auto longPressTime   = std::chrono::milliseconds{700};
    static constexpr auto debouncePress   = std::chrono::milliseconds{5};
    static constexpr auto debounceRelease = std::chrono::milliseconds{20};
    static constexpr auto invert          = ActiveLow;
    // every switch line has its pull resistor on the board (HWConfig.hpp)
    static constexpr auto pull = Kvasir::Io::PullConfiguration::pullNone;
};

// A and B are high while their contact is closed and pulled down by the board otherwise; the
// internal pull-up would hold an open A at about a third of the supply. Both lines are EXTINT
// lines (A: EXTINT11/4/3, B: PA12 EXTINT12, PB09 EXTINT9, PB08 EXTINT8 - SAM C21 data sheet
// DS60001479M Table 6-2), decoded as quadrature: a bounce of one contact steps the state back
// and forth and counts nothing. A whole quadrature cycle per detent with A and B open (low) in
// it: both knobs read A = B = 0 at rest on the board (PORT.IN), and rgb_rotary's COM-10982 showed
// A pulsing once per click.
struct RotaryConfig {
    static constexpr unsigned stepsPerDetent = 4;
    static constexpr unsigned restState      = 0b00;
    static constexpr auto     eicPriority    = eicPriorityValue;
    static constexpr auto     pull           = Kvasir::Io::PullConfiguration::pullNone;
};

template<typename A, typename B>
using Knob = Kvasir::SamQuadratureEncoder<A, B, std::uint32_t, RotaryConfig>;

template<typename Pin, bool ActiveLow>
using Switch = Kvasir::SamPushButton<Clock, Pin, 4, ButtonConfig<ActiveLow>>;

using Knob1 = Knob<HW::Pin::sw1_ro_a, HW::Pin::sw1_ro_b>;
using Knob2 = Knob<HW::Pin::sw2_ro_a, HW::Pin::sw2_ro_b>;
using Knob3 = Knob<HW::Pin::sw3_ro_a, HW::Pin::sw3_ro_b>;

// the knobs' push switches: high while pressed
using KnobButton1 = Switch<HW::Pin::sw1_button, false>;
using KnobButton2 = Switch<HW::Pin::sw2_button, false>;
using KnobButton3 = Switch<HW::Pin::sw3_button, false>;

// the five panel buttons: low while pressed
using Button1 = Switch<HW::Pin::bu1_button, true>;
using Button2 = Switch<HW::Pin::bu2_button, true>;
using Button3 = Switch<HW::Pin::bu3_button, true>;
using Button4 = Switch<HW::Pin::bu4_button, true>;
using Button5 = Switch<HW::Pin::bu5_button, true>;

using Eic = Kvasir::EIC::EicBase;

using I2C = Kvasir::Sercom::I2C::I2CBehaviorQueued<HW::I2CConfig, Clock, 2, 16>;

// U3: AD0..AD2 on ground is address 0x01 (PCA9956B data sheet Table 5, md l.319), REXT 2.2 k (R21).
// 0x01 is in the I2C-bus's reserved block (the data sheet's Remark under Table 5 says to use those
// "with caution"): the board strapped it, and U3 is alone on its bus.
// The diagnostics variant reads EFLAG0..5 too, so an open or shorted LED is named by its channel.
using Pca = Kvasir::I2C::Chips::Pca9956bDiagnostics<Kvasir::I2C::Address7::reserved(0x01),
                                                    Kvasir::Units::ohm(2200)>;

using Leds   = Kvasir::I2C::Device<I2C, Clock, Pca>;
using LedBus = Kvasir::I2C::Bus<I2C, Clock, Leds>;

// The flash self-check (IMAGE_CRC): the DSU computes the CRC-32 over the image, 2 KiB every 50 ms from the main loop
// (a pass of the ~20 KB image in about half a second), and once in full before the loop. A mismatch is a panic in
// release and release_log (PSU_HMI_IMAGE_PANIC, CMakeLists.txt), a crit line in debug and
// sanitize.
using ImageCheck = Kvasir::ImageCheck::Checker<Kvasir::ImageCheck::SamDsu<>,
                                               Kvasir::ImageCheck::Paced<Clock, 50, 2048>>;
#if defined(PSU_HMI_IMAGE_PANIC) && PSU_HMI_IMAGE_PANIC
template<>
struct Kvasir::ImageCheck::MismatchReaction<Kvasir::Tag::User> {
    using type = Kvasir::ImageCheck::OnMismatch::Panic;
};
#endif

using Can = Kvasir::CAN::CANBehavior<HW::CANConfig, Clock>;
// NBTP as solved: prescaler 1, 1 + 12 + 3 quanta (sample point 13/16 = 81.25 %), jump width 3
// (NBTP 0x04000B02). The candleLight samples later ("tq 125 prop-seg 6 phase-seg1 7 phase-seg2 2",
// 87.5 %); bitTiming() refuses that phase segment 2 of two quanta (NTSEG2 1).
static_assert(Can::timing.nbrp == 0 && Can::timing.ntseg1 == 11 && Can::timing.ntseg2 == 2
                && Can::timing.nsjw == 2,
              "the expected CAN bit timing");

// Eic is the EIC's clock and enable; every knob brings its own EXTINT lines (pin, sense, filter)
// and its share of the EIC interrupt; every switch only its pin (debounced: handler() polls it).
using Startup = Kvasir::Startup::Startup<HW::ClockSettings,
                                         Clock,
                                         HW::ComBackend,
                                         Runtime,
                                         HW::PinConfig,
                                         Eic,
                                         Knob1,
                                         Knob2,
                                         Knob3,
                                         KnobButton1,
                                         KnobButton2,
                                         KnobButton3,
                                         Button1,
                                         Button2,
                                         Button3,
                                         Button4,
                                         Button5,
                                         I2C,
                                         Can>;
