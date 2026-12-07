#include "hftvp_transcriber.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <hft_transformer.h>
#include <numeric>
#include <tuple>
#include <utility>

// StreamResampler (identical to the resampler of the MT3 Vamp Plugin)

namespace
{
    // The parameters and the filter of core_audio::resample_polyphase (the
    // computations are reproduced exactly so that the coefficients are
    // identical).
    constexpr int gResampleZeros = 14;
    constexpr double gResampleBeta = static_cast<double>(8.6f);
    constexpr int gResampleMaxRatio = 64;
    constexpr int64_t gResampleMaxTaps = 16 * 1024 * 1024;
    constexpr int gResampleMaxRate = 384000;
    // The input samples that are no longer needed are discarded by blocks to
    // avoid moving the buffer at each call.
    constexpr int64_t gResampleDiscardSize = 16384;
    static_assert(2 * static_cast<int64_t>(gResampleZeros) * gResampleMaxRate + 1 <= gResampleMaxTaps, "the filter of the maximum rate exceeds the maximum number of taps");
    constexpr double gPi = 3.14159265358979323846;

    double besselI0(double x)
    {
        auto sum = 1.0;
        auto term = 1.0;
        auto const xx4 = (x * x) / 4.0;
        for(int k = 1; k < 50; k++)
        {
            term *= xx4 / static_cast<double>(k * k);
            sum += term;
            if(term < sum * 1e-15)
            {
                break;
            }
        }
        return sum;
    }

    std::vector<float> buildFilter(int up, int down)
    {
        auto const maxUpDown = std::max(up, down);
        auto const halfLength = gResampleZeros * maxUpDown;
        auto const totalLength = 2 * halfLength + 1;
        auto const cutoff = 1.0 / static_cast<double>(maxUpDown);
        std::vector<float> filter(static_cast<size_t>(totalLength));
        auto const i0Beta = besselI0(gResampleBeta);
        for(int n = 0; n < totalLength; n++)
        {
            auto const k = static_cast<double>(n - halfLength);
            auto const sincArg = k * cutoff;
            auto const sinc = (k == 0.0) ? 1.0 : std::sin(gPi * sincArg) / (gPi * sincArg);
            auto const t = k / static_cast<double>(halfLength);
            auto const windowArg = gResampleBeta * std::sqrt(std::max(0.0, 1.0 - t * t));
            auto const window = besselI0(windowArg) / i0Beta;
            filter[static_cast<size_t>(n)] = static_cast<float>(sinc * window * cutoff);
        }
        return filter;
    }
} // namespace

Hftvp::StreamResampler::StreamResampler(int sourceRate, int targetRate)
{
    // The rates are clamped to the supported range (the upsampling ratio is
    // limited to 64), the filter then never exceeds the maximum number of
    // taps.
    assert(targetRate > 0 && targetRate <= gResampleMaxRate);
    targetRate = std::clamp(targetRate, 1, gResampleMaxRate);
    auto const minSourceRate = (targetRate + gResampleMaxRatio - 1) / gResampleMaxRatio;
    assert(sourceRate >= minSourceRate && sourceRate <= gResampleMaxRate);
    sourceRate = std::clamp(sourceRate, minSourceRate, gResampleMaxRate);
    auto const divisor = std::gcd(sourceRate, targetRate);
    mUp = targetRate / divisor;
    mDown = sourceRate / divisor;
    if(mUp == mDown)
    {
        // The rates are identical, the samples are copied.
        return;
    }
    mFilter = buildFilter(mUp, mDown);
    mHalfLength = (static_cast<int>(mFilter.size()) - 1) / 2;
}

void Hftvp::StreamResampler::process(float const* input, size_t numInput, std::vector<float>& output)
{
    if(numInput == 0)
    {
        return;
    }
    if(mUp == mDown)
    {
        output.insert(output.end(), input, input + numInput);
        return;
    }
    mInput.insert(mInput.end(), input, input + numInput);
    mNumInput += static_cast<int64_t>(numInput);
    compute(false, output);
}

void Hftvp::StreamResampler::finish(std::vector<float>& output)
{
    if(mUp != mDown)
    {
        compute(true, output);
    }
}

