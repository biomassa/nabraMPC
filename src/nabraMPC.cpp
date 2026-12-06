// nabraMPC - nabra (the Nabra modular tapestry, by femifleming) as an MPC instrument.
//
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Signal flow:
//   MIDI (notes, bend, CC1, CC11, CC74, aftertouch) and the host transport -> nabra Engine (all 56 boards, the cords
//   of the 32 slots) at 2x or 1x the host rate -> 2x: JUCE's half-band IIR down-sampler (src/halfband.h);
//   1x: a delay of the same latency -> out L/R.  The engine applies Master, the 20 volumes, DC block and soft clip.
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
enum Param {
    kMaster = 0, kOversample = 1, kVol0 = 2,
    kSlot0 = kVol0 + kNumKnobs,                 // 22: From 1, To 1, Cord 1, From 2 ..
    kMixCount = kSlot0,                         // 0-21 stay on a program change
    kPick = kSlot0 + 3 * kNumSlots,             // 118
    kTitle, kBoardsKnob, kJacksKnob,
    kBdRow0, kBdSel0 = kBdRow0 + kRows, kBdTX = kBdSel0 + kRows, kBdTY, kBdBar0,
    kJkRow0 = kBdBar0 + 2 * kBarPieces, kJkSel0 = kJkRow0 + kRows, kJkTX = kJkSel0 + kRows, kJkTY, kJkBar0,
    kParamCount = kJkBar0 + 2 * kBarPieces
};
constexpr int kPanel0 = kPick;
constexpr int kPicks = 2 * kNumSlots;   // Pick 1..64: (slot * 2 + end) + 1, end 0 = From, 1 = To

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
        i.version = 100;   // 0.1.0
        i.isInstrument = true;
        i.numInputs = 0;
        i.numOutputs = 2;
        i.latencySamples = nabrampc::upstreamLatencySamples();
        return i;
    }

    NabraMPC() : mpc::Plugin(makeInfo())
    {
        latency_ = info().latencySamples;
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

        // ----- programs: the mix values are listed (setProgram sets them) but put back in parameterChanged -----
        for (const auto& p : kPrograms)
        {
            std::vector<float> v;
            v.push_back(0.8f);
            v.push_back(0.0f);
            for (int k = 0; k < kNumKnobs; ++k) v.push_back(0.7f);
            const std::vector<float> s = slotValues(p.recipe);
            v.insert(v.end(), s.begin(), s.end());
            addProgram(p.name, v);
        }

        // ----- the mix shadow (normalised for a restore, plain for the engine) -----
        for (int i = 0; i < kMixCount; ++i) { mixNorm_[(size_t)i] = getNormalised(i); mixPlain_[(size_t)i].store(get(i)); }
        engine_.master = &mixPlain_[kMaster];
        for (int k = 0; k < kNumKnobs && k < (int)engine_.knobs.size(); ++k) engine_.knobs[(size_t)k] = &mixPlain_[(size_t)(kVol0 + k)];
        cables_.reserve(kNumSlots);
        seenProgram_ = currentProgram();
        for (int i = kPanel0; i < kParamCount; ++i) panelSeen_[(size_t)(i - kPanel0)] = getNormalised(i);
        panelSeen_[0] = -1.0f;   // the worker places the lists once at start (a project may open with a panel open)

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
            for (auto& d : delay_) std::fill(d.begin(), d.end(), 0.0f);
            delayPos_ = 0;
            patchDirty_.store(true);   // Engine::setPatch computes the Cap cord coefficient from the engine rate
        }
        if (patchDirty_.exchange(false)) rebuildPatch();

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
        std::lock_guard<std::mutex> l(textMutex_);
        if (index == kTitle) { out = titleText_; return true; }
        if (index == kBoardsKnob) { out = boardsText_; return true; }
        if (index == kJacksKnob) { out = jacksText_; return true; }
        if (index >= kBdRow0 && index < kBdRow0 + kRows) { out = bdRowText_[(size_t)(index - kBdRow0)]; return true; }
        if (index >= kJkRow0 && index < kJkRow0 + kRows) { out = jkRowText_[(size_t)(index - kJkRow0)]; return true; }
        out.clear();
        return true;
    }

    // saved state: the program number (the parameters are in the SDK's chunk)
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        const uint32_t v = (uint32_t)currentProgram();
        const uint8_t b[8] = {'N', 'b', 'P', '1', (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
        out.insert(out.end(), b, b + 8);
    }
    void loadExtraState(const uint8_t* data, size_t size) override
    {
        if (size < 8 || std::memcmp(data, "NbP1", 4) != 0) return;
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
        // 1x: delay by the same latency, so the plugin's latency never changes
        const int len = (int)delay_[0].size();
        for (int i = 0; i < n; ++i)
        {
            const int rd = (delayPos_ + len - latency_) % len;
            delay_[0][(size_t)delayPos_] = bufL_[(size_t)i];
            delay_[1][(size_t)delayPos_] = bufR_[(size_t)i];
            outL[i] = latency_ > 0 ? delay_[0][(size_t)rd] : bufL_[(size_t)i];
            if (outR) outR[i] = latency_ > 0 ? delay_[1][(size_t)rd] : bufR_[(size_t)i];
            delayPos_ = (delayPos_ + 1) % len;
        }
    }

    void rebuildPatch()
    {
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
        engine_.setPatch(cables_);
    }

    // ----- the Board -> Jack panel (worker thread) -----
    void work();
    void panelPass();
    void placeOnCurrent();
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
    void panelNotify(int i) { notifyHostParameterChanged(i); }
    int pickedParam() const { return pick_ <= 0 ? -1 : kSlot0 + 3 * ((pick_ - 1) / 2) + (pick_ - 1) % 2; }
    bool pickIsTo() const { return pick_ > 0 && (pick_ - 1) % 2 == 1; }
    const std::vector<JackEntry>& pickTable() const { return pickIsTo() ? toTable() : fromTable(); }
    void buildBoards();
    void buildJacks();

    nabra::Engine engine_;
    std::vector<nabra::Cable> cables_;
    std::atomic<bool> patchDirty_{true};
    double rate_ = 44100.0;
    int oversample_ = -1, latency_ = 0;
    nabrampc::HalfbandDown down_[2];
    std::array<float, 2 * kChunk> bufL_{}, bufR_{};
    std::array<std::array<float, 64>, 2> delay_{};
    int delayPos_ = 0;

    // mix shadow
    std::array<float, kMixCount> mixNorm_{};
    std::array<std::atomic<float>, kMixCount> mixPlain_{};
    int seenProgram_ = 0;
    static thread_local bool restoring_;   // our own restore write (program loads and knob writes come on different threads)
    std::atomic<int> guardProgram_{-1}, guardFrames_{0};   // after a state load: the program number to skip once

    // panel (worker only, except the texts)
    std::thread worker_;
    std::mutex wakeMutex_;
    std::condition_variable wake_;
    bool quit_ = false;
    std::array<float, kParamCount - kPanel0> panelSeen_{};
    std::array<float, 4 * kBarPieces> bars_{};
    flist::List bdList_, jkList_;
    int pick_ = 0;                  // the open panel (0 = closed)
    int pickedValue_ = -1;          // the picked From/To value the lists were placed for
    std::vector<int> boards_;       // Boards list: cell index (-1 = Off)
    std::vector<int> jacks_;        // Jacks list: choice index in pickTable()
    int openBoard_ = 0;             // index in boards_
    std::mutex textMutex_;
    std::string titleText_, boardsText_, jacksText_, bdRowText_[kRows], jkRowText_[kRows];
};

