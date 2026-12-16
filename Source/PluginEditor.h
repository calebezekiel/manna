#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include "PluginProcessor.h"
#include "HouseStyle.h"

// OMEGA interface, drawn on Caleb's artwork (Assets/): the expanded suite (art is 1408 x 704) or the compact
// strip (1280 x 290 design). Real knobs, meters and displays sit exactly on the painted ones. The art and all
// static covers are rendered once per size into an image; only the live parts are drawn at 30 frames a second.
class OmegaEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit OmegaEditor (OmegaAudioProcessor&);
    ~OmegaEditor() override;

    void paint (juce::Graphics&) override {}
    void resized() override;

    void setExpandedView (bool expanded);
    bool isExpandedView() const { return expanded; }
    void tickForTest (int frames) { for (int i = 0; i < frames; ++i) tickNow(); }
    int presetCountForTest() const;
    juce::String profileForTest() const;
    void profileResetForTest();
    juce::RectangleList<int> liveRegionForTest() const;

    // Animation: 0 Full (30 frames/s), 1 Light (15 frames/s), 2 Off (meters only). Saved with the instance and as the
    // default for new instances. Full drops to Light by itself when frames run over budget or several windows are open.
    enum { animFull = 0, animLight = 1, animOff = 2 };
    void setAnimation (int mode, bool saveAsDefault = true);
    int animation() const { return animMode; }
    int effectiveAnimation() const;
    bool lastTickRepainted() const { return repaintedLastTick; }
    int tickCount() const { return ticks; }
    void timerCallbackForTest() { timerCallback(); }
    void setPaintBudgetForTest (double ms);
    float heavenDriveForTest() const;
    int presetIndexForTest() const;
    void loadPresetForTest (int);
    void stepPresetForTest (int);
    juce::StringArray presetMenuForTest() const;
    juce::String presetLabelForTest() const;

    static constexpr int expW = 1408, expH = 704, cmpW = 1280, cmpH = 227;
    static int designW (bool e) { return e ? expW : cmpW; }
    static int designH (bool e) { return e ? expH : cmpH; }

private:
    void timerCallback() override;
    void tickNow();
    void applyView (int width);
    void showSizeMenu (juce::Component* target);

    struct Root;
    struct ArtLook;
    OmegaAudioProcessor& proc;
    std::unique_ptr<ArtLook> look;
    std::unique_ptr<Root> root;
    juce::TooltipWindow tooltips { this, 600 };
    bool expanded = true;
    int animMode = animFull, ticks = 0, overBudgetTicks = 0;
    bool autoLight = false, repaintedLastTick = false;
    static int openEditors;
    static int globalAnimationDefault();
    static void saveGlobalAnimationDefault (int);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OmegaEditor)
};
