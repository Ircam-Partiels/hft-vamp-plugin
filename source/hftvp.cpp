#include "hftvp.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <ggml.h>
#include <hft_transformer.h>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vamp-sdk/PluginAdapter.h>
#include <vector>

#if !defined(_WIN32)
#include <dlfcn.h>
#else
// Prevents Windows.h from defining the min and max macros that break std::min and std::max.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

std::string Hftvp::toUtf8(std::filesystem::path const& path)
{
    auto const u8 = path.u8string();
    return std::string(u8.cbegin(), u8.cend());
}

// The functions of std::filesystem are used with error codes because an
// exception must not cross the C interface of the Vamp plugin.
static std::filesystem::path getContentsDir()
{
    static auto const dir = []() -> std::filesystem::path
    {
        std::error_code ec;
#if !defined(_WIN32)
        Dl_info info;
        if(dladdr(reinterpret_cast<void const*>(&getContentsDir), &info) != 0 && info.dli_fname != nullptr)
        {
            auto const path = std::filesystem::absolute(std::filesystem::path(info.dli_fname), ec);
            if(!ec)
            {
                return path.parent_path().parent_path();
            }
        }
#else
        HMODULE module = nullptr;
        if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPWSTR>(&getContentsDir), &module) != 0)
        {
            std::vector<wchar_t> filename(MAX_PATH);
            auto capacity = static_cast<DWORD>(filename.size());
            auto length = GetModuleFileNameW(module, filename.data(), capacity);
            while(length == capacity)
            {
                filename.resize(filename.size() * 2);
                capacity = static_cast<DWORD>(filename.size());
                length = GetModuleFileNameW(module, filename.data(), capacity);
            }
            if(length != 0)
            {
                return std::filesystem::path(filename.data()).parent_path().parent_path();
            }
        }
#endif
        return std::filesystem::current_path(ec) / "Contents";
    }();
    return dir;
}

std::filesystem::path Hftvp::getModelPath()
{
    return getContentsDir() / "Resources" / "models" / HFTVP_MODEL_FILE;
}

int Hftvp::getNumThreads()
{
    return static_cast<int>(std::clamp(std::thread::hardware_concurrency(), 1u, 8u));
}

bool Hftvp::useGpu()
{
#if defined(__APPLE__)
    return true;
#else
    return false;
#endif
}

std::string Hftvp::getNoteName(int note)
{
    static std::array<std::string_view, 12> const names{{"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"}};
    auto const octave = static_cast<int>(std::floor(static_cast<double>(note) / 12.0)) - 1;
    auto const pitchClass = ((note % 12) + 12) % 12;
    return std::to_string(note) + " (" + std::string(names.at(static_cast<size_t>(pitchClass))) + std::to_string(octave) + ")";
}

float Hftvp::getFrequency(int note)
{
    return static_cast<float>(440.0 * std::pow(2.0, (static_cast<double>(note) - 69.0) / 12.0));
}

Hftvp::Plugin::Plugin(float inputSampleRate, std::filesystem::path modelPath)
: Vamp::Plugin(inputSampleRate)
, mModelPath(std::move(modelPath))
{
    // The logs of ggml are only reported from the warnings.
    ggml_log_set([](enum ggml_log_level level, char const* text, [[maybe_unused]] void* userData)
                 {
                     if(level >= GGML_LOG_LEVEL_WARN && level != GGML_LOG_LEVEL_CONT)
                     {
                         std::cerr << text;
                     }
                 },
                 nullptr);
}

Hftvp::Plugin::~Plugin() = default;

void Hftvp::Plugin::ContextDeleter::operator()(hft_transformer_ctx* context) const
{
    hft_transformer_free(context);
}

bool Hftvp::Plugin::initialise(size_t channels, size_t stepSize, size_t blockSize)
{
    if(channels != static_cast<size_t>(1) || stepSize != blockSize || blockSize == 0)
    {
        return false;
    }
    // The model is only loaded once (at the first initialization rather than
    // in the constructor because the hosts instantiate the plugin to list it).
    if(mContext == nullptr)
    {
        std::error_code ec;
        if(!std::filesystem::exists(mModelPath, ec))
        {
            std::cerr << "The model does not exist : " << toUtf8(mModelPath) << "\n";
        }
        else
        {
            auto params = hft_transformer_default_params();
            params.n_threads = getNumThreads();
            params.verbosity = 0;
            params.use_gpu = useGpu();
            mContext.reset(hft_transformer_init_from_file(toUtf8(mModelPath).c_str(), params));
            if(mContext == nullptr)
            {
                std::cerr << "Failed to load the model : " << toUtf8(mModelPath) << "\n";
            }
        }
    }
    mBlockSize = blockSize;
    reset();
    return mTranscriber != nullptr;
}

