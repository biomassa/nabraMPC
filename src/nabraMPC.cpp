// nabraMPC - nabra (the Nabra modular tapestry, by femifleming) as an MPC instrument.
//
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Signal flow:
//   MIDI (notes, bend, CC1, CC11, CC74, aftertouch) and the host transport -> nabra Engine (all 56 boards, the cords
//   of the 32 slots) at 2x or 1x the host rate -> 2x: JUCE's half-band IIR down-sampler (src/halfband.h);
//   1x: straight -> out L/R. No latency is reported to the host.  The engine applies Master, the 20 volumes, DC block and soft clip.
//
// Parameters (ids and order are permanent):
//   0 Master (0-1.5), 1 Oversample (2x / 1x), 2-21 the 20 volumes (Trang1-4, Noise1-4, Sine1-8, Wave1-4)
//   22-117 the 32 patch slots: From (Off + 234 outputs), To (Off + 218 inputs), Cord (Wire 1k 10k 100k Cap Diode)
//   118- the Board -> Jack panel (hidden): Pick (0 = closed, 1-64 = which From/To opened it), Panel title,
//        the Boards and Jacks scroll knobs (they rest at 0.5), then two finger-scrolled lists of 9 rows
//        (row texts, picked flags, touch X / Y, position bar pieces X / Y).
//
// Programs change the cords only: Master, Oversample and the volumes stay. setProgram() of the SDK sets every value
// of a program; a change of currentProgram() seen in parameterChanged() puts the mix values (0-21) back at once.
// Saved state holds the program number too. The MPC selects the saved program number on a project load (host
// contract), and the SDK docs do not say if that comes before or after the state: for 1 s after a state load, a
// selection of that same number changes nothing, so the project's own cords stay (the entry point at the end).
//
// Threads: the engine runs on the audio thread only. The panel (list texts, scrolls, a jack pick) runs on one worker
// thread, which polls the panel parameters every 10 ms.
#include "mpc_plugin.h"
#include "Engine.h"
#include "halfband.h"
#include "../third_party/finger_list.h"   // MIT, blackdingus skins: the finger-scrolled list

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kNumKnobs = 20, kNumSlots = 32, kRows = 9, kBarPieces = flist::kBarPieces;
constexpr int kNumCells = 56, kMaxJacks = 8, kListRows = 9;
enum Param {
    kMaster = 0, kOversample = 1, kVol0 = 2,
    kSlot0 = kVol0 + kNumKnobs,                 // 22: From 1, To 1, Cord 1, From 2 ..
    kMixCount = kSlot0,                         // 0-21 stay on a program change
    kPick = kSlot0 + 3 * kNumSlots,             // 118
    kTitle, kBoardsKnob, kJacksKnob,
    kBdRow0, kBdSel0 = kBdRow0 + kRows, kBdTX = kBdSel0 + kRows, kBdTY, kBdBar0,
    kJkRow0 = kBdBar0 + 2 * kBarPieces, kJkSel0 = kJkRow0 + kRows, kJkTX = kJkSel0 + kRows, kJkTY, kJkBar0,
    kOldEnd = kJkBar0 + 2 * kBarPieces,         // 202: 118-201 are the 0.1.0 panel (no longer on the screen)
    // 0.2.0: the CORDS and PATCH pages
    kCordsInUse = kOldEnd,                      // cords in use: slots 1..count (saved; programs set it)
    kSel, kEnd,                                 // selected cord (0-based), the end being picked (From / To)
    kFromBoard, kFromJack, kToBoard, kToJack, kCordEdit,   // the selected cord on the knobs
    kScrollKnob, kBoardTap, kJackSel, kJackCount, kAction,
    kJackText0, kTile0 = kJackText0 + kMaxJacks,
    kRowNum0 = kTile0 + kNumCells, kRowFrom0 = kRowNum0 + kListRows, kRowCord0 = kRowFrom0 + kListRows,
    kRowTo0 = kRowCord0 + kListRows, kRowSel0 = kRowTo0 + kListRows,
    kCordsTX = kRowSel0 + kListRows, kCordsTY, kPatchTX, kPatchTY,
    kCordsBar0, kPatchBar0 = kCordsBar0 + 2 * kBarPieces,
    kJackLit = kPatchBar0 + 2 * kBarPieces,     // the lit jack of the strip (kJackSel is only the tap)
    kJackUsed0,                                 // 0.3.0: 1 = this jack of the strip has a cord (8)
    kJackUsedEnd = kJackUsed0 + kMaxJacks - 1,
    kParamCount
};
constexpr int kPanel0 = kPick;
constexpr int kPicks = 2 * kNumSlots;   // Pick 1..64: (slot * 2 + end) + 1, end 0 = From, 1 = To
constexpr int kCordsRows = 5;           // CORDS shows the first 5 of the 9 shared rows

// cord choice -> engine cord (Wire, 1k, 10k, 100k, Cap, Diode)
const char* const kCordNames[] = {"Wire", "1k", "10k", "100k", "Cap", "Diode"};
constexpr int kCordCount = 6;

