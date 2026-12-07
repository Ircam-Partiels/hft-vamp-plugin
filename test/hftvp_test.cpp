// Tests the plugin with synthetic signals. The path of the downloaded model is
// defined by HFTVP_TEST_MODEL_PATH (the test is not in the Vamp bundle). The
// tests check
// - the split of notes into voices (without the model): the lower of two
//   overlapping notes is in a lower voice, and the streaming splitter
//   generates the same voices as the split of all the notes,
// - the descriptors of the outputs (voices, extra outputs and their value
//   names),
// - the notes transcribed from a sequence of harmonic tones followed by a
//   chord (each note of the chord in its own voice, from the lowest),
// - the notes of the analysis of a stream, that must be identical to the
//   notes of the analysis of the whole signal (resampled then analyzed by
//   hft_transformer_transcribe and split into voices) for signals shorter than
//   one window, with an exact number of windows, with several windows and with
//   different sample rates and block sizes.

#include "hftvp.h"
#include <algorithm>
#include <cmath>
#include <core/audio_resample.h>
#include <hft_transformer.h>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
    int gFailures = 0;
    auto constexpr gSampleRate = 44100.0f;
    auto constexpr gPi = 3.14159265358979323846;

    void check(bool condition, std::string const& message)
    {
        if(!condition)
        {
            std::cerr << "FAILED: " << message << "\n";
            ++gFailures;
        }
    }

    double toSeconds(Vamp::RealTime const& time)
    {
        return static_cast<double>(time.sec) + static_cast<double>(time.nsec) / 1000000000.0;
    }

    std::filesystem::path getTestModelPath()
    {
        // The path defined by CMake is UTF-8 (char8_t in C++20).
        return std::filesystem::path(u8"" HFTVP_TEST_MODEL_PATH);
    }

    // Initializes the plugin, processes the signal by blocks and returns the
    // features of all the outputs.
    Vamp::Plugin::FeatureSet analyse(Vamp::Plugin& plugin, std::vector<float> const& signal, float sampleRate = gSampleRate, size_t blockSize = 4096)
    {
        Vamp::Plugin::FeatureSet result;
        if(!plugin.initialise(1, blockSize, blockSize))
        {
            check(false, plugin.getIdentifier() + " initializes");
            return result;
        }
        std::vector<float> block(blockSize);
        for(size_t position = 0; position < signal.size(); position += blockSize)
        {
            std::fill(block.begin(), block.end(), 0.0f);
            std::copy_n(signal.cbegin() + static_cast<std::ptrdiff_t>(position), std::min(blockSize, signal.size() - position), block.begin());
            float const* buffers[1]{block.data()};
            auto fs = plugin.process(buffers, Vamp::RealTime::frame2RealTime(static_cast<long>(position), static_cast<unsigned int>(sampleRate)));
            for(auto& [index, features] : fs)
            {
                std::move(features.begin(), features.end(), std::back_inserter(result[index]));
            }
        }
        auto fs = plugin.getRemainingFeatures();
        for(auto& [index, features] : fs)
        {
            std::move(features.begin(), features.end(), std::back_inserter(result[index]));
        }
        return result;
    }

    double toFrequency(int midiNote)
    {
        return 440.0 * std::pow(2.0, (static_cast<double>(midiNote) - 69.0) / 12.0);
    }

    // Adds a harmonic tone with an exponential decay (similar to a struck
    // string) to the signal.
    void addTone(std::vector<float>& signal, float sampleRate, double frequency, double start, double duration, double gain)
    {
        auto const startSample = static_cast<size_t>(start * sampleRate);
        auto const numSamples = static_cast<size_t>(duration * sampleRate);
        for(size_t index = 0; index < numSamples && startSample + index < signal.size(); ++index)
        {
            auto const time = static_cast<double>(index) / sampleRate;
            // A struck string: a fast attack and an exponential decay (without
            // release, which the piano model can take for a re-onset).
            auto const envelope = std::exp(-3.0 * time) * std::min(1.0, time * 500.0);
            auto value = 0.0;
            for(int harmonic = 1; harmonic <= 6; ++harmonic)
            {
                value += std::sin(2.0 * gPi * frequency * harmonic * time) / static_cast<double>(harmonic * harmonic);
            }
            signal[startSample + index] += static_cast<float>(gain * envelope * value);
        }
    }

    // A piano-like piece with a melody over sustained chords whose bass is
    // repeated while it sounds (a re-onset ends the previous note), so that the
    // notes overlap (several voices) and cross the boundaries of the windows.
    std::vector<float> makePiece(double duration, float sampleRate)
    {
        std::vector<float> signal(static_cast<size_t>(duration * sampleRate), 0.0f);
        std::vector<std::vector<int>> const chords{{48, 55, 64}, {53, 57, 65}, {55, 59, 62}, {48, 52, 60}};
        std::vector<int> const melody{72, 74, 76, 77, 79, 77, 76, 74};
        auto step = 0;
        for(auto time = 0.25; time < duration - 0.5; time += 0.25, ++step)
        {
            if(step % 12 == 0)
            {
                auto const& chord = chords.at(static_cast<size_t>(step / 12) % chords.size());
                for(auto const pitch : chord)
                {
                    addTone(signal, sampleRate, toFrequency(pitch), time, std::min(2.9, duration - time), 0.15);
                }
                addTone(signal, sampleRate, toFrequency(chord.front()), time + 1.5, std::min(1.4, std::max(0.0, duration - time - 1.5)), 0.2);
            }
            if(step % 2 == 0)
            {
                addTone(signal, sampleRate, toFrequency(melody.at(static_cast<size_t>(step / 2) % melody.size())), time, 0.45, 0.2);
            }
        }
        return signal;
    }

    // The notes of the voices of the plugin (the empty features mark the ends
    // of the notes).
    std::vector<Vamp::Plugin::FeatureList> getVoiceNotes(Vamp::Plugin::FeatureSet const& result, size_t numVoices)
    {
        std::vector<Vamp::Plugin::FeatureList> voices(numVoices);
        for(size_t voice = 0; voice < numVoices; ++voice)
        {
            if(result.count(static_cast<int>(voice)) > 0)
            {
                auto const& features = result.at(static_cast<int>(voice));
                std::copy_if(features.cbegin(), features.cend(), std::back_inserter(voices[voice]), [](auto const& feature)
                             {
                                 return !feature.values.empty();
                             });
            }
        }
        return voices;
    }

    Hftvp::Note makeNote(double start, double end, int pitch, int velocity = 64)
    {
        Hftvp::Note note;
        note.start = start;
        note.end = end;
        note.pitch = pitch;
        note.velocity = velocity;
        return note;
    }

    void testSplitVoices()
    {
        // A chord C-E-G with a melody note above that overlaps the end of the
        // chord, and a later C alone.
        std::vector<Hftvp::Note> const notes{
            makeNote(0.0, 1.0, 64),
            makeNote(0.0, 1.0, 60),
            makeNote(0.5, 1.5, 72),
            makeNote(0.0, 1.0, 67),
            makeNote(1.0, 2.0, 60),
        };
        auto const voices = Hftvp::splitVoices(notes, 8);
        auto const getPitches = [&](size_t voice)
        {
            std::vector<int> pitches;
            for(auto const& note : voices.at(voice))
            {
                pitches.push_back(note.pitch);
            }
            return pitches;
        };
        check(getPitches(0) == std::vector<int>{60, 60}, "the lowest voice contains the C of the chord and the later C");
        check(getPitches(1) == std::vector<int>{64}, "the E is in the second voice");
        check(getPitches(2) == std::vector<int>{67}, "the G is in the third voice");
        check(getPitches(3) == std::vector<int>{72}, "the melody note is in the fourth voice");
        check(Hftvp::splitVoices(notes, 2).size() == 2 && Hftvp::splitVoices(notes, 2).at(1).size() == 1, "the notes of the higher voices are ignored");

        // The streaming splitter generates the same voices whatever the
        // updates: the notes become final at their end, and the time of the
        // stream is the start of the first note that is not yet final.
        std::vector<Hftvp::Note> sorted(notes);
        std::sort(sorted.begin(), sorted.end(), [](auto const& lhs, auto const& rhs)
                  {
                      return lhs.end < rhs.end;
                  });
        Hftvp::VoiceSplitter splitter(8);
        std::vector<std::vector<Hftvp::Note>> streamed;
        size_t numFinal = 0;
        for(auto time = 0.0; time < 2.5; time += 0.25)
        {
            std::vector<Hftvp::Note> final;
            while(numFinal < sorted.size() && sorted.at(numFinal).end <= time)
            {
                final.push_back(sorted.at(numFinal++));
            }
            auto streamTime = time;
            for(auto index = numFinal; index < sorted.size(); ++index)
            {
                streamTime = std::min(streamTime, sorted.at(index).start);
            }
            splitter.update(final, streamTime, streamed);
        }
        splitter.finish({}, streamed);
        auto identical = streamed.size() == voices.size();
        for(size_t voice = 0; identical && voice < voices.size(); ++voice)
        {
            identical = streamed.at(voice).size() == voices.at(voice).size();
            for(size_t index = 0; identical && index < voices.at(voice).size(); ++index)
            {
                auto const& lhs = streamed.at(voice).at(index);
                auto const& rhs = voices.at(voice).at(index);
                identical = lhs.start == rhs.start && lhs.end == rhs.end && lhs.pitch == rhs.pitch && lhs.velocity == rhs.velocity;
            }
        }
        check(identical, "the streaming splitter generates the same voices as the split of all the notes");
    }

    void testDescriptors()
    {
        Hftvp::Plugin plugin(gSampleRate, getTestModelPath());
        auto const voiceDescriptor = plugin.getOutputVoiceDescriptor(0);
        check(voiceDescriptor.has_value() && voiceDescriptor->defaultValue == static_cast<float>(Hftvp::Plugin::defaultNumVoices), "the notes have voices");
        check(!plugin.getOutputVoiceDescriptor(1).has_value(), "only the first output has voices");
        auto outputs = plugin.getOutputDescriptors();
        check(outputs.size() == Hftvp::Plugin::defaultNumVoices, "the plugin has the default number of voices");
        check(!outputs.empty() && outputs.front().identifier == "notes", "the identifier of the first voice");

        plugin.setOutputVoiceCount("notes", 3);
        outputs = plugin.getOutputDescriptors();
        check(outputs.size() == 3 && outputs.at(2).identifier == "notes3", "the number of voices is set by the host");
        check(plugin.getOutputVoiceCount(0) == 3, "the number of voices of the notes");

        auto const noteExtras = plugin.getOutputExtraDescriptors(0);
        check(noteExtras.size() == 2 && noteExtras.at(0).identifier == "midi" && noteExtras.at(1).identifier == "velocity", "the extra outputs of the notes");
        if(noteExtras.size() == 2)
        {
            check(noteExtras.at(0).valueNames.size() == 128 && noteExtras.at(0).valueNames.at(60) == "60 (C4)", "the MIDI notes are named");
            check(noteExtras.at(1).valueNames.empty(), "the velocities are not named");
        }
    }

    void testNotes()
    {
        Hftvp::Plugin plugin(gSampleRate, getTestModelPath());
        std::vector<float> signal(static_cast<size_t>(7.0 * gSampleRate), 0.0f);
        std::vector<int> const melody{60, 64, 67, 72};
        for(size_t index = 0; index < melody.size(); ++index)
        {
            addTone(signal, gSampleRate, toFrequency(melody.at(index)), 0.5 + static_cast<double>(index), 0.9, 0.4);
        }
        // A chord F3-A3-C4 (each note in its own voice, from the lowest)
        std::vector<int> const chord{53, 57, 60};
        for(auto const pitch : chord)
        {
            addTone(signal, gSampleRate, toFrequency(pitch), 4.5, 2.0, 0.4);
        }
        auto const result = analyse(plugin, signal);
        auto const voices = getVoiceNotes(result, Hftvp::Plugin::defaultNumVoices);
        std::cout << "Notes: ";
        for(size_t voice = 0; voice < voices.size(); ++voice)
        {
            for(auto const& note : voices.at(voice))
            {
                std::cout << "[" << voice + 1 << " " << toSeconds(note.timestamp) << "s";
                if(note.values.size() == 3)
                {
                    std::cout << " " << Hftvp::getNoteName(static_cast<int>(note.values.at(1))) << " v" << note.values.at(2);
                }
                std::cout << "] ";
            }
        }
        std::cout << "\n";
        auto const hasValues = std::all_of(voices.cbegin(), voices.cend(), [](auto const& notes)
                                           {
                                               return std::all_of(notes.cbegin(), notes.cend(), [](auto const& note)
                                                                  {
                                                                      return note.values.size() == 3 && std::abs(note.values.at(0) - Hftvp::getFrequency(static_cast<int>(note.values.at(1)))) < 0.01f && note.values.at(2) >= 1.0f && note.values.at(2) <= 127.0f && note.hasDuration;
                                                                  });
                                           });
        check(hasValues, "each note has its pitch in Hz, its MIDI note and its velocity (1 to 127)");
        auto const findNote = [&](int pitch, double onset) -> std::optional<size_t>
        {
            for(size_t voice = 0; voice < voices.size(); ++voice)
            {
                auto const& notes = voices.at(voice);
                auto const found = std::any_of(notes.cbegin(), notes.cend(), [&](auto const& note)
                                               {
                                                   return static_cast<int>(note.values.at(1)) == pitch && std::abs(toSeconds(note.timestamp) - onset) < 0.1;
                                               });
                if(found)
                {
                    return voice;
                }
            }
            return {};
        };
        for(size_t index = 0; index < melody.size(); ++index)
        {
            auto const onset = 0.5 + static_cast<double>(index);
            check(findNote(melody.at(index), onset).has_value(), "the note " + std::to_string(melody.at(index)) + " at " + std::to_string(onset) + "s is transcribed");
        }
        std::vector<std::optional<size_t>> chordVoices;
        for(auto const pitch : chord)
        {
            chordVoices.push_back(findNote(pitch, 4.5));
            check(chordVoices.back().has_value(), "the note " + std::to_string(pitch) + " of the chord is transcribed");
        }
        if(std::all_of(chordVoices.cbegin(), chordVoices.cend(), [](auto const& voice)
                       {
                           return voice.has_value();
                       }))
        {
            check(*chordVoices.at(0) < *chordVoices.at(1) && *chordVoices.at(1) < *chordVoices.at(2), "the notes of the chord are in distinct voices from the lowest");
        }
    }

    // Transcribes the whole signal as CrispASR (resampling with
    // core_audio::resample_polyphase then hft_transformer_transcribe) and
    // splits the notes into voices.
    std::vector<std::vector<Hftvp::Note>> transcribeWholeSignal(hft_transformer_ctx* context, std::vector<float> const& signal, int sampleRate, size_t numVoices)
    {
        auto const modelRate = static_cast<int>(hft_transformer_sample_rate(context));
        auto const audio = core_audio::resample_polyphase(signal.data(), static_cast<int>(signal.size()), sampleRate, modelRate);
        hft_transformer_result result{};
        check(hft_transformer_transcribe(context, audio.data(), static_cast<int>(audio.size()), &result) == 0, "the whole signal is transcribed");
        std::vector<Hftvp::Note> notes;
        for(int index = 0; index < result.n_notes; ++index)
        {
            auto const& event = result.note_events[index];
            notes.push_back(makeNote(static_cast<double>(event.onset_time), static_cast<double>(event.offset_time), event.midi_note, event.velocity));
        }
        hft_transformer_result_free(&result);
        return Hftvp::splitVoices(notes, numVoices);
    }

    bool isIdentical(std::vector<Hftvp::Note> lhs, std::vector<Hftvp::Note> rhs)
    {
        auto const sort = [](std::vector<Hftvp::Note>& notes)
        {
            std::sort(notes.begin(), notes.end(), [](auto const& a, auto const& b)
                      {
                          return std::tie(a.start, a.pitch, a.end) < std::tie(b.start, b.pitch, b.end);
                      });
        };
        sort(lhs);
        sort(rhs);
        if(lhs.size() != rhs.size())
        {
            return false;
        }
        for(size_t index = 0; index < lhs.size(); ++index)
        {
            auto const& a = lhs.at(index);
            auto const& b = rhs.at(index);
            if(a.start != b.start || a.end != b.end || a.pitch != b.pitch || a.velocity != b.velocity)
            {
                std::cerr << "  note " << index << ": " << a.start << "-" << a.end << " " << a.pitch << " (" << a.velocity << ") instead of " << b.start << "-" << b.end << " " << b.pitch << " (" << b.velocity << ")\n";
                return false;
            }
        }
        return true;
    }

    void testNotesStreaming()
    {
        auto const path = getTestModelPath();
        auto params = hft_transformer_default_params();
        params.n_threads = Hftvp::getNumThreads();
        params.verbosity = 0;
        params.use_gpu = Hftvp::useGpu();
        std::unique_ptr<hft_transformer_ctx, decltype(&hft_transformer_free)> context(hft_transformer_init_from_file(Hftvp::toUtf8(path).c_str(), params), &hft_transformer_free);
        if(context == nullptr)
        {
            check(false, "the model " + Hftvp::toUtf8(path) + " is loaded");
            return;
        }

        // The model processes windows of 128 frames of 256 samples at 16 kHz.
        // The cases are: a signal shorter than one window, a signal of exactly
        // three windows of samples at 16 kHz (no resampling), and a longer
        // signal at 44.1 kHz
        // and 48 kHz with various block sizes.
        struct Case
        {
            std::string name;
            std::vector<float> signal;
            int sampleRate;
            size_t blockSize;
            size_t numVoices;
        };
        auto const exactWindows = [&]()
        {
            auto signal = makePiece(7.0, 16000.0f);
            signal.resize(3 * 32768);
            return signal;
        }();
        auto const longPiece = makePiece(14.0, 44100.0f);
        std::vector<Case> cases;
        cases.push_back({"1.5s at 44.1kHz", makePiece(1.5, 44100.0f), 44100, 4096, 8});
        cases.push_back({"3 windows at 16kHz", exactWindows, 16000, 1000, 8});
        cases.push_back({"14s at 44.1kHz (odd blocks)", longPiece, 44100, 777, 4});
        // The piece synthesized at 44.1 kHz is interpreted at 48 kHz (the
        // content does not matter for the equivalence).
        cases.push_back({"14s at 48kHz", longPiece, 48000, 2048, 8});
        for(auto const& testCase : cases)
        {
            std::vector<std::vector<Hftvp::Note>> expectedVoices;
            expectedVoices = transcribeWholeSignal(context.get(), testCase.signal, testCase.sampleRate, testCase.numVoices);

            auto const transcriber = Hftvp::NoteTranscriber::create(*context, testCase.sampleRate, testCase.numVoices);
            check(transcriber != nullptr, "the transcriber is created (" + testCase.name + ")");
            if(transcriber == nullptr)
            {
                continue;
            }
            std::vector<std::vector<Hftvp::Note>> voices;
            for(size_t position = 0; position < testCase.signal.size(); position += testCase.blockSize)
            {
                if(!transcriber->process(testCase.signal.data() + position, std::min(testCase.blockSize, testCase.signal.size() - position), voices))
                {
                    check(false, "the transcriber processes the stream (" + testCase.name + ")");
                    break;
                }
            }
            size_t numNotesBeforeEnd = 0;
            for(auto const& notes : voices)
            {
                numNotesBeforeEnd += notes.size();
            }
            check(transcriber->finish(voices), "the transcriber processes the end of the stream (" + testCase.name + ")");
            voices.resize(testCase.numVoices);

            size_t numNotes = 0;
            size_t numExpectedNotes = 0;
            auto identical = voices.size() == expectedVoices.size();
            for(size_t voice = 0; voice < voices.size() && voice < expectedVoices.size(); ++voice)
            {
                numNotes += voices.at(voice).size();
                numExpectedNotes += expectedVoices.at(voice).size();
                // The notes of each voice are generated in order.
                check(std::is_sorted(voices.at(voice).cbegin(), voices.at(voice).cend(), [](auto const& lhs, auto const& rhs)
                                     {
                                         return lhs.start < rhs.start;
                                     }),
                      "the notes of the voice " + std::to_string(voice + 1) + " are generated in order (" + testCase.name + ")");
                if(!isIdentical(voices.at(voice), expectedVoices.at(voice)))
                {
                    std::cerr << "  voice " << voice + 1 << ": " << voices.at(voice).size() << " notes instead of " << expectedVoices.at(voice).size() << "\n";
                    identical = false;
                }
            }
            std::cout << "Notes streaming (" << testCase.name << "): " << numNotes << " notes (" << numNotesBeforeEnd << " before the end), " << numExpectedNotes << " expected\n";
            check(identical, "the voices of the stream are identical to the voices of the whole signal (" + testCase.name + ")");
            if(testCase.signal.size() > static_cast<size_t>(10 * testCase.sampleRate))
            {
                check(numNotesBeforeEnd > 0, "the notes are generated before the end of a long stream (" + testCase.name + ")");
            }
        }
    }
} // namespace

int main()
{
    testSplitVoices();
    testDescriptors();
    testNotes();
    testNotesStreaming();
    if(gFailures > 0)
    {
        std::cerr << gFailures << " test(s) failed\n";
        return 1;
    }
    std::cout << "All tests passed\n";
    return 0;
}
