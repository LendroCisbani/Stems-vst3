// stems-engine: separa un WAV estéreo de 44,1 kHz. Corre fuera de Ableton.
// Uso: stems-engine <entrada.wav> <carpeta_salida> <carpeta_modelos> <stem,stem,...> [cpu]
#include <juce_audio_formats/juce_audio_formats.h>
#include <onnxruntime_cxx_api.h>
#include <iostream>
#include <set>
#include "Separate.h"

using sep::Stereo;

static juce::File statusFile; // el plugin lo lee para mostrar el progreso
static void say (const juce::String& s)
{
    std::cout << s.toRawUTF8() << std::endl;
    if (statusFile != juce::File()) statusFile.appendText (s.replaceCharacters ("\r\n", "  ") + "\n", false, false, "\n");
}

static Stereo readWav (const juce::File& f)
{
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatReader> r (wav.createReaderFor (f.createInputStream().release(), true));
    if (r == nullptr) throw std::runtime_error ("No se pudo leer el WAV de entrada");
    if (r->sampleRate != 44100.0) throw std::runtime_error ("La entrada tiene que ser de 44100 Hz");
    juce::AudioBuffer<float> b (2, (int) r->lengthInSamples);
    r->read (&b, 0, b.getNumSamples(), 0, true, true);
    Stereo s;
    for (int c = 0; c < 2; ++c) s[(size_t) c].assign (b.getReadPointer (c), b.getReadPointer (c) + b.getNumSamples());
    return s;
}

