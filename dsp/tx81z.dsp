// TX81Z — a 4-operator FM synthesiser.
//
// Faust port of the TX81Z example of the Cmajor toolkit
// (reference/cmajor/TX81Z.cmajor, (C)2024 Cmajor Software Ltd, GPLv3).
// Every parameter keeps the name, range and default of the Cmajor endpoint
// annotations, and every per-sample rule follows the Cmajor processors; the
// comments name the processor or function each definition ports.
//
// Polyphony: this file is one voice (key, gain, gate). The host allocates
// voices (8, like the Cmajor graph) and runs `effect` once on their sum.

declare name "TX81Z";
declare version "1.0";
declare author "Faust port of the Cmajor TX81Z example";
declare license "GPL-3.0-or-later";
declare description "4-operator FM synthesiser, port of the Cmajor TX81Z patch";
declare nvoices "8";
declare tail_sec "4";

import("stdfaust.lib");

//==============================================================================
// Host voice controls. `key` is the MIDI note and `gain` the velocity / 127,
// as std::midi::MPEConverter gives them to the Cmajor voices.

key  = nentry("key", 60, 0, 127, 1);
vel  = nentry("gain", 0.8, 0, 1, 0.001);
gate = button("gate");

// Pitch wheel, in semitones. Cmajor's MPE converter maps the wheel to
// ±48 semitones; the port uses the TX81Z's ±2 (see the README).
bend = hslider("Pitch Bend [midi:pitchwheel] [hide:1]", 0, -2, 2, 0.001);

