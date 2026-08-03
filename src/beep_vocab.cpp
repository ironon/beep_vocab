// ============================================================
//  Impulse buzzer vocabulary — patterns + non-blocking player
// ============================================================
// See beep_vocab.h for the vocabulary table and the reasoning behind every
// number in it. Change a duration here and you are changing what a sound MEANS,
// so check it against the table before you do.

#include "beep_vocab.h"

#include <stddef.h>

#include <Arduino.h>

// ── Watch: short, clipped chirps (<= 120 ms) ────────────────

// Three 90 ms chirps then a rest, one group per second. Nagging rather than
// alarming — it is on your wrist, so it does not need volume, it needs to be
// impossible to tune out. 90+90+90+90+90+550 = 1000 ms exactly, so the profile's
// 2000 ms burst is precisely two groups.
static const BeepSeg SEG_WATCH_ALARM[] = {
    { 90,  90},
    { 90,  90},
    { 90, 550},
};
const BeepPattern BEEP_WATCH_ALARM = {SEG_WATCH_ALARM, 3, true, "watch_alarm"};

// ti-ti-DAAA. The only long tone the watch ever makes, and it is terminal, which
// is what makes it read as "accepted" rather than "attention". See the exception
// noted in the header.
static const BeepSeg SEG_WATCH_PAIRED[] = {
    { 90,  90},
    { 90,  90},
    {500,   0},
};
const BeepPattern BEEP_WATCH_PAIRED = {SEG_WATCH_PAIRED, 3, false, "watch_paired"};

// Two quick ticks: shorter than the alarm chirp and only two of them, so a boot
// during an enforcement window cannot be misheard as the alarm restarting.
static const BeepSeg SEG_WATCH_BOOT[] = {
    { 60,  80},
    { 60,   0},
};
const BeepPattern BEEP_WATCH_BOOT = {SEG_WATCH_BOOT, 2, false, "watch_boot"};

// A single click, deliberately below every meaningful pattern. DEBUG_MODE only.
static const BeepSeg SEG_WATCH_TICK[] = {
    { 40,   0},
};
const BeepPattern BEEP_WATCH_TICK = {SEG_WATCH_TICK, 1, false, "watch_tick"};

// ── Anchor: long, sustained blares (>= 400 ms) ──────────────

// One 700 ms blare per second. 700+300 = 1000 ms, which divides both anchor
// burst lengths (3000 and 4000 ms) exactly — three blares on light/medium, four
// on hard, never a clipped one.
static const BeepSeg SEG_ANCHOR_ALARM[] = {
    {700, 300},
};
const BeepPattern BEEP_ANCHOR_ALARM = {SEG_ANCHOR_ALARM, 1, true, "anchor_alarm"};

// One unbroken 2000 ms tone. Identify's whole job is "I am this physical box",
// so it is the one sound with no internal structure at all: nothing else on
// either device sustains a tone for two seconds without a break.
static const BeepSeg SEG_ANCHOR_IDENTIFY[] = {
    {2000, 0},
};
const BeepPattern BEEP_ANCHOR_IDENTIFY = {SEG_ANCHOR_IDENTIFY, 1, false, "anchor_identify"};

// Three 400 ms tones: still anchor-length, but shorter and more numerous than
// the alarm blare, so a boot mid-window is not heard as the alarm.
static const BeepSeg SEG_ANCHOR_BOOT[] = {
    {400, 150},
    {400, 150},
    {400,   0},
};
const BeepPattern BEEP_ANCHOR_BOOT = {SEG_ANCHOR_BOOT, 3, false, "anchor_boot"};

// One diagnostic pulse. DEBUG_MODE only; debug_beeps() repeats it N times and
// the count is what carries the meaning.
static const BeepSeg SEG_ANCHOR_NOTICE[] = {
    {BEEP_ANCHOR_NOTICE_ON_MS, 0},
};
const BeepPattern BEEP_ANCHOR_NOTICE = {SEG_ANCHOR_NOTICE, 1, false, "anchor_notice"};

// ── Player ──────────────────────────────────────────────────

static BeepPinFn           s_pin      = NULL;
static const BeepPattern  *s_pat      = NULL;
static uint8_t             s_seg      = 0;
static bool                s_tone_on  = false;
static uint32_t            s_phase_ms = 0;   // when the current phase started

uint32_t beep_pattern_duration_ms(const BeepPattern *p) {
    if (!p) return 0;
    uint32_t total = 0;
    for (uint8_t i = 0; i < p->seg_count; i++)
        total += (uint32_t)p->segs[i].on_ms + p->segs[i].off_ms;
    return total;
}

static void pin_write(bool on) {
    if (s_pin) s_pin(on);
}

void beep_player_init(BeepPinFn fn) {
    s_pin = fn;
    s_pat = NULL;
    pin_write(false);
}

void beep_play(const BeepPattern *p, const char *who) {
    if (!p || p->seg_count == 0) { beep_stop(who); return; }
    s_pat      = p;
    s_seg      = 0;
    s_tone_on  = true;
    s_phase_ms = millis();
    pin_write(true);
    // Logged at group granularity rather than per edge: the enforcement-silence
    // investigation needs to know when the buzzer started and stopped, and a
    // pattern that toggles the pin six times a second would bury that in noise.
    Serial.printf("[BEEP] play %s t=%lums by=%s\n",
                  p->name, (unsigned long)millis(), who ? who : "?");
}

void beep_stop(const char *who) {
    if (s_pat) Serial.printf("[BEEP] stop %s t=%lums by=%s\n",
                             s_pat->name, (unsigned long)millis(), who ? who : "?");
    s_pat     = NULL;
    s_tone_on = false;
    pin_write(false);
}

bool beep_active(void) { return s_pat != NULL; }

const BeepPattern *beep_current(void) { return s_pat; }

void beep_play_blocking(const BeepPattern *p, const char *who) {
    if (!p || p->seg_count == 0) return;
    beep_stop(who);   // never let the loop-task player fight this for the pin
    Serial.printf("[BEEP] play %s (blocking) t=%lums by=%s\n",
                  p->name, (unsigned long)millis(), who ? who : "?");
    for (uint8_t i = 0; i < p->seg_count; i++) {
        pin_write(true);
        delay(p->segs[i].on_ms);
        pin_write(false);
        if (p->segs[i].off_ms) delay(p->segs[i].off_ms);
    }
}

void beep_service(uint32_t now_ms) {
    if (!s_pat) return;

    const BeepSeg &seg = s_pat->segs[s_seg];
    // Unsigned subtraction, so this is millis()-rollover safe.
    uint32_t elapsed = now_ms - s_phase_ms;

    if (s_tone_on) {
        if (elapsed < seg.on_ms) return;
        s_tone_on  = false;
        s_phase_ms = now_ms;
        pin_write(false);
        // A zero-length gap means "run straight into the next segment"; fall
        // through so a {500,0} terminal tone ends the pattern on this same pass
        // instead of hanging on for a service call it does not need.
        if (seg.off_ms != 0) return;
        elapsed = 0;
    }

    if (elapsed < seg.off_ms) return;

    // Advance to the next segment, or wrap / finish.
    s_seg++;
    if (s_seg >= s_pat->seg_count) {
        if (!s_pat->loops) {
            const char *nm = s_pat->name;
            s_pat = NULL;
            Serial.printf("[BEEP] done %s t=%lums\n", nm, (unsigned long)now_ms);
            return;
        }
        s_seg = 0;
    }
    s_tone_on  = true;
    s_phase_ms = now_ms;
    pin_write(true);
}
