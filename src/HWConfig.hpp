#pragma once

// uc_log.hpp reads kvasir_config.hpp (log sink, log clock) before anything else; every other header in
// any order.
#include "chip/chip.hpp"
#include "uc_log/uc_log.hpp"

namespace HW {
static constexpr auto crystalSpeed
  = 8'000'000;   // Y1, an 8 MHz ceramic resonator (muRata CSTxExxV)

using ComBackend = uc_log::ComBackend<uc_log::Tag::User>;

/// The board, psu_hmi rev 3.0 (old_bare/214_psu_hmi, KiCad): U1 ATSAMC21G17A in QFN-48, the
/// pin numbers below are its pads (SAM C20/C21 data sheet DS60001479M, Table 6-2, column SAM
/// C21G).
namespace Pin {
    // The three RGB rotary encoders (SparkFun COM-10982). Common pin C on 3V3, A and B each 10 k
    // to ground behind 10 k / 10 nF: high while the contact is closed. The push switch and the
    // LED anodes share pin 5 on +12 V; the switch reaches the MCU through a 10 k / 10 k / 10 k
    // divider (4 V while pressed, R9/R11/R13), so also high while pressed.
    using sw1_ro_a   = decltype(makePinLocation(Kvasir::Io::portB, Kvasir::Io::pin11));   // 20
    using sw1_ro_b   = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin12));   // 21
    using sw1_button = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin13));   // 22
    using sw2_ro_a   = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin4));    // 9
    using sw2_ro_b   = decltype(makePinLocation(Kvasir::Io::portB, Kvasir::Io::pin9));    // 8
    using sw2_button = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin5));    // 10
    using sw3_ro_a   = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin3));    // 4
    using sw3_ro_b   = decltype(makePinLocation(Kvasir::Io::portB, Kvasir::Io::pin8));    // 7
    using sw3_button = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin6));    // 11

    // The five RGB buttons on J4..J8 (1 GND, 2 switch, 3 B, 4 G, 5 R, 6 +12 V): the switch line
    // is pulled up to 3V3 (10 k, 10 nF) and reaches the MCU through 220 R - low while pressed.
    using bu1_button = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin10));   // 15
    using bu2_button = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin2));    // 3
    using bu3_button = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin0));    // 1
    using bu4_button = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin1));    // 2
    using bu5_button = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin7));    // 12

    // U3, the PCA9956B LED driver: SERCOM0 PAD0/PAD1 (function C), 10 k pull-ups, 220 R in
    // series; RESET has no pull-up on the board.
    using sda       = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin8));    // 13
    using scl       = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin9));    // 14
    using pca_reset = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin11));   // 16

    // U4 TCAN332 to J3 (1 GND, 2 CAN_L, 3 CAN_H, 4 +12 V in).
    using can_tx = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin24));   // 33
    using can_rx = decltype(makePinLocation(Kvasir::Io::portA, Kvasir::Io::pin25));   // 34

    // LS1, a piezo transducer (TDK PS1240) switched to 3V3 by Q1 (P-MOSFET): on while low.
    using piezo = decltype(makePinLocation(Kvasir::Io::portB, Kvasir::Io::pin2));   // 47

    // J1 "UART" (1 GND, 2 RX, 3 TX): SERCOM5 PAD3/PAD2 (function D). Unused: chip_atsamc21 has
    // no USART driver yet, the log goes over RTT.
    using debug_tx = decltype(makePinLocation(Kvasir::Io::portB, Kvasir::Io::pin22));   // 37
    using debug_rx = decltype(makePinLocation(Kvasir::Io::portB, Kvasir::Io::pin23));   // 38

    // TP1..TP5 on PA16..PA20 (25..29); PB10 (19), PA21..PA23 (30..32), PA27 (39), PA28 (41) and
    // PB03 (48) are not connected.
}   // namespace Pin

