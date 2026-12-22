// Play a story mission's on-foot part as another character (issue #260):
// Game > Story > On-foot character, Original by default.
//
// The game keeps the character of each player in one byte (0x802A2CA3 + player), in versus
// and in the story. In the story it writes 0 there (Fox) before each level. The pilot takes
// everything else from tables by that number: body, joints, motions, voice, speed and health.
// The disc holds a pack of story models for each character too (nud and tex packs 62 to 66),
// but no code of the game loads them. So this is missing in a mission, and this file adds it,
// with the game's own functions:
//
// - The number. fn_8001D5B4 stores what sfa_story_character gives (0 with the setting on
//   Original, and in every mission but the ones below).
// - Room. A story mission's area for motions has 0x7D000 bytes, and a mission with a second
//   character needs up to 0xC52E4. sfa_story_motion_area makes the area as large as in versus,
//   0xCD000, for such a mission only.
// - The data: the character's voice, motions and story models. The mission's own packs come
//   from one .fpc file, whose order is fixed, so the extra ones load before it as loose files,
//   as versus loads them. sfa_story_wait holds the mission's loading task until they are in.
//   They must come first: the boss part of a mission removes the last model pack from the
//   stack and puts another one there.
// - The end. The result screen keeps the mission's first model pack, which has the portraits,
//   and removes the packs after it. sfa_story_keep makes it keep one more, since the
//   character's pack is now the first.
//
// - The role. Some places read the pilot's number to know if it is the player: 0, Fox. They are
//   a wingman's words when the player shoots him, the team's record of health and who destroyed
//   a target. sfa_story_role gives them 0 for player 1's pilot. The computer's pilots are
//   player 2, so they keep their number, also when it is the same one.
//
// With Original nothing here writes to the game's memory. The setting is one the guest reads,
// so the input log records it and a replay does what its recording did. A mission keeps the
// character it was loaded with, whatever the setting says later. Not in online play.
//
// SFASSAULT_STORY_CHARACTER=<character>[:all] is for tests: another character (1 Falco,
// 2 Slippy, 3 Krystal, 4 Peppy, 5 Wolf), and with ":all" every on-foot mission. The input log
// does not record it. SFASSAULT_STORY_LOG=1 prints the packs and the room they leave.
//
// The study is docs/dev/story-character.md.
#include "netplay.h"
#include "runtime.h"
#include "settings.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
void fn_80017958(CPU*);  // load a model pack (number)
void fn_80019344(CPU*);  // load a sound or voice pack (number)
void fn_800954EC(CPU*);  // load a motion pack (number, set)
void fn_8001A24C(CPU*);  // run the queue of loose files for a frame
}

namespace {

auto& s_story = settings::choice("game.story_character", "Game/Story", "On-foot character (changes play)",
                                 {"Original", "Falco", "Slippy", "Krystal", "Peppy", "Wolf"}, 0)
                    .help("Who you play in the on-foot parts of mission 2, Katina. Krystal has her own model, voice, "
                          "motions, speed and health, as in versus: less health than Fox. The radio talk and the "
                          "cutscenes stay as they are, with Fox. It counts from the next time the mission loads. Not "
                          "in online play.")
                    .flags(settings::AffectsGuest | settings::Cheat)
                    .enabled_if([] { return !netplay::wanted(); }, "Not in online play.");

constexpr uint32_t kCharacter = 0x802A2CA3;     // u8 [player]
constexpr uint32_t kLevel = 0x802A2C9C;         // u8
constexpr uint32_t kMode = 0x802A2C9D, kStory = 0;  // u8
constexpr uint32_t kPilotPlayer = 0x1FA, kPilotCharacter = 0x1FB;  // u8, in a pilot
constexpr uint32_t kLoose = 0x80386148;         // s8: 0 reads loose files, 1 the .fpc file
constexpr uint32_t kModelsWait = 0x80385BEC, kSoundsWait = 0x80385C18, kMotionsWait = 0x80385F74;  // files queued
constexpr uint32_t kModelError = 0x80385BE8, kSoundError = 0x80385C28, kMotionError = 0x80385F44;  // bits
constexpr uint32_t kMotionSize = 0x80385F58, kMotionUsed = 0x80385F78;
constexpr uint32_t kModelSize = 0x80385BE0, kModelUsed = 0x80385BF0;
constexpr uint32_t kTaskLevel = 0x48;           // s16, the loading task's

// The game's own tables, s16 by character.
constexpr uint32_t kStoryModels = 0x8022916C, kMotions = 0x80229178, kVoices = 0x80229184;
constexpr uint32_t kFullRate = 1;               // the story's set of motion packs
constexpr uint32_t kStoryRoom = 0x7D000, kVersusRoom = 0xCD000;

constexpr int kCharacters = 6;

// The on-foot missions: the level that loads everything, and the last level of the mission.
struct Mission {
    int first, last;
    bool done;  // the setting covers it
};
constexpr Mission kMissions[] = {{5, 8, true},    {9, 10, false},  {11, 14, false},
                                 {19, 19, false}, {20, 23, false}, {27, 28, false}};

const bool g_log = getenv("SFASSAULT_STORY_LOG") != nullptr;
const char* const g_test = getenv("SFASSAULT_STORY_CHARACTER");

const Mission* g_mission = nullptr;  // the mission that is loaded with another character
int g_character = 0;                 // that character
bool g_queued = false;               // its packs are in the queue
bool g_pack = false;                 // its model pack is on the stack, below the mission's

const Mission* mission_of(int level) {
    for (const Mission& m : kMissions)
        if (level >= m.first && level <= m.last) return &m;
    return nullptr;
}

int wanted(const Mission* m) {
    if (!m || netplay::active()) return 0;
    if (g_test) {
        const int ch = atoi(g_test);
        return ch > 0 && ch < kCharacters && (m->done || strstr(g_test, ":all")) ? ch : 0;
    }
    return m->done ? s_story.get() : 0;
}

int of(uint32_t table) { return (int16_t)mem_r16(table + 2 * g_character); }

uint32_t call(CPU* c, void (*fn)(CPU*), uint32_t a, uint32_t b) {
    c->r[3] = a;
    c->r[4] = b;
    fn(c);
    return c->r[3];
}

// Whether the mission's own packs hold the character's story models: Slippy's in mission 3
// (pack 33), Krystal's in missions 6 and 9 (36 and 39).
bool has_models(const Mission& m) {
    return (g_character == 2 && m.first == 9) || (g_character == 3 && (m.first == 19 || m.first == 27));
}

// Whether the mission asks for the character's motion pack itself: Slippy's (pack 1), for the
// computer's Slippy in mission 3. The game skips a pack that is there already, and does not take
// its entry from the .fpc file, so all entries after it would go to the wrong place.
bool has_motions(const Mission& m) { return g_character == 2 && m.first == 9; }

}  // namespace

