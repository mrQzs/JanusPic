# JanusPic local matting: third-party notices

This directory contains the licenses distributed with JanusPic's local model
matting integration. The application code, runtime SDK, runtime binaries, model
weights, and the model conversion repositories have separate upstream authors.
Their licenses remain in effect. The model weights and runtime binaries are
downloaded unchanged; JanusPic verifies their exact byte counts and SHA-256
digests before use. The catalog is recorded in the source repository at
`libs/ai/model-assets.json` and embedded in the application.

## MODNet portrait matting

- Original project: [ZHKKKe/MODNet](https://github.com/ZHKKKe/MODNet).
- Original authors: Zhanghan Ke, Jiayu Sun, Kaican Li, Qiong Yan, and Rynson W. H.
  Lau. MODNet: Real-Time Trimap-Free Portrait Matting via Objective Decomposition,
  AAAI 2022.
- Distributed conversion: [Xenova/modnet](https://huggingface.co/Xenova/modnet),
  revision `fa2fa546052fba4c08921230a26cc69a333fca12`, `onnx/model.onnx` (FP32).
- Local asset name: `modnet-portrait.onnx`; 25,888,640 bytes.
- SHA-256:
  `07c308cf0fc7e6e8b2065a12ed7fc07e1de8febb7dc7839d7b7f15dd66584df9`.
- License: Apache License 2.0; full upstream license in
  [MODNet-Apache-2.0.txt](MODNet-Apache-2.0.txt).
- The upstream README expressly applies Apache-2.0 to its code, models, and demos,
  except the GIF files in `doc/gif`. That exclusion remains in effect. Those files
  are not part of JanusPic's model or license distribution.
- The conversion repository also declares `apache-2.0`. Its ONNX graph is used
  without modification; JanusPic supplies separate preprocessing and alpha
  compositing code.

## BiRefNet Lite general foreground segmentation

- Original project: [ZhengPeng7/BiRefNet](https://github.com/ZhengPeng7/BiRefNet).
- Copyright (c) 2024 ZhengPeng.
- Original authors: Peng Zheng, Dehong Gao, Deng-Ping Fan, Li Liu, Jorma Laaksonen,
  Wanli Ouyang, and Nicu Sebe. Bilateral Reference for High-Resolution Dichotomous
  Image Segmentation, CAAI Artificial Intelligence Research, 2024.
- Base model: [ZhengPeng7/BiRefNet_lite](https://huggingface.co/ZhengPeng7/BiRefNet_lite).
- Distributed conversion:
  [onnx-community/BiRefNet_lite-ONNX](https://huggingface.co/onnx-community/BiRefNet_lite-ONNX),
  revision `de15b22ba131738a16dff04aab8bdf8dc32e3ac1`, `onnx/model.onnx` (FP32).
- Local asset name: `birefnet-lite.onnx`; 224,005,088 bytes.
- SHA-256:
  `5600024376f572a557870a5eb0afb1e5961636bef4e1e22132025467d0f03333`.
- License: MIT; full upstream copyright and license in
  [BiRefNet-MIT.txt](BiRefNet-MIT.txt). The base model and conversion model cards
  declare the MIT license. JanusPic uses the conversion graph unchanged.

## Windows ML Runtime (optional GPU acceleration)

- Package: [Microsoft.Windows.AI.MachineLearning 2.5.96](https://www.nuget.org/packages/Microsoft.Windows.AI.MachineLearning/2.5.96)
  (bundles ONNX Runtime 1.28.3 with the DirectML execution provider).
- Archive: `microsoft.windows.ai.machinelearning.2.5.96.nupkg`; 52,171,134 bytes.
- Archive SHA-256:
  `35d6e84feb4142e8cecaf36704fa3ab0fc8251d892850fb80e8341f7d09653a3`.
- `runtimes/win-x64/native/onnxruntime.dll`: 23,579,512 bytes; SHA-256
  `f4904f839c48216fa98c83847a9eb8ded25e3258105630cad98916329a0538ef`.
- `runtimes/win-x64/native/DirectML.dll`: 18,700,648 bytes; SHA-256
  `82c6e345cc62a9d1e06874aac4e3e1f990432a2baeae5888477933e26b2c0894`.
- License: Microsoft Software License Terms for the Windows ML Runtime, in
  [WindowsML-Runtime-License.txt](WindowsML-Runtime-License.txt); third-party
  notices in [WindowsML-ThirdPartyNotices.txt](WindowsML-ThirdPartyNotices.txt).
- JanusPic does not ship these files. The user downloads them only after
  accepting the license terms shown in the app; the two DLLs are extracted
  unchanged and verified by exact size and SHA-256 before every use.

## ONNX Runtime

- Upstream: [microsoft/onnxruntime](https://github.com/microsoft/onnxruntime).
- Version: **1.31.0**, official Windows x64 CPU release, published 2026-10-09.
- Archive: `onnxruntime-win-x64-1.31.0.zip`; 82,887,349 bytes.
- Archive SHA-256:
  `3958d8a44984160692c1b4ffd0de3cb48f8c39f9d34bb31e433db06e30b82195`.
- `onnxruntime.dll`: 17,253,176 bytes; SHA-256
  `0c42dc4e278f0968fdf9ebf1b1e54a74c657a9942e70803e453c91993451cf4c`.
- `onnxruntime_providers_shared.dll`: 21,816 bytes; SHA-256
  `e45d471ea2a842b268c51291b96d53568b0dae10807f43d1fb7dc0eb84e83723`.
- The unmodified C API headers in `../third_party/onnxruntime/include` are copied
  from this verified archive. Runtime DLLs are loaded dynamically and are not
  embedded in JanusPic source files.
- License: MIT, Copyright (c) Microsoft Corporation. See
  [ONNXRuntime-MIT.txt](ONNXRuntime-MIT.txt) and the accompanying
  [ONNXRuntime-ThirdPartyNotices.txt](ONNXRuntime-ThirdPartyNotices.txt), both
  copied unchanged from the official archive. The third-party notices cover
  additional dependencies included by the upstream distribution.

## miniz

- Upstream: [richgel999/miniz](https://github.com/richgel999/miniz), tag **3.0.2**.
- The vendored source and upstream `LICENSE` come from that tag. The `MZ_VERSION`
  string is an internal compatibility version and is not the release tag.
- `miniz_export.h` is a locally generated export-definition header containing
  `#define MINIZ_EXPORT`. JanusPic builds the ZIP-reading and inflate paths to
  extract the approved runtime files; it does not enable archive writing.
- Copyright 2013-2014 RAD Game Tools and Valve Software.
- Copyright 2010-2014 Rich Geldreich and Tenacious Software LLC.
- Copyright 2016 Martin Raiber (ZIP implementation).
- License: MIT permission text in [miniz-MIT.txt](miniz-MIT.txt). Source files
  additionally contain their original public-domain/unlicense statements.
  JanusPic preserves the original copyright and license notices.

## Real-ESRGAN General x4v3 super-resolution

- Original project: [xinntao/Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN).
- Copyright (c) 2021, Xintao Wang. License: BSD 3-Clause, reproduced unchanged in
  [RealESRGAN-BSD-3-Clause.txt](RealESRGAN-BSD-3-Clause.txt).
- Official source weight release: **v0.2.5.0**, `realesr-general-x4v3.pth`,
  4,885,111 bytes; SHA-256
  `8dc7edb9ac80ccdc30c3a5dca6616509367f05fbc184ad95b731f05bece96292`.
- Official download:
  <https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesr-general-x4v3.pth>.
- ONNX conversion publisher: **CoderViking**, an independent third-party
  publisher, not the original Real-ESRGAN authors.
- Conversion repository:
  [CoderViking/realesr-general-x4v3-onnx](https://huggingface.co/CoderViking/realesr-general-x4v3-onnx),
  revision `c6a971706797c7502945a2b4c4274fce4900d4ab`.
- Converted asset: `realesr-general-x4v3.onnx`, 4,866,417 bytes; SHA-256
  `1940a93ee08283a0a7286183186357b1688fe9fa8ede74604b424586aaddf112`.
- The conversion repository declares BSD-3-Clause and includes the reproducible
  `export_realesr.py` script. JanusPic independently verified every one of the
  ONNX graph's **101 parameter tensors** against the downloaded official PTH
  storage values: all were exactly equal. This statement describes that pinned
  artifact, not arbitrary future files published by the conversion repository.
- Architecture: `SRVGGNetCompact`, 64 features, 32 intermediate convolution
  layers, PReLU, native 4x pixel-shuffle output. ONNX opset 17; single-file FP32
  graph, no external tensor data or custom operators. The converted graph and
  its weights are distributed without modification.
- The approved weight is the original `realesr-general-x4v3` variant. It is not
  the separate weak-denoise weight or an interpolated pair of weights.
- JanusPic supplies separate input normalization, bounded tile inference,
  context cropping, alpha resampling, and output composition. The 2x option
  downsamples the model's learned 4x result; it does not change the network into
  a native 2x architecture.

## LaMa FP32 inpainting

- Original project: [advimman/lama](https://github.com/advimman/lama),
  "Resolution-robust Large Mask Inpainting with Fourier Convolutions" by
  Roman Suvorov and collaborators, WACV 2022.
- Copyright [2021] Samsung Research. The original project's Apache License 2.0
  is reproduced unchanged in [LaMa-Apache-2.0.txt](LaMa-Apache-2.0.txt), from
  revision `786f5936b27fb3dacd2b1ad799e4de968ea697e7`.
- ONNX conversion publisher: **Carve**, an independent conversion publisher.
  The [conversion model card](https://huggingface.co/Carve/LaMa-ONNX/blob/c3c0c9e468934d62e79c329e35d82dd09ff8c444/README.md)
  declares Apache-2.0 and identifies the original PyTorch `big-lama` model.
- Approved conversion revision: `c3c0c9e468934d62e79c329e35d82dd09ff8c444`.
  Upstream file `lama_fp32.onnx`, stored locally as `lama-fp32.onnx`, is
  **208,044,816 bytes** with SHA-256
  `1faef5301d78db7dda502fe59966957ec4b79dd64e16f03ed96913c7a4eb68d6`.
- Fixed download:
  <https://huggingface.co/Carve/LaMa-ONNX/resolve/c3c0c9e468934d62e79c329e35d82dd09ff8c444/lama_fp32.onnx>.
- Conversion implementation and export notebook:
  [Carve-Photos/lama](https://github.com/Carve-Photos/lama/blob/f5fb39a18022c34a71bf9a47a6ec393c804b49ca/export_LaMa_to_onnx.ipynb),
  revision `f5fb39a18022c34a71bf9a47a6ec393c804b49ca`.
  The converter replaces Fourier transforms with equivalent matrix operations
  in `FourierUnitJIT` and exports fixed 512 x 512 spatial dimensions. These are
  upstream conversion changes; JanusPic downloads the graph without changes.
- JanusPic verified the downloaded hash, inspected the complete ONNX graph
  (opset 17, FP32, standard operators only, no external tensor files), and ran
  real image and mask inference with ONNX Runtime CPU 1.31.0. This audit does
  not claim an independent tensor-by-tensor proof against the PyTorch release.
- The graph accepts normalized RGB and a binary repair mask; it returns
  composited RGB in the range 0 through 255. JanusPic performs separate ROI
  selection, input padding, color-depth conversion, masked composition, and
  exact preservation of source alpha. The model does not generate alpha.

