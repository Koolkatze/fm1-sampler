#include "Session.h"
#include "Wav.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

static constexpr int sr = 48000, length = 96000;
static int failures = 0;
#define CHECK(v,msg) do { if(!(v)) {++failures; std::printf("FAIL: %s\n",msg);} else std::printf("OK: %s\n",msg); } while(0)
struct Fixture {
    Session s{sr};
    std::array<float, 1024> in{}, out{};
    std::string folder;
    int64_t frame = 0;
    explicit Fixture(const std::string& n):folder("/tmp/fm1-overdub-pcm/"+n) {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        s.setDataDir(folder); s.setSampleDir(folder);
        s.setLoopSource(0); s.setCorrectBpm(120);
        s.setMetronome(4,0,0,2);
    }
    template<class Signal> void render(int frames, Signal signal, int block=257) {
        while(frames>0) {
            const int n=std::min(frames,block);
            for(int i=0;i<n;++i) {
                float v=signal(frame++);
                in[2*i]=v; in[2*i+1]=v;
            }
            s.process(out.data(),in.data(),n);
            frames-=n;
        }
    }
    void pump(int n,float v=0,int block=257) { render(n,[&](int64_t){return v;},block); }
    void base() {
        s.requestLoopRecord(0,false); pump(length,.1f);
        s.requestLoopRecord(0,false); pump(1);
    }
    void start(int t,float speed) {
        s.setLoopSpeed(speed); s.seek(0); s.requestLoopRecord(t,false);
    }
    void stop(int t) { s.requestLoopRecord(t,false); pump(1); }
    std::vector<float> wav(int t, const std::string& name) {
        if(!s.saveClip(t,name)) return {};
        pump(1);
        std::vector<float> a; int rate=0;
        for(int i=0;i<250;++i) {
            if(readWav(folder+"/SAVED/LOOPS/"+name+".wav",a,rate) && rate==sr &&
                a.size()==2*length) return a;
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
        return {};
    }
};
static bool flat(const std::vector<float>& a,int begin,int end,float expected,float eps=.0001f) {
    if(a.size()<size_t(2*end)) return false;
    for(int i=2*begin;i<2*end;++i) if(!std::isfinite(a[(size_t)i])||std::abs(a[(size_t)i]-expected)>eps) return false;
    return true;
}
int main() {
    // DC is deliberately used as a diagnostic: any missing/duplicate tape
    // cell becomes obvious and persists in the saved recording.
    for(float speed : {1.f, .995f, 1.005f, .73f, 1.27f}) {
        const std::string name="speed-"+std::to_string(speed);
        Fixture f(name); f.base(); f.start(1,speed); f.pump(48000,.2f); f.stop(1);
        const auto a=f.wav(1,"recorded");
        const int end=(int)(48000*speed)-64;
        CHECK(flat(a,64,end,.2f),("overdub PCM has no holes / double writes at "+name).c_str());
        CHECK(flat(f.wav(0,"original"),0,length,.1f),"original track remains sample-for-sample unchanged");
    }
    {
        Fixture f("variable");f.base();f.start(1,.995f);
        f.pump(24000,.2f,257);
        f.s.setLoopSpeed(1.005f);f.pump(24000,.2f,191);
        f.stop(1);
        CHECK(flat(f.wav(1,"variable"),64,47936,.2f),"crossing 1x and changing callback sizes does not cause a seam or missed cells");
    }
    {
        // Two complete physical tape revolutions, with a non-integer rate.
        // Every cell receives exactly two new contributions, including cells
        // straddling the loop wrap. The source track and the grid stay intact.
        Fixture f("same-track-wrap");f.base();
        constexpr float speed=1.005f;
        f.start(0,speed);
        const int frames=(int)std::ceil(2.*length/speed);
        f.pump(frames,.15f,191);f.stop(0);
        const auto a=f.wav(0,"double");
        CHECK(flat(a,0,length,.4f),"two near-unity overdubs across wraps keep every source cell intact and sum exactly twice");
        const auto st=f.s.status();
        CHECK(st.metroBpm==120 && st.loopSamples==length && st.recordedBpm==120,
              "overdub correction never changes Correct Tempo, source tempo or loop length");
    }
    {
        Fixture f("seek");f.base();f.start(1,1.27f);f.pump(6000,.2f);
        f.s.seek(.65f);f.pump(6000,.2f);f.stop(1);
        const auto a=f.wav(1,"seek");
        CHECK(flat(a,8000,62000,0.f),"manual seek during overdub does not interpolate over the skipped tape region");
    }
    {
        Fixture f("sine");f.base();f.start(1,1.005f);
        const double omega=2.*3.141592653589793*440./sr;
        const int64_t first=f.frame;
        f.render(48000,[&](int64_t n){return (float)(.25*std::sin((n-first)*omega));},251);
        f.stop(1);
        const auto a=f.wav(1,"sine");
        double mse=0.,maxStep=0.;
        if(a.size()==2*length) for(int i=64;i<48000;++i) {
            const double expected=.25*std::sin(i*omega/(double)1.005f);
            const double error=a[2*i]-expected;mse+=error*error;
            maxStep=std::max(maxStep,std::abs((double)a[2*i]-a[2*(i-1)]));
        } else mse=1e6;
        CHECK(std::sqrt(mse/(48000-64))<.0005 && maxStep<.016,
              "440 Hz sine overdub stays continuous across blocks, without saved broadband impulses");
    }
    return failures?1:0;
}
