# psu_hmi: lab notebook for Claude

The PSU front panel (3 RGB encoders + 5 RGB buttons on a PCA9956B, ATSAMC21G17A). `README.md` is the firmware's own
documentation, with the board's pin and LED tables.

**This project's half of the lab notebook: what is only true here goes in here, in the same turn; short, dated,
concrete.** What holds for the whole bench goes to the `kvasir-*` skill that the routing table of `../CLAUDE.md` names - load it before flashing here.

## Origin

- Ported 2026-10-03 from `~/repos/old_bare/307_psu_hmi.git` (firmware, 2021-05) and `~/repos/old_bare/214_psu_hmi.git`
  (KiCad board rev 3.0). Pin and LED tables read from the PCB file's pad nets (`psu_hmi.kicad_pcb`, KiCad 5: the net
  is on the line AFTER `(pad ...`), checked against the 2021 HWConfig.hpp and the PCA9956B/SAM C21 data sheets.
- First firmware on chip_atsamc21's ATSAMC21G17A variant (`KVASIR_ATSAMC21_MPU`).

## Flashing

- **On the EDU since 2026-12-29** (dominic; before: the network J-Link from 2026-10-03, the EDU from 2026-10-13, none from
  2026-11-03). `build/` names no J-Link: `kvasir_bench.py ... --jlink EDU`. Seen that day: DSU.DID `0x11010305`, core
  running; the unknown older build on it was replaced by `sanitize` 72a7604c the same day. Read DSU.DID before each session's first flash.
- **The chip is an ATSAMC21G18A rev D, not a G17A** (read 2026-10-03): DSU.DID `0x11010305` (DEVSEL 0x05 = G18A in
  errata DS80000740T Table 2), NVMCTRL.PARAM `0x08031000` = 4096 pages of 64 B = 256 KB + 128 RWWEE pages (data sheet
  27.8.3), RAM readable to 0x20007FFF. The G17A image runs on it unchanged (a subset); chip_atsamc21 has no G18A
  variant. User row `B1D088FF FFFFF8BB`: BOOTPROT = 7, nothing locked.
- Flash before the first flash (2021 firmware, 0x4A00 bytes), RWWEE and user row: `doc/flash_before_first_port/`
  (`loadbin old_flash_256k.bin 0` puts it back).
- **U3 (PCA9956B) not fitted on the first board** (2026-10-03): the firmware logs `i2c0 send addr=0x01: no ACK` and
  `i2c device 0x01 not responding ... probing every 1000ms .. 30000ms` and runs on - expected, not a fault. SDA/SCL
  still idle high (pull-ups fitted).
- First run 2026-10-03, `sanitize`: boot line, 0 UB, firmware match. Idle input levels read beside the printer
  (`mem32 0x41000020 1` PORTA.IN = `43000F87`, `mem32 0x410000A0 1` PORTB.IN = `00000004`) match the README: buttons
  high, knob switches and encoder A/B low, CAN recessive, PB02 (piezo off) high.
- **Inputs, first hand test 2026-10-03** (SW3 = knob 3 not fitted on this board): knob 1 and 2 switches give `down` /
  `up (short)`; knob 1 counted 8 up and 8 back down cleanly, knob 2 6 up and 11 down. Knob 2 had one `-1` then `+1`
  18 ms apart at its first turn: an encoder bounce the one-edge-of-A counting lets through (cancels out). No button
  (J4..J8) line at all. Counts logged as u32, so below zero read `4294967295` (signed since the same day).
- **Knobs on `SamQuadratureEncoder` since 2026-10-03** (both lines on EXTINT, both edges, Gray-code state machine, 4
  steps per detent, rest A = B = 0; B pins PA12/PB09/PB08 = EXTINT 12/9/8, free). Knobs 1 and 2: 10 clicks cw = +10,
  10 ccw = -10, exactly; fast spins ~6 ms per click; 0 skipped edges (main warns `knobs: N edge(s) skipped` if that
  changes); no bounce glitch. Clockwise counts up.