static_assert(kParamCount == 202, "parameter count");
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
        panelPass();
    }
}

void NabraMPC::buildBoards()
{
    boards_.assign(1, -1);
    const auto& cs = nabra::cells();
    for (int ci = 0; ci < (int)cs.size(); ++ci)
    {
        const auto& sp = nabra::spec(cs[(size_t)ci].type);
        if (pickIsTo() ? sp.numIn > 0 : sp.numOut > 0) boards_.push_back(ci);
    }
    bdList_.count = (int)boards_.size();
}

void NabraMPC::buildJacks()
{
    jacks_.clear();
    const int cell = boards_[(size_t)openBoard_];
    const auto& t = pickTable();
    if (cell >= 0)
        for (int i = 1; i < (int)t.size(); ++i) if (t[(size_t)i].cell == cell) jacks_.push_back(i);
    jkList_.count = (int)jacks_.size();
}

void NabraMPC::placeOnCurrent()
{
    // the board of the current value picked and in view, its jack in view (N8)
    const int value = getInt(pickedParam());
    pickedValue_ = value;
    buildBoards();
    const int cell = value > 0 ? pickTable()[(size_t)value].cell : -1;
    openBoard_ = 0;
    for (int b = 0; b < (int)boards_.size(); ++b) if (boards_[(size_t)b] == cell) openBoard_ = b;
    bdList_.scroll = 0;
    bdList_.show(openBoard_);
    buildJacks();
    jkList_.scroll = 0;
    for (int j = 0; j < (int)jacks_.size(); ++j) if (jacks_[(size_t)j] == value) jkList_.show(j);
}

