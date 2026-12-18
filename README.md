# OtoSamplerPro
![OtoSamplerPro](otosamplerpro%20.png)

> **Note:** This repository is a temporary fork/mitigation to support building and running OtoSamplerPro on **macOS** (Universal `arm64` + `x86_64`: VST3, Audio Unit, and Standalone) while upstream is Windows-only.
>
> For the main README, full feature overview, and upstream updates, please refer to the original repository:
> **[tempma1n/OtoSamplerPro](https://github.com/tempma1n/OtoSamplerPro)**

## Building & Installing on macOS

### Requirements
- Xcode (or Apple Command Line Tools)
- CMake (3.25+)
- Git (used to fetch JUCE)
- Ninja (optional, for faster builds)

### Build & Install
```bash
./build.sh
./install.sh
```

- `./build.sh` builds Universal Binary (`arm64` + `x86_64`) bundles into `dist/`:
  - `dist/Oto Sampler Pro.vst3`
  - `dist/Oto Sampler Pro.component` (Audio Unit)
  - `dist/Oto Sampler Pro.app` (Standalone)
  - `dist/licenses/` (AGPL-3.0 + JUCE and bundled third-party licenses)
  - Additional flags: `native`, `arm64`, `x86_64`, `debug`, `clean`, `xcode`
- `./install.sh` copies the VST3 and AU plugins into `~/Library/Audio/Plug-Ins/VST3` and `~/Library/Audio/Plug-Ins/Components`:
  - `--system`: install system-wide into `/Library/Audio/Plug-Ins` (run with `sudo`)
  - `--app`: also install the Standalone app into `~/Applications` (or `/Applications` with `--system`)

### macOS Notes
- On macOS, use `Cmd` in place of `Ctrl` (`Cmd+click` on the waveform for a narrow sustain loop; `Cmd+C`, `Cmd+V`, `Cmd+D`, and `Delete` for OSC/FX actions). See the [original README](https://github.com/tempma1n/OtoSamplerPro#readme) for all other features and shortcuts.
- If macOS Gatekeeper blocks downloaded ad-hoc signed bundles, strip quarantine attributes:
  ```bash
  xattr -cr ~/Library/Audio/Plug-Ins/VST3/"Oto Sampler Pro.vst3" ~/Library/Audio/Plug-Ins/Components/"Oto Sampler Pro.component"
  ```

## License

[GNU Affero General Public License v3.0](LICENSE).
