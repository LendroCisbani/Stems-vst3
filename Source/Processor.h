#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include "Dsp.h"

struct StemInfo { const char* id; const char* name; };
inline constexpr StemInfo stemInfo[] = {
    { "kick", "Kick" }, { "snare", "Snare" }, { "hihat", "Hi-hat" }, { "toms", "Toms" }, { "platillos", "Platillos" },
    { "toploop", "Top loop (sin kick)" }, { "drums", "Drums (completa)" }, { "bass", "Bass" }, { "vocal", "Vocal" },
    { "other", "Synths y otros" }, { "guitarra", "Guitarra" }, { "piano", "Piano" } };
inline constexpr int numStems = (int) std::size (stemInfo);

using Audio = juce::AudioBuffer<float>;

inline Audio resampleBuffer (const Audio& in, double from, double to, juce::int64 outLen = -1)
{
    if (outLen < 0) outLen = (juce::int64) std::llround (in.getNumSamples() * to / from);
    Audio out (2, (int) outLen);
    for (int c = 0; c < 2; ++c)
    {
        const auto v = dsp::resample (in.getReadPointer (juce::jmin (c, in.getNumChannels() - 1)), in.getNumSamples(),
                                      juce::roundToInt (from), juce::roundToInt (to), outLen);
        out.copyFrom (c, 0, v.data(), (int) outLen);
    }
    return out;
}

inline bool writeWav (const juce::File& f, const Audio& a, double rate, int bits)
{
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
    if (out == nullptr) return false;
    juce::WavAudioFormat wav;
    auto w = wav.createWriterFor (out, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (a.getNumChannels())
               .withBitsPerSample (bits).withSampleFormat (bits == 32 ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                                      : juce::AudioFormatWriterOptions::SampleFormat::integral));
    return w != nullptr && w->writeFromAudioSampleBuffer (a, 0, a.getNumSamples());
}

