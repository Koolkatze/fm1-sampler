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
    const auto length = s.status().loopSamples;
    app.tick(100);
    SamplerUI ui(app); ui.setSize(860, 400, 0, 0);
    for (bool light : {true, false}) {
        theme::apply(light);
        ui.frame(100);
        bool read = false, tap = false;
        float x = 0, y = 0;
        for (const auto& op : ui.ops()) if (op.type == UiOp::TEXT) {
            tap |= op.text == "TAP TEMPO";
            if (op.text == "READ TEMPO") { read = true; x = op.f[0]; y = op.f[1] - op.f[2] * .36f; }
        }
        CHECK(read && tap, light ? "Light theme displays both tempo buttons" : "Dark theme displays both tempo buttons");
        if (light && read) { ui.touch(0, x, y, 101); ui.touch(2, x, y, 101); }
    }
    pump(1);
    CHECK(std::fabs(app.correctedTempoBpm()-96) < .01f && s.status().metroBpm == 96 && app.tempoFlexBpm() == 137 && s.status().loopSamples == length, "read affects only grid, preserves recording and Flex");
    CHECK(app.gridBars(2.5) == 1, "96 BPM, 4/4, one measure");
    app.setCorrectTempoBpm(192); CHECK(app.gridBars(2.5) == 2, "double corrected BPM doubles number of measures");
    app.knobs(SamplerApp::P_METRO_SETTINGS)[0].set(2.f/63.f);
    CHECK(app.gridBars(2.5) == 3 && app.gridBeats() == 3, "3/4 creates three measures including partial tail");
    app.setCorrectTempoBpm(120); app.setTempoFlexBpm(180); app.setPitchedTempo(.8);
    s.setSequencerBeats(64); s.seek(0); pump(100);
    CHECK(s.status().metroBpm == 120 && s.status().seqStep >= 7 && s.status().seqStep <= 8, "one second at 120 BPM advances 8 steps, ignores tape effects");
    s.clipRecord(0, true); pump(100); s.clipRecord(0, false); pump(1);
    CHECK(app.correctedTempoBpm() == 120 && app.tempoFlexBpm() == 180 && s.status().metroBpm == 120, "overdub does not change tempos");
    app.setReadTempoTrack(0); CHECK(app.readTempo() && std::fabs(app.correctedTempoBpm()-96)<.01f, "overdub shares the original loop tempo");
    s.captureScene(0); pump(1); s.launchScene(0); pump(250);
    CHECK(app.correctedTempoBpm() == 96 && app.tempoFlexBpm() == 180, "scene changes do not change tempo controls");
    CHECK(std::fabs(s.status().recordedBpm - 96) < .01f, "scene captures original tempo, never Flex");
    app.setCorrectTempoBpm(125);
    CHECK(app.readTempo() && std::fabs(app.correctedTempoBpm()-96) < .01f, "READ TEMPO works after scene launch");
    return fails ? 1 : 0;
}
