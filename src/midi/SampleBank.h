#ifndef SAMPLE_BANK_H
#define SAMPLE_BANK_H

#include <cinttypes>

// Layout of gm_bank.bin, written by tools/midi/make_bank.py. Little endian, read in place
// from flash. Samples are 8 bit with one scale byte per BANK_BLOCK samples: the value is
// pcm * 2^(scale / 4).
constexpr uint32_t BANK_BLOCK_SHIFT = 5;
constexpr uint32_t BANK_BLOCK = 1u << BANK_BLOCK_SHIFT;
constexpr uint32_t BANK_PROGRAMS = 129;     // 128 GM programs and the drum kit
constexpr uint8_t BANK_ZONE_LOOPS = 1;

struct BankHeader {
    char magic[4];                          // "CSB1"
    uint32_t zoneCount;
    uint32_t zoneOffset;                    // from the start of the bank
    uint32_t scaleOffset;
    uint32_t pcmOffset;
    uint32_t crc32;
    uint32_t zoneIndex[BANK_PROGRAMS + 1];  // first zone of each program
};

struct BankZone {
    uint32_t block;         // first block of the sample
    uint32_t loopStart;     // in samples
    uint32_t length;        // end of the sample or of the loop
    int32_t tune;           // log2 of the playback ratio at key 0, 1/65536 octave
    uint16_t keyScale;      // the same per key, 5461 is a semitone
    uint16_t attenuation;   // 1/256 dB, biased by 60 dB
    uint16_t delayMs;
    uint16_t attackMs;
    uint16_t holdMs;
    uint16_t decay;         // to the sustain level, 1/16 dB/s
    uint16_t naturalDecay;  // of a sample that was cut and looped, 1/64 dB/s
    int16_t vibrato;        // cents
    uint8_t keyLow;
    uint8_t keyHigh;
    uint8_t sustain;        // attenuation, 1/2 dB
    int8_t pan;             // -64..63
    uint8_t flags;
    uint8_t exclusive;      // a new note ends the others of the same class
    uint8_t release;        // 16 dB/s
    uint8_t vibratoRate;    // 1/16 Hz
};
static_assert(sizeof(BankZone) == 40, "must match make_bank.py");

extern "C" const uint8_t gm_bank[];

#endif /* SAMPLE_BANK_H */
