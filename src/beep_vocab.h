// ============================================================
//  Impulse buzzer vocabulary — shared by the watch and the anchor
// ============================================================
//
// Every sound either device can make is defined in ONE table, here, because the
// whole requirement is that the patterns be distinguishable *from each other*.
// A pattern is only meaningful relative to the others, so a copy of this table
// living in each firmware would be a copy that eventually drifts, and the day it
// drifts is the day two different events start sounding the same. Both projects
// link this directory (`symlink://../beep_vocab`).
//
// ── The hardware constraint ─────────────────────────────────
//
// Both buzzers are ACTIVE (self-oscillating) parts driven by a bare GPIO: the
// firmware writes HIGH and the buzzer emits its own fixed pitch. That is why
// start_beeping() can hold the pin high for 3000 ms and get a 3-second tone — a
// passive piezo would be silent. It also means there is NO pitch to spend:
// no note, no chord, no rising/falling sweep. Every distinction below is
// therefore carried by RHYTHM alone. (Changing that needs a hardware change to a
// passive transducer plus an LEDC channel, not a firmware change.)
//
// ── Cue 1: pulse LENGTH tells you WHICH DEVICE ──────────────
//
//      WATCH  — short, clipped chirps    (<= 120 ms)
//      ANCHOR — long, sustained blares   (>= 400 ms)
//
// No repeating watch pattern holds a tone longer than 120 ms and no anchor
// pattern holds one shorter than 400 ms, so the very first sound you hear has
// already told you whether the noise is on your wrist or across the room. That
// is the distinction that has to survive being half asleep, so it gets the
// strongest, crudest cue available.
//
// ── Cue 2: grouping tells you WHY ───────────────────────────
//
//   Device  Reason               Pattern                      Sounds like
//   ------  -------------------  ---------------------------  ---------------------
//   Watch   enforcement alarm    3 x 90 ms, once a second     chirp-chirp-chirp ...
//   Watch   paired OK            90, 90, then 500 ms          ti-ti-DAAA   (once)
//   Watch   boot OK              2 x 60 ms                    tick-tick    (once)
//   Watch   debug tick           1 x 40 ms                    tick         (once)
//   Anchor  enforcement alarm    700 on / 300 off, repeating  BRAAP BRAAP BRAAP ...
//   Anchor  identify me          one unbroken 2000 ms         BRAAAAAAAAAP (once)
//   Anchor  boot OK              3 x 400 ms                   baap baap baap (once)
//   Anchor  notice (diagnostic)  N x 250 ms                   bip bip      (once)
//
// The two alarms are the pair that actually matters, and they are maximally far
// apart: three 90 ms chirps versus one 700 ms blare — an 8x difference in tone
// length and a 3x difference in count, in opposite directions.
//
// The anchor's three one-shots separate by length alone (2000 / 400 / 250), so
// none of them can be mistaken for the 700 ms alarm blare in either direction.
//
// ── Two deliberate exceptions ───────────────────────────────
//
// 1. The watch's pairing chime ENDS on a 500 ms tone, which breaks the "watch is
//    always short" rule. It is a one-shot you only ever hear with the phone in
//    your hand, mid-pairing, so there is no ambiguity to protect — and ending
//    long is exactly what makes it read as "done" instead of "attention".
// 2. The anchor's 250 ms notice sits below the 400 ms floor. It is DEBUG_MODE
//    only and never fires during enforcement.
//
// ── Why both alarm groups are exactly 1000 ms ───────────────
//
// The escalation profiles decide how long a burst of noise lasts: 2000 ms on the
// watch, 3000 or 4000 ms on the anchor. A 1000 ms group divides all three
// exactly, so a burst always contains a whole number of groups and never cuts
// off mid-chirp. That is what makes the rhythm legible as a rhythm rather than
// as a ragged fragment, and it is why the numbers below are not round-ish
// guesses. If you retune a pattern, keep the group period a divisor of the burst
// lengths in PROFILE_TABLE (watch) and beep_durations() (anchor).

