// native_test.cpp - checks of nabraMPC on the build machine (not on the MPC). Run: tests/run.sh
// SPDX-License-Identifier: AGPL-3.0-or-later
// the standard headers first; then the engine's private parts are opened for the checks
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#define private public
#include "../src/nabraMPC.cpp"
#undef private

#include <cstdio>
#include <set>

static int failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { ++failures; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

struct Run
{
    NabraMPC p;
    std::vector<float> L, R;
    std::vector<mpc::MidiEvent> midi;
    Run() { p.internalSetSampleRate(44100.0); p.internalSetBlockSize(128); p.prepare(44100.0, 128); }
    // n frames in blocks of 128; returns the peak
    float render(int n, bool transport = false)
    {
        float peak = 0;
        std::vector<float> l(128), r(128);
        for (int done = 0; done < n; done += 128)
        {
            const int f = std::min(128, n - done);
            std::fill(l.begin(), l.end(), 0.f); std::fill(r.begin(), r.end(), 0.f);
            float* outs[2] = {l.data(), r.data()};
            mpc::ProcessContext c;
            c.outputs = outs; c.numOutputs = 2; c.numFrames = f; c.sampleRate = 44100.0;
            c.transport.valid = transport; c.transport.playing = transport; c.transport.tempoValid = transport; c.transport.bpm = 120;
            c.midi = midi.data(); c.numMidiEvents = (int)midi.size();
            p.process(c);
            midi.clear();
            for (int i = 0; i < f; ++i)
            {
                CHECK(std::isfinite(l[(size_t)i]) && std::isfinite(r[(size_t)i]), "non-finite output");
                peak = std::max(peak, std::max(std::fabs(l[(size_t)i]), std::fabs(r[(size_t)i])));
                L.push_back(l[(size_t)i]); R.push_back(r[(size_t)i]);
            }
        }
        return peak;
    }
    void note(int n, int v) { mpc::MidiEvent e; e.data[0] = 0x90; e.data[1] = (uint8_t)n; e.data[2] = (uint8_t)v; e.size = 3; midi.push_back(e); }
};

static bool sameCables(const std::vector<nabra::Cable>& a, const std::vector<nabra::Cable>& b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (!(a[i].src == b[i].src) || !(a[i].dst == b[i].dst) || a[i].cord != b[i].cord) return false;
        if (a[i].cord == nabra::Cord::Resistor && a[i].resVal != b[i].resVal) return false;
    }
    return true;
}

static void writeWav(const std::string& path, const std::vector<float>& L, const std::vector<float>& R)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t n = (uint32_t)L.size(), data = n * 4, rate = 44100, byteRate = rate * 4;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f); u32(36 + data); std::fwrite("WAVEfmt ", 1, 8, f); u32(16); u16(1); u16(2); u32(rate); u32(byteRate); u16(4); u16(16);
    std::fwrite("data", 1, 4, f); u32(data);
    for (uint32_t i = 0; i < n; ++i)
        for (float v : {L[i], R[i]}) { const int16_t s = (int16_t)std::lround(std::max(-1.0f, std::min(1.0f, v)) * 32767.0f); std::fwrite(&s, 2, 1, f); }
    std::fclose(f);
}

static void waitWorker() { std::this_thread::sleep_for(std::chrono::milliseconds(60)); }

