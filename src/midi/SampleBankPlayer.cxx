#include "SampleBankPlayer.h"
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include "pico/platform.h"
#include "pico/time.h"

namespace {

constexpr int32_t OCTAVE = 65536;
constexpr int32_t DB = 10885;               // 1 dB, 65536 / 6.0206
constexpr int32_t SILENCE = 90 * DB;
constexpr uint32_t FRAMES = SampleBankPlayer::BLOCK_FRAMES;
constexpr uint32_t RATE = SampleBankPlayer::SAMPLE_RATE;
constexpr uint32_t MAX_RATIO = 8u << 16;    // three octaves above the recorded rate
constexpr uint8_t SQUARE_LEAD = 80;
constexpr int32_t MASTER = 7 * DB;          // headroom of the mix
constexpr int32_t KNEE = 26000;
constexpr int32_t CEILING = 32700;

uint32_t EXP2[257];                         // 2^(n / 256), Q16
int16_t SOURCE[FRAMES * 8 + 4];             // samples of a voice for one block
int16_t RESAMPLED[FRAMES];

constexpr int32_t cents(int32_t value) {
    return value * OCTAVE / 1200;
}

constexpr uint32_t msFrames(uint32_t ms) {
    return ms * (RATE / 1000);
}

// 2^(value / 65536), Q16
inline uint32_t exp2Fixed(int32_t value) {
    const int32_t octave = value >> 16;
    const uint32_t index = (value >> 8) & 0xff;
    const uint32_t base = EXP2[index];
    const uint32_t mantissa = base + (((EXP2[index + 1] - base) * (value & 0xff)) >> 8);
    if (octave >= 0) {
        return octave > 14 ? 0x7fffffff : mantissa << octave;
    }
    return octave < -16 ? 0 : mantissa >> -octave;
}

inline int16_t limit(int32_t value) {
    if (value > KNEE) {
        value = KNEE + ((value - KNEE) >> 2);
        return value > CEILING ? CEILING : value;
    }
    if (value < -KNEE) {
        value = -KNEE + ((value + KNEE) >> 2);
        return value < -CEILING ? -CEILING : value;
    }
    return value;
}

// Attenuation per block of a slope in 1/units dB/s
constexpr int32_t slope(uint32_t value, uint32_t units) {
    return (int32_t) ((uint64_t) value * DB * FRAMES / (units * RATE));
}

}

SampleBankPlayer::SampleBankPlayer(AudioTarget &audioTarget):
    m_audioTarget(audioTarget),
    m_bank(*reinterpret_cast<const BankHeader *>(gm_bank)),
    m_zones(reinterpret_cast<const BankZone *>(gm_bank + m_bank.zoneOffset)),
    m_serial(0), m_blocks(0), m_totalUs(0), m_worstUs(0), m_worstVoices(0), m_stolen(0) {
}

bool SampleBankPlayer::init() {
    for (int i = 0; i <= 256; i++) {
        EXP2[i] = lroundf(65536.0f * exp2f(i / 256.0f));
    }
    for (int i = 0; i < 64; i++) {
        const float value = 64.0f * exp2f(i / 4.0f);
        m_scale[i] = value > 65535.0f ? 65535 : lroundf(value);
    }
    m_levelLut[0] = SILENCE;
    for (int i = 1; i < 128; i++) {
        m_levelLut[i] = lroundf(2.0f * OCTAVE * log2f(127.0f / i));
    }
    for (int i = 0; i <= 128; i++) {
        m_panLut[i] = lroundf(16384.0f * sinf(i * 1.5707963f / 128.0f));
    }
    for (Voice &voice : m_voices) {
        voice.stage = IDLE;
    }
    resetChannelState();
    return true;
}

void SampleBankPlayer::resetControllers(uint8_t channel) {
    Channel &ch = m_channels[channel];
    ch.expression = 127;
    ch.modulation = 0;
    ch.pedal = false;
    ch.bend = 0x2000;
    updatePitch(channel);
}

void SampleBankPlayer::resetChannelState() {
    for (uint8_t i = 0; i < CHANNELS; i++) {
        Channel &ch = m_channels[i];
        ch.program = 0;
        ch.bankSelect = 0;
        ch.bank = 0;
        ch.volume = 100;
        ch.pan = 64;
        ch.reverb = 40;
        ch.bendRange = 200;
        ch.tuning = 0;
        resetControllers(i);
    }
}