void NabraMPC::panelPass()
{
    bdList_.rows = jkList_.rows = kRows;
    bool dirty = false;

    // open / close / another From/To
    if (changed(kPick))
    {
        pick_ = std::max(0, std::min(kPicks, getInt(kPick)));
        if (pick_ > 0) placeOnCurrent();
        dirty = true;
    }
    if (pick_ > 0 && getInt(pickedParam()) != pickedValue_) { placeOnCurrent(); dirty = true; }   // changed elsewhere

    const bool open = pick_ > 0;
    if (open)
    {
        const bool bx = changed(kBdTX), by = changed(kBdTY);
        if (bx || by)
        {
            bool scrolled = false;
            const int e = bdList_.touch(getNormalised(kBdTX), getNormalised(kBdTY), &scrolled);
            if (scrolled) dirty = true;
            if (e >= 0 && e != openBoard_) { openBoard_ = e; buildJacks(); jkList_.scroll = 0; dirty = true; }
            if (e >= 0 && boards_[(size_t)e] < 0)
            {
                // Off: set it and close
                set(pickedParam(), 0.0f);
                notifyHostParameterChanged(pickedParam());
                panelSet(kPick, 0.0f);
                pick_ = 0;
                dirty = true;
            }
        }
    }
    if (pick_ > 0)
    {
        const bool jx = changed(kJkTX), jy = changed(kJkTY);
        if (jx || jy)
        {
            bool scrolled = false;
            const int e = jkList_.touch(getNormalised(kJkTX), getNormalised(kJkTY), &scrolled);
            if (scrolled) dirty = true;
            if (e >= 0 && e < (int)jacks_.size())
            {
                // a jack: set it and close (P17)
                set(pickedParam(), (float)jacks_[(size_t)e]);
                notifyHostParameterChanged(pickedParam());
                pickedValue_ = jacks_[(size_t)e];
                panelSet(kPick, 0.0f);
                pick_ = 0;
                dirty = true;
            }
        }
    }
    // the scroll knobs rest at 0.5; while the panel is closed a turn does nothing (N10)
    if (changed(kBoardsKnob) && getNormalised(kBoardsKnob) != 0.5f)
    {
        if (pick_ > 0) { bdList_.knob(getNormalised(kBoardsKnob)); dirty = true; }
        panelSet(kBoardsKnob, 0.5f);
    }
    if (changed(kJacksKnob) && getNormalised(kJacksKnob) != 0.5f)
    {
        if (pick_ > 0) { jkList_.knob(getNormalised(kJacksKnob)); dirty = true; }
        panelSet(kJacksKnob, 0.5f);
    }
    // bar pieces are touch pads too: put a moved one back
    for (int i = 0; i < 2 * kBarPieces; ++i)
    {
        if (getNormalised(kBdBar0 + i) != bars_[(size_t)i]) dirty = true;
        if (getNormalised(kJkBar0 + i) != bars_[(size_t)(2 * kBarPieces + i)]) dirty = true;
    }
    for (int i = kTitle; i < kParamCount; ++i) changed(i);   // other writes (a project load)
    if (!dirty) return;

    // texts, picked rows, bars
    std::vector<int> notify;
    const int current = pick_ > 0 ? getInt(pickedParam()) : -1;
    {
        std::lock_guard<std::mutex> l(textMutex_);
        auto put = [&](std::string& dst, const std::string& v, int idx) { if (dst != v) { dst = v; notify.push_back(idx); } };
        const auto pos = [](int first, int count) { return std::to_string(std::min(count, first + 1)) + " / " + std::to_string(count); };
        std::string title;
        if (pick_ > 0) title = std::string(pickIsTo() ? "TO " : "FROM ") + std::to_string((pick_ - 1) / 2 + 1);
        put(titleText_, title, kTitle);
        put(boardsText_, pick_ > 0 ? pos(bdList_.scroll, bdList_.count) : std::string(), kBoardsKnob);
        put(jacksText_, pick_ > 0 ? pos(jkList_.scroll, jkList_.count) : std::string(), kJacksKnob);
        for (int r = 0; r < kRows; ++r)
        {
            const int b = bdList_.scroll + r, j = jkList_.scroll + r;
            std::string bt, jt;
            if (pick_ > 0 && b < (int)boards_.size()) bt = boards_[(size_t)b] < 0 ? "Off" : boardName(boards_[(size_t)b]);
            if (pick_ > 0 && j < (int)jacks_.size()) jt = pickTable()[(size_t)jacks_[(size_t)j]].label;
            put(bdRowText_[r], bt, kBdRow0 + r);
            put(jkRowText_[r], jt, kJkRow0 + r);
        }
    }
    for (int i : notify) panelNotify(i);
    for (int r = 0; r < kRows; ++r)
    {
        const int b = bdList_.scroll + r, j = jkList_.scroll + r;
        panelSet(kBdSel0 + r, pick_ > 0 && b < (int)boards_.size() && b == openBoard_ ? 1.f : 0.f);
        panelSet(kJkSel0 + r, pick_ > 0 && j < (int)jacks_.size() && jacks_[(size_t)j] == current ? 1.f : 0.f);
    }
    float bx[kBarPieces], by[kBarPieces];
    bdList_.bar(bx, by);
    for (int b = 0; b < kBarPieces; ++b)
    {
        bars_[(size_t)(2 * b)] = bx[b]; bars_[(size_t)(2 * b + 1)] = by[b];
        panelSet(kBdBar0 + 2 * b, bx[b]); panelSet(kBdBar0 + 2 * b + 1, by[b]);
    }
    jkList_.bar(bx, by);
    for (int b = 0; b < kBarPieces; ++b)
    {
        bars_[(size_t)(2 * kBarPieces + 2 * b)] = bx[b]; bars_[(size_t)(2 * kBarPieces + 2 * b + 1)] = by[b];
        panelSet(kJkBar0 + 2 * b, bx[b]); panelSet(kJkBar0 + 2 * b + 1, by[b]);
    }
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