void Hftvp::StreamResampler::compute(bool final, std::vector<float>& output)
{
    // See core_audio::resample_polyphase: the output sample i is at the
    // position i * down of the upsampled stream, the input sample j at the
    // position j * up, and the tap of the input sample j for the output sample
    // i is (i * down - j * up) + halfLength. The taps are in [0, 2 *
    // halfLength], hence the output sample i depends on the input samples from
    // (i * down - halfLength) / up (rounded up) to (i * down + halfLength) / up
    // (rounded down). It is only computed once they are all received, unless
    // the end of the signal is known (the samples beyond are zero).
    auto const up = static_cast<int64_t>(mUp);
    auto const down = static_cast<int64_t>(mDown);
    auto const halfLength = static_cast<int64_t>(mHalfLength);
    auto const firstInput = [&](int64_t outputIndex)
    {
        auto const offset = outputIndex * down - halfLength;
        return offset > 0 ? (offset + up - 1) / up : static_cast<int64_t>(0);
    };
    auto const numInput = mNumInput;
    auto const extent = numInput * up - (final ? 0 : halfLength);
    auto const numOutput = extent > 0 ? (extent + down - 1) / down : 0;
    while(mNumOutput < numOutput)
    {
        auto const upPosition = mNumOutput * down;
        auto const start = firstInput(mNumOutput);
        auto const end = std::min(numInput - 1, (upPosition + halfLength) / up);
        auto sum = 0.0;
        auto tap = upPosition + halfLength - start * up;
        for(auto index = start; index <= end; ++index, tap -= up)
        {
            sum += static_cast<double>(mInput[static_cast<size_t>(index - mInputOffset)]) * static_cast<double>(mFilter[static_cast<size_t>(tap)]);
        }
        output.push_back(static_cast<float>(sum * static_cast<double>(mUp)));
        ++mNumOutput;
    }

    // The next output samples only depend on the input samples from the first
    // input sample of the next output sample, the previous ones are discarded.
    auto const numUnneeded = firstInput(mNumOutput) - mInputOffset;
    assert(numUnneeded <= static_cast<int64_t>(mInput.size()));
    if(numUnneeded > gResampleDiscardSize)
    {
        mInput.erase(mInput.begin(), mInput.begin() + static_cast<std::ptrdiff_t>(numUnneeded));
        mInputOffset += numUnneeded;
    }
}

// Voices

namespace
{
    // The time of the end of the stream (all the notes are final).
    constexpr double gEndOfStream = std::numeric_limits<double>::infinity();

    // The order of the notes in the voices: pitch, start and end.
    bool isLower(Hftvp::Note const& lhs, Hftvp::Note const& rhs)
    {
        return std::tie(lhs.pitch, lhs.start, lhs.end) < std::tie(rhs.pitch, rhs.start, rhs.end);
    }

    bool overlap(Hftvp::Note const& lhs, Hftvp::Note const& rhs)
    {
        return lhs.start < rhs.end && rhs.start < lhs.end;
    }

    bool isEarlier(Hftvp::Note const& lhs, Hftvp::Note const& rhs)
    {
        return std::tie(lhs.start, lhs.pitch, lhs.end) < std::tie(rhs.start, rhs.pitch, rhs.end);
    }

    // The times of the notes are single-precision floats (see hft_transformer_note_event),
    // the time of the stream is rounded the same way so that the comparisons
    // with the times of the notes are consistent.
    double toNoteTime(double time)
    {
        return std::isinf(time) ? time : static_cast<double>(static_cast<float>(time));
    }
} // namespace

std::vector<std::vector<Hftvp::Note>> Hftvp::splitVoices(std::vector<Note> const& notes, size_t maxVoices)
{
    std::vector<Note> sorted(notes);
    std::sort(sorted.begin(), sorted.end(), isLower);
    std::vector<size_t> noteVoices(sorted.size(), 0);
    std::vector<std::vector<Note>> voices(maxVoices);
    for(size_t index = 0; index < sorted.size(); ++index)
    {
        auto const& note = sorted.at(index);
        size_t voice = 0;
        for(size_t lowerIndex = 0; lowerIndex < index; ++lowerIndex)
        {
            auto const& lowerNote = sorted.at(lowerIndex);
            if(isLower(lowerNote, note) && overlap(lowerNote, note))
            {
                voice = std::max(voice, noteVoices.at(lowerIndex) + 1);
            }
        }
        noteVoices[index] = voice;
        if(voice < maxVoices)
        {
            voices[voice].push_back(note);
        }
    }
    for(auto& voiceNotes : voices)
    {
        std::sort(voiceNotes.begin(), voiceNotes.end(), isEarlier);
    }
    return voices;
}

Hftvp::VoiceSplitter::VoiceSplitter(size_t maxVoices)
: mMaxVoices(maxVoices)
{
}

void Hftvp::VoiceSplitter::update(std::vector<Note> const& notes, double time, std::vector<std::vector<Note>>& voices)
{
    for(auto const& note : notes)
    {
        Entry entry;
        entry.note = note;
        mEntries.push_back(entry);
    }
    auto const noteTime = toNoteTime(time);
    decide(noteTime);
    generate(voices);
    prune(noteTime);
}

void Hftvp::VoiceSplitter::finish(std::vector<Note> const& notes, std::vector<std::vector<Note>>& voices)
{
    update(notes, gEndOfStream, voices);
    mEntries.clear();
}

