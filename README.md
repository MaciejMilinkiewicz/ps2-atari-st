# PS/2 mouse to Atari ST adapter

Firmware for a CH32V003A4M6 (SOP-16), built for a 24 MHz HSI clock with
`ch32fun`. It reads a standard PS/2 mouse in streaming mode and converts X/Y
movement to Atari ST quadrature signals. PS/2 left and right buttons are
mapped to the Atari mouse buttons; the middle button and wheel are ignored.

## Pin mapping

The pin numbers below are the CH32V003A4M6 package pin numbers.

| Signal | CH32V003 pin | Atari DE-9 |
| --- | --- | --- |
| PS/2 clock | PC1, pin 1 | PS/2 clock |
| PS/2 data | PC2, pin 2 | PS/2 data |
| +5 V | VDD, pin 15 | PS/2 +5 V |
| Ground | VSS, pin 14 | PS/2 ground |
| X_A | PC0, pin 16 | pin 1 |
| X_B | PC3, pin 3 | pin 2 |
| Y_A | PC4, pin 4 | pin 3 |
| Y_B | PC6, pin 5 | pin 4 |
| Left button | PC7, pin 6 | pin 6 |
| Right button | PD4, pin 8 | pin 9 |
| +5 V | VDD, pin 15 | pin 7 |
| Ground | VSS, pin 14 | pin 8 |
| WCH-LinkE SWIO | PD1, pin 7 | — |

Connect PS/2 clock and data to their corresponding socket contacts. Add a
4.7 kOhm pull-up from each PS/2 line to +5 V. All signal grounds must be
common. The Atari mouse signals are open-drain: the firmware never drives
them high. Add pull-ups to +5 V on Atari signal lines if the host does not
already provide them.

Power the adapter at 5 V. Check the current draw of the particular PS/2 mouse
before powering it from the Atari port; use a separate regulated 5 V supply
if needed, with a common ground. Do not connect two 5 V supplies together.
During programming, do not let the WCH-LinkE and Atari independently power
the target at the same time.

## Build and flash on Ubuntu 24.04

Install the build tools:

```sh
sudo apt update
sudo apt install git make gcc-riscv64-unknown-elf libnewlib-dev libusb-1.0-0-dev libudev-dev
```

Clone `ch32fun` alongside this project and build:

```sh
git clone https://github.com/cnlohr/ch32fun.git ../ch32fun
make
```

Connect WCH-LinkE GND and SWIO to the target, then flash:

```sh
make flash
```

If the linker/programmer is somewhere else, override `CH32FUN`, for example:

```sh
make CH32FUN=/path/to/ch32fun/ch32fun
make CH32FUN=/path/to/ch32fun/ch32fun flash
```

## Notes

- Movement is emitted as one quadrature transition per axis every 250 us;
  queued motion absorbs bursts from the PS/2 mouse.
- If an axis moves in the wrong direction, swap that axis' A/B wires or
  reverse its phase sequence in `advance_x()` or `advance_y()`.
- Check the package pinout before wiring; pin numbers above are for the
  A4M6 SOP-16 package, not the other CH32V003 package variants.
