#include "Processor.h"

static juce::String u (const char* s) { return juce::String::fromUTF8 (s); }
static const juce::Colour bg (0xff141416), panel (0xff1f1f23), accent (0xff3d7bff);

class Waveform : public juce::Component
{
public:
    explicit Waveform (StemsProcessor& p) : proc (p) {}
    void rebuild()
    {
        peaks.assign (1000, 0.0f);
        const int n = proc.source.getNumSamples();
        if (n > 0)
            for (size_t i = 0; i < peaks.size(); ++i)
            {
                const int a = (int) (n * (juce::int64) i / (juce::int64) peaks.size());
                const int b = juce::jmax (a + 1, (int) (n * (juce::int64) (i + 1) / (juce::int64) peaks.size()));
                peaks[i] = proc.source.getMagnitude (a, juce::jmin (b, n) - a);
            }
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (panel);
        const int n = proc.source.getNumSamples();
        if (n == 0) { g.setColour (juce::Colours::grey); g.drawText (u ("Arrastrá una canción acá"), getLocalBounds(), juce::Justification::centred); return; }
        const float w = (float) getWidth(), h = (float) getHeight();
        const float x0 = w * (float) proc.selStart / (float) n, x1 = w * (float) proc.selEnd / (float) n;
        g.setColour (accent.withAlpha (0.25f));
        g.fillRect (x0, 0.0f, x1 - x0, h);
        for (int x = 0; x < getWidth(); ++x)
        {
            const float v = juce::jmin (1.0f, peaks[(size_t) (x * (int) peaks.size() / getWidth())]) * h * 0.48f;
            g.setColour ((float) x >= x0 && (float) x <= x1 ? accent : juce::Colour (0xff55555c));
            g.drawVerticalLine (x, h / 2 - v, h / 2 + v + 1);
        }
        auto t = [this] (juce::int64 s) { const double v = (double) s / proc.sourceRate; return juce::String ((int) v / 60) + ":" + juce::String (std::fmod (v, 60.0), 2).paddedLeft ('0', 5); };
        g.setColour (juce::Colours::white);
        g.drawText (u ("Selección ") + t (proc.selStart) + " - " + t (proc.selEnd), getLocalBounds().reduced (6, 3), juce::Justification::topRight);
        if (proc.playing)
        {
            const float px = x0 + w * (float) (proc.previewSeconds() * proc.sourceRate) / (float) n;
            g.fillRect (px, 0.0f, 1.5f, h);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { anchor = at (e.x); }
    void mouseDrag (const juce::MouseEvent& e) override { select (anchor, at (e.x)); }
    void mouseDoubleClick (const juce::MouseEvent&) override { select (0, proc.source.getNumSamples()); }
private:
    juce::int64 at (int x) const { return (juce::int64) (juce::jlimit (0.0, 1.0, (double) x / getWidth()) * proc.source.getNumSamples()); }
    void select (juce::int64 a, juce::int64 b)
    {
        if (proc.isBusy() || std::abs (b - a) < proc.sourceRate / 10) return;
        proc.selStart = juce::jmin (a, b); proc.selEnd = juce::jmax (a, b);
        repaint();
    }
    StemsProcessor& proc;
    std::vector<float> peaks;
    juce::int64 anchor = 0;
};

class DragHandle : public juce::Component
{
public:
    std::function<juce::File()> file;
    void paint (juce::Graphics& g) override
    {
        g.setColour (isEnabled() ? accent.withAlpha (0.35f) : panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 4);
        g.setColour (isEnabled() ? juce::Colours::white : juce::Colours::grey);
        g.drawText (u ("Arrastrar"), getLocalBounds(), juce::Justification::centred);
    }
    void mouseDrag (const juce::MouseEvent&) override
    {
        if (! isEnabled() || dragging) return;
        const auto f = file();
        if (! f.existsAsFile()) return;
        dragging = juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this, [this] { dragging = false; });
    }
private:
    bool dragging = false;
};

struct StemRow : juce::Component
{
    juce::ToggleButton tick;
    juce::TextButton solo { "Solo" };
    juce::Slider volume { juce::Slider::LinearHorizontal, juce::Slider::NoTextBox };
    DragHandle drag;
    void resized() override
    {
        auto r = getLocalBounds().reduced (0, 2);
        tick.setBounds (r.removeFromLeft (200));
        drag.setBounds (r.removeFromRight (90));
        r.removeFromRight (8);
        solo.setBounds (r.removeFromLeft (54));
        volume.setBounds (r);
    }
};

class StemsEditor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget,
                    public juce::DragAndDropContainer, private juce::Timer
{
public:
    explicit StemsEditor (StemsProcessor& p) : AudioProcessorEditor (p), proc (p), wave (p), bar (progress)
    {
        for (auto* c : std::initializer_list<juce::Component*> { &loadButton, &separateButton, &playButton, &abButton, &allButton,
                                                                  &exportButton, &rate, &bits, &mixDown, &wave, &bar, &status })
            addAndMakeVisible (c);
        for (int i = 0; i < numStems; ++i)
        {
            auto& r = rows[(size_t) i];
            addAndMakeVisible (r);
            for (auto* c : std::initializer_list<juce::Component*> { &r.tick, &r.solo, &r.volume, &r.drag }) r.addAndMakeVisible (c);
            r.tick.setButtonText (u (stemInfo[i].name));
            r.tick.setToggleState (proc.enabled[(size_t) i], juce::dontSendNotification);
            r.tick.onClick = [this, i] { proc.enabled[(size_t) i] = rows[(size_t) i].tick.getToggleState(); };
            r.solo.setClickingTogglesState (false);
            r.solo.onClick = [this, i] { proc.solo = proc.solo == i ? -1 : i; };
            r.volume.setRange (0.0, 1.5); r.volume.setValue (proc.gain[(size_t) i], juce::dontSendNotification);
            r.volume.setDoubleClickReturnValue (true, 1.0);
            r.volume.onValueChange = [this, i] { proc.gain[(size_t) i] = (float) rows[(size_t) i].volume.getValue(); };
            r.drag.file = [this, i] { return proc.fileForDrag (i); };
        }
        loadButton.onClick = [this] { chooseFile(); };
        separateButton.onClick = [this]
        {
            if (proc.isBusy()) { proc.cancel(); return; }
            juce::StringArray ids;
            for (int i = 0; i < numStems; ++i) if (rows[(size_t) i].tick.getToggleState()) ids.add (stemInfo[i].id);
            proc.separate (ids);
        };
        playButton.onClick = [this] { proc.togglePlay(); };
        abButton.onClick = [this] { proc.listenOriginal = ! proc.listenOriginal; };
        allButton.onClick = [this]
        {
            bool any = false;
            for (auto& r : rows) any = any || ! r.tick.getToggleState();
            for (auto& r : rows) r.tick.setToggleState (any, juce::sendNotification);
        };
        exportButton.onClick = [this] { chooseFolder(); };
        rate.addItem ("Frecuencia original", 1); rate.addItem ("44100 Hz", 44100); rate.addItem ("48000 Hz", 48000); rate.addItem ("96000 Hz", 96000);
        rate.setSelectedId (1);
        bits.addItem ("32 bits float", 32); bits.addItem ("24 bits", 24); bits.setSelectedId (32);
        mixDown.setButtonText ("Unir en un archivo");
        status.setJustificationType (juce::Justification::centredLeft);
        status.setMinimumHorizontalScale (1.0f);
        wave.rebuild();
        seen = proc.version;
        setSize (640, 640);
        timerCallback();
        startTimerHz (20);
    }

    void paint (juce::Graphics& g) override { g.fillAll (bg); }
    void resized() override
    {
        auto r = getLocalBounds().reduced (14);
        auto top = r.removeFromTop (30);
        loadButton.setBounds (top.removeFromLeft (110));
        top.removeFromLeft (8);
        separateButton.setBounds (top.removeFromLeft (130));
        top.removeFromLeft (8);
        allButton.setBounds (top.removeFromLeft (150));
        abButton.setBounds (top.removeFromRight (130));
        top.removeFromRight (8);
        playButton.setBounds (top.removeFromRight (80));
        r.removeFromTop (8);
        wave.setBounds (r.removeFromTop (110));
        r.removeFromTop (6);
        bar.setBounds (r.removeFromTop (16));
        status.setBounds (r.removeFromTop (44));
        for (auto& row : rows) row.setBounds (r.removeFromTop (30));
        r.removeFromTop (8);
        auto bottom = r.removeFromTop (28);
        exportButton.setBounds (bottom.removeFromRight (110));
        rate.setBounds (bottom.removeFromLeft (170));
        bottom.removeFromLeft (8);
        bits.setBounds (bottom.removeFromLeft (130));
        bottom.removeFromLeft (8);
        mixDown.setBounds (bottom);
    }

    bool isInterestedInFileDrag (const juce::StringArray& f) override
    {
        return f.size() == 1 && juce::File (f[0]).hasFileExtension ("wav;mp3;flac;aif;aiff")
            && ! juce::File (f[0]).isAChildOf (juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("StemsLab"));
    }
    void filesDropped (const juce::StringArray& f, int, int) override { proc.load (juce::File (f[0])); }

private:
    void chooseFile()
    {
        chooser = std::make_unique<juce::FileChooser> (u ("Elegí una canción"), juce::File(), "*.wav;*.mp3;*.flac;*.aif;*.aiff");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& c) { if (c.getResult().existsAsFile()) proc.load (c.getResult()); });
    }
    void chooseFolder()
    {
        chooser = std::make_unique<juce::FileChooser> (u ("Carpeta donde exportar"));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& c)
        {
            if (c.getResult() == juce::File()) return;
            juce::Array<int> which;
            for (int i = 0; i < numStems; ++i) if (rows[(size_t) i].tick.getToggleState()) which.add (i);
            const double sr = rate.getSelectedId() == 1 ? 0.0 : (double) rate.getSelectedId();
            note = proc.exportTo (c.getResult().getChildFile (proc.sourceFile.getFileNameWithoutExtension() + "_stems"),
                                  which, sr, bits.getSelectedId(), mixDown.getToggleState());
            noteTicks = 160;
        });
    }
    void timerCallback() override
    {
        if (seen != proc.version)
        {
            seen = proc.version;
            wave.rebuild();
            for (int i = 0; i < numStems; ++i)
                if (proc.hasResult (i)) rows[(size_t) i].tick.setToggleState (proc.enabled[(size_t) i], juce::dontSendNotification);
        }
        const bool busy = proc.isBusy();
        bool any = false;
        for (int i = 0; i < numStems; ++i)
        {
            const bool has = ! busy && proc.hasResult (i);
            any = any || has;
            auto& r = rows[(size_t) i];
            r.solo.setEnabled (has); r.volume.setEnabled (has); r.drag.setEnabled (has);
            r.solo.setToggleState (proc.solo == i, juce::dontSendNotification);
            r.tick.setEnabled (! busy);
        }
        separateButton.setButtonText (busy ? "Cancelar" : "Separar");
        separateButton.setEnabled (busy || proc.source.getNumSamples() > 0);
        loadButton.setEnabled (! busy);
        playButton.setEnabled (any); abButton.setEnabled (any); exportButton.setEnabled (any);
        playButton.setButtonText (proc.playing ? "Parar" : "Escuchar");
        abButton.setButtonText (proc.listenOriginal ? "A: Original" : "B: Stems");
        progress = proc.progressValue();
        bar.setVisible (busy);
        if (noteTicks > 0) --noteTicks;
        status.setText (noteTicks > 0 ? note : proc.status(), juce::dontSendNotification);
        wave.repaint();
    }

    StemsProcessor& proc;
    Waveform wave;
    double progress = 0;
    juce::ProgressBar bar;
    juce::TextButton loadButton { "Cargar" }, separateButton { "Separar" }, playButton { "Escuchar" }, abButton { "B: Stems" },
                     allButton { "Tildar / destildar" }, exportButton { "Exportar" };
    juce::ComboBox rate, bits;
    juce::ToggleButton mixDown;
    juce::Label status;
    std::array<StemRow, numStems> rows;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String note;
    int noteTicks = 0, seen = 0;
};

juce::AudioProcessorEditor* StemsProcessor::createEditor() { return new StemsEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StemsProcessor(); }