static void writeWav (const juce::File& f, const Stereo& s)
{
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> out = f.createOutputStream();
    juce::WavAudioFormat wav;
    auto w = out == nullptr ? nullptr : wav.createWriterFor (out, juce::AudioFormatWriterOptions()
               .withSampleRate (44100).withNumChannels (2).withBitsPerSample (32)
               .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    const float* ptr[] = { s[0].data(), s[1].data() };
    if (w == nullptr || ! w->writeFromFloatArrays (ptr, 2, (int) s[0].size()))
        throw std::runtime_error ("No se pudo escribir un stem (¿disco lleno?)");
}

struct Model
{
    Ort::Session session { nullptr };

    Model (Ort::Env& env, const juce::File& file, bool& useGpu)
    {
        auto open = [&] (bool gpu)
        {
            Ort::SessionOptions o;
            o.SetGraphOptimizationLevel (GraphOptimizationLevel::ORT_ENABLE_ALL);
            o.DisableMemPattern();
            o.DisableCpuMemArena();
            if (gpu)
            {
                OrtCUDAProviderOptions cuda {};
                cuda.arena_extend_strategy = 1; // no reservar VRAM de más
                cuda.gpu_mem_limit = SIZE_MAX;
                o.AppendExecutionProvider_CUDA (cuda);
            }
           #if JUCE_WINDOWS
            session = Ort::Session (env, file.getFullPathName().toWideCharPointer(), o);
           #else
            session = Ort::Session (env, file.getFullPathName().toRawUTF8(), o);
           #endif
        };
        if (useGpu)
        {
            try { open (true); return; }
            catch (const std::exception& e) { useGpu = false; say (juce::String ("AVISO Sin GPU, uso CPU (muy lento): ") + e.what()); }
        }
        open (false);
    }

    // entrada y salida float; devuelve la salida copiada
    std::vector<float> run (std::vector<float>& in, const std::vector<int64_t>& shape)
    {
        auto mem = Ort::MemoryInfo::CreateCpu (OrtArenaAllocator, OrtMemTypeDefault);
        auto tensor = Ort::Value::CreateTensor<float> (mem, in.data(), in.size(), shape.data(), shape.size());
        Ort::AllocatorWithDefaultOptions alloc;
        const auto inName = session.GetInputNameAllocated (0, alloc);
        const auto outName = session.GetOutputNameAllocated (0, alloc);
        const char* ins[] = { inName.get() };
        const char* outs[] = { outName.get() };
        auto result = session.Run (Ort::RunOptions { nullptr }, ins, &tensor, 1, outs, 1);
        const auto count = result[0].GetTensorTypeAndShapeInfo().GetElementCount();
        const float* p = result[0].GetTensorData<float>();
        return { p, p + count };
    }
};

// BS-RoFormer SW: el grafo devuelve máscaras complejas; orden de stems:
// bass, drums, other, vocals, guitar, piano
static std::vector<Stereo> mainBlock (Model& m, const Stereo& x)
{
    const sep::Spec spec[] = { sep::stft (x[0]), sep::stft (x[1]) };
    const int T = (int) (spec[0].size() / sep::bins), F = sep::bins * 2;
    std::vector<float> in ((size_t) F * T * 2);
    for (int f = 0; f < sep::bins; ++f)
        for (int c = 0; c < 2; ++c)
            for (int t = 0; t < T; ++t)
            {
                const auto v = spec[c][(size_t) f * T + t];
                const size_t i = ((size_t) (f * 2 + c) * T + t) * 2;
                in[i] = v.real(); in[i + 1] = v.imag();
            }
    const auto mask = m.run (in, { 1, F, T, 2 });
    std::vector<Stereo> out (6);
    for (size_t s = 0; s < 6; ++s)
        for (int c = 0; c < 2; ++c)
        {
            sep::Spec y (spec[c].size());
            for (int f = 0; f < sep::bins; ++f)
                for (int t = 0; t < T; ++t)
                {
                    const size_t i = ((s * F + (size_t) (f * 2 + c)) * T + t) * 2;
                    y[(size_t) f * T + t] = spec[c][(size_t) f * T + t] * std::complex<float> (mask[i], mask[i + 1]);
                }
            out[s][(size_t) c] = sep::istft (y);
        }
    return out;
}

// MDX23C DrumSep: canales [L re, L im, R re, R im], 1024 bins; salida kick, snare, toms, hh, ride, crash
static std::vector<Stereo> drumBlock (Model& m, const Stereo& x)
{
    constexpr int F = 1024;
    const sep::Spec spec[] = { sep::stft (x[0]), sep::stft (x[1]) };
    const int T = (int) (spec[0].size() / sep::bins);
    std::vector<float> in ((size_t) 4 * F * T);
    for (int c = 0; c < 2; ++c)
        for (int f = 0; f < F; ++f)
            for (int t = 0; t < T; ++t)
            {
                const auto v = spec[c][(size_t) f * T + t];
                in[((size_t) (2 * c) * F + f) * T + t] = v.real();
                in[((size_t) (2 * c + 1) * F + f) * T + t] = v.imag();
            }
    const auto res = m.run (in, { 1, 4, F, T });
    std::vector<Stereo> out (6);
    for (size_t s = 0; s < 6; ++s)
        for (int c = 0; c < 2; ++c)
        {
            sep::Spec y ((size_t) sep::bins * T);
            for (int f = 0; f < F; ++f)
                for (int t = 0; t < T; ++t)
                {
                    const size_t base = s * 4 * F * T;
                    y[(size_t) f * T + t] = { res[base + ((size_t) (2 * c) * F + f) * T + t],
                                              res[base + ((size_t) (2 * c + 1) * F + f) * T + t] };
                }
            out[s][(size_t) c] = sep::istft (y);
        }
    return out;
}

static int run (const juce::StringArray& args)
{
    if (args.size() < 4) { say ("ERROR Uso: entrada salida modelos stems [cpu]"); return 2; }
    const juce::File input (args[0]), outDir (args[1]), models (args[2]);
    std::set<juce::String> wanted;
    for (auto& s : juce::StringArray::fromTokens (args[3], ",", "")) wanted.insert (s);
    bool gpu = ! (args.size() > 4 && args[4] == "cpu");
    outDir.createDirectory();
    statusFile = outDir.getChildFile ("status.txt");

    const juce::StringArray drumParts { "kick", "snare", "toms", "hihat", "platillos", "toploop" };
    bool needDrumStage = false;
    for (auto& d : drumParts) needDrumStage = needDrumStage || wanted.count (d) > 0;
    const double mainShare = needDrumStage ? 0.75 : 1.0;

    const auto mix = readWav (input);
    Ort::Env env (ORT_LOGGING_LEVEL_ERROR, "stems");
    std::vector<Stereo> stems;
    {
        say ("ESTADO Cargando el separador principal");
        Model m (env, models.getChildFile ("main.onnx"), gpu);
        say (gpu ? "ESTADO Separando (GPU)" : "ESTADO Separando (CPU)");
        stems = sep::chunked (mix, sep::hop * 689, 6,
                              [&] (const Stereo& b) { return mainBlock (m, b); },
                              [&] (double p) { say ("PROGRESO " + juce::String (p * mainShare, 3)); });
    } // libera la VRAM antes del segundo modelo

    const char* names[] = { "bass", "drums", "other", "vocal", "guitarra", "piano" };
    for (int i = 0; i < 6; ++i)
        if (wanted.count (names[i])) writeWav (outDir.getChildFile (juce::String (names[i]) + ".wav"), stems[(size_t) i]);

    if (needDrumStage)
    {
        say (juce::String::fromUTF8 ("ESTADO Separando la batería"));
        Model m (env, models.getChildFile ("drumsep.onnx"), gpu);
        auto parts = sep::chunked (stems[1], sep::hop * 255, 6,
                                   [&] (const Stereo& b) { return drumBlock (m, b); },
                                   [&] (double p) { say ("PROGRESO " + juce::String (mainShare + p * (1 - mainShare), 3)); });
        auto save = [&] (const char* n, const Stereo& s) { if (wanted.count (n)) writeWav (outDir.getChildFile (juce::String (n) + ".wav"), s); };
        save ("kick", parts[0]); save ("snare", parts[1]); save ("toms", parts[2]); save ("hihat", parts[3]);
        Stereo cymbals = parts[4], top = stems[1];
        for (int c = 0; c < 2; ++c)
            for (size_t i = 0; i < top[(size_t) c].size(); ++i)
            {
                cymbals[(size_t) c][i] += parts[5][(size_t) c][i];
                top[(size_t) c][i] -= parts[0][(size_t) c][i];
            }
        save ("platillos", cymbals); save ("toploop", top);
    }
    say ("LISTO");
    return 0;
}

#if JUCE_WINDOWS
int wmain (int argc, wchar_t** argv)
#else
int main (int argc, char** argv)
#endif
{
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (juce::String (argv[i]));
    try { return run (args); }
    catch (const std::exception& e) { say (juce::String ("ERROR ") + juce::String::fromUTF8 (e.what())); return 1; }
}
