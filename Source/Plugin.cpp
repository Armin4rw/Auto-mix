#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <cstring>
#include "Core.h"

struct Tap {
    juce::AbstractFifo fifo{8192}; float in[8192]{},out[8192]{};
    void push(const float* i,const float* o,int n){auto w=fifo.write(n);int j=0;
        w.forEach([&](int x){in[x]=i[j];out[x]=o[j];++j;});}
};
struct AutoMix : juce::AudioProcessor, private juce::Timer {
    juce::AudioProcessorValueTreeState state;
    am::Chain chain; am::Plan plan, pending;
    std::atomic<bool> newPlan{false}, capturing{false}, ready{false};
    std::vector<float> capL, capR; int pos=0; double sr=44100;
    juce::SmoothedValue<float> k, wet, out, ab;
    juce::AudioBuffer<float> dry; am::Limiter lim;
    Tap tap; std::atomic<float> inPk{0},outPk{0},grDb{0},corr{1};

    static juce::AudioProcessorValueTreeState::ParameterLayout layout(){
        using F=juce::AudioParameterFloat;
        return { std::make_unique<F>(juce::ParameterID{"intensity",1},"Intensity",0.f,1.5f,1.f),
                 std::make_unique<F>(juce::ParameterID{"wet",1},"Dry/Wet",0.f,1.f,1.f),
                 std::make_unique<F>(juce::ParameterID{"out",1},"Output dB",-12.f,12.f,0.f),
                 std::make_unique<F>(juce::ParameterID{"warmth",1},"Warmth",-1.f,1.f,0.f),
                 std::make_unique<F>(juce::ParameterID{"clarity",1},"Clarity",-1.f,1.f,0.f),
                 std::make_unique<F>(juce::ParameterID{"punch",1},"Punch",0.f,1.f,0.f),
                 std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"style",1},"Style",juce::StringArray{"Light","Balanced","Aggressive"},1),
                 std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"orig",1},"A/B Original",false),
                 std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"source",1},"Source",
                     juce::StringArray{"Auto","Vocal","Bass / 808","Kick","Drum loop","Instrument","Full mix"},0) };
    }
    AutoMix() : AudioProcessor(BusesProperties().withInput("In",juce::AudioChannelSet::stereo())
                    .withOutput("Out",juce::AudioChannelSet::stereo())),
                state(*this,nullptr,"S",layout()) { startTimerHz(10); }
    ~AutoMix() override { stopTimer(); }
    float val(const char* id) const { return state.getRawParameterValue(id)->load(); }

    void prepareToPlay(double s,int block) override {
        capturing=false; ready=false; sr=s; pos=0;
        capL.assign((size_t)(s*8),0); capR=capL; dry.setSize(2,block);
        chain.prepare(s); lim.prepare(s); setLatencySamples(lim.latency()); chain.set(plan,val("intensity"));
        for(auto* v:{&k,&wet,&out,&ab}) v->reset(s,0.03);
        k.setCurrentAndTargetValue(val("intensity")); wet.setCurrentAndTargetValue(val("wet"));
        out.setCurrentAndTargetValue(am::lin(val("out"))); ab.setCurrentAndTargetValue(val("orig")>0.5f?0.f:1.f);
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        auto o=l.getMainOutputChannelSet();
        return o==l.getMainInputChannelSet() && (o==juce::AudioChannelSet::mono()||o==juce::AudioChannelSet::stereo());
    }
    void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override {
        juce::ScopedNoDenormals nd;
        const int total=b.getNumSamples(), chans=b.getNumChannels();
        if(chans<1||dry.getNumSamples()<1) return;
        if(newPlan.load(std::memory_order_acquire)){ chain.set(pending,chain.k); newPlan.store(false,std::memory_order_release); }
        k.setTargetValue(val("intensity")); wet.setTargetValue(val("wet"));
        out.setTargetValue(am::lin(val("out"))); ab.setTargetValue(val("orig")>0.5f?0.f:1.f);
        for(int start=0;start<total;){
            int n=std::min({total-start,dry.getNumSamples(),64});
            float* L=b.getWritePointer(0,start); float* R=chans>1?b.getWritePointer(1,start):L;
            if(capturing.load()){
                int m=std::min(n,(int)capL.size()-pos);
                std::copy(L,L+m,capL.begin()+pos); std::copy(R,R+m,capR.begin()+pos); pos+=m;
                if(pos>=(int)capL.size()){ capturing=false; ready=true; }
            }
            for(int i=0;i<n;++i){ if(!std::isfinite(L[i])) L[i]=0; if(!std::isfinite(R[i])) R[i]=0; }
            dry.copyFrom(0,0,L,n); dry.copyFrom(1,0,R,n);
            float kk=k.skip(n); if(std::abs(kk-chain.k)>1e-4f) chain.set(chain.p,kk);
            chain.tone(val("warmth"),val("clarity"),val("punch"));
            float mono[64];
            if(chans==1){ std::copy(L,L+n,mono); chain.process(L,mono,n); }
            else chain.process(L,R,n);
            for(int i=0;i<n;++i){
                float mix=wet.getNextValue()*ab.getNextValue(), g=out.getNextValue();
                float l=dry.getSample(0,i)*(1-mix)+L[i]*mix, r=dry.getSample(1,i)*(1-mix)+R[i]*mix;
                l*=g; r*=g; lim.run(l,r); L[i]=l; if(chans>1) R[i]=r;
            }
            float mi[64],mo[64],ip=0,op=0,lr=0,ll=0,rr=0;
            for(int i=0;i<n;++i){float a=dry.getSample(0,i),c=dry.getSample(1,i);
                mi[i]=(a+c)/2;mo[i]=(L[i]+R[i])/2;
                ip=std::max({ip,std::abs(a),std::abs(c)});op=std::max({op,std::abs(L[i]),std::abs(R[i])});
                lr+=L[i]*R[i];ll+=L[i]*L[i];rr+=R[i]*R[i];}
            tap.push(mi,mo,n);
            inPk=std::max(inPk.load(),ip);outPk=std::max(outPk.load(),op);grDb=chain.gr;
            if(ll*rr>1e-12f)corr=lr/std::sqrt(ll*rr);
            start+=n;
        }
    }
    void processBlockBypassed(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override {
        if(b.getNumChannels()<1) return;
        float* L=b.getWritePointer(0); float* R=b.getNumChannels()>1?b.getWritePointer(1):nullptr;
        for(int i=0;i<b.getNumSamples();++i){ float l=L[i],r=R?R[i]:l; lim.run(l,r); L[i]=l; if(R) R[i]=r; }
    }
    void startAnalysis(){ if(capL.empty()) return; capturing=false; ready=false; pos=0; capturing=true; }
    void timerCallback() override {
        if(!ready.load()||newPlan.load()) return;
        ready=false;
        plan=am::decide(capL.data(),capR.data(),(int)capL.size(),sr,(int)val("source"),0.6f+0.4f*val("style"));
        remember(); publish();
    }
    std::vector<am::Plan> hist; int at=-1;
    void remember(){ hist.resize((size_t)(at+1)); hist.push_back(plan); ++at; }
    void step(int d){ int to=at+d; if(to<0||to>=(int)hist.size()||newPlan.load()) return; at=to; plan=hist[(size_t)at]; publish(); }
    void publish(){ pending=plan; newPlan.store(true,std::memory_order_release); }
    juce::String report() const {
        if(capturing) return "Listening for 8 seconds... keep the audio playing.";
        if(plan.confidence<=0) return "Press ANALYZE & AUTO MIX while audio is playing.";
        juce::String t;
        t<<"Source: "<<am::name(plan.source)<<"  (confidence "<<int(plan.confidence*100)<<"%)\n\n"
         <<"High-pass: "<<(plan.hpHz>0?juce::String(plan.hpHz,0)+" Hz":juce::String("off"))<<"\n"
         <<"Mud 300 Hz: "<<juce::String(plan.mudDb,1)<<" dB\nHarsh 3.6 kHz: "<<juce::String(plan.harshDb,1)<<" dB\n"
         <<"Air 9 kHz: "<<juce::String(plan.airDb,1)<<" dB\n";
        for(int j=0;j<3;++j) if(plan.resDb[j]<0) t<<"Resonance "<<juce::String(plan.resHz[j],0)<<" Hz: "<<juce::String(plan.resDb[j],1)<<" dB\n";
        t<<"Compression: "<<juce::String(plan.ratio,1)<<":1 @ "<<juce::String(plan.thresh,1)<<" dB\n"
         <<"Multiband: "<<(plan.mb>0?"on":"off")<<"\n"<<"De-ess max: "<<juce::String(plan.deess,1)<<" dB\nSaturation: "<<int(plan.drive*100)<<"%\n"
         <<"Width: "<<int(plan.width*100)<<"%\nLoudness makeup: "<<juce::String(plan.makeup,1)<<" dB";
        return t;
    }
    void getStateInformation(juce::MemoryBlock& d) override {
        auto t=state.copyState(); t.setProperty("plan",juce::MemoryBlock(&plan,sizeof plan).toBase64Encoding(),nullptr);
        if(auto x=t.createXml()) copyXmlToBinary(*x,d);
    }
    void setStateInformation(const void* d,int n) override {
        auto x=getXmlFromBinary(d,n); if(!x) return;
        auto t=juce::ValueTree::fromXml(*x); juce::MemoryBlock m;
        if(m.fromBase64Encoding(t["plan"].toString())&&m.getSize()==sizeof plan){ std::memcpy(&plan,m.getData(),sizeof plan); remember(); publish(); }
        state.replaceState(t);
    }
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "AutoMix AI Pro"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int,const juce::String&) override {}
};

#include "Editor.h"
juce::AudioProcessorEditor* AutoMix::createEditor(){ return new Editor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){ return new AutoMix(); }
