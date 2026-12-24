#pragma once
#include "Processor.h"

namespace songe
{
class Content;

class Editor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget
{
public:
    explicit Editor (Processor&);
    ~Editor() override;
    void resized() override;
    void paint (juce::Graphics&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray&, int, int) override;
    void openModule (int);   // usado tambien por las pruebas
private:
    Processor& proc;
    std::unique_ptr<juce::LookAndFeel_V4> lnf;
    std::unique_ptr<Content> content;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Editor)
};
}
