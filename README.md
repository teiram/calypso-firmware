# Calypso Firmware

This firmware supports the middleboard [Calypso](https://github.com/teiram/calypso-cyc1000-board) featuring Mist compatibility.

In order to encourage experimentation and alternate approaches, the firmware is organized in the following way:
- Folder src/core. Provides the C++ foundations of the firmware. A sort of hardware abstraction layer that can be used to easily manage the rp2040 peripherals.
- Folder src/mist. Provides the Mist adaptation layer so that the oficial mist-firmware can find all the required dependencies and run. The mist firmware lifecycle is implemented in the class `calypso::MistService`
- Folder src/midi. Provides the MIDI and audio path. `calypso::MIDIService` owns the I2S audio target and feeds the incoming MIDI byte stream to a `Player`. `Player` is a selectable synthesiser engine; the firmware runs `SampleBankPlayer` (64 voices over `gm_bank.bin`, a multisampled General MIDI bank made from the FluidR3_GM soundfont by Frank Wen, MIT license, see `src/midi/gm_bank.LICENSE`), while `WaveTablePlayer` and `SquareWavePlayer` are kept alongside it. The bank is built with `tools/midi/make_bank.py --trim trim.json` and its levels are calibrated with `tools/midi/calibrate.py`. The engine needs the core overclocked to 250 MHz (see `src/main.cxx`). The same folder holds the MIDI file player: `calypso::MidiFileParser` reads a Standard MIDI File (format 0 or 1, merged tracks, with tempo), and `calypso::MidiPlayerService` replays it over the wall clock into the MIDI service. The Mist-side OSD page parser for it lives in `src/mist/midi_processor.cxx` (page plugin id `MID`).
- Folder libs. 3rd party libraries or modules are expected to be added here (so far only mist-firmware is provided)
- src/main.cxx. This is the core of the firmware, where the different componentes are instantiated. Elements with lifecycle can be implemented as `calypso::Service` subclasses (like the existing MistService or USBService), registered in the Service repository and main will take care of their initialization and updates.

The official Mist firmware is included as a submodule, it's the official unmodified version that can be found in https://github.com/mist-devel/mist-firmware

# Compiling from sources
## Requirements
- Pico SDK 2 properly installed and configured. If you are able to build the pico examples you are good to go. Please refer to [this page](https://www.raspberrypi.com/documentation/microcontrollers/c_sdk.html)
- It should work regardless of your operating system. I'm using Linux Mint 21.3
## Procedure
- Clone this repository
```
  git clone https://github.com/teiram/calypso-firmware
```
- Create an empty build directory (you can do it inside the repository itself since `build` is in .gitignore blacklist but another directory outside of the repository folder is also okey
- Create the makefiles with the cmake utility, providing as argument the source location (the location of the top CMakeLists.txt file). For instance if you created the build directory inside the repository itself, it would be like:
```
    cd build
    cmake ..
```   
- Compile the firmware. Just run make inside the build directory
- Install the firmware on your rp2040. If you have another pico as SWD host connected to the pico on the calypso board, and a working openocd tool, you can just run:
```
    make upload
```
  otherwise you can also upload the firmware via USB (press boot and reset on the USB connected RP2040 and drop the file on the opening Mass Storage device) using the generated file
```
    build/src/calypso-firmware.uf2
```

# Updating the firmware from the SD card

The firmware can update itself from a file on the SD card, the same way the
original mist-firmware does it on the MiST: the update is triggered from the
on-screen menu (`Update FIRMWARE`), no USB or SWD host is needed.

## Preparing the update file

Next to `build/src/calypso-firmware.uf2` the build writes the update file:

```
    build/src/FIRMWARE.UPG
```

It is the same image with a metadata block appended (version, build date, git
hash and a CRC32 of the whole image, by `tools/uf2meta.py`). Copy it as is to
the root of the SD card.

Only a file with a valid metadata block is accepted; a plain UF2 is rejected
with `Invalid update file`. Do not use `FIRMWARE.UPG` for BOOTSEL: its image
blocks announce one block less than the file holds, so the bootrom reboots
before the last block is written and the copy fails (on Windows, error
0x800703EE). Use `calypso-firmware.uf2` for BOOTSEL.

## Updating

With `FIRMWARE.UPG` on the SD card root:

- The `About` page shows both versions: `ARM s/w ver.` (running firmware) and
  `FILE s/w ver.` (the update file).
- The `Update FIRMWARE` menu item validates the file (magic, family, block
  layout and payload CRC32) and asks for confirmation.

After confirmation the update runs in two phases, takes a few minutes and the
disk LED blinks while it works:

1. The new image is streamed into a staging area in the upper half of the
   flash and verified against the metadata CRC.
2. The staged image is copied over the firmware from a RAM-resident routine
   and the device reboots into the new version. Do not power off during this
   phase: a running core may stall briefly until the reboot.

If the update is interrupted (power loss), the RP2040 bootrom will not find a
valid image and falls back to BOOTSEL USB mass storage, so the board can
always be recovered by dragging a firmware UF2 (or any earlier release) onto
it.

## Updating from the menu while development

For testing the update flow without touching the flash, build with
`-DUPDATE_DRY_RUN=ON`: the update file is validated and staged, the final
programming step is skipped and a message is logged on the UART console.


# Serial port

Files can be copied to the SD card through the serial port, and a core started as soon as it
is there, without taking the card out. Since version 0.35.

## Connection

Any USB-TTL adapter with **3.3 V** levels. Many have a jumper to choose between 3.3 V and
5 V: 5 V can damage the RP2040.

| Adapter | RP2040 | J5 (SWD/UART) | J2 (AUX) |
|---------|--------|---------------|----------|
| RX      | GP0    | pin 1         | pin 15   |
| TX      | GP1    | pin 2         | pin 17   |
| GND     | GND    | pin 3         | pin 13   |

Leave the supply pin of the adapter unconnected, the board has its own. A Raspberry Pi Debug
Probe, or a Pico with its firmware, works too. Use version 2.2.2 or later of that firmware:
the older ones damage the data above 460800 baud.

## Sending files

`tools/calypso-send.py` needs Python 3 and pyserial (`pip install pyserial`):

```
    calypso-send.py -p /dev/ttyUSB0 --run core.rbf
    calypso-send.py -p COM5 -d /games a.dsk b.dsk
```

| Option        | Meaning |
|---------------|---------|
| `-p`, `--port`  | Serial port |
| `-d`, `--dir`   | Folder of the card, the root by default. It is created if it does not exist |
| `-r`, `--run`   | Start the core that was sent: the ARC file if there is one, or the RBF |
| `-s`, `--speed` | Use this speed. Without it, the script looks for the fastest one that works, up to 2000000 |

It compares the files of the card with the original ones. A core takes about 12 seconds at
2000000 baud, and a little more than one minute at 115200.

Any program with YMODEM can send files too, at 115200 baud, 8N1 and without flow control.
In minicom or Tera Term, write `rx` or `rx /folder`, press Enter and send the files with
YMODEM. With `sb`, of lrzsz:

```
    stty -F /dev/ttyUSB0 115200 raw -echo
    printf 'rx /folder\r' > /dev/ttyUSB0
    sb -k core.rbf < /dev/ttyUSB0 > /dev/ttyUSB0
```

## What happens during an upload

- The core cannot use the SD card until the upload ends. The tape and MIDI players stop.
- The screen shows the file, the folder and the progress, in the cores with a menu. The errors stay until they are
  closed.
- A file is replaced only when the new one is complete. An interrupted upload leaves the old
  one as it was.
- A file that the core has mounted as a disk cannot be replaced. With a floppy inserted in
  the Atari ST core, no file can.
- The folder of an RBF or ARC file gets the system attribute, needed to see it in the list of
  cores.

## Commands

One per line, in lowercase. The paths count from the root of the card.

| Command         | Action | Answer |
|-----------------|--------|--------|
| `rx [folder]`   | Receive files with YMODEM. Waits 60 seconds for them | `ready to receive`, and at the end `RX OK files=<n>` or `RX ERROR files=<n> <file>: <reason>` |
| `ls [folder]`   | List a folder | `LS DIR <name>` and `LS FILE <size> <name>` lines, and at the end `LS OK files=<n> folders=<n>` or `LS ERROR <reason>` |
| `rm <path>`     | Delete a file, or a folder with all its contents. The user has to say yes on the screen | `RM WAIT`, and later `RM OK files=<n>` or `RM CANCELLED`. Or `RM ERROR <reason>` |
| `run <file>`    | Start an RBF or ARC file | `RUN OK <file>` or `RUN ERROR <file>: <reason>` |
| `crc <file>`    | CRC32 and size of a file | `CRC OK <crc> <size>` or `CRC ERROR <reason>` |
| `reset`         | Restart the board | `RESET OK` |
| `reset core`    | Reset the machine, with the same core and disks | `RESET OK` or `RESET ERROR <reason>` |
| `version`       | Version of the firmware | `VERSION CLP-<version>` |
| `dialog <text>` | Show a text, up to 5 lines of 28 characters. `\n` starts a new line | `DIALOG OK` or `DIALOG ERROR <reason>`, and `DIALOG CLOSED` when the user closes it |
| `baud <rate>`   | Change the speed, from 9600 to 3000000. It goes back to 115200 after 10 seconds without commands | `BAUD OK <rate>`, still at the old speed, or `BAUD ERROR` |
| `echo <text>`   | Answer the same text, to test a speed | `<text>` |

The port has the log of the firmware too, so a script has to look for these answers among
other lines. `DIALOG CLOSED` does not come if something else takes the screen before.

Another command that uses the screen cancels the question of `rm`. Nothing is deleted if one
of the files is read-only or mounted by the core, and the current folder, where the running
core was started, cannot be deleted. A folder with more than a thousand files takes minutes.