class StemsProcessor : public juce::AudioProcessor, private juce::Thread
{
public:
    StemsProcessor()
        : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo(), true)
                                           .withOutput ("Out", juce::AudioChannelSet::stereo(), true)),
          juce::Thread ("stems-job")
    {
        for (auto& g : gain) g = 1.0f;
        for (auto& e : enabled) e = false;
    }
    ~StemsProcessor() override { cancel(); }

    static juce::File home()
    {
        const auto env = juce::SystemStats::getEnvironmentVariable ("STEMSLAB_HOME", {});
        if (env.isNotEmpty()) return juce::File (env);
       #if JUCE_WINDOWS
        return juce::File::getSpecialLocation (juce::File::windowsLocalAppData).getChildFile ("StemsLab");
       #else
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("StemsLab");
       #endif
    }

    bool isBusy() const { return isThreadRunning(); }

    // ---- archivo y selección (hilo de interfaz) ----
    bool load (const juce::File& f)
    {
        if (isBusy()) return false;
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
        if (r == nullptr || r->lengthInSamples < 1 || r->lengthInSamples > (juce::int64) (r->sampleRate * 1200))
        { setStatus (juce::String::fromUTF8 ("No se pudo abrir (formato no soportado o más de 20 minutos).")); return false; }
        Audio a (2, (int) r->lengthInSamples);
        r->read (&a, 0, a.getNumSamples(), 0, true, true);
        if (r->numChannels == 1) a.copyFrom (1, 0, a, 0, 0, a.getNumSamples());
        playing = false;
        { const juce::ScopedLock sl (dataLock); source = std::move (a); sourceRate = r->sampleRate; sourceFile = f;
          results.clear(); resultStart = 0; resultEnd = 0; dragDir = juce::File(); }
        selStart = 0; selEnd = source.getNumSamples();
        setPreview (nullptr);
        ++version;
        setStatus ("Marcá una parte (o dejá todo), tildá los stems y tocá Separar.");
        return true;
    }

    // ---- separación ----
    void separate (const juce::StringArray& ids)
    {
        if (isBusy() || source.getNumSamples() == 0) return;
        if (ids.isEmpty()) { setStatus ("Tildá al menos un stem."); return; }
        if (selEnd - selStart < sourceRate / 10) { setStatus ("La selección es demasiado corta."); return; }
        playing = false;
        requested = ids;
        progress = 0.0;
        setStatus ("Preparando el audio");
        startThread();
    }

    void cancel()
    {
        stopThread (20000); // el propio hilo de trabajo cierra el motor
    }

    juce::String status() const { const juce::ScopedLock sl (statusLock); return statusText; }
    double progressValue() const { return progress; }
    bool hasResult (int i) const { const juce::ScopedLock sl (dataLock); return results.count (stemInfo[i].id) > 0; }

    // ---- escucha ----
    struct Preview { Audio original; std::array<Audio, numStems> stems; };

    void togglePlay() { if (playing) { playing = false; return; } position = 0; playing = true; }
    std::atomic<bool> playing { false }, listenOriginal { false };
    std::atomic<int> position { 0 }, solo { -1 }, version { 0 };
    std::array<std::atomic<float>, numStems> gain;
    std::array<std::atomic<bool>, numStems> enabled;
    juce::int64 selStart = 0, selEnd = 0;
    Audio source;
    double sourceRate = 44100;
    juce::File sourceFile;

    double previewSeconds() const { return hostRate > 0 ? position / hostRate : 0; }

    // ---- exportación ----
    // Devuelve un mensaje para el usuario. Todos los archivos salen con el mismo inicio y largo.
    juce::String exportTo (const juce::File& dir, const juce::Array<int>& which, double rate, int bits, bool mixDown)
    {
        const juce::ScopedLock sl (dataLock);
        if (rate <= 0) rate = sourceRate;
        if (! dir.createDirectory()) return "No se pudo crear la carpeta.";
        const auto base = sourceFile.getFileNameWithoutExtension();
        Audio mix; int written = 0; bool clipped = false;
        for (int i : which)
        {
            auto it = results.find (stemInfo[i].id);
            if (it == results.end()) continue;
            if (mixDown)
            {
                if (mix.getNumSamples() == 0) mix.makeCopyOf (it->second);
                else for (int c = 0; c < 2; ++c) mix.addFrom (c, 0, it->second, c, 0, mix.getNumSamples());
                continue;
            }
            const auto a = resampleBuffer (it->second, sourceRate, rate);
            clipped = clipped || (bits != 32 && a.getMagnitude (0, a.getNumSamples()) > 1.0f);
            if (! writeWav (dir.getChildFile (base + " - " + stemInfo[i].name + ".wav"), a, rate, bits))
                return "Error al escribir. Revisá el espacio en disco.";
            ++written;
        }
        if (mixDown && mix.getNumSamples() > 0)
        {
            const auto a = resampleBuffer (mix, sourceRate, rate);
            clipped = bits != 32 && a.getMagnitude (0, a.getNumSamples()) > 1.0f;
            if (! writeWav (dir.getChildFile (base + " - mezcla.wav"), a, rate, bits)) return "Error al escribir.";
            ++written;
        }
        if (written == 0) return "No hay stems separados y tildados para exportar.";
        return juce::String (written) + " archivo(s) en " + dir.getFullPathName()
             + (clipped ? juce::String::fromUTF8 ("\nOJO: hay picos recortados. Exportá en 32 bits float.") : juce::String());
    }

    // Archivo persistente para arrastrar a Live (32 bits float, frecuencia original).
    juce::File fileForDrag (int i)
    {
        const juce::ScopedLock sl (dataLock);
        auto it = results.find (stemInfo[i].id);
        if (it == results.end()) return {};
        if (dragDir == juce::File())
            dragDir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("StemsLab")
                        .getNonexistentChildFile (sourceFile.getFileNameWithoutExtension() + "_"
                                                  + juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S"), "");
        dragDir.createDirectory();
        auto f = dragDir.getChildFile (sourceFile.getFileNameWithoutExtension() + " - " + stemInfo[i].name + ".wav");
        if (! f.existsAsFile() && ! writeWav (f, it->second, sourceRate, 32)) return {};
        return f;
    }

    // ---- audio ----
    void prepareToPlay (double sr, int) override
    {
        if (sr != hostRate) { hostRate = sr; playing = false; rebuildPreview(); }
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        auto in = l.getMainInputChannelSet();
        return in == l.getMainOutputChannelSet() && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
    }

    // Sin reservas de memoria ni esperas. Si no se está escuchando, el audio pasa intacto.
    void processBlock (Audio& buffer, juce::MidiBuffer&) override
    {
        if (! playing) return;
        const juce::SpinLock::ScopedTryLockType sl (previewLock);
        if (! sl.isLocked() || preview == nullptr) return;
        const int len = preview->original.getNumSamples(), start = position, n = juce::jmin (buffer.getNumSamples(), len - start);
        buffer.clear();
        if (n <= 0) { playing = false; return; }
        auto add = [&] (const Audio& a, float g)
        {
            if (a.getNumSamples() < start + n) return;
            for (int c = 0; c < buffer.getNumChannels(); ++c) buffer.addFrom (c, 0, a, c, start, n, g);
        };
        if (listenOriginal) add (preview->original, 1.0f);
        else
        {
            const int s = solo;
            for (int i = 0; i < numStems; ++i)
                if (s >= 0 ? i == s : enabled[(size_t) i].load()) add (preview->stems[(size_t) i], gain[(size_t) i]);
        }
        position = start + n;
        if (start + n >= len) position = 0; // repite la selección
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "StemsLab"; }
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
    void setStatus (const juce::String& s) { const juce::ScopedLock sl (statusLock); statusText = s; }
    void setStatus (const char* s) { setStatus (juce::String::fromUTF8 (s)); }

    void setPreview (std::unique_ptr<Preview> p)
    {
        const juce::SpinLock::ScopedLockType sl (previewLock);
        preview.swap (p);
        position = 0;
    } // el anterior se libera acá, fuera del hilo de audio

    void rebuildPreview()
    {
        const juce::ScopedLock sl (dataLock);
        if (hostRate <= 0 || results.empty()) { setPreview (nullptr); return; }
        auto p = std::make_unique<Preview>();
        Audio sel (2, (int) (resultEnd - resultStart));
        for (int c = 0; c < 2; ++c) sel.copyFrom (c, 0, source, c, (int) resultStart, sel.getNumSamples());
        p->original = resampleBuffer (sel, sourceRate, hostRate);
        for (int i = 0; i < numStems; ++i)
        {
            auto it = results.find (stemInfo[i].id);
            if (it != results.end()) p->stems[(size_t) i] = resampleBuffer (it->second, sourceRate, hostRate, p->original.getNumSamples());
        }
        setPreview (std::move (p));
    }

    void run() override
    {
        const auto engine = home().getChildFile ("engine").getChildFile (
           #if JUCE_WINDOWS
            "stems-engine.exe");
           #else
            "stems-engine");
           #endif
        const auto models = home().getChildFile ("models");
        if (! engine.existsAsFile() || ! models.getChildFile ("BS-Roformer-SW.ckpt").existsAsFile()
            || ! models.getChildFile ("MDX23C-DrumSep-aufr33-jarredou.ckpt").existsAsFile())
        { setStatus ("Falta el motor o los modelos. Corré instalar.bat.\n" + home().getFullPathName()); return; }

        const auto job = juce::File::getSpecialLocation (juce::File::tempDirectory)
                           .getNonexistentChildFile ("stemslab_job", "");
        if (! job.createDirectory()) { setStatus ("No se pudo crear la carpeta temporal."); return; }
        struct Cleanup { juce::File f; ~Cleanup() { f.deleteRecursively(); } } cleanup { job };

        // Se procesa la selección con 4 s de contexto a cada lado y después se recorta.
        const juce::int64 ctx = (juce::int64) (4 * sourceRate), start = selStart, end = selEnd,
                          cs = juce::jmax ((juce::int64) 0, start - ctx), ce = juce::jmin ((juce::int64) source.getNumSamples(), end + ctx);
        Audio segment (2, (int) (ce - cs));
        for (int c = 0; c < 2; ++c) segment.copyFrom (c, 0, source, c, (int) cs, segment.getNumSamples());
        const auto in = job.getChildFile ("in.wav");
        if (! writeWav (in, resampleBuffer (segment, sourceRate, 44100), 44100, 32)) { setStatus ("No se pudo escribir el audio temporal."); return; }
        if (threadShouldExit()) return;

        juce::ChildProcess child;
        juce::StringArray args { engine.getFullPathName(), in.getFullPathName(), job.getFullPathName(),
                                 models.getFullPathName(), requested.joinIntoString (",") };
        if (! child.start (args, 0)) { setStatus ("No se pudo iniciar el motor."); return; }

        juce::String error, warning;
        bool ok = false;
        int seenLines = 0;
        const auto statusFile = job.getChildFile ("status.txt");
        auto readStatus = [&]
        {
            const auto content = statusFile.loadFileAsString();
            auto lines = juce::StringArray::fromLines (content.upToLastOccurrenceOf ("\n", false, false));
            for (; seenLines < lines.size(); ++seenLines)
            {
                const auto& text = lines[seenLines];
                if (text.startsWith ("PROGRESO ")) progress = text.substring (9).getDoubleValue();
                else if (text.startsWith ("ESTADO ")) setStatus (text.substring (7) + (warning.isEmpty() ? juce::String() : "\n" + warning));
                else if (text.startsWith ("AVISO ")) warning = text.substring (6);
                else if (text.startsWith ("ERROR ")) error = text.substring (6);
                else if (text == "LISTO") ok = true;
            }
        };
        while (child.isRunning())
        {
            if (threadShouldExit()) { child.kill(); child.waitForProcessToFinish (10000); setStatus ("Cancelado."); return; }
            readStatus();
            wait (200);
        }
        readStatus();
        if (! ok) { setStatus (juce::String::fromUTF8 ("Falló la separación: ") + (error.isNotEmpty() ? error : juce::String::fromUTF8 ("el motor se cerró (¿falta de memoria?)"))); return; }

        std::map<juce::String, Audio> out;
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        for (auto& id : requested)
        {
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (job.getChildFile (id + ".wav")));
            if (r == nullptr) { setStatus ("Falta el stem " + id); return; }
            Audio a (2, (int) r->lengthInSamples);
            r->read (&a, 0, a.getNumSamples(), 0, true, true);
            const auto back = resampleBuffer (a, 44100, sourceRate, segment.getNumSamples());
            Audio cut (2, (int) (end - start));
            for (int c = 0; c < 2; ++c) cut.copyFrom (c, 0, back, c, (int) (start - cs), cut.getNumSamples());
            out[id] = std::move (cut);
        }
        { const juce::ScopedLock sl (dataLock); results = std::move (out); resultStart = start; resultEnd = end; dragDir = juce::File(); }
        for (int i = 0; i < numStems; ++i) enabled[(size_t) i] = requested.contains (stemInfo[i].id);
        solo = -1;
        rebuildPreview();
        progress = 1.0;
        setStatus (juce::String::fromUTF8 ("Listo. Escuchá, arrastrá a Live o exportá.") + (warning.isEmpty() ? juce::String() : "\n" + warning));
        ++version;
    }

    juce::CriticalSection dataLock, statusLock;
    juce::SpinLock previewLock;
    std::unique_ptr<Preview> preview;
    std::map<juce::String, Audio> results;
    juce::int64 resultStart = 0, resultEnd = 0;
    juce::StringArray requested;
    juce::String statusText { juce::String::fromUTF8 ("Arrastrá una canción acá o tocá Cargar.") };
    std::atomic<double> progress { 0.0 };
    double hostRate = 0;
    juce::File dragDir;
};
