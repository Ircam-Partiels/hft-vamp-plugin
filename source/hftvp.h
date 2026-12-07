#pragma once

#include "hftvp_transcriber.h"
#include <IvePluginAdapter.hpp>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Hftvp
{
    // CrispASR uses UTF-8 paths while std::filesystem::path::string() uses the ANSI
    // code page on Windows (and throws for unrepresentable characters).
    std::string toUtf8(std::filesystem::path const& path);

    // Returns the path of the model embedded in the Resources/models folder of
    // the bundle (the file is defined by resource/model.txt).
    std::filesystem::path getModelPath();

    // Returns the number of threads used by the model.
    int getNumThreads();

    // Returns whether the model uses the GPU (Metal on macOS, the CPU on the
    // other platforms). The environment variable CRISPASR_HFT_NO_GPU forces
    // the CPU.
    bool useGpu();

    // Returns the number and the name of a MIDI note (for example "60 (C4)").
    std::string getNoteName(int note);

    // Returns the frequency in Hz of a MIDI note (A4 at 440 Hz).
    float getFrequency(int note);

    // Piano transcription with the hFT-Transformer model (Sony). The notes are
    // split into monophonic voices (whose number is controlled by the host
    // with the Ircam Vamp Extension). The audio stream is analyzed as it is
    // received (by windows of 2.048 seconds), with exactly the same result as
    // the analysis of the whole stream.
    class Plugin
    : public Vamp::Plugin
    , public Ive::PluginExtension
    {
    public:
        static size_t constexpr maxNumVoices = 32;
        static size_t constexpr defaultNumVoices = 8;

        // The model path is the embedded model by default (it can be defined by
        // the tests that are not in the bundle).
        Plugin(float inputSampleRate, std::filesystem::path modelPath = getModelPath());
        ~Plugin() override;

        // Vamp::Plugin
        bool initialise(size_t channels, size_t stepSize, size_t blockSize) override;

        InputDomain getInputDomain() const override;

        std::string getIdentifier() const override;
        std::string getName() const override;
        std::string getDescription() const override;
        std::string getMaker() const override;
        int getPluginVersion() const override;
        std::string getCopyright() const override;

        size_t getPreferredBlockSize() const override;
        size_t getPreferredStepSize() const override;
        OutputList getOutputDescriptors() const override;

        void reset() override;
        FeatureSet process(float const* const* inputBuffers, Vamp::RealTime timestamp) override;
        FeatureSet getRemainingFeatures() override;

        // Ive::PluginExtension
        void setPreComputingFeatures(FeatureSet const& fs) override;
        OutputExtraList getOutputExtraDescriptors(size_t outputDescriptorIndex) const override;
        std::optional<VoiceDescriptor> getOutputVoiceDescriptor(size_t outputDescriptorIndex) const override;
        size_t getOutputVoiceCount(size_t outputDescriptorIndex) const override;
        void setOutputVoiceCount(std::string const& identifier, size_t count) override;

    private:
        // Generates the features of the notes of the voices.
        void generate(std::vector<std::vector<Note>> const& voices, FeatureSet& fs) const;

        int getSampleRate() const;
        static Vamp::RealTime toRealTime(double seconds);

        struct ContextDeleter
        {
            void operator()(hft_transformer_ctx* context) const;
        };

        std::filesystem::path const mModelPath;
        std::unique_ptr<hft_transformer_ctx, ContextDeleter> mContext;
        size_t mNumVoices{defaultNumVoices};
        size_t mBlockSize{0};
        std::unique_ptr<NoteTranscriber> mTranscriber;
        bool mFailed{false};
    };
} // namespace Hftvp
