// Audio > Volume: Music, Effects and Voices (issue #172). The fork scales each group in
// what the device plays only (gcn-recomp runtime/hw/ax.h); this file says which of this
// game's AX voices belong to which group. See docs/dev/audio.md, "Sound groups".
//
// The game's sound library sets each voice's mixer control itself, and the three kinds of
// sound use it differently (measured over the fortuna and katina routes with GCN_AXVOICES):
//
//   - Speech (briefings, radio, cutscenes) is the only sound sent to the AuxA bus: the bus
//     whose level moves the portraits' mouths (docs/dev/lip-sync.md). Its mixer control
//     has AuxA bits (0x0010, 0x0020 or the AuxA ramp, 0x0040) from the first frame.
//   - Music is streamed from /bgm into ARAM ring buffers as two looping voices, one hard
//     left (0x0001) and one hard right (0x0002), with no aux sends; the 0x4000 Dolby Pro
//     Logic II bit may be set too. The movies' sound (a 44.1 kHz PCM16 stream) plays the
//     same way, so it is in Music.
//   - Every other voice is an effect: these play to both sides, most with an AuxB send for
//     the reverb.
//
// The classifier reads only the voice's parameter block, so it needs no guest addresses.
#include "hw/ax.h"

namespace {

constexpr uint16_t kMainL = 0x0001, kMainR = 0x0002, kAuxA = 0x0010 | 0x0020 | 0x0040 | 0x0080 | 0x0100;
constexpr uint16_t kDpl2 = 0x4000;

int classify(const AxVoiceInfo& v) {
    const uint16_t mc = v.mixer_control;
    if (mc & kAuxA) return kGroupVoices;
    const uint16_t outputs = mc & ~kDpl2;
    if (v.looping && (outputs == kMainL || outputs == kMainR)) return kGroupMusic;
    return kGroupEffects;
}

const bool g_registered = (ax_set_voice_classifier(classify), true);

}  // namespace
