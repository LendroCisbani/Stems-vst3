// Módulo 0: pasa el audio sin tocarlo y captura la pista a WAV 32 bits float.
// Todavía NO separa stems.
#include <juce_audio_utils/juce_audio_utils.h>

class CaptureProcessor : public juce::AudioProcessor
{
public:
    CaptureProcessor()
        : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo(), true)
                                           .withOutput ("Out", juce::AudioChannelSet::stereo(), true))
    { disk.startThread(); }

    ~CaptureProcessor() override { stopCapture(); }

    // Hilo de interfaz: crea el archivo y deja la captura esperando al transporte.
    bool arm()
    {
        stopCapture();
        if (sampleRate <= 0) return false;
        auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("StemsCapture");
        if (! dir.createDirectory()) return false;
        auto f = dir.getNonexistentChildFile ("captura_" + juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S"), ".wav");
        std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
        if (out == nullptr) return false;
        juce::WavAudioFormat wav;
        auto w = wav.createWriterFor (out, juce::AudioFormatWriterOptions()
                     .withSampleRate (sampleRate).withNumChannels (getTotalNumInputChannels())
                     .withBitsPerSample (32)
                     .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
        if (w == nullptr) return false;
        auto threaded = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (w.release(), disk, 1 << 19);
        const juce::SpinLock::ScopedLockType sl (lock);
        writer = std::move (threaded);
        file = f; written = 0; startSample = -1; expected = -1; failed = false; finished = false;
        return true;
    }

    // Hilo de interfaz: vacía el buffer a disco y cierra el WAV.
    void stopCapture()
    {
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> old;
        { const juce::SpinLock::ScopedLockType sl (lock); old = std::move (writer); }
    }

    void prepareToPlay (double sr, int) override
    {
        if (sr != sampleRate) stopCapture(); // un WAV no puede cambiar de frecuencia a mitad
        sampleRate = sr;
    }
    void releaseResources() override {}

    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        auto in = l.getMainInputChannelSet();
        return in == l.getMainOutputChannelSet()
            && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
    }

    // Hilo de audio: sin reservas de memoria, sin disco, sin esperas.
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        const juce::SpinLock::ScopedTryLockType sl (lock);
        if (! sl.isLocked() || writer == nullptr || finished) return;

        bool playing = false; juce::int64 pos = -1;
        if (auto* ph = getPlayHead())
            if (auto p = ph->getPosition())
            {
                playing = p->getIsPlaying();
                if (auto t = p->getTimeInSamples()) pos = *t;
            }

        const bool jumped = expected >= 0 && pos != expected; // loop o salto del cursor
        if (! playing || jumped) { if (written > 0) finished = true; return; }

        if (startSample < 0) startSample = pos;
        expected = pos >= 0 ? pos + buffer.getNumSamples() : -1;
        if (writer->write (buffer.getArrayOfReadPointers(), buffer.getNumSamples()))
            written += buffer.getNumSamples();
        else { failed = true; finished = true; } // el disco no alcanzó: la toma no sirve
    }

    juce::String status()
    {
        if (failed) return "Error: se perdieron muestras. Volve a capturar.";
        if (file == juce::File()) return "Listo para capturar.";
        const auto secs = juce::String (sampleRate > 0 ? (double) written.load() / sampleRate : 0.0, 1) + " s";
        if (finished) return "Capturado: " + secs + "\n" + file.getFullPathName();
        return written > 0 ? "Capturando: " + secs : "Armado. Dale Play en Live.";
    }

    bool isFinished() const { return finished; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Stems Capture"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

private:
    juce::TimeSliceThread disk { "capture-disk" };
    juce::SpinLock lock;
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
    juce::File file;
    double sampleRate = 0;
    std::atomic<juce::int64> written { 0 };
    juce::int64 startSample = -1, expected = -1;
    std::atomic<bool> failed { false }, finished { false };
};

class CaptureEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit CaptureEditor (CaptureProcessor& p) : AudioProcessorEditor (p), proc (p)
    {
        addAndMakeVisible (armButton); addAndMakeVisible (stopButton); addAndMakeVisible (label);
        label.setJustificationType (juce::Justification::centred);
        armButton.onClick = [this] { if (! proc.arm()) label.setText ("No se pudo crear el WAV.", juce::dontSendNotification); else startTimerHz (10); };
        stopButton.onClick = [this] { proc.stopCapture(); label.setText ("Captura cerrada.", juce::dontSendNotification); stopTimer(); };
        setSize (460, 170);
        startTimerHz (10);
    }
    void paint (juce::Graphics& g) override { g.fillAll (juce::Colour (0xff141416)); }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        auto top = r.removeFromTop (36);
        armButton.setBounds (top.removeFromLeft (top.getWidth() / 2).reduced (4, 0));
        stopButton.setBounds (top.reduced (4, 0));
        label.setBounds (r);
    }
private:
    void timerCallback() override
    {
        label.setText (proc.status(), juce::dontSendNotification);
        if (proc.isFinished()) proc.stopCapture();
    }
    CaptureProcessor& proc;
    juce::TextButton armButton { "Capturar" }, stopButton { "Detener" };
    juce::Label label;
};

juce::AudioProcessorEditor* CaptureProcessor::createEditor() { return new CaptureEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new CaptureProcessor(); }