Hftvp::Plugin::InputDomain Hftvp::Plugin::getInputDomain() const
{
    return TimeDomain;
}

std::string Hftvp::Plugin::getIdentifier() const
{
    return "hfttransformer";
}

std::string Hftvp::Plugin::getName() const
{
    return "hFT-Transformer";
}

std::string Hftvp::Plugin::getDescription() const
{
    return "Piano transcription using the hFT-Transformer model (Sony, ISMIR 2023). "
           "The plugin generates the notes with their pitch (in Hz), their duration, their MIDI "
           "note and their velocity as extra outputs, split into monophonic voices (when two "
           "notes overlap, the lower note is in a lower voice). The audio stream is analyzed "
           "as it is received, by windows of 2.048 seconds, with exactly the same result as "
           "the analysis of the whole stream.";
}

std::string Hftvp::Plugin::getMaker() const
{
    return "Ircam";
}

int Hftvp::Plugin::getPluginVersion() const
{
    return PLUGIN_VERSION;
}

std::string Hftvp::Plugin::getCopyright() const
{
    return "hFT-Transformer by Sony (MIT License). Implementation by CrispASR (MIT License). hFT-Transformer Vamp Plugin by Pierre Guillot. Copyright 2026 Ircam. MIT License.";
}

size_t Hftvp::Plugin::getPreferredBlockSize() const
{
    return static_cast<size_t>(4096);
}

size_t Hftvp::Plugin::getPreferredStepSize() const
{
    return static_cast<size_t>(0);
}

Hftvp::Plugin::OutputList Hftvp::Plugin::getOutputDescriptors() const
{
    // The outputs are the voices of the notes (the identifier of the first
    // voice doesn't depend on the number of voices).
    OutputList list;
    for(size_t voice = 0; voice < mNumVoices; ++voice)
    {
        OutputDescriptor d;
        d.identifier = voice == 0 ? std::string("notes") : "notes" + std::to_string(voice + 1);
        d.name = "Notes " + std::to_string(voice + 1);
        d.description = "The notes of the voice " + std::to_string(voice + 1) + " (the voice 1 is the lowest voice) with their pitch in Hz (equal temperament with A4 at 440 Hz), with the MIDI note and the velocity as extra outputs";
        d.unit = "Hz";
        d.hasFixedBinCount = true;
        d.binCount = static_cast<size_t>(1);
        d.hasKnownExtents = true;
        // The extents match the frequency range of a spectrogram of the audio
        // (from 0 Hz to the Nyquist frequency) so that the notes can be
        // overlaid on it.
        d.minValue = 0.0f;
        d.maxValue = getInputSampleRate() / 2.0f;
        d.isQuantized = false;
        d.sampleType = OutputDescriptor::SampleType::VariableSampleRate;
        d.hasDuration = true;
        list.push_back(std::move(d));
    }

    return list;
}

Hftvp::Plugin::OutputExtraList Hftvp::Plugin::getOutputExtraDescriptors(size_t outputDescriptorIndex) const
{
    OutputExtraList list;
    if(outputDescriptorIndex < mNumVoices)
    {
        OutputExtraDescriptor midi;
        midi.identifier = "midi";
        midi.name = "MIDI Note";
        midi.description = "The MIDI note number of the note (60 for C4)";
        midi.unit = "";
        midi.hasKnownExtents = true;
        midi.minValue = 0.0f;
        midi.maxValue = 127.0f;
        midi.isQuantized = true;
        midi.quantizeStep = 1.0f;
        for(int note = 0; note < 128; ++note)
        {
            midi.valueNames.push_back(getNoteName(note));
        }
        list.push_back(std::move(midi));

        OutputExtraDescriptor velocity;
        velocity.identifier = "velocity";
        velocity.name = "Velocity";
        velocity.description = "The MIDI velocity of the note";
        velocity.unit = "";
        velocity.hasKnownExtents = true;
        velocity.minValue = 0.0f;
        velocity.maxValue = 127.0f;
        velocity.isQuantized = true;
        velocity.quantizeStep = 1.0f;
        list.push_back(std::move(velocity));
    }
    return list;
}

std::optional<Hftvp::Plugin::VoiceDescriptor> Hftvp::Plugin::getOutputVoiceDescriptor(size_t outputDescriptorIndex) const
{
    if(outputDescriptorIndex != 0)
    {
        return {};
    }
    VoiceDescriptor d;
    d.identifier = "voices";
    d.name = "Number of Voices";
    d.description = "The number of monophonic voices of the notes (the voices are ordered from the lowest to the highest, the notes of the higher voices are ignored)";
    d.unit = "";
    d.minValue = 1.0f;
    d.maxValue = static_cast<float>(maxNumVoices);
    d.defaultValue = static_cast<float>(defaultNumVoices);
    d.isQuantized = true;
    d.quantizeStep = 1.0f;
    return d;
}