void SampleBankPlayer::updatePitch(uint8_t channel) {
    Channel &ch = m_channels[channel];
    ch.pitch = cents(ch.tuning) +
        (int32_t) ((int64_t) ((int32_t) ch.bend - 0x2000) * cents(ch.bendRange) / 8192);
}

SampleBankPlayer::Voice *SampleBankPlayer::allocateVoice() {
    Voice *best = nullptr;
    int32_t bestScore = -1;
    for (Voice &voice : m_voices) {
        if (voice.stage == IDLE) {
            return &voice;
        }
        // the quietest one; released voices go first, and drums and new notes last
        int32_t score = voice.attenuation + voice.envelope + voice.natural +
            (uint16_t) (m_serial - voice.serial) * (DB / 8);
        if (voice.stage == RELEASE) {
            score += 40 * DB;
        }
        if (voice.channel == DRUM_CHANNEL) {
            score -= 10 * DB;
        }
        if (score > bestScore) {
            bestScore = score;
            best = &voice;
        }
    }
    m_stolen++;
    return best ? best : &m_voices[0];
}

SampleBankPlayer::Voice &SampleBankPlayer::startVoice(const BankZone &zone, uint8_t channel,
                                                      uint8_t key, uint8_t velocity) {
    Voice &voice = *allocateVoice();
    voice.zone = &zone;
    voice.scale = gm_bank + m_bank.scaleOffset + zone.block;
    voice.pcm = reinterpret_cast<const int8_t *>(gm_bank + m_bank.pcmOffset) +
        (zone.block << BANK_BLOCK_SHIFT);
    voice.position = 0;
    voice.fraction = 0;
    voice.basePitch = zone.tune + key * zone.keyScale;
    voice.attenuation = MASTER + ((int32_t) zone.attenuation - 60 * 256) * DB / 256 +
        m_levelLut[velocity];
    voice.envelope = 0;
    voice.natural = 0;
    voice.releaseStep = slope(zone.release * 16, 1);
    voice.stageFrames = 0;
    voice.vibratoPhase = 0;
    voice.serial = m_serial;
    voice.stage = zone.delayMs ? DELAY : ATTACK;
    voice.channel = channel;
    voice.key = key;
    voice.pan = zone.pan;
    voice.started = false;
    voice.sustained = false;
    return voice;
}

void SampleBankPlayer::playNote(uint8_t channel, uint8_t pitch, uint8_t velocity) {
    channel &= 0x0f;
    m_serial++;
    const uint32_t program = channel == DRUM_CHANNEL ? 128 : m_channels[channel].program;
    for (Voice &voice : m_voices) {
        if (voice.stage != IDLE && voice.channel == channel && voice.key == pitch) {
            releaseVoice(voice);
        }
    }
    for (uint32_t i = m_bank.zoneIndex[program]; i < m_bank.zoneIndex[program + 1]; i++) {
        const BankZone &zone = m_zones[i];
        if (pitch < zone.keyLow || pitch > zone.keyHigh) {
            continue;
        }
        if (zone.exclusive) {
            for (Voice &voice : m_voices) {
                if (voice.stage != IDLE && voice.channel == channel && voice.serial != m_serial &&
                    voice.zone->exclusive == zone.exclusive) {
                    fadeVoice(voice);
                }
            }
        }
        Voice &voice = startVoice(zone, channel, pitch, velocity);
        if (program == SQUARE_LEAD && m_channels[channel].bank == 1) {
            // GS variation "Square": one oscillator in the centre instead of two detuned ones
            voice.pan = 0;
            voice.attenuation -= 3 * DB;
            break;
        }
    }
}

void SampleBankPlayer::releaseVoice(Voice &voice) {
    voice.sustained = false;
    if (voice.stage == RELEASE || voice.stage == IDLE) {
        return;
    }
    if (voice.stage == DELAY) {
        voice.stage = IDLE;
        return;
    }
    if (voice.stage == ATTACK) {
        // go on from the level of the attack ramp
        const uint32_t frames = msFrames(voice.zone->attackMs);
        if (voice.stageFrames < frames) {
            const uint32_t level = (voice.stageFrames << 7) / frames;
            voice.envelope = m_levelLut[level > 127 ? 127 : level] / 2;
        }
    }
    voice.stage = RELEASE;
}

void SampleBankPlayer::fadeVoice(Voice &voice) {
    releaseVoice(voice);
    voice.releaseStep = slope(4000, 1);
}

