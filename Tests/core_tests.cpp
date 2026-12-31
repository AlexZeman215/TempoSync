#include "TempoCore.h"
#include <cassert>
#include <iostream>
#include <vector>
using namespace temposync;
int main() {
    constexpr double sr = 48000;
    for (double bpm : {60., 90., 100., 120., 140., 180.}) {
        BeatTracker tracker; OnsetDetector detector;
        tracker.prepare(sr); detector.prepare(sr);
        int onsets=0; const int period=int(sr*60/bpm);
        for (int i=0; i<period*12; ++i) {
            float sample = i%period < 180 ? .8f : 0.f;
            if (detector.process(sample, i, .55)) { tracker.onset(i); ++onsets; }
        }
        auto g=tracker.snapshot(period*12);
        std::cout<<bpm<<" BPM click test: "<<g.bpm(sr)<<" BPM, "<<onsets<<" onsets\n";
        assert(onsets==12 && g.valid() && std::abs(g.bpm(sr)-bpm)<1.0);
    }
    Grid g{24000,0,24000,.99};
    CorrectionSettings settings{1.,0.,65.,1};
    assert(std::abs(correctionFor(24000+960,g,sr,settings)+960)<1e-6);
    assert(std::abs(correctionFor(24000-960,g,sr,settings)-960)<1e-6);
    settings.toleranceMs=12;
    assert(correctionFor(24000+480,g,sr,settings)==0);
    SharedGrid bus; Grid result{};
    assert(bus.claim(1) && !bus.claim(2)); bus.publish(1,g);
    assert(bus.read(result)&&result.period==24000);
    bus.release(1); assert(!bus.read(result) && bus.claim(2));
    for (int offset : {-960,0,960,3120,-3120}) {
        DelayAligner align; align.prepare(sr);
        int input=12000+offset, peak=-1; float max=0;
        for(int i=0;i<20000;++i){
            float l=i==input?1.f:0.f, r=l;
            if(i==input) align.setShift(-offset,240);
            align.process(l,r,2,240);
            assert(l==r); if(std::abs(l)>max){max=std::abs(l); peak=i;}
        }
        std::cout<<"Timing correction "<<offset<<" samples -> peak at "<<peak<<" (expected 15840)\n";
        assert(peak==15840 && max>.99f);
    }
    // Complete detector -> reference grid -> follower onset -> delay chain.
    {
        constexpr int period=24000, offset=960, n=period*12;
        BeatTracker reference; OnsetDetector refOnset, followerOnset;
        DelayAligner delay; reference.prepare(sr); refOnset.prepare(sr);
        followerOnset.prepare(sr); delay.prepare(sr);
        std::vector<int> audiblePeaks;
        for(int i=0;i<n;++i) {
            float ref=i%period==0?1.f:0.f;
            // Use a short click for reliable onset detection.
            if(refOnset.process(i%period<120?.8f:0.f,i,.55)) reference.onset(i);
            (void)ref;
            float l=(i>=offset && (i-offset)%period<120)?.8f:0.f, r=l;
            if(followerOnset.process(l,i,.55)) {
                auto grid=reference.snapshot(i);
                if(grid.valid()) delay.setShift(correctionFor(i,grid,sr,{1.,0.,65.,1}),240);
            }
            delay.process(l,r,2,240);
            if(l>.7f && (audiblePeaks.empty() || i-audiblePeaks.back()>period/2)) audiblePeaks.push_back(i);
        }
        assert(audiblePeaks.size()>=10);
        for(size_t i=4;i<audiblePeaks.size();++i) {
            int actual=audiblePeaks[i], expected=int(std::round(double(actual-delay.latency())/period))*period+delay.latency();
            assert(std::abs(actual-expected)<5);
        }
        std::cout<<"Integrated reference/follower: steady post-lock clicks align within 5 samples.\n";
    }
    std::cout<<"All tempo core tests passed.\n";
}
