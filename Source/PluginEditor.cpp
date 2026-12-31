#include "PluginEditor.h"

namespace {
const auto bg=juce::Colour(0xff141a20), surface=juce::Colour(0xff202a32), black=juce::Colour(0xff0e151b),
           muted=juce::Colour(0xff9aadb8), white=juce::Colour(0xffe8f1f3),
           teal=juce::Colour(0xff70dfcf), amber=juce::Colour(0xffedb974);
juce::String bpmText(float bpm) { return bpm>0 ? juce::String(bpm,2) : juce::String("--.--"); }
}

TempoSyncEditor::TempoSyncEditor(TempoSyncProcessor& p) : AudioProcessorEditor(&p), processor(p) {
    const std::array<juce::String,5> names{"MODE","PROCESSING","SYNC GROUP","FOLLOWER SOURCE","BEAT GRID"};
    const std::array<juce::String,5> ids{"mode","quality","group","source","division"};
    const std::array<juce::StringArray,5> options{
        juce::StringArray{"Master","Follower","Host"},
        juce::StringArray{"Live","Studio"},
        juce::StringArray{"Group A","Group B","Group C","Group D"},
        juce::StringArray{"Master group","Sidechain"},
        juce::StringArray{"Quarter","Eighth","Sixteenth"}};
    for(size_t i=0;i<combos.size();++i) {
        auto& c=combos[i]; auto& label=comboLabels[i];
        label.setText(names[i],juce::dontSendNotification);
        label.setColour(juce::Label::textColourId,muted); label.setFont(juce::Font(11.f,juce::Font::bold));
        addAndMakeVisible(label);
        for(int j=0;j<options[i].size();++j) c.addItem(options[i][j],j+1);
        c.setColour(juce::ComboBox::backgroundColourId,black);
        c.setColour(juce::ComboBox::textColourId,white);
        c.setColour(juce::ComboBox::outlineColourId,juce::Colour(0xff41525d));
        c.setColour(juce::ComboBox::arrowColourId,teal);
        addAndMakeVisible(c);
        comboAttachments[i]=std::make_unique<ComboAttachment>(processor.state,ids[i],c);
    }
    const std::array<juce::String,4> sn{"SYNC STRENGTH","BEAT TOLERANCE","SMOOTHING","ONSET SENSITIVITY"};
    const std::array<juce::String,4> si{"strength","tolerance","smooth","sensitivity"};
    for(size_t i=0;i<sliders.size();++i) {
        auto& s=sliders[i]; auto& label=sliderLabels[i];
        label.setText(sn[i],juce::dontSendNotification);
        label.setFont(juce::Font(11.f,juce::Font::bold)); label.setColour(juce::Label::textColourId,muted);
        addAndMakeVisible(label);
        s.setSliderStyle(juce::Slider::LinearHorizontal); s.setTextBoxStyle(juce::Slider::TextBoxRight,false,68,26);
        s.setTextValueSuffix(i==1?" ms":" %");
        s.setColour(juce::Slider::trackColourId,teal); s.setColour(juce::Slider::thumbColourId,teal);
        s.setColour(juce::Slider::backgroundColourId,juce::Colour(0xff344550));
        s.setColour(juce::Slider::textBoxTextColourId,white);
        s.setColour(juce::Slider::textBoxBackgroundColourId,black);
        s.setColour(juce::Slider::textBoxOutlineColourId,juce::Colour(0xff41525d));
        addAndMakeVisible(s);
        sliderAttachments[i]=std::make_unique<SliderAttachment>(processor.state,si[i],s);
    }
    setSize(750,460);
    startTimerHz(15);
}
void TempoSyncEditor::resized() {
    const int w=getWidth(), margin=24, gap=10;
    const int itemW=(w-2*margin-4*gap)/5;
    for(int i=0;i<5;++i) {
        int x=margin+i*(itemW+gap);
        comboLabels[size_t(i)].setBounds(x,196,itemW,18);
        combos[size_t(i)].setBounds(x,217,itemW,32);
    }
    const int colW=(w-2*margin-24)/2;
    for(int i=0;i<4;++i) {
        int x=margin+(i%2)*(colW+24), y=272+(i/2)*65;
        sliderLabels[size_t(i)].setBounds(x,y,colW,18);
        sliders[size_t(i)].setBounds(x,y+20,colW,30);
    }
}
void TempoSyncEditor::paint(juce::Graphics& g) {
    g.fillAll(bg);
    const int width=getWidth();
    g.setColour(teal); g.fillRoundedRectangle(24.f,22.f,5.f,39.f,2.f);
    g.setFont(juce::Font(29.f,juce::Font::bold)); g.drawText("TEMPO.SYNC",41,14,300,37,juce::Justification::centredLeft);
    g.setFont(juce::Font(12.f)); g.setColour(muted);
    g.drawText("Adaptive beat alignment",43,48,290,19,juce::Justification::centredLeft);
    g.drawText("VST3  /  v0.1",width-160,22,136,20,juce::Justification::centredRight);

    const auto st=processor.status.load();
    const bool locked=st==TempoSyncProcessor::masterReady || st==TempoSyncProcessor::followerReady ||
                      st==TempoSyncProcessor::hostReady || st==TempoSyncProcessor::sidechainReady;
    const juce::StringArray statuses{"Learning tempo","Master transmitting","Follower linked","Host grid active",
        "No reference signal","Group already has a master","Sidechain active","Start DAW playback"};
    g.setColour(locked?teal:amber); g.fillEllipse(float(width-222),50.f,7.f,7.f);
    g.setFont(juce::Font(12.f)); g.drawText(statuses[juce::jlimit(0,statuses.size()-1,st)],width-210,42,186,23,juce::Justification::centredRight);

    const int x0=24, gap=10, cw=(width-48-3*gap)/4;
    const std::array<juce::String,4> labels{"REFERENCE BPM","INPUT BPM","TIMING ERROR","APPLIED SHIFT"};
    const float phase=processor.phaseErrorMs.load(), shift=processor.lastShiftMs.load();
    auto signedMs=[](float t) { return (t>0?juce::String("+"):juce::String())+juce::String(t,1)+" ms"; };
    const std::array<juce::String,4> values{bpmText(processor.referenceBpm.load()),bpmText(processor.inputBpm.load()),
        locked?signedMs(-phase):juce::String("--"),locked?signedMs(shift):juce::String("--")};
    const std::array<juce::Colour,4> colors{teal,amber,white,teal};
    for(int i=0;i<4;++i) {
        float x=float(x0+i*(cw+gap));
        g.setColour(surface); g.fillRoundedRectangle(x,85.f,float(cw),91.f,8.f);
        g.setColour(muted); g.setFont(juce::Font(11.f,juce::Font::bold));
        g.drawText(labels[size_t(i)],int(x)+12,95,cw-24,18,juce::Justification::centredLeft);
        g.setColour(colors[size_t(i)]); g.setFont(juce::Font(25.f,juce::Font::bold));
        g.drawText(values[size_t(i)],int(x)+12,120,cw-24,34,juce::Justification::centredLeft);
        if(i==0) {
            g.setColour(black); g.fillRoundedRectangle(x+12,161.f,float(cw-24),4.f,2.f);
            g.setColour(teal); g.fillRoundedRectangle(x+12,161.f,float(cw-24)*juce::jlimit(0.f,1.f,processor.confidence.load()),4.f,2.f);
        }
    }
    g.setColour(juce::Colour(0xff344550)); g.drawHorizontalLine(406,24.f,float(width-24));
    g.setColour(muted); g.setFont(juce::Font(12.f));
    g.drawText("80 ms lookahead  /  Stereo + mono  /  Live ±24 ms  •  Studio ±65 ms",
               24,418,width-48,20,juce::Justification::centredLeft);
}
