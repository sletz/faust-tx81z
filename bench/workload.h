// The note sequences both benchmark harnesses play, block by block.
// Events land on block boundaries (the same frames for both engines), as a
// host delivers them with a block-granular MIDI buffer.
// The two voices are frozen in bench/voices.json: LatelyBass (the patch's
// initial voice, factory voice C15) and Organ 1, a voice of the 16-voice bank
// the Cmajor patch had before its 128 factory voices (upstream 2e52bf8936),
// kept so that the measurements stay comparable.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct MidiEvent
{
    int64_t frame;
    uint8_t status, data1, data2;
};

struct Workload
{
    std::string name;
    std::string description;
    int program;                 // 1-based index in bench/voices.json
    std::vector<MidiEvent> events;
};

inline std::vector<Workload> makeWorkloads (int64_t frames, int rate)
{
    std::vector<Workload> list;

    // 8 notes held for the whole run, on a sustaining voice: every voice
    // computes on every sample in both engines — the pure per-voice cost.
    Workload full { "8-voices", "8 notes held, Organ 1 (sustains)", 2, {} };
    for (int k = 0; k < 8; ++k)
        full.events.push_back ({ 0, 0x90, uint8_t (48 + 3 * k), 100 });
    list.push_back (full);

    // A bass line: one note every 250 ms, held 200 ms, on the default voice.
    // Mostly 1-2 voices sound at once (each release overlaps the next note).
    Workload phrase { "bass-line", "bass line, 4 notes/s, LatelyBass", 1, {} };
    const int pattern[] = { 36, 36, 48, 43, 36, 46, 48, 41 };
    const int64_t step = rate / 4, hold = rate / 5;
    for (int64_t t = 0, i = 0; t + hold < frames; t += step, ++i)
    {
        auto note = uint8_t (pattern[i % 8]);
        phrase.events.push_back ({ t, 0x90, note, uint8_t (80 + 40 * (i % 2)) });
        phrase.events.push_back ({ t + hold, 0x80, note, 0 });
    }
    list.push_back (phrase);

    // Nothing played: the cost of an idle instrument.
    list.push_back ({ "idle", "no notes", 1, {} });
    return list;
}