// fn_8001D5B4, before each level: player 1's character.
extern "C" uint32_t sfa_story_character(uint32_t level) {
    return g_mission && g_mission == mission_of((int)level) ? (uint32_t)g_character : 0;
}

// The mission's loading task as it is made (fn_8005F470), for a level that loads everything:
// the size of the area for motions.
extern "C" uint32_t sfa_story_motion_area(uint32_t level) {
    const Mission* m = mission_of((int)level);
    const bool had = g_mission != nullptr;
    g_character = wanted(m);
    g_mission = g_character ? m : nullptr;
    g_queued = g_pack = false;
    if (!g_mission) {
        if (had) mem_w8(kCharacter, 0);  // fn_8001D5B4 ran before this, with the last character
        return kStoryRoom;
    }
    fprintf(stderr, "[story] level %u loads with character %d: a modified run\n", level, g_character);
    return kVersusRoom;
}

// The character of a pilot, for the places that take 0 to mean the player: 0 for player 1's
// pilot in such a mission, the pilot's own number for every other. to, from: the registers that
// get the number and hold the pilot.
extern "C" void sfa_story_role(CPU* c, int to, int from) {
    const uint32_t pilot = c->r[from];
    const uint32_t character = mem_r8(pilot + kPilotCharacter);
    const bool player = g_mission && mem_r8(kMode) == kStory && (int)character == g_character &&
                        mem_r8(pilot + kPilotPlayer) == 0;
    c->r[to] = player ? 0 : character;
}

// m10.rel, a part on a wing, where it makes the pilot: the character it asks for.
extern "C" void sfa_story_wing(CPU* c) { c->r[5] = sfa_story_character(mem_r8(kLevel)); }

// The result screen of a mission (m3.rel): how many of the mission's model packs it keeps.
extern "C" uint32_t sfa_story_keep(uint32_t packs) { return packs + (g_mission && g_pack ? 1 : 0); }

// The task's update (fn_8005F040), when it is about to ask for the level's packs. 1: wait.
extern "C" int sfa_story_wait(CPU* c) {
    const uint32_t task = c->r[31];
    if (!g_mission || (int16_t)mem_r16(task + kTaskLevel) != g_mission->first) return 0;
    if (!g_queued) {
        g_queued = true;
        const uint8_t loose = mem_r8(kLoose);
        mem_w8(kLoose, 0);
        // The order of versus: a voice's samples pass through the free part of the area of
        // models, so the models come after them.
        // Each gives 0, 1 when the pack is there already, or -1 when it does not fit.
        const int voice = (int)call(c, fn_80019344, of(kVoices), 0);
        const int motion = has_motions(*g_mission) ? 1 : (int)call(c, fn_800954EC, of(kMotions), kFullRate);
        const int model = has_models(*g_mission) ? 1 : (int)call(c, fn_80017958, of(kStoryModels), 0);
        mem_w8(kLoose, loose);
        g_pack = model == 0;
        if (g_log)
            fprintf(stderr, "[story] voice %d: %d, motions %d: %d, models %d: %d\n", of(kVoices), voice,
                    of(kMotions), motion, of(kStoryModels), model);
        if (voice < 0 || motion < 0 || model < 0) {
            fprintf(stderr, "[story] a pack of character %d does not fit: the mission stays with Fox\n", g_character);
            g_character = 0;
        }
        return 1;
    }
    if (mem_r32(kSoundsWait) || mem_r32(kMotionsWait) || mem_r32(kModelsWait)) {
        call(c, fn_8001A24C, 0, 0);
        return 1;
    }
    if (g_log)
        fprintf(stderr, "[story] loaded: errors %X %X %X, motions %X of %X, models %X of %X\n", mem_r32(kSoundError),
                mem_r32(kMotionError), mem_r32(kModelError), mem_r32(kMotionUsed), mem_r32(kMotionSize),
                mem_r32(kModelUsed), mem_r32(kModelSize));
    mem_w8(kCharacter, (uint8_t)g_character);
    g_queued = false;
    return 0;  // the task goes on, and asks for the level's own packs
}