size_t Hftvp::Plugin::getOutputVoiceCount(size_t outputDescriptorIndex) const
{
    return outputDescriptorIndex == 0 ? mNumVoices : 1;
}

void Hftvp::Plugin::setOutputVoiceCount(std::string const& identifier, size_t count)
{
    if(identifier == "notes")
    {
        mNumVoices = std::clamp(count, static_cast<size_t>(1), maxNumVoices);
    }
}

void Hftvp::Plugin::setPreComputingFeatures([[maybe_unused]] FeatureSet const& fs)
{
}

int Hftvp::Plugin::getSampleRate() const
{
    return static_cast<int>(std::lround(getInputSampleRate()));
}

Vamp::RealTime Hftvp::Plugin::toRealTime(double seconds)
{
    return Vamp::RealTime::fromSeconds(std::max(seconds, 0.0));
}

void Hftvp::Plugin::reset()
{
    mTranscriber.reset();
    if(mContext != nullptr)
    {
        // The model rejects the audio at another sample rate than its own
        // (16 kHz), the transcriber resamples the stream.
        mTranscriber = std::make_unique<NoteTranscriber>(mContext.get(), getSampleRate(), mNumVoices);
        if(!mTranscriber->isValid())
        {
            std::cerr << "Failed to allocate the transcription stream\n";
            mTranscriber.reset();
        }
    }
    mFailed = false;
}

Hftvp::Plugin::FeatureSet Hftvp::Plugin::process(float const* const* inputBuffers, [[maybe_unused]] Vamp::RealTime timestamp)
{
    FeatureSet fs;
    if(mTranscriber == nullptr || mFailed)
    {
        return fs;
    }
    std::vector<std::vector<Note>> voices;
    if(!mTranscriber->process(inputBuffers[0], mBlockSize, voices))
    {
        std::cerr << "Failed to transcribe the notes\n";
        mFailed = true;
    }
    generate(voices, fs);
    return fs;
}

Hftvp::Plugin::FeatureSet Hftvp::Plugin::getRemainingFeatures()
{
    FeatureSet fs;
    if(mTranscriber == nullptr || mFailed)
    {
        return fs;
    }
    std::vector<std::vector<Note>> voices;
    if(!mTranscriber->finish(voices))
    {
        std::cerr << "Failed to transcribe the notes\n";
        mFailed = true;
    }
    generate(voices, fs);
    return fs;
}

void Hftvp::Plugin::generate(std::vector<std::vector<Note>> const& voices, FeatureSet& fs) const
{
    for(size_t voice = 0; voice < voices.size() && voice < mNumVoices; ++voice)
    {
        for(auto const& note : voices.at(voice))
        {
            auto& fl = fs[static_cast<int>(voice)];
            Feature feature;
            feature.hasTimestamp = true;
            feature.timestamp = toRealTime(note.start);
            feature.hasDuration = true;
            feature.duration = toRealTime(note.end - note.start);
            feature.values = {getFrequency(note.pitch), static_cast<float>(note.pitch), static_cast<float>(note.velocity)};
            fl.push_back(std::move(feature));
            // As in the Basic Pitch Vamp plugin, an empty feature marks the end
            // of the note so that the hosts don't join the consecutive notes of
            // a voice.
            Feature end;
            end.hasTimestamp = true;
            end.timestamp = toRealTime(note.end);
            end.hasDuration = true;
            end.duration = Vamp::RealTime();
            fl.push_back(std::move(end));
        }
    }
}

#ifdef __cplusplus
extern "C"
{
#endif
    VampPluginDescriptor const* vampGetPluginDescriptor(unsigned int version, unsigned int index)
    {
        if(version < 1)
        {
            return nullptr;
        }
        switch(index)
        {
            case 0:
            {
                static Vamp::PluginAdapter<Hftvp::Plugin> adaptater;
                return adaptater.getDescriptor();
            }
            default:
            {
                return nullptr;
            }
        }
    }

    IVE_EXTERN IvePluginDescriptor const* iveGetPluginDescriptor(unsigned int version, unsigned int index)
    {
        if(version < 1)
        {
            return nullptr;
        }
        switch(index)
        {
            case 0:
            {
                return Ive::PluginAdapter::getDescriptor<Hftvp::Plugin>();
            }
            default:
            {
                return nullptr;
            }
        }
    }
#ifdef __cplusplus
}
#endif
