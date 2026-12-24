#ifndef SAMPLE_BANK_PLAYER_H
#define SAMPLE_BANK_PLAYER_H

#include <cinttypes>
#include "Player.h"
#include "AudioTarget.h"
#include "FixedReverb.h"
#include "SampleBank.h"

// Plays the multisampled GM bank. Pitch and levels are kept as base 2 logarithms in
// 1/65536 octave (6.02 dB) and turned into linear values once per block; gains ramp
// along the block.
class SampleBankPlayer: public Player {
public:
    static constexpr uint32_t SAMPLE_RATE = 24000;
    static constexpr uint16_t BLOCK_FRAMES = 64;
    static constexpr uint16_t POOL_BUFFERS = 32;
    static constexpr uint8_t MAX_VOICES = 64;
    static constexpr uint8_t CHANNELS = 16;
    static constexpr uint8_t DRUM_CHANNEL = 9;

    explicit SampleBankPlayer(AudioTarget &audioTarget);
    virtual bool init();
    virtual void playNote(uint8_t channel, uint8_t pitch, uint8_t velocity);
    virtual void stopNote(uint8_t channel, uint8_t pitch);
    virtual void allNotesOff();
    virtual void allSoundOff();
    virtual void resetChannelState();
    virtual void changeProgram(uint8_t channel, uint8_t program);
    virtual void setVolume(uint8_t channel, uint8_t volume);
    virtual void setPan(uint8_t channel, uint8_t pan);
    virtual void setPitchBending(uint8_t channel, uint16_t bending);
    virtual void setPitchBendRange(uint8_t channel, uint8_t semitones, uint8_t cents);
    virtual void setTuning(uint8_t channel, int16_t cents);
    virtual bool controlChange(uint8_t channel, uint8_t controller, uint8_t value);
    virtual void synthTask();
    virtual void showStats();
#ifdef MIDI_STATS
    void benchmark();
#endif
    virtual uint16_t audioBufferCount() const { return POOL_BUFFERS; }
    virtual uint16_t audioBufferSamples() const { return BLOCK_FRAMES; }

private:
    enum Stage : uint8_t { IDLE, DELAY, ATTACK, HOLD, DECAY, RELEASE };

    struct Voice {
        const BankZone *zone;
        const int8_t *pcm;
        const uint8_t *scale;
        uint32_t position;      // sample index
        uint32_t fraction;      // 1/65536 sample
        int32_t basePitch;      // log2 of the ratio without bend or vibrato
        int32_t attenuation;    // zone and velocity
        int32_t envelope;       // attenuation of the decay and release stages
        int32_t natural;        // attenuation of the natural decay
        int32_t releaseStep;
        int32_t gainL;          // Q22, value at the end of the last block
        int32_t gainR;
        uint32_t stageFrames;   // frames spent in the stage
        uint32_t vibratoPhase;
        uint16_t serial;
        Stage stage;
        uint8_t channel;
        uint8_t key;
        int8_t pan;
        bool started;           // gains are valid
        bool sustained;         // key released with the pedal down
    };

    struct MixFrame {
        int32_t left;
        int32_t right;
        int32_t reverb;
    };

    struct Channel {
        uint8_t program;
        uint8_t bankSelect;     // CC0, used by the next program change
        uint8_t bank;
        uint8_t volume;
        uint8_t expression;
        uint8_t pan;
        uint8_t modulation;
        uint8_t reverb;
        bool pedal;
        uint16_t bend;
        uint16_t bendRange;     // cents
        int16_t tuning;         // cents
        int32_t pitch;          // bend and tuning, 1/65536 octave
    };

    Voice &startVoice(const BankZone &zone, uint8_t channel, uint8_t key, uint8_t velocity);
    Voice *allocateVoice();
    void releaseVoice(Voice &voice);
    void fadeVoice(Voice &voice);
    void releaseChannel(uint8_t channel);
    void updatePitch(uint8_t channel);
    void resetControllers(uint8_t channel);
    void render(Voice &voice);
    void unpack(const Voice &voice, uint32_t needed, uint32_t loop);
    uint32_t interpolate(uint32_t phase, uint32_t ratio);
    void mix(int32_t gainL, int32_t gainR, int32_t stepL, int32_t stepR, uint32_t send);
    uint8_t renderBlock(int16_t *samples);
    bool advanceEnvelope(Voice &voice, int32_t &level, uint32_t &attack);

    AudioTarget &m_audioTarget;
    FixedReverb m_reverb;
    const BankHeader &m_bank;
    const BankZone *m_zones;
    Voice m_voices[MAX_VOICES];
    Channel m_channels[CHANNELS];
    MixFrame m_mix[BLOCK_FRAMES];
    uint16_t m_scale[64];           // 2^(n / 4), Q6
    int32_t m_levelLut[128];        // attenuation of a velocity, volume or expression value
    int16_t m_panLut[129];          // sine quarter wave, Q14
    uint16_t m_serial;
    uint32_t m_blocks;
    uint32_t m_totalUs;
    uint32_t m_worstUs;
    uint8_t m_worstVoices;
    uint32_t m_stolen;
};

#endif /* SAMPLE_BANK_PLAYER_H */
