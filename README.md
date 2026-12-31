# psu_hmi

Firmware of the PSU front panel: three RGB rotary encoders with push switches, five RGB push
buttons, a piezo and a CAN port, on an **ATSAMC21G17A** (48-pin, 128 KiB flash, 16 KiB RAM),
built on Kvasir. The board is [psu_hmi_hw](https://github.com/dominicpoeschko/psu_hmi_hw)
(KiCad, rev 3.0, 2020-04); this is the port of its 2021 firmware to the current SDK.

    just build-all            # all four variants, warning-free
    just flash release_log    # write it over J-Link
    just log release_log      # the RTT log (uc_log_printer)

## The board

| what | where | notes |
|---|---|---|
| knob 1 (SW1) | A PB11 (EXTINT11), B PA12, switch PA13 | A/B high while closed, 10 k down + 10 k / 10 nF; switch high while pressed (12 V through 10 k / 10 k / 10 k) |
| knob 2 (SW2) | A PA04 (EXTINT4), B PB09, switch PA05 | |
| knob 3 (SW3) | A PA03 (EXTINT3), B PB08, switch PA06 | |
| buttons 1..5 (J4..J8) | PA10, PA02, PA00, PA01, PA07 | low while pressed (10 k up, 10 nF, 220 R) |
| U3 PCA9956B | SERCOM0: SDA PA08, SCL PA09; RESET PA11 | address 0x01 (AD0..2 on ground), REXT 2.2 k, OE on ground |
| U4 TCAN332 | CAN0: TX PA24, RX PA25 | J3: GND, CAN_L, CAN_H, +12 V in |
| LS1 piezo | PB02, through Q1 (P-MOSFET): on while low | kept off |
| J1 UART | SERCOM5 TX PB22, RX PB23 | unused: chip_atsamc21 has no USART driver yet |
| J2 SWD | PA30/PA31, RESET, SWO | the log is RTT over this |
| Y1 | 8 MHz ceramic resonator on XOSC | DPLL to 48 MHz |

All knob and button LEDs are common-anode on +12 V, their cathodes on U3's outputs:

| LED | red | green | blue |
|---|---|---|---|
| knob 1 | LED9 | LED10 | LED11 |
| knob 2 | LED6 | LED7 | LED8 |
| knob 3 | LED3 | LED4 | LED5 |
| button 1 | LED15 | LED16 | LED17 |
| button 2 | LED0 | LED1 | LED2 |
| button 3 | LED12 | LED13 | LED14 |
| button 4 | LED21 | LED22 | LED23 |
| button 5 | LED18 | LED19 | LED20 |

Read from the PCB's nets and the PCA9956B's pinout; `src/Panel.hpp` holds it (with a
static_assert that each output is used once), `src/HWConfig.hpp` the pins.

## What it does

A panel test, until the PSU channel module (psu302) speaks a protocol over CAN:

- turning a knob walks its LED round the colour wheel (a whole circle per 24 detents); a short
  press of its switch turns the LED off and on, a long one (700 ms) back to red;
- a short press of a button steps its LED through off, red, green, blue, white; a long one
  turns it off;
- every detent, press and release is a log line, so are CAN frames that arrive (id, length, data);
- a CAN frame to 0x7F0 is answered on 0x7F1 with the same data: the bring-up ping, checked from
  the PC with `tools/can_ping.py` (SocketCAN, `can0` at 500 kbit/s);
- U3's ERROR flag is cleared 1 s after each bring-up (before the PWM values are in every output
  reports "open"); after that an open or shorted LED is logged by name (`LED9 (knob 1 red) open`).
- the firmware checks its own flash (`IMAGE_CRC`, `Kvasir::ImageCheck` with the DSU's CRC32): one whole pass
  before the loop, then 2 KiB every 50 ms (a pass of the release image in about 0.4 s). A mismatch is a panic in
  `release` and `release_log` (`PSU_HMI_IMAGE_PANIC`), a crit log line in `debug` and `sanitize`, which also compare
  the DSU with a software pass at boot: `image check: dsu 0x... (ok, 1908µs), software 0x... (ok, 95533µs),
  descriptor 0x...`.

LED current is 2 mA per channel (`LedCurrent` in main.cpp; the 2021 firmware ran 0.5 mA).

## Remote control (tui/)

`just log sanitize` in one terminal, `just tui` in another: an RTXUI screen
(https://github.com/ArthurSonzogni/RTXUI) on the printer's `duplex.0.sock`, which the firmware's
"control" duplex channel (`src/Remote.hpp`, protocol `src/Protocol.hpp`) is bridged to. It shows what
every LED and output is set to, U3's error flags, the knob counts and which switch is held, and sets:

- each LED to red, green, blue, white or off, or any mix with three sliders;
- **Identify**: every LED its own colour (VOLTAGE red, CURRENT green, knob 3 blue, CH1 yellow, CH2
  cyan, button 3 magenta, 4 white, 5 orange), to tell them apart on the board;
- any single PCA9956B output on or off (the grid), to see which LED and colour it drives;
- back to the panel test (knobs and buttons drive their LEDs again).

The first colour set takes the LEDs over from the panel test. Without a screen:
`just tui --dump CH1=255,0,0 ch9=255 panel` sends those in order and prints the States for 2 s.

## What changed from the 2021 firmware

- Kvasir as it is now: Startup list, uc_log over RTT, the queued SERCOM I2C master and the
  `Kvasir::I2C::Device` engine with kvasir_devices' `Pca9956bDiagnostics`, `SamQuadratureEncoder` /
  `SamPushButton` on the generated EIC dispatcher, the DPLL clock solver (LBYPASS for errata
  1.25.1).
- The third knob and the five buttons are wired up; the 2021 code had two knobs and two buttons.
- The knobs are decoded from both lines (`SamQuadratureEncoder`: A and B each an EXTINT line on
  both edges, a Gray-code state machine that counts a detent on arrival in one, A = B = low): the
  2021 code counted one edge of A, which takes a bounce of A for a click.
- The encoder lines use no internal pull (the board pulls them down; the 2021 code used
  pull-down, the library helpers' default pull-up would have held an open contact at ~1/3 V_DD).
- Gone: the debug UART and its bootloader command (no C21 USART driver; RTT instead), the
  `suntracer_pro` test packet that was copied in from another project, and the CAN echo test.
- The ATSAMC21G17A needed a variant of chip_atsamc21 (until now E17A only): `KVASIR_ATSAMC21_MPU`
  in CMakeLists.txt.

## Not done yet

- Run on the board 2026-10-03 without U3 (the PCA9956B) and without knob 3 and the buttons: the
  LEDs, knob 3 and buttons 1..5 are build-checked only.
- The piezo is only held off; a tone needs a TC/TCC waveform on PB02 (TC2/WO0, function E).
- Measured on knobs 1 and 2 (2026-10-03): a whole quadrature cycle per detent, clockwise counts
  up, 10 clicks each way = +10 / -10 exactly, spins down to ~6 ms per click with 0 skipped edges.
  The switches' bounce is not measured (debounced 5 ms / 20 ms by polling).
- CAN checked the same day against a candleLight: 200/200 pings answered, 0 bus errors.
- The encoder switches see 4 V while pressed (12 V divided by three), above V_DD: the pin's
  clamp takes the excess from the divider's ~6.7 k source, some 60 uA. A board matter, noted.

## License

MIT, see [LICENSE](LICENSE).