void Hftvp::VoiceSplitter::decide(double time)
{
    // The notes are decided in the order of the voices, hence the lower notes
    // are decided before the notes that they overlap. A note can be decided
    // once the stream has reached its end (the notes that are not yet final
    // start after its end, hence they don't overlap it).
    std::vector<size_t> indices;
    for(size_t index = 0; index < mEntries.size(); ++index)
    {
        if(!mEntries.at(index).decided)
        {
            indices.push_back(index);
        }
    }
    std::sort(indices.begin(), indices.end(), [this](auto lhs, auto rhs)
              {
                  return isLower(mEntries.at(lhs).note, mEntries.at(rhs).note);
              });
    for(auto const index : indices)
    {
        auto& entry = mEntries.at(index);
        if(entry.note.end > time)
        {
            continue;
        }
        size_t voice = 0;
        auto decidable = true;
        for(auto const& lowerEntry : mEntries)
        {
            if(isLower(lowerEntry.note, entry.note) && overlap(lowerEntry.note, entry.note))
            {
                if(!lowerEntry.decided)
                {
                    decidable = false;
                    break;
                }
                voice = std::max(voice, lowerEntry.voice + 1);
            }
        }
        if(decidable)
        {
            entry.decided = true;
            entry.voice = voice;
        }
    }
}

void Hftvp::VoiceSplitter::generate(std::vector<std::vector<Note>>& voices)
{
    voices.resize(mMaxVoices);
    std::vector<size_t> indices;
    for(size_t index = 0; index < mEntries.size(); ++index)
    {
        if(!mEntries.at(index).generated)
        {
            indices.push_back(index);
        }
    }
    std::sort(indices.begin(), indices.end(), [this](auto lhs, auto rhs)
              {
                  return isEarlier(mEntries.at(lhs).note, mEntries.at(rhs).note);
              });
    for(auto const index : indices)
    {
        auto& entry = mEntries.at(index);
        if(!entry.decided)
        {
            break;
        }
        entry.generated = true;
        if(entry.voice < mMaxVoices)
        {
            voices[entry.voice].push_back(entry.note);
        }
    }
}

void Hftvp::VoiceSplitter::prune(double time)
{
    // The generated notes are kept as long as they can overlap a note that
    // is not decided or not yet known.
    auto bound = time;
    for(auto const& entry : mEntries)
    {
        if(!entry.decided)
        {
            bound = std::min(bound, entry.note.start);
        }
    }
    mEntries.erase(std::remove_if(mEntries.begin(), mEntries.end(), [&](auto const& entry)
                                  {
                                      return entry.generated && entry.note.end <= bound;
                                  }),
                   mEntries.end());
}

// NoteTranscriber

void Hftvp::NoteTranscriber::StreamDeleter::operator()(hft_transformer_stream* stream) const
{
    hft_transformer_stream_free(stream);
}

std::unique_ptr<Hftvp::NoteTranscriber> Hftvp::NoteTranscriber::create(hft_transformer_ctx& context, int sampleRate, size_t maxVoices)
{
    StreamPtr stream(hft_transformer_stream_init(&context));
    if(stream == nullptr)
    {
        return nullptr;
    }
    // The constructor is private (std::make_unique cannot be used).
    return std::unique_ptr<NoteTranscriber>(new NoteTranscriber(std::move(stream), sampleRate, static_cast<int>(hft_transformer_sample_rate(&context)), maxVoices));
}

Hftvp::NoteTranscriber::NoteTranscriber(StreamPtr stream, int sampleRate, int modelRate, size_t maxVoices)
: mStream(std::move(stream))
, mResampler(sampleRate, modelRate)
, mSplitter(maxVoices)
{
}

Hftvp::NoteTranscriber::~NoteTranscriber() = default;

bool Hftvp::NoteTranscriber::process(float const* samples, size_t numSamples, std::vector<std::vector<Note>>& voices)
{
    mSamples.clear();
    mResampler.process(samples, numSamples, mSamples);
    if(!mSamples.empty() && hft_transformer_stream_process(mStream.get(), mSamples.data(), static_cast<int>(mSamples.size())) != 0)
    {
        return false;
    }
    return collect(false, voices);
}

bool Hftvp::NoteTranscriber::finish(std::vector<std::vector<Note>>& voices)
{
    mSamples.clear();
    mResampler.finish(mSamples);
    if(!mSamples.empty() && hft_transformer_stream_process(mStream.get(), mSamples.data(), static_cast<int>(mSamples.size())) != 0)
    {
        return false;
    }
    return hft_transformer_stream_finish(mStream.get()) == 0 && collect(true, voices);
}

bool Hftvp::NoteTranscriber::collect(bool final, std::vector<std::vector<Note>>& voices)
{
    hft_transformer_result result{};
    if(hft_transformer_stream_take_notes(mStream.get(), &result) != 0)
    {
        return false;
    }
    std::vector<Note> notes;
    for(int index = 0; index < result.n_notes; ++index)
    {
        auto const& event = result.note_events[index];
        Note note;
        note.start = static_cast<double>(event.onset_time);
        note.end = static_cast<double>(event.offset_time);
        note.pitch = event.midi_note;
        note.velocity = event.velocity;
        notes.push_back(note);
    }
    hft_transformer_result_free(&result);
    if(final)
    {
        mSplitter.finish(notes, voices);
    }
    else
    {
        mSplitter.update(notes, hft_transformer_stream_time(mStream.get()), voices);
    }
    return true;
}