int main()
{
    // ----- choice lists -----
    {
        CHECK(fromTable().size() == 235, "From has %zu choices", fromTable().size());
        CHECK(toTable().size() == 219, "To has %zu choices", toTable().size());
        for (const auto* t : {&fromTable(), &toTable()})
        {
            std::set<std::string> names;
            for (const auto& e : *t) CHECK(names.insert(e.name).second, "duplicate jack name %s", e.name.c_str());
        }
        std::printf("From: %s .. %s; To: %s .. %s\n", fromTable()[1].name.c_str(), fromTable().back().name.c_str(),
                    toTable()[1].name.c_str(), toTable().back().name.c_str());
    }
    // ----- parameters -----
    {
        Run r;
        CHECK(r.p.numParams() == 377, "%d parameters", r.p.numParams());
        CHECK(r.p.numPrograms() == 8, "%d programs", r.p.numPrograms());
        for (int k = 0; k < kNumKnobs; ++k) std::printf("%s%s", k ? ", " : "Volumes: ", r.p.param(kVol0 + k).name.c_str());
        std::printf("\n");
    }
    // ----- programs: slot values -> cables == buildRecipe (round trip) -----
    for (int i = 0; i < 8; ++i)
    {
        Run r;
        r.p.setProgram(i);
        r.render(128);
        const int rec = kPrograms[i].recipe;
        const std::vector<nabra::Cable> want = rec < 0 ? std::vector<nabra::Cable>() : nabra::buildRecipe(nabra::recipes()[(size_t)rec]);
        CHECK(sameCables(r.p.cables(), want), "program %s: cables differ from the recipe", kPrograms[i].name);
    }
    // ----- defaults = Kee Sings -----
    {
        Run r;
        r.render(128);
        CHECK(sameCables(r.p.cables(), nabra::buildRecipe(nabra::recipes()[3])), "default patch is not Kee Sings");
    }
    // ----- N4: a program change keeps the mix, changes the cords -----
    {
        Run r;
        r.p.set(kMaster, 1.2f); r.p.set(kOversample, 1.0f); r.p.set(kVol0 + 5, 0.25f);
        r.p.setProgram(2);
        CHECK(std::fabs(r.p.get(kMaster) - 1.2f) < 1e-4f, "Master %f after a program change", r.p.get(kMaster));
        CHECK(r.p.getInt(kOversample) == 1, "Oversample %d after a program change", r.p.getInt(kOversample));
        CHECK(std::fabs(r.p.get(kVol0 + 5) - 0.25f) < 1e-4f, "Noise2 Vol %f after a program change", r.p.get(kVol0 + 5));
        r.render(128);
        CHECK(sameCables(r.p.cables(), nabra::buildRecipe(nabra::recipes()[1])), "cords of Dust Melody not loaded");
        // the known limit: the same program again resets the mix
        r.p.set(kMaster, 1.2f);
        r.p.setProgram(2);
        std::printf("N4 limit: same program again -> Master %.2f (1.20 kept, 0.80 reset)\n", r.p.get(kMaster));
        // a normal edit after a program change is kept
        r.p.set(kMaster, 0.5f);
        CHECK(std::fabs(r.p.get(kMaster) - 0.5f) < 1e-4f, "Master edit after a program change lost");
    }
    // ----- project reload through the entry point: the host may select the saved program number after the state -----
    {
        Run a;
        a.p.setProgram(4);
        a.p.set(kMaster, 1.1f);
        a.p.set(kSlot0, 7.0f);   // an edit: From 1 no longer as in the program
        std::vector<uint8_t> chunk = a.p.internalSaveState();
        std::vector<nabra::Cable> want;
        a.render(128);
        want = a.p.cables();
        auto load = [&](int programBefore, int programAfter, const char* what, bool expectKept) {
            AEffect* e = VSTPluginMain(nullptr);
            auto* p = static_cast<NabraMPC*>(static_cast<mpc::Plugin*>(e->object));
            if (programBefore >= 0) e->dispatcher(e, effSetProgram, 0, programBefore, nullptr, 0.f);
            e->dispatcher(e, effSetChunk, 0, (VstIntPtr)chunk.size(), chunk.data(), 0.f);
            if (programAfter >= 0) e->dispatcher(e, effSetProgram, 0, programAfter, nullptr, 0.f);
            float l[128], r[128]; float* outs[2] = {l, r};
            mpc::ProcessContext c; c.outputs = outs; c.numOutputs = 2; c.numFrames = 128;
            std::fill(l, l + 128, 0.f); std::fill(r, r + 128, 0.f);
            p->process(c);
            const bool kept = sameCables(p->cables(), want) && std::fabs(p->get(kMaster) - 1.1f) < 1e-4f;
            CHECK(kept == expectKept, "%s: patch %s", what, kept ? "kept" : "replaced");
            std::printf("reload, %s: patch %s, program %d\n", what, kept ? "kept" : "replaced", p->currentProgram());
            e->dispatcher(e, effClose, 0, 0, nullptr, 0.f);
        };
        load(4, -1, "program 4 before the state", true);
        load(0, 4, "program 4 after the state", true);
        load(-1, 2, "another program right after the state", false);
        // after the guard time a re-pick of the same number is a normal selection
        {
            AEffect* e = VSTPluginMain(nullptr);
            auto* p = static_cast<NabraMPC*>(static_cast<mpc::Plugin*>(e->object));
            e->dispatcher(e, effSetChunk, 0, (VstIntPtr)chunk.size(), chunk.data(), 0.f);
            float l[128], r[128]; float* outs[2] = {l, r};
            mpc::ProcessContext c; c.outputs = outs; c.numOutputs = 2; c.numFrames = 128;
            for (int i = 0; i < 400; ++i) p->process(c);   // 1.16 s
            e->dispatcher(e, effSetProgram, 0, 4, nullptr, 0.f);
            p->process(c);
            CHECK(sameCables(p->cables(), nabra::buildRecipe(nabra::recipes()[4])), "re-pick after the guard time did not load the program");
            e->dispatcher(e, effClose, 0, 0, nullptr, 0.f);
        }
    }
    // ----- every program renders finite audio at 2x and 1x, with a note and with transport -----
    for (int os = 0; os < 2; ++os)
        for (int i = 0; i < 8; ++i)
        {
            Run r;
            r.p.set(kOversample, (float)os);
            r.p.setProgram(i);
            r.note(48, 100);
            const float peak = r.render(44100 * 4, true);
            writeWav(std::string("build/test/") + kPrograms[i].name + (os ? " 1x" : " 2x") + ".wav", r.L, r.R);
            std::printf("%s %-14s peak %.3f\n", os ? "1x" : "2x", kPrograms[i].name, peak);
            CHECK(peak <= 1.0f, "peak above 1");
        }
    // ----- switching Oversample while running -----
    {
        Run r;
        r.note(48, 100);
        r.render(4096);
        r.p.set(kOversample, 1.0f); r.render(4096);
        r.p.set(kOversample, 0.0f); r.render(4096);
    }
    // ----- onset: the same note at 2x and 1x (first sample above 1e-4) -----
    {
        int onset[2] = {-1, -1};
        for (int os = 0; os < 2; ++os)
        {
            Run r;
            r.p.set(kOversample, (float)os);
            r.render(512);   // settle
            r.L.clear();
            r.note(60, 127);
            r.render(512);
            for (size_t i = 0; i < r.L.size(); ++i) if (std::fabs(r.L[i]) > 1e-4f) { onset[os] = (int)i; break; }
        }
        std::printf("onset after note-on: 2x %d samples, 1x %d samples\n", onset[0], onset[1]);
        // no latency report and no added delay at 1x: 1x is not later than 2x (2x has the down-sampler)
        Run r;
        CHECK(r.p.info().latencySamples == 0, "reported latency %d (want 0)", r.p.info().latencySamples);
        CHECK(onset[1] >= 0 && onset[1] <= onset[0], "1x onset %d later than 2x onset %d", onset[1], onset[0]);
    }
    // ----- Cap cords follow an Oversample switch -----
    {
        Run r;
        r.p.set(kSlot0 + 2, 4.0f);   // Cord 1 = Cap
        r.render(1024);
        const float at2x = r.p.engine_.conns[0].gain;
        r.p.set(kOversample, 1.0f);
        r.render(1024);
        const float want = std::exp(-1.0f / (0.01f * 44100.0f));
        CHECK(std::fabs(r.p.engine_.conns[0].gain - want) < 1e-7f, "Cap cord after a switch to 1x: %.7f, want %.7f (2x %.7f)",
              r.p.engine_.conns[0].gain, want, at2x);
    }
    // ----- 0.2.0: the CORDS and PATCH pages -----
    auto cellOf = [](const char* name) { for (int c = 0; c < kNumCells; ++c) if (boardName(c) == name) return c; return -1; };
    {
        Run r;
        auto text = [&](int idx) { std::string t; r.p.formatValue(idx, r.p.get(idx), t); return t; };
        auto row = [&](int rr) { return text(kRowNum0 + rr) + "|" + text(kRowFrom0 + rr) + "|" + text(kRowCord0 + rr) + "|" + text(kRowTo0 + rr); };
        auto tile = [&](const char* b) { return r.p.getInt(kTile0 + cellOf(b)); };
        auto tap = [&](int tx, int rows, int rr) {   // press on a row, then the MPC's reset (x = 0, then y = 0)
            const float ph = flist::padHeight(rows), y = 1.0f - (rr * flist::kPitch + 20) / ph;
            r.p.setNormalised(tx, 0.5f); r.p.setNormalised(tx + 1, y); waitWorker();
            r.p.setNormalised(tx, 0.0f); waitWorker();
            r.p.setNormalised(tx + 1, 0.0f); waitWorker();
        };
        auto setInt = [&](int i, int v) { r.p.set(i, (float)v); waitWorker(); };
        auto from = [&](int s) { return fromTable()[(size_t)r.p.getInt(kSlot0 + 3 * s)].name; };
        auto to = [&](int s) { return toTable()[(size_t)r.p.getInt(kSlot0 + 3 * s + 1)].name; };
        waitWorker();
        CHECK(text(kCordsInUse) == "7 cords", "count text '%s'", text(kCordsInUse).c_str());
        CHECK(row(0) == "1|Kee1 KEY|Wire|Sine5 key", "row 1 '%s'", row(0).c_str());
        CHECK(row(6) == "7|Trang1 OBJET A|100k|Sine5 fm", "row 7 '%s'", row(6).c_str());
        CHECK(row(7) == "|||", "row 8 '%s'", row(7).c_str());
        CHECK(r.p.getNormalised(kRowSel0) == 1.0f && r.p.getNormalised(kRowSel0 + 1) == 0.5f && r.p.getNormalised(kRowSel0 + 7) == 0.0f, "row flags");
        // tiles (U30): cord 1 Kee1 -> Sine5; Trang1 and Port1 are sources and destinations (6)
        CHECK(tile("Kee1") == 2 && tile("Sine5") == 3 && tile("Trang1") == 6 && tile("Port1") == 6 && tile("Slope1") == 0,
              "tiles Kee1 %d Sine5 %d Trang1 %d Port1 %d Slope1 %d", tile("Kee1"), tile("Sine5"), tile("Trang1"), tile("Port1"), tile("Slope1"));
        // the roles: with cord 2 (Kee1 -> Trang1) selected, Sine5 is a destination only (5); with cord 4 (Port1 -> Sine5), Kee1 a source only (1)
        setInt(kSel, 1);
        CHECK(tile("Sine5") == 5 && tile("Kee1") == 2 && tile("Trang1") == 3, "roles, cord 2: Sine5 %d Kee1 %d Trang1 %d", tile("Sine5"), tile("Kee1"), tile("Trang1"));
        setInt(kSel, 3);
        CHECK(tile("Kee1") == 1 && tile("Port1") == 2 && tile("Sine5") == 3, "roles, cord 4: Kee1 %d Port1 %d", tile("Kee1"), tile("Port1"));
        setInt(kSel, 0);
        // the jack strip: From = Kee1 outputs, KEY lit; the knobs
        CHECK(r.p.getInt(kJackCount) == (int)jacksByCell(false)[(size_t)cellOf("Kee1")].size() && r.p.getInt(kJackLit) == 1 && text(kJackText0) == "KEY",
              "strip: %d jacks, lit %d, first '%s'", r.p.getInt(kJackCount), r.p.getInt(kJackLit), text(kJackText0).c_str());
        CHECK(r.p.getInt(kFromBoard) == cellOf("Kee1") + 1 && text(kFromJack) == "KEY" && text(kToJack) == "key", "knobs: board %d, jacks '%s' '%s'",
              r.p.getInt(kFromBoard), text(kFromJack).c_str(), text(kToJack).c_str());
        // TO: the boards without inputs dim, the selected ones not (U20, U30)
        setInt(kEnd, 1);
        CHECK(tile("Pow1") == 4 && tile("Duo1") == 4 && tile("Kee1") == 2 && tile("Slope1") == 0, "TO tiles Pow1 %d Duo1 %d Kee1 %d", tile("Pow1"), tile("Duo1"), tile("Kee1"));
        setInt(kBoardTap, cellOf("Pow1") + 1);   // ignored while TO
        CHECK(r.p.getInt(kBoardTap) == 0 && r.p.getInt(kJackCount) == (int)jacksByCell(true)[(size_t)cellOf("Sine5")].size(), "Pow1 tap while TO changed the strip");
        // the jack strip marks the jacks that have a cord: Sine5's inputs while TO (key: cord 1, env A: cord 4, fm: cord 7)
        {
            int used = 0;
            for (int k = 0; k < r.p.getInt(kJackCount); ++k)
                if (r.p.getInt(kJackUsed0 + k)) { ++used; CHECK(text(kJackText0 + k) == "key" || text(kJackText0 + k) == "env A" || text(kJackText0 + k) == "fm", "used To jack '%s'", text(kJackText0 + k).c_str()); }
            CHECK(used == 3, "TO: %d used jacks on Sine5 (want 3)", used);
        }
        // FROM: a tile tap shows Port1's jacks, nothing lit, the cord unchanged (U28); a jack tap sets it, FROM stays
        setInt(kEnd, 0);
        setInt(kBoardTap, cellOf("Port1") + 1);
        CHECK(r.p.getInt(kJackCount) == 2 && r.p.getInt(kJackLit) == 0 && text(kJackText0) == "OUT A" && from(0) == "Kee1 KEY",
              "Port1 tap: %d jacks, lit %d, '%s', From 1 %s", r.p.getInt(kJackCount), r.p.getInt(kJackLit), text(kJackText0).c_str(), from(0).c_str());
        CHECK(tile("Port1") == 10 && tile("Kee1") == 2, "pending outline: Port1 %d (want 10 = both + amber outline), Kee1 %d", tile("Port1"), tile("Kee1"));
        CHECK(r.p.getInt(kJackUsed0) == 1 && r.p.getInt(kJackUsed0 + 1) == 0, "Port1 outputs used: OUT A %d OUT B %d", r.p.getInt(kJackUsed0), r.p.getInt(kJackUsed0 + 1));
        setInt(kJackSel, 2);
        CHECK(from(0) == "Port1 OUT B" && r.p.getInt(kEnd) == 0, "jack tap: From 1 %s, end %d (want FROM to stay)", from(0).c_str(), r.p.getInt(kEnd));
        CHECK(r.p.getInt(kJackLit) == 2 && r.p.getInt(kJackSel) == 0 && text(kJackText0 + 1) == "OUT B", "after the From pick the strip shows Port1: lit %d", r.p.getInt(kJackLit));
        CHECK(r.p.getInt(kJackUsed0 + 1) == 1, "OUT B used after the pick: %d", r.p.getInt(kJackUsed0 + 1));
        r.render(128);
        CHECK(r.p.cables()[0].src.cell == cellOf("Port1"), "patch did not follow the jack tap");
        CHECK(tile("Port1") == 2, "Port1 after the pick: %d (want 2, no outline)", tile("Port1"));
        // a tap on the lit From jack changes nothing: only FROM and TO switch the end
        {
            const int lit = r.p.getInt(kJackLit);
            setInt(kJackSel, lit);
            CHECK(lit == 2 && from(0) == "Port1 OUT B" && r.p.getInt(kEnd) == 0, "lit jack tap: lit %d, From 1 %s, end %d", lit, from(0).c_str(), r.p.getInt(kEnd));
        }
        // knobs (U29): From Board -> Slope3 keeps jack 2; Off; To Jack clamps; Cord
        setInt(kFromBoard, cellOf("Slope3") + 1);
        CHECK(from(0) == "Slope3 ANGLE A", "From Board knob -> %s", from(0).c_str());
        setInt(kFromBoard, 0);
        CHECK(r.p.getInt(kSlot0) == 0 && row(0) == "1|Off|Wire|Sine5 key", "From Board Off: row '%s'", row(0).c_str());
        setInt(kToJack, 8);
        CHECK(to(0) == toTable()[(size_t)jacksByCell(true)[(size_t)cellOf("Sine5")].back()].name, "To Jack clamp -> %s", to(0).c_str());
        setInt(kCordEdit, 4);
        CHECK(r.p.getInt(kSlot0 + 2) == 4 && text(kRowCord0) == "Cap", "Cord knob");
        // ADD (U10)
        setInt(kAction, 1);
        CHECK(r.p.getInt(kCordsInUse) == 8 && r.p.getInt(kSel) == 7 && r.p.getInt(kEnd) == 0 && r.p.getInt(kAction) == 0, "ADD: count %d sel %d end %d",
              r.p.getInt(kCordsInUse), r.p.getInt(kSel), r.p.getInt(kEnd));
        CHECK(r.p.scroll_ == 3, "ADD did not scroll to cord 8 (scroll %d)", r.p.scroll_);
        CHECK(row(4) == "8|Off|Wire|Off", "ADD row '%s'", row(4).c_str());
        CHECK(tile("Port1") == 6 && tile("Kee1") == 1, "ADD: no tile lit as selected: Port1 %d Kee1 %d", tile("Port1"), tile("Kee1"));
        // the unfinished cord survives a reload (U35)
        {
            std::vector<uint8_t> chunk = r.p.internalSaveState();
            Run b;
            b.p.internalLoadState(chunk.data(), chunk.size());
            b.p.reset();
            b.render(128); waitWorker();
            CHECK(b.p.getInt(kCordsInUse) == 8 && b.p.getInt(kSlot0 + 21) == 0, "reload: count %d", b.p.getInt(kCordsInUse));
        }
        // DELETE (U9, U31): delete cord 3 of the 8: cords 4-8 move up, cord 3 (was 4) selected
        const std::string was4 = from(3) + ">" + to(3);
        setInt(kSel, 2);
        setInt(kAction, 2);
        CHECK(r.p.getInt(kCordsInUse) == 7 && r.p.getInt(kSel) == 2 && from(2) + ">" + to(2) == was4 && r.p.getInt(kSlot0 + 21) == 0,
              "DELETE: count %d sel %d cord 3 %s", r.p.getInt(kCordsInUse), r.p.getInt(kSel), (from(2) + ">" + to(2)).c_str());
        // the last cord deleted -> the new last one selected
        setInt(kSel, 6);
        setInt(kAction, 2);
        CHECK(r.p.getInt(kCordsInUse) == 6 && r.p.getInt(kSel) == 5, "DELETE last: count %d sel %d", r.p.getInt(kCordsInUse), r.p.getInt(kSel));
        // PATCH: a tap on row 6 selects cord 6 and scrolls CORDS to it (U36)
        setInt(kSel, 0);
        r.p.scroll_ = 0; waitWorker();
        tap(kPatchTX, kListRows, 5);
        CHECK(r.p.getInt(kSel) == 5 && r.p.scroll_ == 1, "PATCH tap: sel %d scroll %d", r.p.getInt(kSel), r.p.scroll_);
        // CORDS: a tap on row 1 (shared scroll 1) selects cord 2
        tap(kCordsTX, kCordsRows, 0);
        CHECK(r.p.getInt(kSel) == 1, "CORDS tap: sel %d", r.p.getInt(kSel));
        // the scroll knob rests at 0.5
        r.p.setNormalised(kScrollKnob, 0.4f); waitWorker();
        CHECK(r.p.scroll_ == 0 && r.p.getNormalised(kScrollKnob) == 0.5f, "scroll knob: scroll %d", r.p.scroll_);
        // all deleted (U33): dark tiles, no jacks, the knobs and taps do nothing, ADD works
        for (int i = 0; i < 10; ++i) setInt(kAction, 2);
        CHECK(r.p.getInt(kCordsInUse) == 0 && text(kCordsInUse) == "0 cords" && r.p.getInt(kJackCount) == 0 && tile("Port1") == 0 && row(0) == "|||",
              "empty: count %d jacks %d", r.p.getInt(kCordsInUse), r.p.getInt(kJackCount));
        setInt(kFromBoard, 5);
        setInt(kBoardTap, 3);
        CHECK(r.p.getInt(kFromBoard) == 0 && r.p.getInt(kJackCount) == 0 && r.p.getInt(kSlot0) == 0, "empty: knob or tap acted");
        setInt(kAction, 1);
        CHECK(r.p.getInt(kCordsInUse) == 1 && row(0) == "1|Off|Wire|Off", "ADD on empty: '%s'", row(0).c_str());
        // a program sets the count and the selection
        r.p.setProgram(4); waitWorker();
        CHECK(r.p.getInt(kCordsInUse) == 8 && r.p.getInt(kSel) == 0 && text(kCordsInUse) == "8 cords", "program 5: count %d", r.p.getInt(kCordsInUse));
    }
    // ----- a 0.1.0 project (NbP1, gaps) is packed on load, and the sound does not change (U19) -----
    {
        // Kee Sings with Off slots before cords 1, 4 and 7 (as a 0.1.0 user could leave it)
        const std::vector<float> kee = slotValues(3);
        Run gap;
        int dst = 0;
        std::vector<float> v(3 * kNumSlots, 0.0f);
        for (int s = 0; s < 7; ++s) { if (s == 0 || s == 3 || s == 6) ++dst; for (int k = 0; k < 3; ++k) v[(size_t)(3 * dst + k)] = kee[(size_t)(3 * s + k)]; ++dst; }
        for (int i = 0; i < 3 * kNumSlots; ++i) gap.p.set(kSlot0 + i, v[(size_t)i]);
        std::vector<uint8_t> chunk = gap.p.internalSaveState();
        // make it a 0.1.0 state: the extra state tag NbP1 (the count parameter is then whatever the instance has)
        bool tagged = false;
        for (size_t i = 0; i + 4 <= chunk.size(); ++i) if (std::memcmp(chunk.data() + i, "NbP2", 4) == 0) { chunk[i + 3] = '1'; tagged = true; }
        CHECK(tagged, "no NbP2 tag in the state");
        Run old;
        old.p.internalLoadState(chunk.data(), chunk.size());
        old.p.reset();   // the framework calls it on the audio thread after a load (internalProcess)
        old.render(128); waitWorker();   // reset() on the audio thread, then the worker packs
        bool packed = old.p.getInt(kCordsInUse) == 7;
        for (int i = 0; i < 3 * 7; ++i) if (old.p.getInt(kSlot0 + i) != (int)kee[(size_t)i]) packed = false;
        for (int i = 3 * 7; i < 3 * kNumSlots; ++i) if (old.p.getInt(kSlot0 + i) != 0) packed = false;
        CHECK(packed, "0.1.0 state not packed: count %d", old.p.getInt(kCordsInUse));
        // the same note through the gapped and the packed patch
        Run a, b;
        for (int i = 0; i < 3 * kNumSlots; ++i) a.p.set(kSlot0 + i, v[(size_t)i]);
        a.note(48, 100); b.note(48, 100);
        a.render(44100 * 2); b.render(44100 * 2);
        float diff = 0;
        for (size_t i = 0; i < a.L.size(); ++i) diff = std::max(diff, std::max(std::fabs(a.L[i] - b.L[i]), std::fabs(a.R[i] - b.R[i])));
        std::printf("gapped vs packed Kee Sings, 2 s: max difference %g\n", diff);
        CHECK(diff == 0.0f, "packing changed the sound (max difference %g)", diff);
    }
    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures ? 1 : 0;
}