- **CAN works, 2026-10-03**: bench candleLight (`can0`, `sudo ../tools/can/setup.sh` once) on J3 at 500 kbit/s; the
  firmware answers a frame to 0x7F0 on 0x7F1 with the same data. `tools/can_ping.py --count 200`: 200/200 correct,
  round trip 0.60 / 0.84 / 2.50 ms (min / median / max), 0 bus errors on either side (Linux `ip -s -d link show
  can0`; board ECR `mem32 0x42001C40 1` = 0, PSR 0x708, CAN0 at 0x42001C00 per the data sheet's peripheral table,
  SAMC20_C21_Family_Datasheet.md l.3379). Sample point 87.5 % since the same day (`samplePointPermille = 875` in
  HWConfig.hpp, NBTP read back 0x02000C01 = 1+13+2 tq, SJW 2; the candleLight samples there too - 75 % before):
  1000/1000 pings, 0 bus errors, ECR 0.
  **Since 2026-10-18 81.25 %** (`samplePointPermille = 812`, 13 of 16 tq, expected NBTP 0x04000B02 = 1+12+3 tq, SJW
  3): chip_atsam_common's `bitTiming()` now refuses NTSEG2 0 and 1 (C21 errata DS80000740T 1.6.14 plus a quantum of
  margin), and 87.5 % at 8 MHz is NTSEG2 1. The candleLight still samples at 87.5 %. Re-run 2026-12-29 (sanitize):
  5000/5000, 0.45 / 0.68 / 1.85 ms, NBTP as expected, ECR 0, 0 bus errors on `can0`, 0 UB. `can0` stood at ERROR-WARNING
  before the first ping and went ERROR-ACTIVE with the traffic.
