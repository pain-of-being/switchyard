"""Read the named PCM16 recordings in the October 2017 FMOD sound banks."""
import struct

import numpy as np


class SoundBank:
    SAMPLE_RATES = (4000, 8000, 11000, 11025, 16000, 22050, 24000, 32000, 44100, 48000, 96000)

    def __init__(self, archive, path):
        self.bank = archive.read(path)
        magic, version, count, header_bytes, name_bytes, data_bytes, codec = struct.unpack_from("<4s6I", self.bank)
        table = 60 + header_bytes
        data = table + name_bytes
        if (magic, version, codec) != (b"FSB5", 1, 2) or data + data_bytes != len(self.bank):
            raise ValueError(f"Expected an FSB5 PCM16 bank at {path}")
        self.entries = {}
        cursor = 60
        for index in range(count):
            name_at = table + struct.unpack_from("<I", self.bank, table + 4 * index)[0]
            name = self.bank[name_at:self.bank.index(b"\0", name_at, data)].decode()
            header, = struct.unpack_from("<Q", self.bank, cursor)
            cursor += 8
            rate = self.SAMPLE_RATES[(header >> 1) & 15]
            channels = (1, 2, 6, 8)[(header >> 5) & 3]
            frames = header >> 34
            offset = data + ((header >> 7) & 0x7ffffff) * 32
            loop = None
            more = header & 1
            while more:
                chunk, = struct.unpack_from("<I", self.bank, cursor)
                cursor += 4
                more, size, kind = chunk & 1, (chunk >> 1) & 0xffffff, chunk >> 25
                if kind == 1:
                    channels = self.bank[cursor]
                elif kind == 2:
                    rate, = struct.unpack_from("<I", self.bank, cursor)
                elif kind == 3:
                    first, last = struct.unpack_from("<II", self.bank, cursor)
                    loop = (first, last + 1)
                cursor += size
            if not (0 < rate and frames > 0 and offset + 2 * frames * channels <= len(self.bank) and cursor <= table):
                raise ValueError(f"Invalid PCM extent for {name}")
            self.entries[name] = rate, channels, frames, offset, loop
        if cursor != table:
            raise ValueError(f"Incomplete sample headers in {path}")

    def pcm(self, name, looped=False):
        rate, channels, frames, offset, loop = self.entries[name]
        samples = np.frombuffer(self.bank, "<i2", frames * channels, offset).reshape(-1, channels)
        if looped and loop:
            samples = samples[slice(*loop)]
        return rate, samples.astype(float) / 32768.
