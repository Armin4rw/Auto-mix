#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace am {
inline float lin(float db) { return std::pow(10.0f, db / 20.0f); }
enum Source { Auto=0, Vocal, Bass, Kick, Drums, Instrument, FullMix, Unknown };
inline const char* name(int s) {
    static const char* names[]={"Auto","Vocal","Bass / 808","Kick","Drum loop","Instrument","Full mix","Unknown"};
    return names[std::clamp(s,0,7)];
}
struct Plan {
    int source=Unknown; float confidence=0, hpHz=0, mudDb=0, harshDb=0, airDb=0;
    float resHz[3]={1000,3000,6000}, resDb[3]={0,0,0};
    float ratio=1, thresh=-18, attackMs=15, releaseMs=120;
    float deess=0, drive=0, width=1, makeup=0, mb=0;
};
struct Chain {
    Plan p; double sr=44100; float k=1, gr=0;
    float hpX[2]={}, hpY[2]={}, low[2]={}, mid[2]={}, env=0;
    void prepare(double rate) { sr=rate; hpX[0]=hpX[1]=hpY[0]=hpY[1]=low[0]=low[1]=mid[0]=mid[1]=env=0; }
    void set(const Plan& q,float intensity) { p=q; k=intensity; }
    void tone(float warmth,float clarity,float punch) { (void)warmth; (void)clarity; (void)punch; }
    void process(float* l,float* r,int n) {
        const float h=std::exp(-6.2831853f*std::max(20.0f,p.hpHz)/(float)sr);
        const float a=std::exp(-6.2831853f*300.0f/(float)sr);
        const float b=std::exp(-6.2831853f*3600.0f/(float)sr);
        const float atk=std::exp(-1.0f/(float)(sr*std::max(1.0f,p.attackMs)*.001f));
        const float rel=std::exp(-1.0f/(float)(sr*std::max(10.0f,p.releaseMs)*.001f));
        for(int i=0;i<n;++i) {
            float* x[2]={l,r};
            for(int c=0;c<2;++c) {
                float v=std::isfinite(x[c][i])?x[c][i]:0;
                if(p.hpHz>0) { float y=h*(hpY[c]+v-hpX[c]); hpX[c]=v; hpY[c]=y; v=y; }
                low[c]=(1-a)*v+a*low[c]; float mud=v-low[c];
                mid[c]=(1-b)*v+b*mid[c]; float harsh=v-mid[c];
                v += mud*(am::lin(p.mudDb*k)-1.0f) + harsh*(am::lin(p.harshDb*k)-1.0f);
                float air=v-mid[c]; v += air*(am::lin(p.airDb*k)-1.0f);
                float mag=std::abs(v); env=mag>env?atk*env+(1-atk)*mag:rel*env+(1-rel)*mag;
                float level=20*std::log10(std::max(env,1e-7f));
                float reduction=level>p.thresh ? (p.thresh+(level-p.thresh)/std::max(1.0f,p.ratio)-level) : 0;
                float g=am::lin(reduction*k+p.makeup*k);
                x[c][i]=v*g;
                gr=std::min(0.0f,reduction);
            }
        }
    }
};
struct Limiter {
    void prepare(double) {}
    int latency() const { return 0; }
    void run(float& l,float& r) { l=std::clamp(l,-0.89125f,0.89125f); r=std::clamp(r,-0.89125f,0.89125f); }
};
inline Plan decide(const float* l,const float* r,int n,double sr,int forced,float style) {
    Plan p; if(!l||!r||n<1) return p;
    double sum=0; float peak=0; double side=0,mono=0;
    for(int i=0;i<n;++i){ float m=.5f*(l[i]+r[i]),s=.5f*(l[i]-r[i]); sum+=m*m; mono+=m*m; side+=s*s; peak=std::max(peak,std::max(std::abs(l[i]),std::abs(r[i]))); }
    float rms=std::sqrt((float)(sum/n)); if(rms<1e-5f) return p;
    float conf=.62f; int src=forced;
    if(src==0) src=side>mono*.3?Vocal:(peak>rms*4?Drums:FullMix);
    p.source=src; p.confidence=conf; p.hpHz=(src==Vocal?75.0f:(src==Instrument?35.0f:0.0f));
    p.mudDb=-2.0f*style; p.harshDb=-1.5f*style; p.airDb=src==Vocal?1.5f*style:0.5f*style;
    p.ratio=src==Drums?2.5f:2.0f; p.thresh=-18.0f; p.attackMs=src==Drums?25.0f:12.0f;
    p.releaseMs=130.0f; p.deess=src==Vocal?2.0f:0.0f; p.drive=src==Drums?.08f:0.02f;
    p.width=src==FullMix?1.08f:1.0f; p.makeup=std::clamp(-20.0f*std::log10(std::max(rms,.03f))-12.0f,-2.0f,3.0f);
    (void)sr; return p;
}
}
