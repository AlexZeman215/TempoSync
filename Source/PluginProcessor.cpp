#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace {
std::array<temposync::SharedGrid, 4> groups;
using ID = juce::ParameterID;
}

TempoSyncProcessor::TempoSyncProcessor()
    : AudioProcessor(BusesProperties()
          .withInput("Input", juce::AudioChannelSet::stereo(), true)
          .withOutput("Output", juce::AudioChannelSet::stereo(), true)
          .withInput("Reference", juce::AudioChannelSet::stereo(), false)),
      state(*this, nullptr, "TempoSyncState", makeParameters()) {
    mode = state.getRawParameterValue("mode");
    quality = state.getRawParameterValue("quality");
    group = state.getRawParameterValue("group");
    source = state.getRawParameterValue("source");
    strength = state.getRawParameterValue("strength");
    tolerance = state.getRawParameterValue("tolerance");
    smooth = state.getRawParameterValue("smooth");
    sensitivity = state.getRawParameterValue("sensitivity");
    division = state.getRawParameterValue("division");
}
TempoSyncProcessor::~TempoSyncProcessor() { releaseGroup(); }
juce::AudioProcessorValueTreeState::ParameterLayout TempoSyncProcessor::makeParameters() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> p;
    auto choice = [&](const char* id, const char* name, juce::StringArray values, int initial) {
        p.push_back(std::make_unique<juce::AudioParameterChoice>(ID{id,1}, name, values, initial));
    };
    auto number = [&](const char* id, const char* name, float min, float max, float step, float initial) {
        p.push_back(std::make_unique<juce::AudioParameterFloat>(ID{id,1}, name,
                     juce::NormalisableRange<float>(min,max,step), initial));
    };
    choice("mode", "Mode", {"Master","Follower","Host"}, 1);
    choice("quality", "Processing", {"Live","Studio"}, 0);
    choice("group", "Sync group", {"A","B","C","D"}, 0);
    choice("source", "Follower reference", {"Master group","Sidechain"}, 0);
    choice("division", "Grid", {"Quarter","Eighth","Sixteenth"}, 0);
    number("strength", "Strength", 0, 100, 1, 85);
    number("tolerance", "Tolerance (ms)", 0, 50, 1, 12);
    number("smooth", "Smoothing", 0, 100, 1, 65);
    number("sensitivity", "Sensitivity", 0, 100, 1, 55);
    return {p.begin(), p.end()};
}
bool TempoSyncProcessor::isBusesLayoutSupported(const BusesLayout& layout) const {
    auto in = layout.getMainInputChannelSet(), out = layout.getMainOutputChannelSet();
    if (in != out || (in != juce::AudioChannelSet::mono() && in != juce::AudioChannelSet::stereo())) return false;
    if (layout.inputBuses.size() > 1) {
        auto sc = layout.getChannelSet(true, 1);
        if (!sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo()) return false;
    }
    return true;
}
void TempoSyncProcessor::releaseGroup() {
    if (ownedGroup >= 0) groups[size_t(ownedGroup)].release(ownerID());
    ownedGroup = -1;
}
void TempoSyncProcessor::clearHistory() {
    mainDetector.reset(); sideDetector.reset();
    mainTracker.reset(); sideTracker.reset(); delay.reset();
    shift=0; lastEvent=-1e12;
    referenceBpm.store(0); inputBpm.store(0); lastShiftMs.store(0); phaseErrorMs.store(0); confidence.store(0);
    if (ownedGroup >= 0) groups[size_t(ownedGroup)].publish(ownerID(), {});
}
void TempoSyncProcessor::prepareToPlay(double sr, int) {
    releaseGroup(); rate = sr > 0 ? sr : 48000;
    mainDetector.prepare(rate); sideDetector.prepare(rate);
    mainTracker.prepare(rate); sideTracker.prepare(rate);
    delay.prepare(rate, 80.0);
    setLatencySamples(delay.latency());
    localFrame=expectedFrame=0; haveFrame=false; previousHostClock=false;
    previousMode=previousGroup=previousSource=-1;
    clearHistory();
}
void TempoSyncProcessor::releaseResources() {
    releaseGroup(); haveFrame=false;
}
void TempoSyncProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    juce::ScopedNoDenormals guard;
    const int n=buffer.getNumSamples();
    if (n<=0) return;
    auto main = getBusBuffer(buffer, false, 0);
    const int channels=main.getNumChannels();
    if (channels < 1) return;
    auto* left=main.getWritePointer(0);
    auto* right=channels>1?main.getWritePointer(1):nullptr;

    const int m=juce::jlimit(0,2,int(mode->load())), gp=juce::jlimit(0,3,int(group->load())),
              refSource=juce::jlimit(0,1,int(source->load()));
    bool studio=quality->load()>=.5f;
    const float st=strength->load()*.01f, tol=tolerance->load(), sens=sensitivity->load()*.01f;
    const int fadeSamples=std::max(1,int(rate*(.003+.009*smooth->load()*.01)));
    const int sub=1<<juce::jlimit(0,2,int(division->load()));
    double start=localFrame;
    bool hostClock=false;
    temposync::Grid hostGrid;
    if (auto* playhead=getPlayHead()) {
        if (auto position=playhead->getPosition()) {
            if (position->getIsPlaying()) {
                if (auto samples=position->getTimeInSamples()) { start=double(*samples); hostClock=true; }
                if (auto bpm=position->getBpm()) {
                    if (auto ppq=position->getPpqPosition(); ppq && *bpm>=40.0 && *bpm<=240.0) {
                        double period=60.0*rate / *bpm;
                        hostGrid={period,start-*ppq*period,start,1.0};
                    }
                }
            }
        }
    }
    if (haveFrame && (previousHostClock!=hostClock ||
                      (hostClock && std::abs(start-expectedFrame)>1.0))) clearHistory();
    haveFrame=true; previousHostClock=hostClock; expectedFrame=start+n; localFrame+=n;
    if (previousMode!=m || previousGroup!=gp || previousSource!=refSource) {
        releaseGroup();
        previousMode=m; previousGroup=gp; previousSource=refSource;
        delay.setShift(0,fadeSamples); shift=0; lastEvent=-1e12;
        mainDetector.reset(); sideDetector.reset(); mainTracker.reset(); sideTracker.reset();
    }
    bool owns=false;
    if (m==0) {
        owns=groups[size_t(gp)].claim(ownerID());
        if (owns) ownedGroup=gp;
    }

    const float* sideL=nullptr; const float* sideR=nullptr;
    if (getBusCount(true)>1 && getBus(true,1)->isEnabled()) {
        auto side=getBusBuffer(buffer,true,1);
        if(side.getNumChannels()>0) sideL=side.getReadPointer(0);
        if(side.getNumChannels()>1) sideR=side.getReadPointer(1);
    }
    temposync::Grid shared;
    if (m==1 && refSource==0) {
        if (!groups[size_t(gp)].read(shared) || start-shared.stamp>std::max(rate*3,shared.period*5)
                || start-shared.stamp < -rate*.5) shared={};
    }
    temposync::Grid ref;
    auto getReference=[&](double t) {
        if(m==0) return mainTracker.snapshot(t);
        if(m==2) return hostGrid;
        if(refSource==1) return sideTracker.snapshot(t);
        return shared;
    };
    const temposync::CorrectionSettings settings{st,tol,studio?65.0:24.0,sub};

    for(int i=0;i<n;++i) {
        const double t=start+i;
        // Read the optional reference before writing output (bus layouts may alias).
        if (m==1 && refSource==1 && sideL) {
            const float a=std::max(std::abs(sideL[i]), sideR?std::abs(sideR[i]):0.f);
            if(sideDetector.process(a,t,sens)) sideTracker.onset(t);
        }
        float l=left[i], r=right?right[i]:l;
        if(mainDetector.process(std::max(std::abs(l),std::abs(r)),t,sens)) {
            mainTracker.onset(t);
            ref=getReference(t);
            if (m!=0 && ref.valid()) {
                const double step=ref.period/sub;
                const double error=ref.anchor+std::round((t-ref.anchor)/step)*step-t;
                phaseErrorMs.store(float(error*1000/rate));
                shift=float(temposync::correctionFor(t,ref,rate,settings));
                delay.setShift(shift,fadeSamples);
                lastShiftMs.store(shift*1000/float(rate)); lastEvent=t;
            }
        }
        delay.process(l,r,channels,fadeSamples);
        left[i]=l; if(right) right[i]=r;
    }
    ref=getReference(start+n);
    if (m==0 && owns) groups[size_t(gp)].publish(ownerID(),ref);
    if (m!=0 && (!ref.valid() || start+n-lastEvent>std::max(rate*2,ref.period*4))) {
        if (shift!=0) { delay.setShift(0,fadeSamples); shift=0; }
        lastShiftMs.store(0); phaseErrorMs.store(0);
    }
    inputBpm.store(float(mainTracker.snapshot(start+n).bpm(rate)));
    referenceBpm.store(float(ref.bpm(rate)));
    confidence.store(float(ref.confidence));
    if(m==0) status.store(!owns?groupBusy:ref.valid()?masterReady:learning);
    else if(m==2) status.store(ref.valid()?hostReady:noHost);
    else if(refSource==1) status.store(ref.valid()?sidechainReady:(sideL?learning:noReference));
    else status.store(ref.valid()?followerReady:noReference);
}
juce::AudioProcessorEditor* TempoSyncProcessor::createEditor() { return new TempoSyncEditor(*this); }
void TempoSyncProcessor::getStateInformation(juce::MemoryBlock& memory) {
    auto tree=state.copyState();
    if(auto xml=tree.createXml()) copyXmlToBinary(*xml,memory);
}
void TempoSyncProcessor::setStateInformation(const void* data,int size) {
    if(auto xml=getXmlFromBinary(data,size))
        if(xml->hasTagName(state.state.getType())) state.replaceState(juce::ValueTree::fromXml(*xml));
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TempoSyncProcessor(); }
