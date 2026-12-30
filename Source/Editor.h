#pragma once
struct Editor final : juce::AudioProcessorEditor, private juce::Timer {
    AutoMix& p;
    juce::TextButton analyze{"ANALYZE & AUTO MIX"};
    juce::TextButton undo{"UNDO"}, redo{"REDO"};
    juce::ComboBox source, style;
    juce::Slider intensity, warmth, clarity, punch, wet, output;
    juce::Label title, report;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> sliders;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> sourceA, styleA;
    Editor(AutoMix& proc) : AudioProcessorEditor(proc), p(proc) {
        setSize(760,520);
        title.setText("AutoMix AI Pro",juce::dontSendNotification);
        title.setFont(juce::Font(juce::FontOptions(26.0f,juce::Font::bold)));
        addAndMakeVisible(title);
        analyze.onClick=[this]{p.startAnalysis();}; addAndMakeVisible(analyze);
        undo.onClick=[this]{p.step(-1);}; redo.onClick=[this]{p.step(1);};
        addAndMakeVisible(undo); addAndMakeVisible(redo);
        source.addItemList({"Auto","Vocal","Bass / 808","Kick","Drum loop","Instrument","Full mix"},1);
        sourceA=std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(p.state,"source",source); addAndMakeVisible(source);
        style.addItemList({"Light","Balanced","Aggressive"},1);
        styleA=std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(p.state,"style",style); addAndMakeVisible(style);
        const char* ids[]={"intensity","warmth","clarity","punch","wet","out"};
        juce::Slider* controls[]={&intensity,&warmth,&clarity,&punch,&wet,&output};
        for(int i=0;i<6;++i) {
            controls[i]->setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            controls[i]->setTextBoxStyle(juce::Slider::TextBoxBelow,false,64,20);
            sliders.push_back(std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(p.state,ids[i],*controls[i]));
            addAndMakeVisible(*controls[i]);
        }
        report.setColour(juce::Label::textColourId,juce::Colours::white);
        report.setJustificationType(juce::Justification::topLeft); addAndMakeVisible(report);
        startTimerHz(5);
    }
    ~Editor() override = default;
    void timerCallback() override { report.setText(p.report(),juce::dontSendNotification); }
    void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xff11151d)); g.setColour(juce::Colour(0xff202a38)); g.fillRoundedRectangle(14,68,732,220,12); g.fillRoundedRectangle(14,302,732,204,12); }
    void resized() override {
        title.setBounds(20,12,300,42); analyze.setBounds(20,76,250,42); undo.setBounds(286,76,90,42); redo.setBounds(382,76,90,42);
        source.setBounds(490,76,115,42); style.setBounds(615,76,115,42);
        juce::Slider* a[]={&intensity,&warmth,&clarity,&punch,&wet,&output};
        for(int i=0;i<6;++i) a[i]->setBounds(18+i*120,135,112,140);
        report.setBounds(30,320,700,170);
    }
};