void SampleBankPlayer::stopNote(uint8_t channel, uint8_t pitch) {
    channel &= 0x0f;
    for (Voice &voice : m_voices) {
        if (voice.stage == IDLE || voice.channel != channel || voice.key != pitch) {
            continue;
        }
        // drums play to their end
        if (channel == DRUM_CHANNEL && !(voice.zone->flags & BANK_ZONE_LOOPS)) {
            continue;
        }
        if (m_channels[channel].pedal) {
            voice.sustained = true;
        } else {
            releaseVoice(voice);
        }
    }
}

void SampleBankPlayer::releaseChannel(uint8_t channel) {
    for (Voice &voice : m_voices) {
        if (voice.stage != IDLE && voice.channel == channel) {
            releaseVoice(voice);
        }
    }
}

void SampleBankPlayer::allNotesOff() {
    for (uint8_t i = 0; i < CHANNELS; i++) {
        m_channels[i].pedal = false;
        releaseChannel(i);
    }
}

void SampleBankPlayer::allSoundOff() {
    for (Voice &voice : m_voices) {
        voice.stage = IDLE;
    }
    m_reverb.reset();
}

void SampleBankPlayer::changeProgram(uint8_t channel, uint8_t program) {
    Channel &ch = m_channels[channel & 0x0f];
    ch.program = program & 0x7f;
    ch.bank = ch.bankSelect;
}

void SampleBankPlayer::setVolume(uint8_t channel, uint8_t volume) {
    m_channels[channel & 0x0f].volume = volume & 0x7f;
}

void SampleBankPlayer::setPan(uint8_t channel, uint8_t pan) {
    m_channels[channel & 0x0f].pan = pan & 0x7f;
}

void SampleBankPlayer::setPitchBending(uint8_t channel, uint16_t bending) {
    m_channels[channel & 0x0f].bend = bending & 0x3fff;
    updatePitch(channel & 0x0f);
}

void SampleBankPlayer::setPitchBendRange(uint8_t channel, uint8_t semitones, uint8_t cents) {
    m_channels[channel & 0x0f].bendRange = semitones * 100 + cents;
    updatePitch(channel & 0x0f);
}

void SampleBankPlayer::setTuning(uint8_t channel, int16_t cents) {
    m_channels[channel & 0x0f].tuning = cents;
    updatePitch(channel & 0x0f);
}

bool SampleBankPlayer::controlChange(uint8_t channel, uint8_t controller, uint8_t value) {
    channel &= 0x0f;
    Channel &ch = m_channels[channel];
    switch (controller) {
        case 0:
            ch.bankSelect = value;
            return true;
        case 1:
            ch.modulation = value;
            return true;
        case 11:
            ch.expression = value;
            return true;
        case 64:
            ch.pedal = value >= 64;
            if (!ch.pedal) {
                for (Voice &voice : m_voices) {
                    if (voice.sustained && voice.channel == channel) {
                        releaseVoice(voice);
                    }
                }
            }
            return true;
        case 91:
            ch.reverb = value;
            return true;
        case 120:
            for (Voice &voice : m_voices) {
                if (voice.stage != IDLE && voice.channel == channel) {
                    fadeVoice(voice);
                }
            }
            return true;
        case 121:
            controlChange(channel, 64, 0);
            resetControllers(channel);
            return true;
        case 123:
            for (Voice &voice : m_voices) {
                if (voice.stage != IDLE) {
                    if (voice.channel == channel) {
                        stopNote(channel, voice.key);
                    }
                }
            }
            return true;
        default:
            return false;
    }
}

// Level of the voice at the end of this block. False when the voice is over.
bool SampleBankPlayer::advanceEnvelope(Voice &voice, int32_t &level, uint32_t &attack) {
    const BankZone &zone = *voice.zone;
    attack = 0x10000;
    voice.stageFrames += FRAMES;
    if (voice.stage == ATTACK) {
        const uint32_t frames = msFrames(zone.attackMs);
        if (voice.stageFrames >= frames) {
            voice.stage = HOLD;
            voice.stageFrames = 0;
        } else {
            attack = ((uint64_t) voice.stageFrames << 16) / frames;
        }
    } else if (voice.stage == HOLD) {
        if (voice.stageFrames >= msFrames(zone.holdMs)) {
            voice.stage = DECAY;
        }
    }
    if (voice.stage == DECAY) {
        const int32_t sustain = zone.sustain * (DB / 2);
        if (voice.envelope < sustain) {
            voice.envelope += slope(zone.decay, 16);
            if (voice.envelope > sustain) {
                voice.envelope = sustain;
            }
        }
    } else if (voice.stage == RELEASE) {
        voice.envelope += voice.releaseStep;
    }
    voice.natural += slope(zone.naturalDecay, 64);
    level = voice.envelope + voice.natural;
    return level + voice.attenuation < SILENCE;
}

