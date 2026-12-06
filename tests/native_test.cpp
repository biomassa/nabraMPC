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
        CHECK(r.p.numParams() == 202, "%d parameters", r.p.numParams());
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
        std::printf("onset after note-on: 2x %d samples, 1x %d samples (reported latency %d)\n", onset[0], onset[1], nabrampc::upstreamLatencySamples());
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
    // ----- the panel -----
    {
        Run r;
        std::string s;
        auto tap = [&](int tx, int row) {   // press on a row, then the MPC's reset (x = 0, then y = 0)
            const float ph = flist::padHeight(kRows), y = 1.0f - (row * flist::kPitch + 20) / ph;
            r.p.setNormalised(tx, 0.5f); r.p.setNormalised(tx + 1, y); waitWorker();
            r.p.setNormalised(tx, 0.0f); waitWorker();
            r.p.setNormalised(tx + 1, 0.0f); waitWorker();
        };
        auto rowText = [&](int idx) { std::string t; r.p.formatValue(idx, 0, t); return t; };
        auto amberRows = [&](int sel0) { std::string a; for (int i = 0; i < kRows; ++i) if (r.p.getNormalised(sel0 + i) > 0.5f) a += std::to_string(i) + " "; return a; };

        // closed panel: a Boards knob turn goes back to 0.5 and scrolls nothing (N10)
        waitWorker();
        r.p.setNormalised(kBoardsKnob, 0.6f); waitWorker();
        CHECK(r.p.getNormalised(kBoardsKnob) == 0.5f, "closed panel: Boards knob not back at 0.5");
        CHECK(rowText(kBoardsKnob).empty(), "closed panel: Boards knob text '%s'", rowText(kBoardsKnob).c_str());

        // From 1 (Kee1 KEY): Kee1 picked and amber, KEY amber (N8)
        r.p.set(kPick, 1.0f); waitWorker();
        CHECK(rowText(kTitle) == "FROM 1", "title '%s'", rowText(kTitle).c_str());
        CHECK(rowText(kBdRow0) == "Off" && rowText(kBdRow0 + 1) == "Kee1", "Boards rows '%s', '%s'", rowText(kBdRow0).c_str(), rowText(kBdRow0 + 1).c_str());
        CHECK(amberRows(kBdSel0) == "1 ", "amber Boards rows: %s", amberRows(kBdSel0).c_str());
        CHECK(rowText(kJkRow0) == "KEY" && amberRows(kJkSel0) == "0 ", "Jacks row 0 '%s', amber %s", rowText(kJkRow0).c_str(), amberRows(kJkSel0).c_str());
        CHECK(rowText(kBoardsKnob) == "1 / 57", "Boards knob text '%s'", rowText(kBoardsKnob).c_str());
        // a tap on Jacks row 2 sets that jack and closes
        tap(kJkTX, 2);
        CHECK(r.p.getInt(kPick) == 0, "panel still open after a jack tap");
        CHECK(fromTable()[(size_t)r.p.getInt(kSlot0)].name == "Kee1 TRIG", "From 1 after the tap: %s", fromTable()[(size_t)r.p.getInt(kSlot0)].name.c_str());
        std::printf("after a tap on Jacks row 3: From 1 = %s\n", fromTable()[(size_t)r.p.getInt(kSlot0)].name.c_str());
        r.render(128);
        CHECK(r.p.cables()[0].src.cell == fromTable()[(size_t)r.p.getInt(kSlot0)].cell, "patch did not follow the jack tap");
        CHECK(rowText(kTitle).empty() && amberRows(kBdSel0).empty(), "closed panel still shows title '%s' / amber rows", rowText(kTitle).c_str());

        // reopen the same control: opens again
        r.p.set(kPick, 1.0f); waitWorker();
        CHECK(rowText(kTitle) == "FROM 1", "reopen: title '%s'", rowText(kTitle).c_str());
        // a Boards knob turn while open scrolls one row
        r.p.setNormalised(kBoardsKnob, 0.6f); waitWorker();
        CHECK(rowText(kBoardsKnob) == "2 / 57" && r.p.getNormalised(kBoardsKnob) == 0.5f, "open panel: Boards knob '%s'", rowText(kBoardsKnob).c_str());
        r.p.setNormalised(kBoardsKnob, 0.4f); waitWorker();
        // tap Off: From 1 = Off, closed
        tap(kBdTX, 0);
        CHECK(r.p.getInt(kSlot0) == 0 && r.p.getInt(kPick) == 0, "Off tap: From 1 = %d, Pick = %d", r.p.getInt(kSlot0), r.p.getInt(kPick));
        // X (Pick = 0) closes without a change
        r.p.set(kPick, 1.0f); waitWorker();
        r.p.set(kPick, 0.0f); waitWorker();
        CHECK(r.p.getInt(kSlot0) == 0, "X changed From 1");

        // To 1: the boards without inputs are not in the list (P20); a tap on a board, then a jack
        r.p.set(kPick, 2.0f); waitWorker();
        CHECK(rowText(kTitle) == "TO 1", "title '%s'", rowText(kTitle).c_str());
        CHECK(rowText(kBoardsKnob).find("/ 50") != std::string::npos, "To boards count: %s", rowText(kBoardsKnob).c_str());
        r.p.setNormalised(kBoardsKnob, 0.4f);   // (scroll up to the top in steps)
        for (int i = 0; i < 60; ++i) { r.p.setNormalised(kBoardsKnob, 0.4f); waitWorker(); if (rowText(kBoardsKnob).rfind("1 /", 0) == 0) break; }
        CHECK(rowText(kBdRow0) == "Off" && rowText(kBdRow0 + 1) == "Slope1", "To boards start '%s', '%s'", rowText(kBdRow0).c_str(), rowText(kBdRow0 + 1).c_str());
        bool noInputs = false;
        for (const auto& e : toTable()) for (const char* b : {"Pow", "Kee", "Duo", "Wheel", "Tick"}) if (e.name.rfind(b, 0) == 0) noInputs = true;
        CHECK(!noInputs, "To list has a board without inputs");
        tap(kBdTX, 1);   // Slope1
        CHECK(rowText(kJkRow0) == "vert" && r.p.getInt(kPick) == 2, "Slope1 jacks: '%s'", rowText(kJkRow0).c_str());
        tap(kJkTX, 2);   // invert
        CHECK(toTable()[(size_t)r.p.getInt(kSlot0 + 1)].name == "Slope1 invert" && r.p.getInt(kPick) == 0,
              "To 1 after the tap: %s", toTable()[(size_t)r.p.getInt(kSlot0 + 1)].name.c_str());
    }
    std::printf(failures ? "%d FAILURES\n" : "all checks passed\n", failures);
    return failures ? 1 : 0;
}