// A note-on reaches the voice: the gate rises.
trig = (gate > 0) & (gate' <= 0);
latch(x) = ba.sAndH(trig, x);

// Cmajor recomputes its derived values in event handlers: at note-on and when
// one of their parameters changes. `onEvent(c, x)` holds x, computed from
// controls only — so once per block — and samples it when c is true; the
// expensive pow/exp then never run per sample.
changed(x) = x != x';
onEvent(c, x) = ba.sAndH(c, x);

//==============================================================================
// Parameters, in the order of the Cmajor Instrument graph.

pitchOffset = hslider("Pitch Offset", -12, -24, 24, 1);
algorithm   = hslider("Algorithm", 2, 1, 8, 1);

// Per-operator defaults, operators 1 to 4 (Cmajor init annotations).
waveInit   = (1, 1, 5, 1);
levelInit  = (99, 74, 71, 79);
fixedInit  = (0, 0, 0, 0);
multInit   = (0.5, 0.5, 1.0, 1.0);
fbInit     = (0, 0, 0, 7);
arInit     = (31, 31, 31, 31);
d1rInit    = (9, 9, 17, 16);
d1lInit    = (0, 0, 0, 3);
d2rInit    = (0, 0, 0, 7);
rrInit     = (8, 8, 8, 8);
kvsInit    = (0, 1, 1, 3);
rsInit     = (1, 1, 1, 0);

init(t, i) = ba.take(i + 1, t);

waveshape(i)  = hslider("Osc %n Waveshape",       init(waveInit, i),  1, 8, 1)    with { n = i + 1; };
level(i)      = hslider("Osc %n Level",           init(levelInit, i), 0, 99, 1)   with { n = i + 1; };
fixed(i)      = hslider("Osc %n Fixed Freq",      init(fixedInit, i), 0, 32640, 0.1) with { n = i + 1; };
multiplier(i) = hslider("Osc %n Freq Multiplier", init(multInit, i),  0, 28, 0.0001) with { n = i + 1; };
feedback(i)   = hslider("Osc %n Feedback",        init(fbInit, i),    0, 7, 1)    with { n = i + 1; };
attackRate(i) = hslider("Osc %n Attack Rate",     init(arInit, i),    0, 31, 1)   with { n = i + 1; };
decayRate1(i) = hslider("Osc %n Decay Rate 1",    init(d1rInit, i),   0, 31, 1)   with { n = i + 1; };
decayLevel(i) = hslider("Osc %n Decay Level",     init(d1lInit, i),   0, 15, 1)   with { n = i + 1; };
decayRate2(i) = hslider("Osc %n Decay Rate 2",    init(d2rInit, i),   0, 31, 1)   with { n = i + 1; };
releaseRate(i)= hslider("Osc %n Release Rate",    init(rrInit, i),    1, 15, 1)   with { n = i + 1; };
kvs(i)        = hslider("Osc %n KVS",             init(kvsInit, i),   0, 7, 1)    with { n = i + 1; };
rateScaling(i)= hslider("Osc %n Rate Scaling",    init(rsInit, i),    0, 3, 1)    with { n = i + 1; };

//==============================================================================
// namespace TX81Z: parameter mappings.

// std::levels::dBtoGain
dBtoGain(db) = select2(db > -100.0, 0.0, pow(10.0, db * 0.05));

// TX81Z::operatorFactor
operatorFactor = 4.0;

// TX81Z::feedbackAmount
feedbackAmount(l) = ba.selectn(8, int(l), 0.0, 0.008, 0.015, 0.024, 0.07, 0.12, 0.19, 0.26);

// TX81Z::keyVelocityMapping
kvmFactor(l, j) = ba.selectn(8, int(l),
    ba.take(j + 1, (0.0, 0.0, 0.0, 0.0, 0.0)),
    ba.take(j + 1, (-34.2, 83.9, -76.2, 36.7, -15.5)),
    ba.take(j + 1, (-59.6, 146.5, -135.9, 69.2, -24.8)),
    ba.take(j + 1, (-110.5, 266.3, -236.0, 110.7, -34.2)),
    ba.take(j + 1, (-145.5, 351.8, -313.0, 147.4, -43.7)),
    ba.take(j + 1, (-184.7, 447.4, -399.4, 188.2, -53.8)),
    ba.take(j + 1, (-147.4, 366.2, -346.2, 185.8, -59.7)),
    ba.take(j + 1, (-98.8, 259.8, -274.3, 178.0, -64.9)));

keyVelocityMapping(l, v) = dBtoGain(db)
with {
    v2 = v * v;
    db = kvmFactor(l, 0) * (v2 * v2) + kvmFactor(l, 1) * (v2 * v) + kvmFactor(l, 2) * v2
       + kvmFactor(l, 3) * v + kvmFactor(l, 4);
};

// TX81Z::levelToGain
levelToGain(l) = dBtoGain(0.74 * (l + 1.0) - 73.26);

// TX81Z::envelopeDecayLevel
envelopeDecayLevel(l) = select2(l == 0, dBtoGain(-3.0 * (15.0 - l)), 0.0);

// TX81Z::enveloperAttackRate (a linear attack)
attackFactor(rate, adj) = min(1.0, max(0.0, 1.0 / (sr * pow(2.0, 3.5 - (rate + adj) * 0.5))));

// TX81Z::enveloperDecayRateFactor: at rate 11, -24 dB take 1 s; two rate
// steps less double the time. Rate 0 holds.
decayFactor(rate, adj) = select2(rate == 0, 1.0 / exp(log(16.0) / samplesPer24db), 1.0)
with {
    samplesPer24db = sr * pow(2.0, 5.5 - (rate + adj) * 0.5);
};

// TX81Z::envelopeReleaseRateFactor: release rate 1 = decay rate 3.
releaseFactor(rate, adj) = decayFactor(1 + rate * 2, adj);

// TX81Z::rateScalingFactor: linear between notes 28 and 110.
rateScalingFactor(rs, note) = select2(note < 28.0, select2(note > 110.0, mid, upper), lower)
with {
    lower = ba.selectn(4, int(rs), -0.5, -0.5, 0.0, 0.5);
    upper = ba.selectn(4, int(rs), 1.0, 3.0, 7.0, 15.0);
    mid = lower + (upper - lower) * ((note - 28.0) / (110.0 - 28.0));
};

sr = float(ma.SR);

//==============================================================================
// TX81Z::getWaveshape — the 8 waveshapes, all pieces of sines.
//
// Each piece is A + B * sin(X * K) with K = 2π (sinOfPhase) or 4π
// (sinOf2Phase). Selecting (A, B, X, K) first and calling sin once gives the
// same arguments, hence the same samples, as the Cmajor branches, at the cost
// of one sine per operator instead of one per candidate piece.
// The phase is wrapped with C fmod, which keeps negative values, as Cmajor does.

twoPi  = 6.283185307179586;
fourPi = 12.566370614359172;

getWaveshape(w, phase0) = A + B * sin(X * K)
with {
    q = fmod(phase0, 1.0);
    lt(t) = q < t;
    // pieces: (A, B, X, K), chosen by the phase region of each waveshape
    pick(c, a, b) = select2(c, b, a);  // c ? a : b
    w1 = (0.0, 1.0, q, twoPi);
    w2 = (pick(lt(0.5), 1.0, -1.0), 1.0,
          pick(lt(0.25) | (q >= 0.5) & lt(0.75), q - 0.25, q + 0.25), twoPi);
    w3 = (0.0, pick(lt(0.5), 1.0, 0.0), q, twoPi);
    w4 = (pick(lt(0.5), 1.0, 0.0), pick(lt(0.5), 1.0, 0.0),
          pick(lt(0.25), q - 0.25, q + 0.25), twoPi);
    w5 = (0.0, pick(lt(0.5), 1.0, 0.0), 2.0 * q, twoPi);
    w6 = (pick(lt(0.25), 1.0, pick(lt(0.5), -1.0, 0.0)), pick(lt(0.5), 1.0, 0.0),
          pick(lt(0.125) | (q >= 0.25) & lt(0.375), q - 0.125, q + 0.125), fourPi);
    w7 = (0.0, pick(lt(0.25), 1.0, pick(lt(0.5), -1.0, 0.0)), q, fourPi);
    w8 = (pick(lt(0.5), 1.0, 0.0), pick(lt(0.25), 1.0, pick(lt(0.5), -1.0, 0.0)),
          pick(lt(0.125) | (q >= 0.25) & lt(0.375), q - 0.125, q + 0.125), fourPi);
    field(j) = ba.selectn(8, int(w) - 1, ba.take(j, w1), ba.take(j, w2), ba.take(j, w3),
                          ba.take(j, w4), ba.take(j, w5), ba.take(j, w6), ba.take(j, w7), ba.take(j, w8));
    inRange = (w >= 1) & (w <= 8);
    A = field(1) * inRange;
    B = field(2) * inRange;
    X = field(3);
    K = field(4);
};

//==============================================================================
// processor TX81Z::Envelope
//
// State (stage, value, killed); stages 0 idle, 1 attack, 2 decay 1, 3 decay 2,
// 4 release. `killed` is the Cmajor `active = false` that decay 2 sets once
// the value falls below the limit; the next note-on clears it.

envelopeLimit = 0.0001;

// Decay 1 toward a level of 0 (Decay Level 0, the default of operators 1 to 3)
// never reaches its target: Cmajor multiplies the value until it rounds to 0,
// through the subnormal range, which costs CPU on hosts that do not flush
// them (x86 without FTZ) and gives subnormal outputs in single precision from
// about 40 s into a held note. The port sets the value to 0 below
// envelopeFloor (-400 dB), where the voice output, at most 173 dB below the
// value (level 0: -72.5 dB, key velocity: -100 dB), is still a normal float: the
// envelope then ends as Cmajor's does once its value reaches 0 (decay 2,
// killed), only earlier, 400 dB down.
envelopeFloor = 1e-20;
flush(x) = select2(x < envelopeFloor, x, 0.0);

// Outputs: keyScaling × value, or 0 when nothing is written (idle); and
// whether the envelope is out of idle.
envelope(i) = (step ~ (_, _, _)) <: out, sounding
with {
    keyScaling = latch(keyVelocityMapping(kvs(i), vel));
    // Envelope::calculateEnvelope(), called at note-on and on rate events,
    // with the rate-scaling offset of the note (Cmajor latches it at note-on;
    // here it is read again at each rate event, see the README).
    adj = rateScalingFactor(rateScaling(i), key);
    calculateEnvelope = trig | changed(attackRate(i)) | changed(decayRate1(i))
                      | changed(decayRate2(i)) | changed(releaseRate(i));
    af  = onEvent(calculateEnvelope, attackFactor(attackRate(i), adj));
    d1t = envelopeDecayLevel(decayLevel(i));
    d1f = onEvent(calculateEnvelope, decayFactor(decayRate1(i), adj));
    d2f = onEvent(calculateEnvelope, decayFactor(decayRate2(i), adj));
    rf  = onEvent(calculateEnvelope, releaseFactor(releaseRate(i), adj));

    step(s, v, killed) = s2, v2, k2
    with {
        k0 = killed * (1 - trig);
        active = (gate > 0) & (k0 == 0);
        restart = (s == 0) | (s == 4);
        vA = select2(restart, v, 0.0);
        eA = select2(restart, s, 1);
        inAttack = (eA == 1) & (vA < 1.0);
        vB = select2(eA == 1, vA, 1.0);
        eB = select2(eA == 1, eA, 2);
        inDecay1 = (eB == 2) & (vB > d1t);
        vOn = select2(inAttack, select2(inDecay1, vB * d2f, flush(vB * d1f)), vA + af);
        sOn = select2(inAttack, select2(inDecay1, 3, 2), 1);
        kOn = (sOn == 3) & (vOn < envelopeLimit);
        releasing = v > envelopeLimit;
        vOff = select2(releasing, v, v * rf);
        sOff = select2(releasing, 0, 4);
        s2 = select2(active, sOff, sOn);
        v2 = select2(active, vOff, vOn);
        k2 = select2(active, k0, kOn);
    };
    out(s, v, killed) = select2(s == 0, keyScaling * v, 0.0);
    sounding(s, v, killed) = s != 0;
};

amplitude(i) = envelope(i) : (_, !);
sounding(i)  = envelope(i) : (!, _);

//==============================================================================
// processor TX81Z::Oscillator
//
// Input: the modulator (one sample late, from the matrix). State (phase,
// value): the phase advances and the value is recomputed only while the
// amplitude is > 0; the phase is reset at note-on, the value never.

oscillator(i, modulator) = (step ~ (_, _)) : (!, _) : out
with {
    amp = amplitude(i);
    active = amp > 0;
    // Oscillator::calculatePhaseIncrement(), called at note-on and on bend,
    // fixed-frequency and ratio events. The transpose is that of the note
    // (Cmajor latches it at note-on; here it is read again at those events).
    calculatePhaseIncrement = trig | changed(bend) | changed(fixed(i)) | changed(multiplier(i));
    notePitch = key + pitchOffset;
    // std::notes::noteToFrequency
    noteFrequency = fixed(i) + multiplier(i) * (440.0 * pow(2.0, (1.0 / 12.0) * (notePitch + bend - 69.0)));
    phaseIncrement = onEvent(calculatePhaseIncrement, noteFrequency / sr);
    fb = feedbackAmount(feedback(i));
    gain = levelToGain(level(i));

    step(phase, value) = phase2, value2
    with {
        p0 = select2(trig, phase, 0.0);
        phase2 = select2(active, p0, fmod(p0 + phaseIncrement, 1.0));
        value2 = select2(active, value,
                         amp * getWaveshape(waveshape(i), phase2 + (operatorFactor * modulator) + (value * fb)));
    };
    out(value) = select2(active, 0.0, gain * value);
};

//==============================================================================
// processor TX81Z::AlgorithmMatrix
//
// From the four oscillator outputs (o1..o4 = Cmajor osc[0..3]) to the
// modulator inputs (m1..m3 = mod[0..2]; mod[3] is never written) and the
// carrier sum. Cmajor stream writes accumulate, in the order written here.

matrix(o1, o2, o3, o4) = m1, m2, m3, out
with {
    a = int(algorithm);
    sel(e1, e2, e3, e4, e5, e6, e7, e8) = ba.selectn(8, a - 1, e1, e2, e3, e4, e5, e6, e7, e8);
    m1  = sel(o2,  o2,      o4 + o2, o3 + o2, o2,  o4, 0.0, 0.0);
    m2  = sel(o3,  o4 + o3, o3,      0.0,     0.0, o4, 0.0, 0.0);
    m3  = sel(o4,  0.0,     0.0,     o4,      o4,  o4, o4,  0.0);
    out = sel(o1,  o1,      o1,      o1,      o3 + o1, o3 + o2 + o1, o3 + o2 + o1, o4 + o3 + o2 + o1);
};

//==============================================================================
// graph Voice: the matrix's modulator outputs come back one sample late
// (Cmajor `-> [1] ->`), which is the delay of the Faust `~`.

// Second output: 1 while any envelope is out of idle, i.e. while the Cmajor
// voice can still produce sound. Faust polyphonic hosts free a released voice
// after one block below -90 dB; the waveshapes 3-8 are silent for half of
// each period, so at low pitches a whole block can be 0 in mid-release and
// the voice would be cut. This channel keeps the voice alive exactly as long
// as its envelopes; `effect` discards it (its sum is the active voice count).
voice = (operators ~ si.bus(3)) : (!, !, !, _), activity
with {
    activity = max(max(sounding(0), sounding(1)), max(sounding(2), sounding(3)));
    operators(m1, m2, m3) = oscillator(0, m1), oscillator(1, m2), oscillator(2, m3), oscillator(3, 0.0)
                          : matrix;
};

process = voice;

//==============================================================================
// processor TX81Z::OutputFilter: DC blocker (std::filters::dcblocker,
// R = 0.996) and volume, once on the sum of the voices. The Cmajor output is
// mono; it is duplicated for stereo hosts.

volume = hslider("Volume", -6, -48, 0, 1);

dcblocker = loop ~ (_, _) : (!, _)
with {
    loop(x1, y1, x) = x, (x - x1 + 0.996 * y1);
};

effect = (dcblocker : *(dBtoGain(volume))), ! <: _, _;