struct ClockSettings {
    /// XOSC 8 MHz -> DPLL96M at 48 MHz -> GCLK0 through chip_atsamc21's Tree (chip/ClockTree.hpp),
    /// the numbers from the target (chip/Dpll.hpp on chip/ClockLimits.hpp): the lowest DCO, 48 MHz,
    /// from a 1 MHz reference (8 MHz / (2 x 4), DIV 3) inside the 32 kHz..2 MHz f_IN of SAM C20/C21
    /// Table 45-52; the wait states from Table 45-41 (1 WS only to 38 MHz: 2). XOSC as the chip's
    /// XOSC::Options default (GAIN for 8 MHz, AMPGC, RUNSTDBY, STARTUP 64 cycles, ONDEMAND off).
    /// LBYPASS on (the Tree's default): below 25 C a spurious unlock halts the DPLL output,
    /// workaround LBYPASS = 1 before ENABLE (SAM C20/C21 errata DS80000740T 1.25.1, PDF page 56:
    /// every E/G/J revision B..H). DPLL RUNSTDBY on. RWS goes up after CLKRDY, before the switch
    /// (27.5.2). The same tree as rgb_rotary's.
    using Tree = Kvasir::Clocks::Sam::Tree<
      {.cpu = clockSpeedValue, .source = {.hz = crystalSpeed}, .dpllRunStandby = true}>;
    static_assert(Tree::dpll.div == 3 && Tree::dpll.ldr == 47 && Tree::dpll.ldrFrac == 0
                    && Tree::dpll.presc == 0 && Tree::dpll.gclkDiv == 1 && Tree::waitStates == 2,
                  "the expected solver result");

    /// What peripheryClockInit routes, as Startup resources (atsam_common Clocks.hpp): generator 0
    /// (the DPLL at ClockSpeed, gclkDiv 1) to SERCOM0, generator 4 (XOSC / 1) to CAN0. Each driver
    /// claims its core clock at the clockSpeed its config says; the main clock and the processor
    /// clock SysTick counts come from the Tree.
    using Provides = brigand::append<
      Tree::Provides,
      brigand::list<Kvasir::Hal::Clk<Kvasir::Clocks::ClkSercomCore<0>, clockSpeedValue>,
                    Kvasir::Hal::Clk<Kvasir::Clocks::ClkCan<0>, crystalSpeed>>>;

    static void coreClockInit() { Tree::coreClockInit(); }

    static void peripheryClockInit() {
        using namespace Kvasir::GCLK;
        apply(GenericClockGenerator<4, GeneratorSource::xosc, 1>::enable(),
              Kvasir::Register::sequencePoint,
              PeripheralChannelController<0, Peripheral::sercom0Core>::enable(),
              PeripheralChannelController<0, Peripheral::eic>::enable(),
              PeripheralChannelController<4, Peripheral::can0>::enable());
    }
};

/// The PCA9956B's bus. 100 kHz: the board pulls up with 10 k, and Fast-mode's 300 ns rise time
/// (PCA9956B data sheet, Table 27 "Dynamic characteristics", t_r; md l.2058) would need less than
/// ~35 pF of bus for that (t_r = 0.8473 R C, 30 % to 70 %).
struct I2CConfig {
    static constexpr auto clockSpeed = clockSpeedValue;

    static constexpr auto instance       = 0;
    static constexpr auto sdaPinLocation = Pin::sda{};
    static constexpr auto sclPinLocation = Pin::scl{};
    static constexpr auto baudRate       = 100'000;
    static constexpr auto isrPriority    = 3;
};

struct CANConfig {
    static constexpr auto clockSpeed = crystalSpeed;

    static constexpr auto instance      = 0;
    static constexpr auto rxPinLocation = Pin::can_rx{};
    static constexpr auto txPinLocation = Pin::can_tx{};
    static constexpr auto baudRate      = 500'000;
    static constexpr auto isrPriority   = 3;
    // 81.25 %: 13 of 16 quanta of 8 MHz, three after the sample point (NBTP.NTSEG2 2) - the latest
    // point bitTiming() accepts at this clock (it refuses NTSEG2 0 and 1: C21 errata DS80000740T
    // 1.6.14 plus a quantum of margin). CiA's recommendation at 500 kbit/s and what the bench
    // candleLight (gs_usb, Linux's default) samples at is 87.5 % (14 of 16, NTSEG2 1, refused); the
    // driver's default is 75 % (the reset value).
    static constexpr std::uint32_t samplePointPermille = 812;
};

/// The pins nobody else sets up: the PCA9956B held in reset until main() lets it go (the board
/// has no pull-up on RESET, so it floats until here), the piezo off (Q1's gate high).
struct PinConfig {
    static constexpr auto initStepPinConfig
      = list(makeOutput(Pin::pca_reset{}), makeOutputInitHigh(Pin::piezo{}));
};

}   // namespace HW