#pragma once

#include <stdbool.h>
#include <stdint.h>

// One segment of a pattern: `on_ms` of tone, then `off_ms` of silence. A pattern
// is a list of these; `loops` decides whether it repeats or plays once.
struct BeepSeg {
    uint16_t on_ms;
    uint16_t off_ms;
};

struct BeepPattern {
    const BeepSeg *segs;
    uint8_t        seg_count;
    bool           loops;
    const char    *name;      // appears in [BEEP] log lines
};

// ── The vocabulary (defined in beep_vocab.cpp) ──────────────
// Both devices' patterns are declared to both devices on purpose: it should be
// impossible to add a pattern to one without seeing what the other already says.
extern const BeepPattern BEEP_WATCH_ALARM;      // enforcement, criterion failing
extern const BeepPattern BEEP_WATCH_PAIRED;     // pairing accepted
extern const BeepPattern BEEP_WATCH_BOOT;       // boot completed
extern const BeepPattern BEEP_WATCH_TICK;       // DEBUG_MODE diagnostic
extern const BeepPattern BEEP_ANCHOR_ALARM;     // enforcement, anchor beeping
extern const BeepPattern BEEP_ANCHOR_IDENTIFY;  // "which anchor am I?"
extern const BeepPattern BEEP_ANCHOR_BOOT;      // boot completed
extern const BeepPattern BEEP_ANCHOR_NOTICE;    // DEBUG_MODE diagnostic (1 group)

// Length of one anchor diagnostic pulse, for the blocking debug_beeps() helper.
#define BEEP_ANCHOR_NOTICE_ON_MS   250
#define BEEP_ANCHOR_NOTICE_OFF_MS  150

// Total wall-clock duration of one pass through a pattern, in ms. Useful for
// callers that need to know when a one-shot will have finished.
uint32_t beep_pattern_duration_ms(const BeepPattern *p);

// ── Non-blocking player ─────────────────────────────────────
// Drives one pattern at a time. Service it from loop(); it never blocks and
// never delays, so it can run underneath enforcement, scanning, and BLE work.
//
// Timing is best-effort, not hard real-time: a segment that overruns because the
// caller was blocked elsewhere (a BLE scan, a GATT connect) simply advances on
// the next service call. That stretches one chirp rather than desynchronising
// the pattern, and it self-corrects immediately.

// How the player drives the pin. Supplied by each firmware so it can also update
// its own bookkeeping (output-envelope tracking, LED sync) on every edge.
typedef void (*BeepPinFn)(bool on);

void beep_player_init(BeepPinFn fn);

// Start `p` from its first segment, replacing anything already playing. Passing
// NULL is the same as beep_stop(). `who` is logged, for attributing a sound.
void beep_play(const BeepPattern *p, const char *who);

// Silence the pin and forget the current pattern.
void beep_stop(const char *who);

// True while a pattern is playing (a one-shot clears this when it finishes).
bool beep_active(void);

// Which pattern is playing, or NULL. Compare against the externs above to decide
// whether something more important should take the buzzer.
const BeepPattern *beep_current(void);

// Advance the state machine. Call every loop pass, and inside any wait loop that
// blocks for longer than the shortest segment (~40 ms) — otherwise that wait
// stretches whichever segment was sounding when it began.
void beep_service(uint32_t now_ms);

// Play a one-shot to completion with delay(), then return. For the handful of
// sounds that fire from a context the loop-task player cannot reach or does not
// need to: BLE characteristic callbacks (which run on the NimBLE host task, and
// so must not touch the player's state), and boot paths that run before loop()
// exists. Cancels any running pattern first, so the two can never fight over the
// pin. Do not use this during enforcement — it blocks for the pattern's whole
// duration.
void beep_play_blocking(const BeepPattern *p, const char *who);
