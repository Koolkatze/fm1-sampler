#include <Session.h>
#include <SamplerApp.h>
#include <SamplerUI.h>
#include <Theme.h>
#include <cmath>
#include <cstdio>
#include <array>
#include <algorithm>
#include <vector>

static int failures = 0;
#define CHECK(v,msg) do { if(!(v)) {++failures; std::printf("FAIL: %s\n",msg);} else std::printf("OK: %s\n",msg); } while(0)
int main() {
    constexpr int sr = 48000;
    Session s(sr);
    s.setDataDir("/tmp/fm1-record-clock-test");
    SamplerApp app(s, [](const uint8_t*,size_t){});
    std::array<float, 1024> in{},out{};
    in.fill(.2f);
    uint32_t now = 100;
    auto pump = [&](int frames) {
        while(frames > 0) {
            int n=std::min(frames,512);
            s.process(out.data(),in.data(),n);
            frames-=n;
        }
    };
    auto tick = [&] { app.tick(now+=20); };
    auto gridMatches = [&] {
        auto st = s.status();
        double beat = st.gridOriginBeat + st.pos * st.metroBpm / (60.*sr*st.gridRate);
        double diff = std::remainder(beat - st.metroPhase, (double)st.metroBeats);
        return std::fabs(diff) < 0.0001;
    };
    s.setLoopSource(0);
    app.setCorrectTempoBpm(120);
    app.knobs(SamplerApp::P_METRO_SETTINGS)[0].set(2.f/63.f); // 3/4
    app.selectMetronome(); app.gotoPage(SamplerApp::P_METRO_CORRECT);
    app.setReadTempoTrack(15);
    const uint8_t k3[]={0xb0,20,65}; app.onMidi(k3,3);
    CHECK(app.readTempoTrack()==SamplerApp::kAutoTempoTrack && !app.autoReadArmed(),
          "K3 reaches AUTO without arming or reading automatically");
    app.readTempo(); pump(1); tick();
    CHECK(app.autoReadArmed() && s.status().autoReadArmed, "READ TEMPO arms one-shot AUTO");
    for(bool light:{true,false}) {
        theme::apply(light); SamplerUI ui(app); ui.setSize(860,400,0,0); ui.frame(now);
        bool autoOn=false; for(const auto& op:ui.ops()) if(op.type==UiOp::TEXT && op.text=="AUTO ON") autoOn=true;
        CHECK(autoOn, light?"light UI armed label":"dark UI armed label");
    }
    app.selectTrack(4);
    // MIDI button held >650 ms toggles the mode without firing short REC.
    const uint8_t down[]={0x91,(uint8_t)SamplerApp::REC,100}, up[]={0x81,(uint8_t)SamplerApp::REC,0};
    app.onMidi(down,3); app.tick(now+=700); app.onMidi(up,3); pump(1); tick();
    CHECK(app.countInEnabled() && s.status().metroMode==1 && !s.status().recordPending,
          "long REC selects count-in and wakes REC click, no inadvertent recording");
    app.loopRecord(); pump(1); tick();
    CHECK(s.status().recordCountIn && !s.status().playing && !s.status().freeRecording,
          "count-in is click-only while STOP");
    app.loopRecord(); pump(1); tick();
    CHECK(!s.status().recordPending && app.autoReadArmed(), "cancelled count-in does not consume AUTO");
    app.loopRecord(); pump(71999);
    CHECK(s.status().recordCountIn && !s.status().freeRecording,
          "3/4 at 120 BPM counts exactly 71999 samples before beat one");
    pump(1);
    CHECK(!s.status().recordCountIn && s.status().freeRecording && s.status().pos==0.,
          "recording begins at sample 72000, exactly after one measure");
    pump(86400); // 1.8 s, one 3/4 bar => 100 BPM
    CHECK(gridMatches() && std::fabs(s.status().freeSeconds-1.8f)<.0001f,"recording waveform and click share the sample clock");
    app.loopRecord(); pump(1); tick();
    CHECK(s.status().track_has_clip[4] && !app.autoReadArmed() && !s.status().autoReadArmed &&
          std::fabs(app.correctedTempoBpm()-100.f)<.001f, "first valid take uses measured 100 BPM once");
    const auto serial = s.status().autoReadSerial;
    app.setCorrectTempoBpm(120); app.setTempoFlexBpm(150); s.setLoopSpeed(1.f); pump(1);
    s.seek(0); pump(9600); // 0.2 sec: beat .4 in a three-beat measure
    app.selectTrack(5); app.loopRecord(); pump(1);
    const auto pending=s.status();
    CHECK(pending.recordPending && !pending.recordCountIn && pending.playing && !pending.track_clip_rec[5],
          "PLAY schedules overdub, never produces count-in");
    CHECK(gridMatches(), "grid remains aligned with click after independent Tempo Flex change");
    const int until=(int)std::lround(pending.recordBeatsRemaining*sr/2.*pending.gridRate/pending.transportRate);
    pump(until-1);
    CHECK(s.status().recordPending && !s.status().track_clip_rec[5], "playing overdub waits until the next first beat");
    pump(1);
    CHECK(s.status().track_clip_rec[5] && !s.status().recordPending && s.status().metroPhase<.0001,
          "overdub starts precisely on downbeat, not mid-bar");
    pump(24000); app.loopRecord(); pump(1); tick();
    CHECK(s.status().track_has_clip[5] && s.status().autoReadSerial==serial &&
          app.correctedTempoBpm()==120 && app.tempoFlexBpm()==150, "next overdub cannot change either tempo");
    // REC PLAY is preserved when arming the count-in.
    app.knobs(SamplerApp::P_METRO_SETTINGS)[3].set(0);
    app.toggleRecordCountIn(); app.toggleRecordCountIn(); pump(1); tick();
    CHECK(s.status().metroMode==0 && app.countInEnabled(), "PLAY/REC mode is preserved");
    // STOP, count-in for existing tracks, and cancellation via transport STOP.
    app.transportSet(false); pump(sr); tick();
    app.selectTrack(6); app.loopRecord(); pump(100); tick();
    CHECK(s.status().recordCountIn && !s.status().track_clip_rec[6], "existing loop also counts in from STOP");
    app.transportSet(false); pump(1); tick();
    CHECK(!s.status().recordPending && !s.status().playing, "STOP cancels count-in");
    // Touch long press triggers the same mode; no second action on release.
    SamplerUI ui(app); ui.setSize(860,400,0,0); ui.frame(now);
    app.recordButton(true, now); app.updateRecordHold(now+700); app.recordButton(false,now+700);
    CHECK(!app.countInEnabled(), "long press toggles mode off without starting a take");
    app.knobs(SamplerApp::P_METRO_SETTINGS)[3].set(1.f); // OFF MON
    app.toggleRecordCountIn(); pump(1); tick();
    CHECK(s.status().metroMode==4 && app.countInEnabled(), "OFF MON wakes into REC MON, retaining private monitor routing");
    app.toggleRecordCountIn(); pump(1);
    app.recordButton(true, now+20); app.updateRecordHold(now+10);
    CHECK(!app.countInEnabled(), "older UI timestamp does not trigger a phantom long press");
    app.cancelRecordHold();
    return failures?1:0;
}