// The three loops below take most of the time of the synth. They run from RAM, so that they
// do not compete with the samples for the flash cache.

// Expand the samples a block needs into SOURCE
void __not_in_flash_func(SampleBankPlayer::unpack)(const Voice &voice, uint32_t needed,
                                                   uint32_t loop) {
    const uint32_t length = voice.zone->length;
    uint32_t position = voice.position;
    int16_t *out = SOURCE;
    while (needed) {
        if (position >= length) {
            if (!loop) {
                while (needed--) {
                    *out++ = 0;
                }
                return;
            }
            position -= loop;
        }
        uint32_t run = BANK_BLOCK - (position & (BANK_BLOCK - 1));
        if (run > length - position) {
            run = length - position;
        }
        if (run > needed) {
            run = needed;
        }
        const int32_t scale = m_scale[voice.scale[position >> BANK_BLOCK_SHIFT] & 63];
        const int8_t *in = voice.pcm + position;
        position += run;
        needed -= run;
        const int8_t *end = in + run;
        while (in != end) {
            *out++ = (*in++ * scale) >> 6;
        }
    }
}

// Resample SOURCE into RESAMPLED. Returns the phase after the block.
uint32_t __not_in_flash_func(SampleBankPlayer::interpolate)(uint32_t phase, uint32_t ratio) {
    int16_t *out = RESAMPLED;
    int16_t *end = out + FRAMES;
    while (out != end) {
        const int16_t *source = SOURCE + (phase >> 16);
        const int32_t first = source[0];
        *out++ = first + (((source[1] - first) * (int32_t) ((phase << 16) >> 18)) >> 14);
        phase += ratio;
    }
    return phase;
}

// Add RESAMPLED to the mix. The gains move every four frames.
void __not_in_flash_func(SampleBankPlayer::mix)(int32_t gainL, int32_t gainR, int32_t stepL,
                                                int32_t stepR, uint32_t send) {
    const int16_t *in = RESAMPLED;
    const int16_t *end = in + FRAMES;
    MixFrame *out = m_mix;
    while (in != end) {
        const int32_t left = gainL >> 8;
        const int32_t right = gainR >> 8;
        const int32_t reverb = ((left + right) * (int32_t) send) >> 8;
        for (int i = 0; i < 4; i++) {
            const int32_t value = *in++;
            out->left += (value * left) >> 6;
            out->right += (value * right) >> 6;
            out->reverb += (value * reverb) >> 6;
            out++;
        }
        gainL += stepL * 4;
        gainR += stepR * 4;
    }
}

void SampleBankPlayer::render(Voice &voice) {
    const BankZone &zone = *voice.zone;
    const Channel &ch = m_channels[voice.channel];

    if (voice.stage == DELAY) {
        voice.stageFrames += FRAMES;
        if (voice.stageFrames >= msFrames(zone.delayMs)) {
            voice.stage = ATTACK;
            voice.stageFrames = 0;
        }
        return;
    }

    int32_t level;
    uint32_t attack;
    if (!advanceEnvelope(voice, level, attack)) {
        voice.stage = IDLE;
        return;
    }

    // Pitch: triangle vibrato from the zone and the modulation wheel
    int32_t pitch = voice.basePitch + ch.pitch;
    const int32_t depth = zone.vibrato + ch.modulation * 50 / 127;
    voice.vibratoPhase += (uint32_t) ((uint64_t) (zone.vibratoRate ? zone.vibratoRate : 88) *
        FRAMES * (1ull << 28) / RATE);
    if (depth) {
        const int32_t ramp = (int32_t) voice.vibratoPhase >> 16;    // -32768..32767
        const int32_t triangle = (ramp < 0 ? -ramp : ramp) - 16384; // -16384..16384
        pitch += (cents(depth) * triangle) >> 14;
    }
    uint32_t ratio = exp2Fixed(pitch);
    if (ratio > MAX_RATIO) {
        ratio = MAX_RATIO;
    }

    // Gains, Q22
    const int32_t total = level + voice.attenuation + m_levelLut[ch.volume] +
        m_levelLut[ch.expression];
    uint32_t gain = exp2Fixed(-total) >> 2;                         // Q14
    if (gain > 0x7fff) {
        gain = 0x7fff;
    }
    gain = (gain * (attack >> 2)) >> 6;                             // Q22
    int32_t pan = ch.pan + voice.pan;
    pan = pan < 0 ? 0 : (pan > 127 ? 127 : pan);
    const int32_t targetL = (gain >> 8) * m_panLut[128 - pan] >> 6;
    const int32_t targetR = (gain >> 8) * m_panLut[pan] >> 6;
    if (!voice.started) {
        // no ramp on a percussive start, it would soften the strike
        voice.gainL = attack == 0x10000 ? targetL : 0;
        voice.gainR = attack == 0x10000 ? targetR : 0;
        voice.started = true;
    }
    int32_t gainL = voice.gainL;
    int32_t gainR = voice.gainR;
    const int32_t stepL = (targetL - gainL) / (int32_t) FRAMES;
    const int32_t stepR = (targetR - gainR) / (int32_t) FRAMES;
    voice.gainL = targetL;
    voice.gainR = targetR;

    const uint32_t loop = (zone.flags & BANK_ZONE_LOOPS) ? zone.length - zone.loopStart : 0;
    unpack(voice, ((voice.fraction + ratio * FRAMES) >> 16) + 2, loop);
    const uint32_t phase = interpolate(voice.fraction, ratio);
    mix(gainL, gainR, stepL, stepR, ch.reverb);

    voice.fraction = phase & 0xffff;
    voice.position += phase >> 16;
    if (voice.position >= zone.length) {
        if (loop) {
            voice.position = zone.loopStart + (voice.position - zone.loopStart) % loop;
        } else {
            voice.stage = IDLE;
        }
    }
}