int cordChoice(nabra::Cord c, int resVal)
{
    switch (c)
    {
        case nabra::Cord::Wire: return 0;
        case nabra::Cord::Resistor: return 1 + std::max(0, std::min(2, resVal));
        case nabra::Cord::Capacitor: return 4;
        case nabra::Cord::Diode: return 5;
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// The jack tables: every output (From) and input (To) in tapestry order (cells() order, then the board's jack order).
// Choice 0 is "Off". These lists are part of the saved state: never reorder them.
struct JackEntry { int cell, jack; std::string name, label; };

std::string boardName(int cell)
{
    const auto& c = nabra::cells()[(size_t)cell];
    return std::string(nabra::spec(c.type).name) + std::to_string(c.num);
}

// "ANGLE A": the tape label; where a board has more than one jack of the label in one direction, the upstream id's
// tail after the label ("angleA" -> A, "capA1" -> A1, "gndL" -> L), or a letter in jack order if the id has none.
std::vector<JackEntry> jackTable(bool outputs)
{
    std::vector<JackEntry> t;
    t.push_back({-1, -1, "Off", "Off"});
    const auto& cs = nabra::cells();
    for (int ci = 0; ci < (int)cs.size(); ++ci)
    {
        const auto& sp = nabra::spec(cs[(size_t)ci].type);
        std::map<std::string, int> count, seen;
        for (const auto& j : sp.jacks) if (j.out == outputs) count[j.label]++;
        for (int ji = 0; ji < (int)sp.jacks.size(); ++ji)
        {
            const auto& j = sp.jacks[(size_t)ji];
            if (j.out != outputs) continue;
            std::string label = j.label;
            if (count[j.label] > 1)
            {
                std::string id = j.id, lower = label;
                for (auto& ch : lower) ch = (char)std::tolower((unsigned char)ch);
                std::string tail;
                if (id.size() > lower.size() && id.compare(0, lower.size(), lower) == 0) tail = id.substr(lower.size());
                for (auto& ch : tail) ch = (char)std::toupper((unsigned char)ch);
                if (tail.empty()) tail = std::string(1, (char)('A' + seen[j.label]));
                seen[j.label]++;
                label += " " + tail;
            }
            t.push_back({ci, ji, boardName(ci) + " " + label, label});
        }
    }
    return t;
}

const std::vector<JackEntry>& fromTable() { static const std::vector<JackEntry> t = jackTable(true); return t; }
const std::vector<JackEntry>& toTable() { static const std::vector<JackEntry> t = jackTable(false); return t; }

// The jacks of each board, as choice indices of the table (in the board's jack order)
const std::vector<std::vector<int>>& jacksByCell(bool to)
{
    static const auto make = [](const std::vector<JackEntry>& t) {
        std::vector<std::vector<int>> v((size_t)kNumCells);
        for (int i = 1; i < (int)t.size(); ++i) v[(size_t)t[(size_t)i].cell].push_back(i);
        return v;
    };
    static const std::vector<std::vector<int>> f = make(fromTable()), d = make(toTable());
    return to ? d : f;
}
bool hasInputs(int cell) { return !jacksByCell(true)[(size_t)cell].empty(); }
// The To Board knob: Off, then the boards with inputs (cell order). The From Board knob: Off, then every board.
const std::vector<int>& toBoards()
{
    static const std::vector<int> v = [] { std::vector<int> b; for (int c = 0; c < kNumCells; ++c) if (hasInputs(c)) b.push_back(c); return b; }();
    return v;
}

int findChoice(const std::vector<JackEntry>& t, const nabra::JackRef& r)
{
    for (int i = 1; i < (int)t.size(); ++i) if (t[(size_t)i].cell == r.cell && t[(size_t)i].jack == r.jack) return i;
    return 0;
}

// Programs: Kee Sings first, then the other upstream recipes in their order, Empty last.
struct ProgramDef { const char* name; int recipe; };
const ProgramDef kPrograms[] = {
    {"Kee Sings", 3}, {"Slopes Sines", 0}, {"Dust Melody", 1}, {"Trang FM", 2},
    {"Duo Dust", 4}, {"Tick Clock", 5}, {"Pinged Filter", 6}, {"Empty", -1}};

// slot values (From, To, Cord) x 32 for a recipe (-1: empty)
std::vector<float> slotValues(int recipe)
{
    std::vector<float> v((size_t)(3 * kNumSlots), 0.0f);
    if (recipe < 0) return v;
    const auto cables = nabra::buildRecipe(nabra::recipes()[(size_t)recipe]);
    for (size_t k = 0; k < cables.size() && k < (size_t)kNumSlots; ++k)
    {
        v[3 * k] = (float)findChoice(fromTable(), cables[k].src);
        v[3 * k + 1] = (float)findChoice(toTable(), cables[k].dst);
        v[3 * k + 2] = (float)cordChoice(cables[k].cord, cables[k].resVal);
    }
    return v;
}

int recipeCount(int recipe)
{
    if (recipe < 0) return 0;
    return std::min(kNumSlots, (int)nabra::buildRecipe(nabra::recipes()[(size_t)recipe]).size());
}

std::string percent(float plain)
{
    char b[16];
    std::snprintf(b, sizeof b, "%d%%", (int)std::lround(plain * 100.0f));
    return b;
}

} // namespace

class NabraMPC : public mpc::Plugin
{
public:
    static mpc::PluginInfo makeInfo()
    {
        mpc::PluginInfo i;
        i.name = "nabraMPC";
        i.vendor = "blackdingus";
        i.uniqueId = MPC_FOURCC('B', 'x', 'N', 'b');
        i.version = 410;   // 0.4.1
        i.isInstrument = true;
        i.numInputs = 0;
        i.numOutputs = 2;
        return i;
    }

    NabraMPC() : mpc::Plugin(makeInfo())
    {
        down_[0].design(0.12f * 0.5f, -75.0f);
        down_[1].design(0.12f * 0.5f, -75.0f);

        // ----- parameters (permanent order) -----
        addParam(mpc::floatParam("master", "Master", 0.0f, 1.5f, 0.8f, "", 2));
        addParam(mpc::choiceParam("oversample", "Oversample", {"2x", "1x"}, 0));
        const auto& cs = nabra::cells();
        for (int ci = 0; ci < (int)cs.size(); ++ci)
        {
            const int k = nabra::knobParamIndex(ci);
            if (k < 0) continue;
            const std::string id = "vol" + std::to_string(k), name = boardName(ci) + " Vol";
            addParam(mpc::floatParam(id.c_str(), name.c_str(), 0.0f, 1.0f, 0.7f, "", 2));
        }
        std::vector<std::string> from, to, cords(kCordNames, kCordNames + kCordCount);
        for (const auto& e : fromTable()) from.push_back(e.name);
        for (const auto& e : toTable()) to.push_back(e.name);
        const std::vector<float> defaults = slotValues(kPrograms[0].recipe);
        for (int s = 0; s < kNumSlots; ++s)
        {
            const std::string n = std::to_string(s + 1);
            addParam(mpc::choiceParam(("from" + n).c_str(), ("From " + n).c_str(), from, (int)defaults[(size_t)(3 * s)]));
            addParam(mpc::choiceParam(("to" + n).c_str(), ("To " + n).c_str(), to, (int)defaults[(size_t)(3 * s + 1)]));
            addParam(mpc::choiceParam(("cord" + n).c_str(), ("Cord " + n).c_str(), cords, (int)defaults[(size_t)(3 * s + 2)]));
        }
        // the panel
        addParam(mpc::intParam("pick", "Pick", 0, kPicks, 0));
        addParam(mpc::floatParam("ptitle", "Panel", 0.0f, 1.0f, 0.0f));
        addParam(mpc::floatParam("boards", "Boards", 0.0f, 1.0f, 0.5f));
        addParam(mpc::floatParam("jacks", "Jacks", 0.0f, 1.0f, 0.5f));
        for (const char* t : {"bd", "jk"})
        {
            const std::string tag = t, name = tag == "bd" ? "Board" : "Jack";
            for (int r = 0; r < kRows; ++r) addParam(mpc::floatParam((tag + "row" + std::to_string(r + 1)).c_str(), (name + " Row " + std::to_string(r + 1)).c_str(), 0.f, 1.f, 0.f));
            for (int r = 0; r < kRows; ++r) addParam(mpc::floatParam((tag + "sel" + std::to_string(r + 1)).c_str(), (name + " Sel " + std::to_string(r + 1)).c_str(), 0.f, 1.f, 0.f));
            addParam(mpc::floatParam((tag + "tx").c_str(), (name + " Touch X").c_str(), 0.f, 1.f, 0.f));
            addParam(mpc::floatParam((tag + "ty").c_str(), (name + " Touch Y").c_str(), 0.f, 1.f, 0.f));
            for (int b = 0; b < kBarPieces; ++b)
            {
                addParam(mpc::floatParam((tag + "bar" + std::to_string(b + 1) + "x").c_str(), (name + " Bar " + std::to_string(b + 1) + " X").c_str(), 0.f, 1.f, 0.f));
                addParam(mpc::floatParam((tag + "bar" + std::to_string(b + 1) + "y").c_str(), (name + " Bar " + std::to_string(b + 1) + " Y").c_str(), 0.f, 1.f, 0.f));
            }
        }

        // ----- 0.2.0: the CORDS and PATCH pages (all hidden UI state except the count and the knobs) -----
        addParam(mpc::intParam("cords", "Cords", 0, kNumSlots, recipeCount(kPrograms[0].recipe)));
        addParam(mpc::intParam("sel", "Selected", 0, kNumSlots - 1, 0));
        addParam(mpc::choiceParam("end", "End", {"From", "To"}, 0));
        {
            std::vector<std::string> fb{"Off"}, tb{"Off"}, jk{"Off"};
            for (int c = 0; c < kNumCells; ++c) fb.push_back(boardName(c));
            for (int c : toBoards()) tb.push_back(boardName(c));
            for (int j = 1; j <= kMaxJacks; ++j) jk.push_back(std::to_string(j));
            addParam(mpc::choiceParam("fromboard", "From Board", fb, 0));
            addParam(mpc::choiceParam("fromjack", "From Jack", jk, 0));
            addParam(mpc::choiceParam("toboard", "To Board", tb, 0));
            addParam(mpc::choiceParam("tojack", "To Jack", jk, 0));
        }
        addParam(mpc::choiceParam("cordedit", "Cord", cords, 0));
        addParam(mpc::floatParam("scroll", "Scroll", 0.0f, 1.0f, 0.5f));
        addParam(mpc::intParam("boardtap", "Board Tap", 0, kNumCells, 0));
        addParam(mpc::intParam("jacksel", "Jack", 0, kMaxJacks, 0));
        addParam(mpc::intParam("jackcount", "Jacks", 0, kMaxJacks, 0));
        addParam(mpc::intParam("action", "Action", 0, 2, 0));
        for (int j = 0; j < kMaxJacks; ++j) addParam(mpc::floatParam(("jacktext" + std::to_string(j + 1)).c_str(), ("Jack " + std::to_string(j + 1)).c_str(), 0.f, 1.f, 0.f));
        for (int c = 0; c < kNumCells; ++c) addParam(mpc::intParam(("tile" + std::to_string(c + 1)).c_str(), ("Tile " + std::to_string(c + 1)).c_str(), 0, 16, 0));
        for (const char* col : {"num", "from", "cord", "to", "sel"})
            for (int r = 0; r < kListRows; ++r)
                addParam(mpc::floatParam((std::string("row") + col + std::to_string(r + 1)).c_str(), ("Row " + std::to_string(r + 1) + " " + col).c_str(), 0.f, 1.f, 0.f));
        for (const char* t : {"cords", "patch"})
        {
            const std::string tag = t;
            addParam(mpc::floatParam((tag + "tx").c_str(), (tag + " Touch X").c_str(), 0.f, 1.f, 0.f));
            addParam(mpc::floatParam((tag + "ty").c_str(), (tag + " Touch Y").c_str(), 0.f, 1.f, 0.f));
        }
        for (const char* t : {"cords", "patch"})
            for (int b = 0; b < kBarPieces; ++b)
            {
                const std::string tag = t;
                addParam(mpc::floatParam((tag + "bar" + std::to_string(b + 1) + "x").c_str(), (tag + " Bar " + std::to_string(b + 1) + " X").c_str(), 0.f, 1.f, 0.f));
                addParam(mpc::floatParam((tag + "bar" + std::to_string(b + 1) + "y").c_str(), (tag + " Bar " + std::to_string(b + 1) + " Y").c_str(), 0.f, 1.f, 0.f));
            }
        addParam(mpc::intParam("jacklit", "Jack Lit", 0, kMaxJacks, 0));
        for (int k = 0; k < kMaxJacks; ++k) addParam(mpc::intParam(("jackused" + std::to_string(k + 1)).c_str(), ("Jack Used " + std::to_string(k + 1)).c_str(), 0, 1, 0));
        // automation targets (user 2026-12-12): Master, Oversample and the voice volumes. The patch editor
        // (boards, jacks, cords), the lists and the screen parameters are not automatable. A name matches when it
        // is equal after each run of digits is written as '#' ("Sine3 Vol" -> "Sine# Vol").
        {
            static const char* keep[] = {"Master", "Oversample", "Trang# Vol", "Noise# Vol", "Sine# Vol", "Wave# Vol"};
            for (mpc::Param& p : params_)
            {
                std::string k;
                for (size_t c = 0; c < p.name.size(); ++c)
                {
                    if (p.name[c] >= '0' && p.name[c] <= '9') { k += '#'; while (c + 1 < p.name.size() && p.name[c + 1] >= '0' && p.name[c + 1] <= '9') ++c; }
                    else k += p.name[c];
                }
                bool ok = false;
                for (const char* s : keep) if (k == s) { ok = true; break; }
                p.automatable = ok;
            }
        }

        // ----- programs: the mix values are listed (setProgram sets them) but put back in parameterChanged.
        // After the slots: the 0.1.0 panel at rest, then the cord count and the selection (cord 1).
        for (const auto& p : kPrograms)
        {
            std::vector<float> v;
            v.push_back(0.8f);
            v.push_back(0.0f);
            for (int k = 0; k < kNumKnobs; ++k) v.push_back(0.7f);
            const std::vector<float> s = slotValues(p.recipe);
            v.insert(v.end(), s.begin(), s.end());
            for (int i = kPanel0; i < kOldEnd; ++i) v.push_back(param(i).toPlain(param(i).toNormalised(param(i).def)));
            v.push_back((float)recipeCount(p.recipe));
            v.push_back(0.0f);
            addProgram(p.name, v);
        }

        // ----- the mix shadow (normalised for a restore, plain for the engine) -----
        for (int i = 0; i < kMixCount; ++i) { mixNorm_[(size_t)i] = getNormalised(i); mixPlain_[(size_t)i].store(get(i)); }
        engine_.master = &mixPlain_[kMaster];
        for (int k = 0; k < kNumKnobs && k < (int)engine_.knobs.size(); ++k) engine_.knobs[(size_t)k] = &mixPlain_[(size_t)(kVol0 + k)];
        cables_.reserve(kNumSlots);
        seenProgram_ = currentProgram();
        for (int i = kPanel0; i < kParamCount; ++i) panelSeen_[(size_t)(i - kPanel0)] = getNormalised(i);
        firstPass_ = true;   // the worker writes every display value once at start

        worker_ = std::thread([this] { work(); });
    }

    ~NabraMPC() override
    {
        { std::lock_guard<std::mutex> l(wakeMutex_); quit_ = true; }
        wake_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    // ----- audio -----
    void prepare(double sampleRate, int) override
    {
        rate_ = sampleRate;
        oversample_ = -1;   // process() prepares the engine for the current setting
        patchDirty_.store(true);
    }

    void reset() override
    {
        patchDirty_.store(true);
        if (oldState_.exchange(false)) packRequest_.store(true);   // a 0.1.0 project: the worker packs its cords
    }

    void process(mpc::ProcessContext& ctx) override
    {
        if (guardProgram_.load() >= 0 && guardFrames_.fetch_sub(ctx.numFrames) <= ctx.numFrames) guardProgram_.store(-1);
        const int os = mixPlain_[kOversample].load() >= 0.5f ? 1 : 2;   // choice 0 = 2x
        if (os != oversample_)
        {
            oversample_ = os;
            engine_.prepare(rate_ * os);
            down_[0].reset(); down_[1].reset();
            patchDirty_.store(true);   // Engine::setPatch computes the Cap cord coefficient from the engine rate
        }
        if (patchDirty_.exchange(false)) rebuildPatch();   // waits while the worker moves cords (editSeq_ odd)

        // transport (upstream: follow the host; without one, play at 120 BPM)
        auto& m = engine_.midi;
        const mpc::Transport& t = ctx.transport;
        if (t.valid)
        {
            if (t.tempoValid) m.bpm = t.bpm;
            m.barLenQ = 4.0 * t.timeSigNumerator / std::max(1, t.timeSigDenominator);
            if (t.playing)
            {
                if (t.ppqValid) m.ppq = t.ppqPos;
                if (!m.playing && m.ppq < 0) m.ppq = 0;
            }
            m.playing = t.playing;
        }
        else
        {
            if (!m.playing) m.ppq = 0;
            m.playing = true; m.bpm = 120.0; m.barLenQ = 4.0;
        }

        float* outL = ctx.outputs[0];
        float* outR = ctx.numOutputs > 1 ? ctx.outputs[1] : nullptr;
        const int n = ctx.numFrames;
        int pos = 0, ev = 0;
        while (pos < n)
        {
            while (ev < ctx.numMidiEvents && ctx.midi[ev].sampleOffset <= pos) handleMidi(ctx.midi[ev++]);
            int end = n;
            if (ev < ctx.numMidiEvents) end = std::max(pos + 1, std::min(n, ctx.midi[ev].sampleOffset));
            end = std::min(end, pos + kChunk);
            renderChunk(outL + pos, outR ? outR + pos : nullptr, end - pos, os);
            pos = end;
        }
        while (ev < ctx.numMidiEvents) handleMidi(ctx.midi[ev++]);
    }

    // ----- parameters -----
    void parameterChanged(int index, float plain) override
    {
        if (index < kMixCount)
        {
            if (restoring_) return;
            if (currentProgram() != seenProgram_)
            {
                // a program load (setProgram) is under way: keep the mix
                restoring_ = true;
                setNormalised(index, mixNorm_[(size_t)index]);
                restoring_ = false;
                if (index == kMixCount - 1) seenProgram_ = currentProgram();
                return;
            }
            mixNorm_[(size_t)index] = getNormalised(index);
            mixPlain_[(size_t)index].store(plain);
            return;
        }
        if (index < kPanel0)
        {
            patchDirty_.store(true);
            return;
        }
        // panel parameters: the worker reads them
    }

    bool formatValue(int index, float plain, std::string& out) override
    {
        if (index == kMaster || (index >= kVol0 && index < kVol0 + kNumKnobs)) { out = percent(plain); return true; }
        if (index < kPanel0) return false;
        if (index == kCordsInUse)
        {
            const int n = (int)std::lround(plain);
            out = std::to_string(n) + (n == 1 ? " cord" : " cords");
            return true;
        }
        if (index == kFromBoard || index == kToBoard || index == kCordEdit || index == kEnd) return false;   // choice names
        if (index == kFromJack || index == kToJack)
        {
            // the jack label of the selected cord's end (the knob shows "ANGLE A", not a number)
            const int sel = getInt(kSel);
            const int v = getInt(kSlot0 + 3 * sel + (index == kToJack ? 1 : 0));
            const auto& t = index == kToJack ? toTable() : fromTable();
            out = (v > 0 && v < (int)t.size()) ? t[(size_t)v].label : std::string("Off");
            return true;
        }
        std::lock_guard<std::mutex> l(textMutex_);
        if (index >= kJackText0 && index < kJackText0 + kMaxJacks) { out = jackText_[(size_t)(index - kJackText0)]; return true; }
        if (index >= kRowNum0 && index < kRowSel0) { out = rowText_[(size_t)(index - kRowNum0)]; return true; }
        out.clear();
        return true;
    }

    // saved state: the program number (the parameters are in the SDK's chunk). "NbP2" (0.2.0) has the cord count
    // as a parameter; "NbP1" (0.1.0) has none, so its cords are packed into slots 1..n after the load (U19).
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        const uint32_t v = (uint32_t)currentProgram();
        const uint8_t b[8] = {'N', 'b', 'P', '2', (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
        out.insert(out.end(), b, b + 8);
    }
    void loadExtraState(const uint8_t* data, size_t size) override
    {
        if (size < 8 || std::memcmp(data, "NbP", 3) != 0 || (data[3] != '1' && data[3] != '2')) return;
        if (data[3] == '1') oldState_.store(true);
        const int v = (int)((uint32_t)data[4] | (uint32_t)data[5] << 8 | (uint32_t)data[6] << 16 | (uint32_t)data[7] << 24);
        if (v < 0 || v >= numPrograms()) return;
        currentProgram_ = v;
        seenProgram_ = v;
        guardFrames_.store((int)rate_);   // about 1 s of audio
        guardProgram_.store(v);
    }
    // the entry point asks this before effSetProgram: true = skip it (the host restores the loaded number)
    bool skipProgramSelect(int n)
    {
        if (guardProgram_.load() < 0 || n != guardProgram_.load()) return false;
        guardProgram_.store(-1);
        return true;
    }

    // ----- test hooks (host_sim / native tests only read these) -----
    const std::vector<nabra::Cable>& cables() const { return cables_; }

private:
    static constexpr int kChunk = 64;   // base-rate frames per engine call

    void handleMidi(const mpc::MidiEvent& e)
    {
        auto& m = engine_.midi;
        if (e.isAllNotesOff()) { m.allOff(); return; }
        if (e.isNoteOn()) m.noteOn(e.note(), e.velocity() / 127.0f);
        else if (e.isNoteOff()) m.noteOff(e.note());
        else if (e.isPitchBend()) m.bend = (float)e.pitchBend() / 8192.0f;
        else if (e.isAftertouch()) m.press = e.data[1] / 127.0f;                    // channel pressure
        else if (e.status() == 0xA0) m.press = e.data[2] / 127.0f;                  // polyphonic aftertouch
        else if (e.isController())
        {
            const float v = e.controllerValue() / 127.0f;
            switch (e.controller())
            {
                case 1: m.mod = v; break;
                case 11: m.expr = v; break;
                case 74: m.brite = v; break;
                default: break;
            }
        }
    }

    void renderChunk(float* outL, float* outR, int n, int os)
    {
        const int hn = n * os;
        std::fill(bufL_.begin(), bufL_.begin() + hn, 0.0f);
        std::fill(bufR_.begin(), bufR_.begin() + hn, 0.0f);
        engine_.render(bufL_.data(), bufR_.data(), hn);   // adds
        if (os == 2)
        {
            down_[0].process(bufL_.data(), outL, n);
            if (outR) down_[1].process(bufR_.data(), outR, n);
            return;
        }
        // 1x: straight out (no latency is reported, so no delay matches 2x)
        std::copy(bufL_.begin(), bufL_.begin() + n, outL);
        if (outR) std::copy(bufR_.begin(), bufR_.begin() + n, outR);
    }

    void rebuildPatch()
    {
        // The worker moves several slots at once (ADD, DELETE, packing) with editSeq_ odd; a patch read in the middle
        // of that would be a mix of old and new cords for a moment. Read only between such moves.
        const unsigned seq = editSeq_.load(std::memory_order_acquire);
        if (seq & 1u) { patchDirty_.store(true); return; }
        cables_.clear();   // reserved: no allocation
        const auto& ft = fromTable();
        const auto& tt = toTable();
        for (int s = 0; s < kNumSlots; ++s)
        {
            const int f = getInt(kSlot0 + 3 * s), d = getInt(kSlot0 + 3 * s + 1), c = getInt(kSlot0 + 3 * s + 2);
            if (f <= 0 || d <= 0 || f >= (int)ft.size() || d >= (int)tt.size()) continue;
            nabra::Cable cb;
            cb.id = s + 1;
            cb.src = {ft[(size_t)f].cell, ft[(size_t)f].jack};
            cb.dst = {tt[(size_t)d].cell, tt[(size_t)d].jack};
            cb.resVal = 1;
            if (c >= 1 && c <= 3) { cb.cord = nabra::Cord::Resistor; cb.resVal = c - 1; }
            else if (c == 4) cb.cord = nabra::Cord::Capacitor;
            else if (c == 5) cb.cord = nabra::Cord::Diode;
            cables_.push_back(cb);
        }
        if (editSeq_.load(std::memory_order_acquire) != seq) { patchDirty_.store(true); return; }   // moved meanwhile
        engine_.setPatch(cables_);
    }

    // ----- the CORDS and PATCH pages (worker thread) -----
    void work();
    void uiPass();
    bool changed(int i)
    {
        const float v = getNormalised(i);
        float& seen = panelSeen_[(size_t)(i - kPanel0)];
        if (v == seen) return false;
        seen = v;
        return true;
    }
    void panelSet(int i, float v)   // a display value: write it and tell the host
    {
        panelSeen_[(size_t)(i - kPanel0)] = v;
        if (getNormalised(i) == v) return;
        setNormalised(i, v);
        notifyHostParameterChanged(i);
    }
    void uiSetInt(int i, int v) { panelSet(i, param(i).toNormalised((float)v)); }
    // the cord slots (s = 0-based slot)
    int slotFrom(int s) const { return getInt(kSlot0 + 3 * s); }
    int slotTo(int s) const { return getInt(kSlot0 + 3 * s + 1); }
    int slotCord(int s) const { return getInt(kSlot0 + 3 * s + 2); }
    void setSlotValue(int i, int v)
    {
        if (getInt(i) == v) return;
        set(i, (float)v);
        notifyHostParameterChanged(i);
    }
    void setSlot(int s, int f, int t, int c) { setSlotValue(kSlot0 + 3 * s, f); setSlotValue(kSlot0 + 3 * s + 1, t); setSlotValue(kSlot0 + 3 * s + 2, c); }
    void beginMove() { editSeq_.fetch_add(1, std::memory_order_acq_rel); }   // odd: the audio thread waits
    void endMove() { editSeq_.fetch_add(1, std::memory_order_acq_rel); patchDirty_.store(true); }
    void packSlots();
    void addCord();
    void deleteCord();
    void applyKnob(int index);
    int endCell(int s, bool to) const;     // the board of a cord's end (-1 = Off)
    int endJackNo(int s, bool to) const;   // 1-based jack number on its board (0 = Off)
    void select(int s, bool follow);

    nabra::Engine engine_;
    std::vector<nabra::Cable> cables_;
    std::atomic<bool> patchDirty_{true};
    std::atomic<unsigned> editSeq_{0};
    double rate_ = 44100.0;
    int oversample_ = -1;
    nabrampc::HalfbandDown down_[2];
    std::array<float, 2 * kChunk> bufL_{}, bufR_{};

    // mix shadow
    std::array<float, kMixCount> mixNorm_{};
    std::array<std::atomic<float>, kMixCount> mixPlain_{};
    int seenProgram_ = 0;
    static thread_local bool restoring_;   // our own restore write (program loads and knob writes come on different threads)
    std::atomic<int> guardProgram_{-1}, guardFrames_{0};   // after a state load: the program number to skip once
    std::atomic<bool> oldState_{false}, packRequest_{false};   // a 0.1.0 state was loaded / pack its cords

    // pages (worker only, except the texts)
    std::thread worker_;
    std::mutex wakeMutex_;
    std::condition_variable wake_;
    bool quit_ = false, firstPass_ = true;
    std::array<float, kParamCount - kPanel0> panelSeen_{};
    flist::List cordsList_, patchList_;
    int scroll_ = 0;                // the shared first row of the lists
    int count_ = 0, sel_ = 0;
    bool endTo_ = false;
    int viewCell_ = -1;             // the board in the jack strip (-1 = none)
    int viewKey_ = -1;              // sel, end and the active end's cell the strip was set for
    std::array<int, 3 * kNumSlots> slotSeen_{};
    std::mutex textMutex_;
    std::string jackText_[kMaxJacks], rowText_[4 * kListRows];
    std::string fromJackLabel_, toJackLabel_;   // worker only
};

static_assert(kOldEnd == 202 && kParamCount == 377, "parameter count");
thread_local bool NabraMPC::restoring_ = false;

void NabraMPC::work()
{
    for (;;)
    {
        {
            std::unique_lock<std::mutex> l(wakeMutex_);
            wake_.wait_for(l, std::chrono::milliseconds(10));
            if (quit_) return;
        }
        uiPass();
    }
}

int NabraMPC::endCell(int s, bool to) const
{
    const int v = to ? slotTo(s) : slotFrom(s);
    const auto& t = to ? toTable() : fromTable();
    return (v > 0 && v < (int)t.size()) ? t[(size_t)v].cell : -1;
}

int NabraMPC::endJackNo(int s, bool to) const
{
    const int cell = endCell(s, to);
    if (cell < 0) return 0;
    const int v = to ? slotTo(s) : slotFrom(s);
    const auto& js = jacksByCell(to)[(size_t)cell];
    for (int k = 0; k < (int)js.size(); ++k) if (js[(size_t)k] == v) return k + 1;
    return 0;
}

void NabraMPC::select(int s, bool follow)
{
    sel_ = std::max(0, std::min(std::max(0, count_ - 1), s));
    uiSetInt(kSel, sel_);
    if (!follow) return;
    // U36: the shared list scrolls so the selected cord is on CORDS's 5 rows
    cordsList_.rows = kCordsRows; cordsList_.count = count_; cordsList_.scroll = scroll_;
    cordsList_.show(sel_);
    scroll_ = cordsList_.scroll;
}

// U19: the cords in use (an end not Off) into slots 1..n, in their order; the rest Off (Wire)
void NabraMPC::packSlots()
{
    int f[kNumSlots], t[kNumSlots], c[kNumSlots], n = 0;
    for (int s = 0; s < kNumSlots; ++s)
        if (slotFrom(s) > 0 || slotTo(s) > 0) { f[n] = slotFrom(s); t[n] = slotTo(s); c[n] = slotCord(s); ++n; }
    beginMove();
    for (int s = 0; s < kNumSlots; ++s)
        if (s < n) setSlot(s, f[s], t[s], c[s]); else setSlot(s, 0, 0, 0);
    endMove();
    count_ = n;
    uiSetInt(kCordsInUse, n);
}

// U10: an empty cord (Off, Off, Wire) after the last one, selected, From is the end being picked
void NabraMPC::addCord()
{
    if (count_ >= kNumSlots) return;
    setSlot(count_, 0, 0, 0);
    ++count_;
    uiSetInt(kCordsInUse, count_);
    endTo_ = false;
    uiSetInt(kEnd, 0);
    select(count_ - 1, true);
}

// U9 / U11 / U31: one tap; the later cords move up one slot; the cord that moves up is selected
void NabraMPC::deleteCord()
{
    if (count_ <= 0) return;
    beginMove();
    for (int s = sel_; s < count_ - 1; ++s) setSlot(s, slotFrom(s + 1), slotTo(s + 1), slotCord(s + 1));
    setSlot(count_ - 1, 0, 0, 0);
    endMove();
    --count_;
    uiSetInt(kCordsInUse, count_);
    select(std::min(sel_, count_ - 1), true);
}

// A knob (or other write) on the selected cord's From Board / From Jack / To Board / To Jack / Cord
void NabraMPC::applyKnob(int index)
{
    if (count_ <= 0) return;   // U33: nothing to edit (the display write puts the knob back)
    const int s = sel_;
    switch (index)
    {
        case kFromBoard:
        case kToBoard:
        {
            // U29: the end moves at once; the same jack number if the new board has it, else its first jack; 0 = Off
            const bool to = index == kToBoard;
            const int b = getInt(index), slot = kSlot0 + 3 * s + (to ? 1 : 0);
            if (b <= 0) { setSlotValue(slot, 0); break; }
            const int cell = to ? toBoards()[(size_t)std::min(b - 1, (int)toBoards().size() - 1)] : std::min(b - 1, kNumCells - 1);
            if (cell == endCell(s, to)) break;
            const auto& js = jacksByCell(to)[(size_t)cell];
            if (js.empty()) break;
            const int k = endJackNo(s, to);
            setSlotValue(slot, js[(size_t)((k >= 1 && k <= (int)js.size()) ? k - 1 : 0)]);
            break;
        }
        case kFromJack:
        case kToJack:
        {
            const bool to = index == kToJack;
            const int cell = endCell(s, to);
            if (cell < 0) break;   // the end is Off: no jacks to step through
            const auto& js = jacksByCell(to)[(size_t)cell];
            const int j = std::max(1, std::min((int)js.size(), getInt(index)));
            setSlotValue(kSlot0 + 3 * s + (to ? 1 : 0), js[(size_t)(j - 1)]);
            break;
        }
        case kCordEdit: setSlotValue(kSlot0 + 3 * s + 2, getInt(kCordEdit)); break;
        default: break;
    }
}

void NabraMPC::uiPass()
{
    // ----- the state as the parameters hold it (a program or project load may have changed it) -----
    count_ = std::max(0, std::min(kNumSlots, getInt(kCordsInUse)));
    if (packRequest_.exchange(false)) packSlots();
    sel_ = std::max(0, std::min(std::max(0, count_ - 1), getInt(kSel)));
    endTo_ = getInt(kEnd) == 1;
    changed(kCordsInUse); changed(kSel); changed(kEnd);
    bool slotsMoved = false;   // written by someone else since the last pass (program, project, automation)
    for (int i = 0; i < 3 * kNumSlots; ++i)
        if (getInt(kSlot0 + i) != slotSeen_[(size_t)i]) slotsMoved = true;

    // ----- taps and knobs -----
    if (changed(kAction))
    {
        const int a = getInt(kAction);
        uiSetInt(kAction, 0);
        if (a == 1) addCord(); else if (a == 2) deleteCord();
    }
    if (changed(kBoardTap))
    {
        // U28: the strip shows the tapped board's jacks; U20: no inputs while TO is the end -> ignored
        const int b = getInt(kBoardTap);
        uiSetInt(kBoardTap, 0);
        if (b >= 1 && b <= kNumCells && count_ > 0 && !(endTo_ && !hasInputs(b - 1))) viewCell_ = b - 1;
    }
    if (changed(kJackSel))
    {
        // a tap; reset to 0, so that a tap on the lit jack is a change too
        const int k = getInt(kJackSel);
        uiSetInt(kJackSel, 0);
        if (count_ > 0 && viewCell_ >= 0 && k >= 1)
        {
            const auto& js = jacksByCell(endTo_)[(size_t)viewCell_];
            if (k <= (int)js.size())
            {
                setSlotValue(kSlot0 + 3 * sel_ + (endTo_ ? 1 : 0), js[(size_t)(k - 1)]);   // the end stays: only FROM and TO switch it
            }
        }
    }
    for (int i : {kFromBoard, kFromJack, kToBoard, kToJack, kCordEdit})
        if (changed(i) && !slotsMoved) applyKnob(i);   // proxies restored with a project are not edits
    if (changed(kScrollKnob) && getNormalised(kScrollKnob) != 0.5f)
    {
        cordsList_.rows = kCordsRows; cordsList_.count = count_; cordsList_.scroll = scroll_;
        cordsList_.knob(getNormalised(kScrollKnob));
        scroll_ = cordsList_.scroll;
        panelSet(kScrollKnob, 0.5f);
    }
    {
        const bool x = changed(kCordsTX), y = changed(kCordsTY);
        if (x || y)
        {
            cordsList_.rows = kCordsRows; cordsList_.count = count_; cordsList_.scroll = scroll_;
            const int e = cordsList_.touch(getNormalised(kCordsTX), getNormalised(kCordsTY), nullptr);
            scroll_ = cordsList_.scroll;
            if (e >= 0) select(e, false);
        }
    }
    {
        const bool x = changed(kPatchTX), y = changed(kPatchTY);
        if (x || y)
        {
            patchList_.rows = kListRows; patchList_.count = count_; patchList_.scroll = scroll_;
            const int e = patchList_.touch(getNormalised(kPatchTX), getNormalised(kPatchTY), nullptr);
            scroll_ = patchList_.scroll;
            if (e >= 0) select(e, true);
        }
    }
    scroll_ = std::max(0, std::min(std::max(0, count_ - kCordsRows), scroll_));
    for (int i = 0; i < 3 * kNumSlots; ++i) slotSeen_[(size_t)i] = getInt(kSlot0 + i);

    // ----- what the pages show -----
    uiSetInt(kEnd, endTo_ ? 1 : 0);
    const bool any = count_ > 0;
    const int fromCell = any ? endCell(sel_, false) : -1, toCell = any ? endCell(sel_, true) : -1;
    const int activeCell = endTo_ ? toCell : fromCell;
    // the knobs
    uiSetInt(kFromBoard, fromCell + 1);
    int tb = 0;
    for (int b = 0; b < (int)toBoards().size(); ++b) if (toBoards()[(size_t)b] == toCell) tb = b + 1;
    uiSetInt(kToBoard, tb);
    uiSetInt(kFromJack, any ? endJackNo(sel_, false) : 0);
    uiSetInt(kToJack, any ? endJackNo(sel_, true) : 0);
    uiSetInt(kCordEdit, any ? slotCord(sel_) : 0);
    // the jack strip: the active end's board, until a tile tap shows another one
    const int key = any ? ((sel_ * 2 + (endTo_ ? 1 : 0)) * 64 + activeCell + 1) : -1;
    if (key != viewKey_) { viewKey_ = key; viewCell_ = activeCell; }
    if (!any) viewCell_ = -1;
    static const std::vector<int> none;
    const auto& js = viewCell_ >= 0 ? jacksByCell(endTo_)[(size_t)viewCell_] : none;
    uiSetInt(kJackCount, (int)std::min<size_t>(js.size(), kMaxJacks));
    uiSetInt(kJackLit, viewCell_ >= 0 && viewCell_ == activeCell ? endJackNo(sel_, endTo_) : 0);
    // the jacks of the strip that have a cord (on the active end's side)
    for (int k = 0; k < kMaxJacks; ++k)
    {
        bool used = false;
        if (k < (int)js.size())
            for (int s = 0; s < count_ && !used; ++s) used = (endTo_ ? slotTo(s) : slotFrom(s)) == js[(size_t)k];
        uiSetInt(kJackUsed0 + k, used ? 1 : 0);
    }
    // the tiles (U30): From amber 2 > To cyan 3 > dim 4 (no inputs while TO) > the role in the patch:
    // source only 1, destination only 5, both 6 > 0.
    // A tapped board whose jack is not picked yet (pending) gets an outline in the colour of the active end:
    // FROM: 7 dark, 8 source, 9 destination, 10 both, 11 To cyan; TO: 12 dark, 13 .. 15, 16 From amber.
    const int pendingCell = any && viewCell_ >= 0 && viewCell_ != activeCell ? viewCell_ : -1;
    bool isSrc[kNumCells] = {}, isDst[kNumCells] = {};
    for (int s = 0; s < count_; ++s)
    {
        const int a = endCell(s, false), b = endCell(s, true);
        if (a >= 0) isSrc[a] = true;
        if (b >= 0) isDst[b] = true;
    }
    for (int c = 0; c < kNumCells; ++c)
    {
        int st = 0;
        if (any)
        {
            const int role = isSrc[c] && isDst[c] ? 3 : isDst[c] ? 2 : isSrc[c] ? 1 : 0;   // 0 none, 1 source, 2 destination, 3 both
            if (c == fromCell) st = 2;
            else if (c == toCell) st = 3;
            else if (endTo_ && !hasInputs(c)) st = 4;
            else st = role == 3 ? 6 : role == 2 ? 5 : role;
            if (c == pendingCell)
                st = (endTo_ ? 12 : 7) + (st == 2 || st == 3 ? 4 : role);   // the other end's colour -> 4
        }
        uiSetInt(kTile0 + c, st);
    }
    // the shared rows and the selected-row flags
    std::string jt[kMaxJacks], rt[4 * kListRows];
    for (int k = 0; k < kMaxJacks && k < (int)js.size(); ++k) jt[k] = (endTo_ ? toTable() : fromTable())[(size_t)js[(size_t)k]].label;
    for (int r = 0; r < kListRows; ++r)
    {
        const int i = scroll_ + r;
        const bool on = i < count_;
        if (on)
        {
            rt[r] = std::to_string(i + 1);
            rt[kListRows + r] = fromTable()[(size_t)std::max(0, std::min((int)fromTable().size() - 1, slotFrom(i)))].name;
            rt[2 * kListRows + r] = kCordNames[std::max(0, std::min(kCordCount - 1, slotCord(i)))];
            rt[3 * kListRows + r] = toTable()[(size_t)std::max(0, std::min((int)toTable().size() - 1, slotTo(i)))].name;
        }
        panelSet(kRowSel0 + r, !on ? 0.0f : (i == sel_ ? 1.0f : 0.5f));   // 3 steps: empty row / cord / selected cord
    }
    std::vector<int> notify;
    {
        std::lock_guard<std::mutex> l(textMutex_);
        for (int k = 0; k < kMaxJacks; ++k) if (jackText_[k] != jt[k]) { jackText_[k] = jt[k]; notify.push_back(kJackText0 + k); }
        for (int k = 0; k < 4 * kListRows; ++k) if (rowText_[k] != rt[k]) { rowText_[k] = rt[k]; notify.push_back(kRowNum0 + k); }
    }
    // the jack knobs show the jack's label: tell the host when it changes with the same knob value
    const std::string fl = any ? fromTable()[(size_t)slotFrom(sel_)].label : "", tl = any ? toTable()[(size_t)slotTo(sel_)].label : "";
    if (fl != fromJackLabel_) { fromJackLabel_ = fl; notify.push_back(kFromJack); }
    if (tl != toJackLabel_) { toJackLabel_ = tl; notify.push_back(kToJack); }
    for (int i : notify) notifyHostParameterChanged(i);
    // the position bars
    float bx[kBarPieces], by[kBarPieces];
    cordsList_.rows = kCordsRows; cordsList_.count = count_; cordsList_.scroll = scroll_;
    cordsList_.bar(bx, by);
    for (int b = 0; b < kBarPieces; ++b) { panelSet(kCordsBar0 + 2 * b, bx[b]); panelSet(kCordsBar0 + 2 * b + 1, by[b]); }
    patchList_.rows = kListRows; patchList_.count = count_; patchList_.scroll = scroll_;
    patchList_.bar(bx, by);
    for (int b = 0; b < kBarPieces; ++b) { panelSet(kPatchBar0 + 2 * b, bx[b]); panelSet(kPatchBar0 + 2 * b + 1, by[b]); }
}

// ---------------------------------------------------------------------------------------------------------------
// Entry: the SDK's dispatcher, wrapped so the host's selection of the program number just loaded with the state
// does not replace the loaded cords.
// ---------------------------------------------------------------------------------------------------------------
namespace {
AEffectDispatcherProc g_inner = nullptr;
VstIntPtr wrappedDispatcher(AEffect* e, VstInt32 op, VstInt32 index, VstIntPtr value, void* ptr, float opt)
{
    auto* p = static_cast<NabraMPC*>(static_cast<mpc::Plugin*>(e->object));
    if (p && op == effSetProgram && p->skipProgramSelect((int)value)) return 0;
    return g_inner(e, op, index, value, ptr, opt);
}
} // namespace

extern "C" MPC_EXPORT AEffect* VSTPluginMain(audioMasterCallback host)
{
    if (host != nullptr && host(nullptr, audioMasterVersion, 0, 0, nullptr, 0.0f) == 0) return nullptr;
    AEffect* e = mpc::detail::createEffect(new NabraMPC(), host);
    if (e) { g_inner = e->dispatcher; e->dispatcher = &wrappedDispatcher; }
    return e;
}
#if defined(__APPLE__)
extern "C" MPC_EXPORT AEffect* main_macho(audioMasterCallback host) { return VSTPluginMain(host); }
#endif
