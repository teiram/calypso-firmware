#ifndef PLAYER_H
#define PLAYER_H

#include <cinttypes>

// One selectable audio engine. MIDIService drives whichever Player it is given,
// and a Player owns its own audio rendering (synthTask pulls a buffer from the
// AudioTarget, fills it and gives it back).
//
// SampleBankPlayer is the engine the firmware runs. WaveTablePlayer and
// SquareWavePlayer are kept buildable as alternatives; selecting between them is a matter of
// constructing the wanted one and handing it to MIDIService (there is no
// runtime selector yet).
class Player {
public:
    // Called once, after the AudioTarget is initialised and before the first
    // synthTask(). Returns false if the engine could not start.
    virtual bool init() = 0;
    virtual void playNote(uint8_t channel, uint8_t pitch, uint8_t velocity) = 0;
    virtual void stopNote(uint8_t channel, uint8_t pitch) = 0;
    // Silence every sounding voice, as a MIDI note-off would but without needing
    // a note-off for each key. The engine's own note table is authoritative, so
    // this lives here rather than being tracked separately by the caller: it is
    // what the idle watchdog and the FPGA reload hook call when a stream stops
    // mid-note and the note-off that would have released a key never arrives.
    virtual void allNotesOff() = 0;
    // Immediate silence: every voice stops where it stands instead of releasing
    // through its envelope. A transport stop (the file player's STOP, parking
    // the shared audio pins) wants this rather than a musical release, so
    // nothing of what was playing leaks into whatever is started next. The
    // default is allNotesOff(), for engines that do not distinguish the two.
    virtual void allSoundOff() { allNotesOff(); }
    // Return the per-channel performance state to the GM power-up defaults
    // (program 0, volume 100, pan centre, bend centred at +/-2 semitones).
    // Songs neither begin nor end with a full reset, so without this one song's
    // leftover bend, sensitivity, volume or patch would leak into the next.
    // Voices are not touched; a transport stop silences them separately.
    virtual void resetChannelState() {};
    virtual void changeProgram(__attribute__((__unused__)) uint8_t channel,
        __attribute__((__unused__)) uint8_t program) {};
    virtual void setVolume(__attribute__((__unused__)) uint8_t channel,
        __attribute__((__unused__)) uint8_t volume) {};
    virtual void setPan(__attribute__((__unused__)) uint8_t channel,
        __attribute__((__unused__)) uint8_t pan) {};
    virtual void setPitchBending(__attribute__((__unused__)) uint8_t channel,
        __attribute__((__unused__)) uint16_t bending) {};
    // RPN 0, the pitch bend sensitivity: how many semitones (plus cents) a full
    // sweep bends. The GM default is +/-2; songs routinely set 7, 12 or more,
    // and an engine that does not track it plays every bend at the wrong depth.
    virtual void setPitchBendRange(__attribute__((__unused__)) uint8_t channel,
        __attribute__((__unused__)) uint8_t semitones,
        __attribute__((__unused__)) uint8_t cents) {};
    // RPN 1 and 2, the fine and coarse tuning of the channel, added together.
    virtual void setTuning(__attribute__((__unused__)) uint8_t channel,
        __attribute__((__unused__)) int16_t cents) {};
    // The controllers without a method of their own. Returns false when the engine
    // does not handle it, and then the parser falls back to its own handling.
    virtual bool controlChange(__attribute__((__unused__)) uint8_t channel,
        __attribute__((__unused__)) uint8_t controller,
        __attribute__((__unused__)) uint8_t value) { return false; };
    virtual void synthTask() = 0;

    virtual void showStats() = 0;

    // Producer pool geometry this engine wants from the AudioTarget. The
    // wavetable mixer quantises a note start to a block, so it wants short
    // blocks; the square engine is indifferent. Both keep the same total slack
    // (count * samples frames), so the choice only moves the delivery step.
    virtual uint16_t audioBufferCount() const = 0;
    virtual uint16_t audioBufferSamples() const = 0;
};

#endif /* PLAYER_H */