uint8_t SampleBankPlayer::renderBlock(int16_t *samples) {
    for (MixFrame &frame : m_mix) {
        frame = {0, 0, 0};
    }
    uint8_t sounding = 0;
    for (Voice &voice : m_voices) {
        if (voice.stage != IDLE) {
            render(voice);
            sounding++;
        }
    }
    for (const MixFrame &frame : m_mix) {
        int32_t wetL, wetR;
        m_reverb.process(frame.reverb >> 8, wetL, wetR);
        *samples++ = limit((frame.left >> 8) + wetL);
        *samples++ = limit((frame.right >> 8) + wetR);
    }
    return sounding;
}

void SampleBankPlayer::synthTask() {
    struct audio_buffer *buffer = m_audioTarget.takeAudioBuffer(false);
    if (!buffer) {
        return;
    }
    const absolute_time_t start = get_absolute_time();
    const uint8_t sounding = renderBlock((int16_t *) buffer->buffer->bytes);
    buffer->sample_count = FRAMES;
    const uint32_t elapsed = (uint32_t) absolute_time_diff_us(start, get_absolute_time());
    m_blocks++;
    m_totalUs += elapsed;
    if (elapsed > m_worstUs) {
        m_worstUs = elapsed;
        m_worstVoices = sounding;
    }
    m_audioTarget.giveAudioBuffer(buffer);
}

void SampleBankPlayer::showStats() {
    printf("MIDI: %lu blocks, average %lu us, worst %lu us with %u voices, of %lu us; stolen %lu\n",
        (unsigned long) m_blocks, (unsigned long) (m_blocks ? m_totalUs / m_blocks : 0),
        (unsigned long) m_worstUs, m_worstVoices,
        (unsigned long) (1000000ull * FRAMES / RATE), (unsigned long) m_stolen);
    m_blocks = m_totalUs = m_worstUs = m_stolen = 0;
}

#ifdef MIDI_STATS
// Time of a block with every voice sounding, for several programs and heights
void SampleBankPlayer::benchmark() {
    static int16_t samples[FRAMES * 2];
    static const uint8_t PROGRAMS[] = {0, 19, 48, 61};
    for (uint8_t program : PROGRAMS) {
        for (uint8_t base : {30, 60}) {
            allSoundOff();
            for (uint8_t i = 0; i < MAX_VOICES; i++) {
                changeProgram(i % 8, program);
                playNote(i % 8, base + i * 36 / MAX_VOICES, 100);
            }
            uint32_t total = 0, worst = 0, voices = 0;
            for (uint32_t i = 0; i < 100; i++) {
                const absolute_time_t start = get_absolute_time();
                voices += renderBlock(samples);
                const uint32_t elapsed = absolute_time_diff_us(start, get_absolute_time());
                total += elapsed;
                worst = elapsed > worst ? elapsed : worst;
            }
            printf("MIDI benchmark: program %u from key %u, %lu voices, average %lu us, worst %lu us\n",
                program, base, (unsigned long) voices / 100, (unsigned long) total / 100,
                (unsigned long) worst);
        }
    }
    allSoundOff();
    resetChannelState();
}
#endif