- **J3 pin 4 is +12 V: never 1:1 to psu302's X5**, whose pin 4 takes 5 V (2026-12-29, psu302/CLAUDE.md "The board").
  The panel's CAN also runs with 5.0 V there (same day, ~24 mA more on the shared feed; LEDs not looked at): panel + psu302
  (09_can) + candleLight on one bus, 1000/1000 each. 09_can echoes every id + 1, so a 0x7F0 gives 2x 0x7F1 (both
  boards) and 1x 0x7F2 (psu302 echoing the panel's answer); only one 0x7F1 = one board is missing.
- **U3 to order: PCA9956BTWY** (= PCA9956BTW, HTSSOP-38, Y = reel packing; status Active). Looked up 2026-10-03: LCSC
  C2678558 $2.08 at 10+ (5070 in stock), DigiKey $3.57 at 10, Farnell/Mouser ~$2.5-2.8 at 10 (~15 000 in stock each).
  Shipping to DE: Farnell 11.99 EUR under 75, DigiKey 18 EUR under 50, Mouser free from 75, LCSC ~5-10 USD standard
  (2-3 weeks). Boards with one chip: NXP OM13321, MikroE Knob G Click (MIKROE-3299, ~20 USD, mostly out of stock);
  none on amazon.de. 10 chips are cheaper than one board.
- **Image self-check, 2026-10-04** (plan 12 of plans/embedded_cpp_ideas; dominic chose psu_hmi as its first
  firmware): `IMAGE_CRC` + `ImageCheck::Checker<SamDsu<>, Paced<Clock, 50, 2048>>`, `OnMismatch::Panic` (the hook
  `MismatchReaction`) in release and release_log. Measured on the board (sanitize, 41 880 bytes in 3 segments): DSU
  1.9 ms per whole pass, the CPU's software CRC 95.5 ms - both equal the descriptor. release_log ran with the panic
  policy: first pass ok, no panic. DSU.DID before that day's first flash: `0x11010305` (this board). release_log image
  left flashed.
- **2026-10-13, then on the EDU: U3 and buttons BU1/BU2 fitted** (dominic). `build/`
  reconfigured `cmake build -DJLINK_IP= -DJLINK_PROBE=EDU` (SWD_SPEED default). DSU.DID still `0x11010305`. A bad SWD
  cable first: every printer connect `InitTarget() returned with error code -1` / `JLINK_Connect failed: -1`, a
  `flash` at 4 MHz `JLINK_DownloadFile failed: -1`, while a JLinkExe `connect` at 1 MHz worked - dominic swapped the
  cable, then flash at the default speed in 1.0 s.
- **Names on the panel (dominic, 2026-10-13)**: knob 1 (SW1) = **VOLTAGE**, knob 2 (SW2) = **CURRENT**; **CH1** =
  firmware button 1 = J4, nets `BU1_*` (PA10, LED15..17); **CH2** = button 2 = J5, nets `BU2_*` (PA02, LED0..2) - from
  the PCB's nets; an earlier note had BU1/BU2 swapped (guessed from the press order). A 1.6 s press on CH1 gives
  `held` at 0.7 s, then `up (after ...)`. All four inputs count cleanly (knobs +/- both ways, no skipped edge; buttons
  down/up, no bounce), sanitize 0 UB.
- **U3's error flags on this board, 2026-10-13**: with the LED anodes on +12 V a lit LED leaves its output pin far
  above Vth(trig) 2.85 V (PCA9956B data sheet 7.3.14.2), so every lit LED is logged `shorted` - normal here, not a
  fault. `open` (current < 0.5 x target, 7.3.14.1) came for VOLTAGE red (LED9) - the VOLTAGE LED stays dark on every
  colour (dominic) - but also for BU2 (LED15..17), which dominic says does light: the flags are not to be trusted as
  they are.
- **Remote control since 2026-10-13** (`src/Remote.hpp`, `src/Protocol.hpp`, `tui/` on RTXUI v0.1.5 since 2026-11-24, v0.1.4 since 2026-11-07,
  v0.1.1 from 2026-10-21; the first pin 861abd1 vanished upstream; 0.1.4 collapses runs of spaces, so the template's
  `self` has `white-space: pre-wrap` - the slider labels pad with them, kvasir-printer/rtxui-traps.md; `just tui`,
  build tree `build_tui/`): `build_tui/psu_hmi_tui --dump
  VOLTAGE=255,0,0 ch16=255 panel` drives it from a tool call (LED by Panel::Map name or index, `ch<n>=pwm`,
  `panel`/`remote`), printing `state remote=.. open=0x.. shorted=0x.. pwm ...`; `RTXUI_STRICT=1
  RTXUI_HEADLESS=130x45 build_tui/psu_hmi_tui /x.sock </dev/null` renders the screen as text without a board.
- **LED results with it, 2026-10-13** (dominic looking, one output at a time): CH2 full RGB (its red dimmer than
  CH1's); **CURRENT: red and green work, BLUE does not** (dominic; LED8 had read `open` once); **CH1 lights RED on
  each of LED15, LED16 and LED17** - should be RGB (dominic), so its LED or wiring is wrong; **VOLTAGE stays dark**
  with LED9..11 all on, also with every output of the unfitted knob 3 / buttons 3..5 on - its LED gets nothing from
  U3. U3's flags meanwhile: CH1 red `open` while it shines (unreliable, see above). Left in the panel test, sanitize
  image b3bd41ef flashed.
- **CH1 analysis, 2026-10-13**: CH1's module works on J5 (dominic), so the fault is on the board. CH1 is red ALWAYS,
  also with every output off (dominic), never green or blue: the red cathode net `BU1_R` (J4 pin 5 -> U3 pin 24 =
  LED15) is pulled to GND. Green/blue then get no voltage: the common anode sits at red's forward voltage. LED15
  reading `open` fits (the current goes through the short, not the driver). Suspects in order: a solder bridge U3 pin
  24-25 (pin 25 is GND; HTSSOP 0.5 mm pitch, pads 0.25 mm wide, U3 at 33.9/25 mm), then the BU1_R trace on F.Cu along
  y = 22.5 mm (x 22.6..30.9) beside a GND pour at 0.25 mm. NOT J4's neighbours: pin 4 is G, pin 6 +12 V. Check
  unpowered: J4 pin 5 to pin 1 (GND), ~0 ohm = short; J5 pin 5 to pin 1 for comparison.
- **`pca_reset` PA11 is a SafeState lever for the PCA9956B** (its RESET pin; PCA9956B DS §7.4), not used yet
  (2026-10-19, refactor 4.2): the firmware has no `Hook::SafeState` entry; its empty `Fault_CleanUpAction` went.
- **The core clock is chip_atsamc21's `Clocks::Sam::Tree` since 2026-10-25** (refactor step 142 P1): `ClockSettings::Tree`
  (8 MHz XOSC -> DPLL96M 48 MHz, DPLL RUNSTDBY), `coreClockInit()` = `Tree::coreClockInit()`, `Provides` start from
  `Tree::Provides`. Same registers as the hand tree; the release image differs only in RWS (NVMCTRL.CTRLB) going up
  after CLKRDY instead of before (both legal, C21 27.5.2). Clock-register readback old vs new owed (sam_board_runs.md
  142 P1; tool `plans/refactor_analysis/goal_audit/steps/142_tools/clock_regs.py`).
- **The main loop runs the I2C master's own `turn()` since 2026-11-07** (`I2C::turn()` before `bus.turn()`,
  src/main.cpp): nothing ran it before (no `Hook::MainLoop` here), so a request queued in a NAK's 1 ms settle (every
  probe of an unfitted U3) waited for the engine's 2 s timeout, and no transfer timeout, stuck-SDA recovery or dead-bus
  watch ran - a stuck bus stayed stuck (kvasir-libs/queued-masters.md). Built warning-free (all four); run owed:
  `PCA9956B: up`, no `no answer from the bus`, no timeout (sam_board_runs.md "queued I2C master turn").
