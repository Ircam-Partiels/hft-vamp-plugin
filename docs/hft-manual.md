<h1 align="center">hFT-Transformer Vamp Plugin Manual</h1>

<p align="center">
<i>Version APPVERSION for Windows, Mac & Linux</i><br>
<i>Manual by Pierre Guillot</i><br>
<a href="https://www.ircam.fr">www.ircam.fr</a><br><br>
</p>

<p align="center">
<img src="../resource/Ircam-logo-noir-RS.png" alt="Example" width="200"/>
</p>

## Table of contents

1. [Introduction](#introduction)
2. [Requirements](#requirements)
3. [Installation](#installation)
4. [Outputs](#outputs)
5. [Analysis](#analysis)
6. [Model](#model)
7. [Use cases and limitations](#use-cases-and-limitations)
8. [Credits](#credits)

## Introduction

The hFT-Transformer plugin is an implementation of the [hFT-Transformer](https://github.com/sony/hFT-Transformer) piano transcription model, developed by Sony, as a [Vamp plugin](https://www.vamp-plugins.org/).

hFT-Transformer (hierarchical frequency-time transformer) is a two-level transformer model that reads the log-mel spectrogram of the audio and estimates, for each frame (62.5 frames per second) and each of the 88 keys of the piano, the probability of an onset, of an offset and of a sounding note (multi-pitch estimation), and the velocity of the note. The notes are obtained from these estimations by a simple post-processing: the onsets and the offsets are the peaks of their probabilities (refined between two frames), and a note ends at its offset, when it stops sounding or at the next onset of the same key.

The hFT-Transformer Vamp Plugin has been designed for use in the free audio analysis application [Partiels](https://forum.ircam.fr/projects/detail/partiels/).

## Requirements

- Windows 10
- MacOS 13.3 (ARM)
- Linux

## Installation

Use the installer for your operating system (on Linux, run the *Install.sh* script of the archive). The plugin bundle *ircamhft.vamp*, which contains the dynamic library, the category file and the model, will be installed in your operating system's Vamp plugin installation directory:
- Linux: `~/vamp`
- MacOS: `/Library/Audio/Plug-Ins/Vamp`
- Windows: `C:\Program Files\Vamp Plugins`

## Outputs

The plugin has one kind of output:

- **Notes**: the notes with their pitch in Hz (equal temperament with A4 at 440 Hz) and their duration, from A0 to C8 (the 88 keys of the piano). As the piano is polyphonic, the notes are split into monophonic **voices**: when two notes overlap, the lower note is in a lower voice (the voice *1* is the lowest voice). The number of voices is controlled by the host (8 by default, up to 32), the notes of the higher voices are ignored. Each note also has extra outputs:
  - **MIDI Note**: the MIDI note number of the note (*60* for C4), named with its number and its name (for example *60 (C4)*).
  - **Velocity**: the MIDI velocity of the note (from 1 to 127).

  In Partiels, the voices are displayed in a single track and the range of the values matches the range of a spectrogram of the audio (from 0 Hz to the Nyquist frequency), so that the notes can be overlaid on it.

The names of the values of the extra outputs are defined with the Ircam Vamp Extension (version 0.0.9) and are displayed by the hosts that support them (Partiels).

## Analysis

The model analyzes the audio at 16 kHz (the audio stream is resampled) and mono (the plugin only accepts one channel, the host mixes the channels). The plugin has no parameter (the number of voices is controlled by the host).

The audio stream is analyzed as it is received: the model answers for windows of 128 frames (2.048 seconds) and uses the 32 frames before and after each window, hence a window is analyzed as soon as its frames are available. The notes are generated progressively, as soon as they cannot be changed by the following frames and their voice is known (the notes that overlap a long note are generated once the long note is finished), and the memory used by the analysis does not depend on the duration of the audio stream. The result is exactly the same as the analysis of the whole audio stream at once.

## Model

The plugin uses the checkpoint of hFT-Transformer trained by Sony on the MAESTRO v3.0.0 dataset (recordings of piano competitions on Yamaha Disklavier pianos), converted to the GGUF format by the [CrispASR](https://huggingface.co/cstr/hft-transformer-GGUF) project, with its weights quantized on 8 bits (Q8_0, the difference with the 32-bit floating-point weights is negligible). It is embedded in the Resources folder of the plugin bundle. The weights of the model are distributed under the Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International License (non-commercial use only).

## Use cases and limitations

The model is trained on solo piano recordings: it is accurate on acoustic piano music, but it is not designed for other instruments (whose notes can be missed or transcribed as piano notes) nor for mixtures with other instruments. The velocity is estimated at the onset of each note, the notes with a zero velocity are ignored.

## Credits

- **[hFT-Transformer Vamp plugin](https://www.ircam.fr/)** by Pierre Guillot at IRCAM
- **[hFT-Transformer](https://github.com/sony/hFT-Transformer)** model by Keisuke Toyama, Taketo Akama, Yukara Ikemiya, Yuhta Takida, Wei-Hsiang Liao and Yuki Mitsufuji, Sony (*Automatic Piano Transcription with Hierarchical Frequency-Time Transformer*, ISMIR 2023), trained on the [MAESTRO v3.0.0](https://magenta.tensorflow.org/datasets/maestro) dataset
- **[CrispASR](https://github.com/CrispStrobe/CrispASR)** for the implementation of hFT-Transformer with [ggml](https://github.com/ggml-org/ggml) and the conversion of the model
- **[Vamp](https://www.vamp-plugins.org)** by the Centre for Digital Music, Queen Mary, University of London

The hFT-Transformer Vamp Plugin is distributed under the MIT License. The weights of hFT-Transformer are distributed under the Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International License (non-commercial use only), the code of hFT-Transformer, CrispASR and ggml under the MIT License, and the other third-party libraries under permissive licenses (MIT, BSD 3-Clause). The third-party notices and the full texts of the licenses are in the Resources/licenses folder of the plugin bundle.
