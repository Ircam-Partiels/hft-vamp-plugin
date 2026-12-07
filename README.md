# hFT-Transformer Vamp Plugin

<p align="center">
    <a href="https://github.com/Ircam-Partiels/hft-vamp-plugin/actions/workflows/ci.yml"><img src="https://github.com/Ircam-Partiels/hft-vamp-plugin/actions/workflows/ci.yml/badge.svg" alt="Workflows"></a>
  </p>

The hFT-Transformer plugin is an implementation of the [hFT-Transformer](https://github.com/sony/hFT-Transformer) piano transcription model, developed by Sony, as a [Vamp plugin](https://www.vamp-plugins.org/). It generates the **notes** with their pitch (in Hz) and their duration, with the **MIDI note** and the **velocity** as extra outputs. The notes are split into monophonic **voices** (when two notes overlap, the lower note is in a lower voice).

The audio stream is analyzed as it is received, by windows of 2.048 seconds, with exactly the same result as the analysis of the whole stream (the notes are generated with a latency of a few seconds and the memory does not depend on the duration of the audio).

The hFT-Transformer model is embedded in the plugin (so you don't have to download anything to start experimenting). Its weights are distributed under the [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/) license: **non-commercial use only** (see [License](#license)).

The hFT-Transformer Vamp Plugin has been designed for use in the free audio analysis application [Partiels](https://forum.ircam.fr/projects/detail/partiels/). The names of the notes are defined with the version 0.0.9 of the [Ircam Vamp Extension](https://github.com/Ircam-Partiels/ircam-vamp-extension) (names of the values of the extra outputs).

## Installation

Download the hFT-Transformer Vamp plugin installation package for your operating system from the [Releases](https://github.com/Ircam-Partiels/hft-vamp-plugin/releases) section and run the installer.

## Use

Launch the Partiels application. In a new or existing document, create a new analysis track with the hFT-Transformer plugin and select the Notes output. The number of voices of the notes can be changed in the properties of the track, and the MIDI note of each note is displayed with its number and its name (for example *60 (C4)*). Please refer to the manual available in the [Releases](https://github.com/Ircam-Partiels/hft-vamp-plugin/releases) section for further information.

## Compilation

The compilation system is based on [CMake](https://cmake.org/), for example:
```
git submodule update --init --recursive
cmake . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest -C Release -VV --test-dir build
```

Only the implementation of hFT-Transformer of [CrispASR](https://github.com/CrispStrobe/CrispASR) (and its ggml library) is compiled. The submodule is the `dev/hft-vamp` branch of the [Ircam-Partiels fork](https://github.com/Ircam-Partiels/CrispASR/tree/dev/hft-vamp) of CrispASR, which exposes the streaming transcription of hFT-Transformer (`hft_transformer_stream_*`) so that the audio stream can be analyzed as it is received (it should be proposed upstream).

## Credits

- **[hFT-Transformer Vamp plugin](https://www.ircam.fr/)** by Pierre Guillot at IRCAM IMR Department
- **[hFT-Transformer](https://github.com/sony/hFT-Transformer)** model by Keisuke Toyama, Taketo Akama, Yukara Ikemiya, Yuhta Takida, Wei-Hsiang Liao and Yuki Mitsufuji, Sony, trained on the [MAESTRO v3.0.0](https://magenta.tensorflow.org/datasets/maestro) dataset
- **[CrispASR](https://github.com/CrispStrobe/CrispASR)** by CrispStrobe for the implementation of hFT-Transformer with ggml
- **[Vamp SDK](https://github.com/vamp-plugins/vamp-plugin-sdk)** by Chris Cannam, copyright (c) 2005-2024 Chris Cannam and Centre for Digital Music, Queen Mary, University of London.
- **[Ircam Vamp Extension](https://github.com/Ircam-Partiels/ircam-vamp-extension)** by Pierre Guillot at [IRCAM IMR department](https://www.ircam.fr/).
- **[Humbug](https://freemusicarchive.org/music/crowander/from-the-piano-solo-piano/humbug/)** by [Crowander](https://freemusicarchive.org/music/crowander/) (album [From The Piano (solo piano)](https://freemusicarchive.org/music/crowander/from-the-piano-solo-piano), Free Music Archive), licensed under [CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/), for the audio excerpt of the test document.

## License

The hFT-Transformer Vamp Plugin is distributed under the [MIT License](LICENSE). It includes third-party software and models that remain under their own licenses:

| Component | License |
| --- | --- |
| [CrispASR](https://github.com/CrispStrobe/CrispASR) (implementation of hFT-Transformer, log-mel spectrogram and loader of the GGUF models) | [MIT License](CrispASR/LICENSE) |
| [ggml](https://github.com/CrispStrobe/ggml) (included in CrispASR) | [MIT License](CrispASR/ggml/LICENSE) |
| [Vamp Plugin SDK](https://github.com/vamp-plugins/vamp-plugin-sdk) | MIT-style license (and BSD 3-Clause for KissFFT) |
| [Ircam Vamp Extension](https://github.com/Ircam-Partiels/ircam-vamp-extension) | [MIT License](ircam-vamp-extension/LICENSE) |
| [hFT-Transformer](https://github.com/sony/hFT-Transformer) code by Sony | [MIT License](resource/hFT-Transformer-LICENSE-CODE.txt) |
| [hFT-Transformer](https://github.com/sony/hFT-Transformer) checkpoint by Sony (trained on MAESTRO v3.0.0) | [CC BY-NC-SA 4.0](resource/hFT-Transformer-LICENSE-CHECKPOINTS.txt) (non-commercial use only) |

The embedded model is the GGUF conversion of the [CrispASR](https://huggingface.co/cstr/hft-transformer-GGUF) project (the model card of the conversion indicates the MIT License, which only applies to the code of hFT-Transformer: the license of the weights is the license of the checkpoint). The [third-party notices](resource/ThirdPartyNotices.txt) and the full texts of the licenses are copied into the `Resources/licenses` folder of the plugin bundle, hence they are distributed with the plugin and the installers.

The audio excerpt of the Partiels test document ([test/Crowander - Humbug - Excerpt.wav](test/Crowander%20-%20Humbug%20-%20Excerpt.wav)) is a mono excerpt of [Humbug](https://freemusicarchive.org/music/crowander/from-the-piano-solo-piano/humbug/) by [Crowander](https://freemusicarchive.org/music/crowander/), licensed under the [Creative Commons Attribution-NonCommercial 4.0 International License](https://creativecommons.org/licenses/by-nc/4.0/). It is not covered by the MIT License and is not distributed with the plugin and the installers.
