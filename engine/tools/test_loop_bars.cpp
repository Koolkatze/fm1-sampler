#include "Session.h"
#include "Wav.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <chrono>
#include <vector>

static int failures = 0;
#define CHECK(v,msg) do { if(!(v)) {++failures; std::printf("FAIL: %s\n",msg);} else std::printf("OK: %s\n",msg); } while(0)
static constexpr int sr = 48000;
struct Fixture {
    Session s{sr};
    std::array<float, 1024> in{}, out{};
    std::string folder;
    float lastOut = 0;
    explicit Fixture(const std::string& name, float bpm=120, int meter=4)
        : folder("/tmp/fm1-loop-bars-test/" + name) {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        s.setDataDir(folder);
        s.setSampleDir(folder);
        s.setLoopSource(0);
        s.setCorrectBpm(bpm);
        s.setMetronome(meter, 0, 0, 2);
    }
    void pump(int frames, float v=0) {
        in.fill(v);
        while(frames > 0) {
            const int n=std::min(frames,512);
            s.process(out.data(),in.data(),n);
            lastOut=out[(size_t)2*(n-1)];
            frames-=n;
        }
    }
    void take(int frames, float level=.2f) {
        s.requestLoopRecord(0,false); pump(frames,level);
        s.requestLoopRecord(0,false); pump(1);
    }
    void dub(int track, int frames, float level) {
        s.seek(0); s.requestLoopRecord(track,false); pump(frames,level);
        s.requestLoopRecord(track,false); pump(1);
    }
    std::vector<float> wav(int track, const std::string& label) {
        if(!s.saveClip(track,label)) return {};
        pump(1);
        std::vector<float> data;
        int rate=0;
        const auto path=folder+"/SAVED/LOOPS/"+label+".wav";
        for(int i=0; i<250; ++i) {
            if(readWav(path,data,rate) && rate==sr && (int)data.size()==2*(int)s.status().loopSamples)
                return data;
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
        return {};
    }
};
static bool allLevel(const std::vector<float>& audio,int from,int to,float level) {
    if(from<0 || to<from || audio.size()<(size_t)to*2) return false;
    for(size_t i=(size_t)from*2;i<(size_t)to*2;++i)
        if(std::abs(audio[i]-level)>.00008f) return false;
    return true;
}
int main() {
    constexpr int one=96000;
    {
        Fixture f("early");
        const int raw=84000;
        f.take(raw);
        auto st=f.s.status();
        CHECK(st.loopSamples==one && st.loopBars==1 && st.recordedBpm==120 && !st.freeRecording,
              "early STOP rounds to one complete 4/4 measure without changing BPM");
        CHECK(st.pos==raw+1 && std::abs(st.metroPhase-((raw+1)*120./(60.*sr)))<1e-4,
              "REC release does not reset the tape or metronome prematurely");
        CHECK(std::abs(f.lastOut)<.00001f,"unrecorded tail begins in silence, not a retrigger");
        f.pump(one-raw-1);
        CHECK(f.s.status().pos<1e-4 && std::abs(f.lastOut)<.00001f,"tape waits until the exact next downbeat before wrapping");
        f.pump(1);
        CHECK(std::abs(f.lastOut)>.01f,"loop becomes audible again on first sample of next bar");
        const auto a=f.wav(0,"early");
        CHECK(allLevel(a,0,raw,.2f) && allLevel(a,raw,one,0.f),
              "saved WAV keeps captured samples and pads exact digital silence");
    }
    {
        Fixture f("late");
        f.s.requestLoopRecord(0,false); f.pump(one,.2f); f.pump(9600,.7f);
        f.s.requestLoopRecord(0,false); f.pump(1);
        CHECK(f.s.status().loopSamples==one && f.s.status().loopBars==1 &&
              f.s.status().pos==9601,
              "late release trims at previous downbeat and resumes on current clock");
        const auto a=f.wav(0,"late");
        CHECK(allLevel(a,0,one,.2f),"late marker is entirely absent from saved PCM");
    }
    {
        Fixture f("three-early",120,3);
        constexpr int length=3*72000, raw=length-7000;
        f.take(raw);
        CHECK(f.s.status().loopSamples==length && f.s.status().loopBars==3,
              "3/4 three-measure take rounds to three complete bars");
        const auto a=f.wav(0,"three");
        CHECK(allLevel(a,0,raw,.2f) && allLevel(a,raw,length,0.f),"3/4 tail is silent");
    }
    {
        Fixture f("seven-late",137.25f,7);
        const int length=(int)std::llround(2*60.*7*sr/137.25);
        f.s.requestLoopRecord(0,false); f.pump(length,.2f); f.pump(1234,.65f);
        f.s.requestLoopRecord(0,false); f.pump(1);
        CHECK(f.s.status().loopSamples==length && f.s.status().loopBars==2,
              "fractional BPM in 7/4 is rounded to the closest whole sample and two bars");
        CHECK(allLevel(f.wav(0,"seven"),0,length,.2f),"odd meter late tail is removed");
    }
    {
        Fixture f("minimum");
        f.take(10);
        CHECK(f.s.status().loopSamples==one && f.s.status().loopBars==1,"even a very short valid take creates one full measure");
        const auto a=f.wav(0,"short");
        CHECK(allLevel(a,0,10,.2f) && allLevel(a,10,one,0),"short take is followed by silence, not a short repeating stutter");
    }
    {
        Fixture f("dub-wrap");
        f.take(one);
        f.s.seek(0); f.s.requestLoopRecord(0,false); f.pump(one,.1f); f.pump(10000,.45f);
        f.s.requestLoopRecord(0,false); f.pump(1);
        const auto a=f.wav(0,"dub");
        CHECK(allLevel(a,0,one,.3f),"late overdub across loop wrap rolls back only the surplus, preserving base and the completed pass");
        f.dub(1,one-12000,.15f);
        const auto b=f.wav(1,"early-dub");
        CHECK(allLevel(b,0,one-12000,.15f)&&allLevel(b,one-12000,one,0.f),
              "new track stopped early preserves silence until its bar ends");
        CHECK(allLevel(f.wav(0,"base"),0,one,.3f),"recording a separate track cannot damage the first");
    }
    {
        Fixture f("dub-multi");
        f.take(2*one);
        f.s.seek(0); f.s.requestLoopRecord(1,false); f.pump(one,.25f); f.pump(5000,.8f);
        f.s.requestLoopRecord(1,false); f.pump(1);
        const auto a=f.wav(1,"two-bars");
        CHECK(f.s.status().loopSamples==2*one && allLevel(a,0,one,.25f)&&allLevel(a,one,2*one,0.f),
              "late REC in a multi-bar shared tape discards the next bar's partial take and never shortens other tracks");
        f.dub(2,one+one*3/4,.2f);
        const auto b=f.wav(2,"early-second");
        CHECK(allLevel(b,0,one+one*3/4,.2f) && allLevel(b,one+one*3/4,2*one,0.f),
              "after the bar midpoint, overdub retains the current partial bar and leaves the rest silent");
        CHECK(allLevel(f.wav(0,"base"),0,2*one,.2f),"the original two-bar recording is unmodified");
        f.dub(3,one+one/2,.12f);
        const auto half=f.wav(3,"midpoint");
        CHECK(allLevel(half,0,one+one/2,.12f) && allLevel(half,one+one/2,2*one,0.f),
              "exact halfway tie keeps the next whole bar");
    }
    {
        Fixture f("flex-independent",100,4);
        f.s.setMasterBpm(150,true);
        const int target=115200;
        f.take(target-4800);
        CHECK(f.s.status().loopSamples==target && f.s.status().recordedBpm==100 &&
              f.s.status().metroBpm==100 && f.s.status().bpm==150,
              "quantization is controlled by Correct Tempo, never Tempo Flex");
    }
    {
        Fixture f("auto",120,3);
        f.s.setAutoReadTempo(true);
        f.take(86400);
        const auto st=f.s.status();
        CHECK(st.loopSamples==86400 && st.loopBars==1 && !st.autoReadArmed &&
              std::abs(st.metroBpm-100)<.001f,
              "explicit one-shot AUTO establishes its new tempo before closing the bar");
    }
    return failures?1:0;
}
