// Prueba sin DAW: carga, separa una selección con el motor real, escucha y exporta.
// Uso: STEMSLAB_HOME=<carpeta con engine/ y models/> plugin-test <cancion.wav> <salida>
#include "../Source/Processor.h"
#include <iostream>
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

#define CHECK(x) do { if (! (x)) { std::cout << "FALLA: " #x << std::endl; return 1; } } while (0)

int main (int, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File song (argv[1]), out (argv[2]);
    std::unique_ptr<juce::AudioProcessor> base (createPluginFilter());
    auto& p = dynamic_cast<StemsProcessor&> (*base);
    p.prepareToPlay (48000, 512);
    CHECK (p.load (song));
    p.selStart = (juce::int64) (1.0 * p.sourceRate);
    p.selEnd = (juce::int64) (3.5 * p.sourceRate);
    p.separate ({ "kick", "toploop", "drums" });
    while (p.isBusy()) juce::Thread::sleep (500);
    std::cout << p.status() << std::endl;
    CHECK (p.hasResult (0));

    p.togglePlay();
    juce::AudioBuffer<float> block (2, 512); juce::MidiBuffer midi;
    float peak = 0;
    for (int i = 0; i < 100; ++i) { block.clear(); p.processBlock (block, midi); peak = juce::jmax (peak, block.getMagnitude (0, 512)); }
    CHECK (peak > 0.01f);

    std::cout << p.exportTo (out, { 0, 5, 6 }, 0, 32, false) << std::endl;
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    for (auto& f : out.findChildFiles (juce::File::findFiles, false, "*.wav"))
    {
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
        CHECK (r != nullptr && r->sampleRate == p.sourceRate && r->lengthInSamples == p.selEnd - p.selStart);
        std::cout << "OK " << f.getFileName() << std::endl;
    }

    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    juce::Thread::sleep (100);
    const auto img = ed->createComponentSnapshot (ed->getLocalBounds());
    auto png = out.getChildFile ("ui.png").createOutputStream();
    juce::PNGImageFormat().writeImageToStream (img, *png);
    return 0;
}
