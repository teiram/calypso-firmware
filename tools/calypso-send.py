#!/usr/bin/env python3
"""Send files to the SD card of a Calypso through the serial port (GP0 and GP1).

    calypso-send.py -p /dev/ttyUSB0 core.rbf
    calypso-send.py -p /dev/ttyUSB0 --run core.rbf
    calypso-send.py -p COM5 -d /games a.dsk b.dsk

Needs pyserial. The port goes up to the fastest speed that works, see --speed.
"""
import argparse
import os
import random
import re
import sys
import time
import zlib

import serial

CONSOLE = 115200
RESULTS = ('RX', 'CRC', 'RUN')
SPEEDS = (2000000, 1500000, 1000000, 921600, 460800, 230400)
SOH, STX, EOT, ACK, NAK, CAN = (bytes([x]) for x in (1, 2, 4, 6, 0x15, 0x18))


class SendError(Exception):
    pass


class Calypso:
    def __init__(self, port):
        self.port = serial.Serial(port, CONSOLE, timeout=0.5, write_timeout=10)
        self.port.reset_input_buffer()

    def command(self, line, prefix, timeout=3):
        """Send a command, return its answer, see below."""
        self.port.reset_input_buffer()
        self.port.write(line.encode('utf-8') + b'\r')
        return self.answer(prefix, timeout)

    def answer(self, prefix, timeout):
        """Return the line from prefix on. RX, CRC, RUN... have OK or ERROR after them."""
        pattern = re.escape(prefix) + (' (OK|ERROR)' if prefix in RESULTS else '')
        end = time.monotonic() + timeout
        text = b''
        while time.monotonic() < end:
            text += self.port.read(self.port.in_waiting or 1)
            for line in text.split(b'\n')[:-1]:
                # Characters of the protocol can come before it
                found = re.search(pattern, line.decode('latin1'))
                if found:
                    return found.string[found.start():].strip()
        return None

    def check(self, count):
        for _ in range(count):
            text = ''.join(random.choices('0123456789abcdefUUU~~~', k=240))
            if self.command('echo ' + text, text, 0.5) is None:
                return False
        return True

    def connect(self):
        # It can still be at the speed of a previous run, that lasts 10 seconds
        for _ in range(12):
            self.port.write(b'\r')
            if self.check(1):
                return
            time.sleep(0.5)
        raise SendError('no answer, check the wires and that the firmware is 0.35 or later')

    def set_speed(self, speed):
        if self.command(f'baud {speed}', 'BAUD OK') is None:
            return False
        time.sleep(0.05)
        try:
            self.port.baudrate = speed
        except (serial.SerialException, ValueError, OSError):
            pass
        else:
            time.sleep(0.05)
            self.port.write(b'\r')
            if self.check(8):
                return True
        # The board goes back by itself
        self.port.baudrate = CONSOLE
        time.sleep(10)
        self.connect()
        return False

    def reply(self, timeout):
        self.port.timeout = timeout
        value = self.port.read(1)
        if value == CAN and self.port.read(1) == CAN:
            raise SendError('cancelled by the board')
        return value

    def wait_start(self):
        end = time.monotonic() + 15
        while time.monotonic() < end:
            if self.reply(1) == b'C':
                return
        raise SendError('the board does not ask for data')

    def block(self, number, data):
        number &= 0xff
        kind = SOH if len(data) == 128 else STX
        frame = kind + bytes([number, 0xff - number]) + data + crc16(data).to_bytes(2, 'big')
        for _ in range(10):
            self.port.write(frame)
            while True:
                value = self.reply(5)
                if value == ACK:
                    return
                if value in (NAK, b''):
                    break
        raise SendError('too many errors')

    def send(self, files, progress=True):
        """files: list of (name on the card, contents)"""
        for name, data in files:
            self.wait_start()
            header = name.encode('cp437') + b'\0' + str(len(data)).encode() + b'\0'
            self.block(0, header.ljust(128 if len(header) <= 128 else 1024, b'\0'))
            self.wait_start()
            for number, offset in enumerate(range(0, len(data), 1024), 1):
                self.block(number, data[offset:offset + 1024].ljust(1024, b'\x1a'))
                if progress and (number % 32 == 0 or offset + 1024 >= len(data)):
                    done = min(offset + 1024, len(data))
                    print(f'\r{name}: {100 * done // len(data)}%', end='', flush=True)
            if progress:
                print()
            for _ in range(10):
                self.port.write(EOT)
                if self.reply(5) == ACK:
                    break
            else:
                raise SendError('the board does not finish the file')
        self.wait_start()
        self.block(0, bytes(128))


