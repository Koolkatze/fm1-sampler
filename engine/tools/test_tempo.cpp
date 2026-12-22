#include <Session.h>
#include <SamplerApp.h>
#include <SamplerUI.h>
#include <Theme.h>
#include <cmath>
#include <cstdio>
#include <array>
#include <filesystem>
static int fails = 0;
#define CHECK(v, msg) do { if (!(v)) { ++fails; std::printf("FAIL: %s\n", msg); } else std::printf("OK: %s\n", msg); } while (0)
int main() {
    constexpr int sr = 48000;
    Session s(sr);
    s.setDataDir("/tmp/fm1-tempo-test");
    SamplerApp app(s, [](const uint8_t*, size_t){});
    std::array<float, 480 * 2> in{}, out{}; in.fill(.2f);
    auto pump = [&](int n) { for (int i = 0; i < n; ++i) s.process(out.data(), in.data(), 480); };
    app.setCorrectTempoBpm(96); app.setTempoFlexBpm(137); app.setPitchedTempo(1);
    pump(1);
    s.setLoopSource(0); s.freeRecord(15, true); pump(250); // 2.5 seconds = 96 BPM in 4/4
    s.freeRecord(15, false); pump(1);
    CHECK(s.status().track_has_clip[15] && std::fabs(s.status().recordedBpm - 96) < .01f, "recorded track has source BPM 96");
    CHECK(app.correctedTempoBpm() == 96 && app.tempoFlexBpm() == 137 && s.status().metroBpm == 96, "recording leaves both tempos unchanged");
    app.setCorrectTempoBpm(110); pump(1);
    app.setReadTempoTrack(14); CHECK(!app.readTempo() && app.correctedTempoBpm() == 110, "empty track cannot change tempo");
    app.selectMetronome(); app.gotoPage(SamplerApp::P_METRO_CORRECT);
    const uint8_t k3[] = {0xb0, 20, 65}; app.onMidi(k3, sizeof k3);
    CHECK(app.readTempoTrack() == 15 && app.correctedTempoBpm() == 110, "K3 selects track without reading");
    const auto length = s.status().recordingFrames[15];
    app.tick(100);
    SamplerUI ui(app); ui.setSize(860, 400, 0, 0);
    for (bool light : {true, false}) {
        theme::apply(light);
        ui.frame(100);
        bool read = false, tap = false, flex = false;
        float x = 0, y = 0;
        for (const auto& op : ui.ops()) if (op.type == UiOp::TEXT) {
            tap |= op.text == "TAP TEMPO";
            flex |= op.text == "FLEX DECIMALS";
            if (op.text == "READ TEMPO") { read = true; x = op.f[0]; y = op.f[1] - op.f[2] * .36f; }
        }
        CHECK(read && tap && flex, light ? "Light theme displays both tempo buttons and Flex fine adjustment" : "Dark theme displays both tempo buttons and Flex fine adjustment");
        if (light && read) { ui.touch(0, x, y, 101); ui.touch(2, x, y, 101); }
    }
    pump(1);
    CHECK(std::fabs(app.correctedTempoBpm()-96) < .01f && s.status().metroBpm == 96 && app.tempoFlexBpm() == 137 && s.status().recordingFrames[15] == length && s.status().loopBars == 1, "read snaps loop end, preserves source recording and Flex");
    CHECK(app.gridBars(2.5) == 1, "96 BPM, 4/4, one measure");
    app.setCorrectTempoBpm(192); CHECK(app.gridBars(2.5) == 2, "double corrected BPM doubles number of measures");
    app.knobs(SamplerApp::P_METRO_SETTINGS)[0].set(2.f/63.f);
    CHECK(app.gridBars(2.5) == 3 && app.gridBeats() == 3, "3/4 creates three measures including partial tail");
    app.setCorrectTempoBpm(120); app.setTempoFlexBpm(180); app.setPitchedTempo(.8);
    s.setSequencerBeats(64); s.seek(0); pump(100);
    CHECK(s.status().metroBpm == 120 && s.status().seqStep >= 11 && s.status().seqStep <= 12, "one second advances sequencer with physical tape travel while Correct BPM stays 120");
    s.clipRecord(0, true); pump(100); s.clipRecord(0, false); pump(1);
    CHECK(app.correctedTempoBpm() == 120 && app.tempoFlexBpm() == 180 && s.status().metroBpm == 120, "overdub does not change tempos");
    app.setReadTempoTrack(0); CHECK(app.readTempo() && std::fabs(app.correctedTempoBpm()-96)<.01f, "overdub shares the original loop tempo");
    s.captureScene(0); pump(1); s.launchScene(0); pump(250);
    CHECK(app.correctedTempoBpm() == 96 && app.tempoFlexBpm() == 180, "scene changes do not change tempo controls");
    CHECK(std::fabs(s.status().recordedBpm - 96) < .01f, "scene captures original tempo, never Flex");
    app.setCorrectTempoBpm(125);
    CHECK(app.readTempo() && std::fabs(app.correctedTempoBpm()-96) < .01f, "READ TEMPO works after scene launch");
    {
        Session exact(sr); exact.setDataDir("/tmp/fm1-flex-decimal-test");
        SamplerApp a(exact, [](const uint8_t*, size_t){});
        auto process = [&](int n) {
            for (int i = 0; i < n; ++i) exact.process(out.data(), in.data(), 480);
        };
        a.setCorrectTempoBpm(147.83f); a.setTempoFlexBpm(147.82f);
        a.selectMetronome(); a.gotoPage(SamplerApp::P_METRO_CORRECT);
        const uint8_t k2[] = {0xb0, 19, 65}; a.onMidi(k2, sizeof k2);
        CHECK(std::fabs(a.tempoFlexBpm() - 147.83f) < .001f &&
              std::fabs(a.correctedTempoBpm() - 147.83f) < .001f, "physical K2 adjusts only Flex by 0.01 BPM");
        CHECK(a.knobs(SamplerApp::P_TEMPO)[0].value == "147.83 BPM" &&
              a.knobs(SamplerApp::P_METRO_TEMPO)[0].value == "147.83 BPM",
              "both Tempo Flex pages display two decimal places");
        auto coarse = [&] { return a.knobs(SamplerApp::P_TEMPO)[0]; };
        auto fine = [&] { return a.knobs(SamplerApp::P_METRO_CORRECT)[1]; };
        coarse().step(1);
        CHECK(std::fabs(a.tempoFlexBpm() - 148.83f) < .001f, "coarse Flex preserves hundredths");
        fine().set(99.f/99.f); fine().step(1);
        CHECK(std::fabs(a.tempoFlexBpm() - 149.f) < .001f, "Flex hundredths carry to next whole BPM");
        fine().step(-1);
        CHECK(std::fabs(a.tempoFlexBpm() - 148.99f) < .001f, "Flex hundredths borrow from whole BPM");
        a.setTempoFlexBpm(30.f); fine().step(-1);
        CHECK(a.tempoFlexBpm() == 30.f, "Flex fine control observes minimum");
        a.setTempoFlexBpm(300.f); fine().step(1);
        CHECK(a.tempoFlexBpm() == 300.f, "Flex fine control observes maximum");
        a.setTempoFlexBpm(147.f); fine().set(83.f/99.f); process(1);
        CHECK(std::fabs(exact.status().bpm - 147.83f) < .001f &&
              std::fabs(exact.status().metroBpm - 147.83f) < .001f, "decimal Flex reaches engine without moving metronome");
        exact.setLoopSource(0); exact.freeRecord(0, true); process(162);
        exact.freeRecord(0, false); process(1);
        const auto st = exact.status();
        CHECK(st.track_has_clip[0] && std::fabs(st.recordedBpm - 147.83f) < .001f &&
              std::fabs(st.transportRate - 1.) < 1e-8 && !st.flexProcessing,
              "matching recorded decimal BPM yields unity rate without stretch");
        a.setTempoFlexBpm(147.82f); process(1);
        CHECK(std::fabs(exact.status().metroBpm - 147.83f) < .001f &&
              exact.status().loopSamples == st.loopSamples &&
              exact.status().transportRate < 1., "one hundredth affects only playback rate, not clock or original audio length");
        // Draw the real phone page and activate the increment half of the
        // fine touch control. Its neighbor TAP and READ must remain independent.
        a.tick(100); SamplerUI phone(a); phone.setSize(860, 400, 0, 0);
        phone.frame(100);
        bool clicked = false;
        for (const auto& op : phone.ops()) {
            if (op.type == UiOp::TEXT && op.text == "FLEX DECIMALS") {
                phone.touch(0, op.f[0] + 8, op.f[1], 101);
                phone.touch(2, op.f[0] + 8, op.f[1], 101);
                clicked = true; break;
            }
        }
        CHECK(clicked && std::fabs(a.tempoFlexBpm() - 147.83f) < .001f &&
              std::fabs(a.correctedTempoBpm() - 147.83f) < .001f, "touch Flex fine adjustment is independent of TAP and READ");
        a.gotoPage(SamplerApp::P_METRO_TEMPO);
        phone.frame(102);
        clicked = false;
        for (const auto& op : phone.ops()) {
            if (op.type == UiOp::TEXT && op.text == "+" &&
                op.f[0] > 460 && op.f[0] < 550 && op.f[1] > 205 && op.f[1] < 235) {
                phone.touch(0, op.f[0], op.f[1], 103);
                phone.touch(2, op.f[0], op.f[1], 103);
                clicked = true; break;
            }
        }
        CHECK(clicked && std::fabs(a.tempoFlexBpm() - 147.84f) < .001f &&
              std::fabs(a.correctedTempoBpm() - 147.83f) < .001f, "Tempo Flex dial supports direct fine touch adjustment");
        a.selectTrack(0); a.tick(110); phone.setEditor(true);
        for (bool light : {true,false}) {
            theme::apply(light); phone.frame(111);
            float x=0,y=0;
            for (const auto& op : phone.ops()) if(op.type==UiOp::TEXT && op.text=="RECORDING" && op.f[0]>300) {x=op.f[0];y=op.f[1];}
            if(x>0) {phone.touch(0,x,y,112);phone.touch(2,x,y,112);phone.frame(113);}
            bool apply=false,start=false,end=false;
            for(const auto& op:phone.ops()) if(op.type==UiOp::TEXT) {
                apply |= op.text=="APPLY TRIM";
                start |= op.text.find("START ")==0;
                end |= op.text.find("END ")==0;
            }
            CHECK(x>0 && apply && start && end,light?"Light recording editor exposes trim":"Dark recording editor exposes trim");
        }
    }
    return fails ? 1 : 0;
}