def crc16(data):
    crc = 0
    for value in data:
        crc = (crc << 8 & 0xff00) ^ CRC16[crc >> 8 ^ value]
    return crc


def crc16_table():
    for value in range(256):
        value <<= 8
        for _ in range(8):
            value = (value << 1 ^ (0x1021 if value & 0x8000 else 0)) & 0xffff
        yield value


CRC16 = tuple(crc16_table())


def main():
    parser = argparse.ArgumentParser(description='Send files to the SD card of a Calypso')
    parser.add_argument('files', nargs='+')
    parser.add_argument('-p', '--port', required=True, help='serial port, /dev/ttyUSB0 or COM5')
    parser.add_argument('-d', '--dir', default='/', help='folder of the card (default: the root)')
    parser.add_argument('-s', '--speed', type=int,
                        help='use only this speed, 115200 for the most compatible')
    parser.add_argument('-r', '--run', action='store_true',
                        help='start the core when it is on the card, the ARC file if there is one')
    args = parser.parse_args()
    cores = [os.path.basename(x) for x in args.files if x.lower().endswith(('.arc', '.rbf'))]
    cores.sort(key=lambda x: not x.lower().endswith('.arc'))
    if args.run and not cores:
        parser.error('--run needs an RBF or ARC file')
    files = []
    for path in args.files:
        with open(path, 'rb') as file:
            files.append((os.path.basename(path), file.read()))

    board = Calypso(args.port)
    speed = CONSOLE
    try:
        board.connect()
        for speed in (args.speed,) if args.speed else SPEEDS:
            if speed == CONSOLE or board.set_speed(speed):
                break
            print(f'{speed} does not work')
        else:
            speed = CONSOLE
        print(f'Speed: {speed}')
        start = time.monotonic()
        if board.command('rx ' + args.dir, 'ready') is None:
            raise SendError('the board does not accept the command')
        try:
            board.send(files)
        except SendError as error:
            raise SendError(board.answer('RX', 40) or str(error)) from None
        result = board.answer('RX', 5)
        if result is None or not result.startswith('RX OK'):
            raise SendError(result or 'the board does not confirm the files')
        folder = '/' + args.dir.strip('/')
        for name, data in files:
            path = folder.rstrip('/') + '/' + name
            expected = f'CRC OK {zlib.crc32(data):08x} {len(data)}'
            answer = board.command('crc ' + path, 'CRC', 10 + len(data) / 300000)
            if answer != expected:
                raise SendError(f'{path} is different on the card: {answer}')
            print(f'{path}: {len(data)} bytes, verified')
        if args.run:
            answer = board.command(f"run {folder.rstrip('/')}/{cores[0]}", 'RUN', 30)
            if answer is None or not answer.startswith('RUN OK'):
                raise SendError(answer or 'the board does not confirm that the core started')
            print(f'{cores[0]} started')
        print(f'{time.monotonic() - start:.1f} s')
    except SendError as error:
        print(f'Error: {error}', file=sys.stderr)
        return 1
    finally:
        if speed != CONSOLE:
            board.command(f'baud {CONSOLE}', 'BAUD OK', 1)
    return 0


if __name__ == '__main__':
    sys.exit(main())
