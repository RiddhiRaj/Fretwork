# Build inputs

The table lists unmodified interface files from the upstream releases below. Each directory contains its license. Only headers required by this host and their dependencies are included. The build links to system copies of libsndfile and Lilv and uses system Eigen 3 headers for the pitch detector.

| Directory | Source | Release |
|---|---|---|
| pluginterfaces | https://github.com/steinbergmedia/vst3_pluginterfaces | v3.8.0_build_66 (MIT) |
| clap | https://github.com/free-audio/clap/tree/1.2.6/include/clap | 1.2.6 (MIT) |
| lv2 | https://github.com/lv2/lv2/tree/v1.18.10/include/lv2 | v1.18.10 |
| lilv | https://github.com/lv2/lilv/tree/v0.24.24/include/lilv | v0.24.24 |
| sndfile | https://github.com/libsndfile/libsndfile/tree/1.2.2/include | 1.2.2 (LGPL-2.1-or-later) |
| jack | https://github.com/jackaudio/jack2/tree/v1.9.22/common/jack | v1.9.22 (client headers, LGPL-2.1-or-later) |
| vestige | https://github.com/LMMS/lmms/blob/v1.2.2/include/aeffectx.h | v1.2.2 (GPL-2.0-or-later, optional legacy host) |
| ladspa | https://github.com/LMMS/lmms/blob/v1.2.2/include/ladspa.h | LADSPA 1.1 (LGPL-2.1-or-later) |

## Vocal pitch

`crepe/tiny.f32` contains the pretrained Tiny weights for [CREPE](https://github.com/marl/crepe), repacked from [torchcrepe’s tiny.pth](https://github.com/maxrmorrison/torchcrepe/blob/master/torchcrepe/assets/tiny.pth). The source Git blob is `18d881163b9f7ddf8daf0709c75cf204f5570da5`. Both MIT notices are included in [LICENSE.crepe](crepe/LICENSE.crepe) and [LICENSE.torchcrepe](crepe/LICENSE.torchcrepe). CMake installs the notices with the application.

The build embeds 1,948,384 bytes of little-endian float data. No network, Python, PyTorch or GPU is needed to build or run Fretwork with the included file. To reproduce the packed resource, obtain the pinned checkpoint, verify its digest and run `python3 third_party/crepe/pack.py /path/to/tiny.pth` from the repository root. This maintenance script reads tensor storage entries with the Python standard library. It writes convolution weights, biases, batch normalization parameters and classifier tensors in the order consumed by `src/crepe.cpp`.

The optional Full detector uses [full.pth at commit 19e2ec3](https://github.com/maxrmorrison/torchcrepe/blob/19e2ec3d494c0797a5ff2a11408ec5838fba6681/torchcrepe/assets/full.pth), Git blob `ddd8a2eb75a1eadb073e5f5bb5bee45d4d8d1323`. The same packer checks the checkpoint size and SHA-256 before extraction. The installer keeps the 88,977,312-byte resource outside Git in the build directory. It links the optional worker to a separately installed copy of LibTorch. See the [setup instructions](../docs/guide.md#optional-gpu-pitch-detection).

| File | SHA-256 |
|---|---|
| tiny.pth | `d4993eea36ed1a0ad9ac549c740dae5265b049ce72004f00c2f59e01c0be8432` |
| tiny.f32 | `d8db3dc6062460cab452cb8eec110844855884211f21cb75bcf22b2a999601d7` |
| full.pth | `133225604dedd2e4005f8bbd1bd0a2ec073ba8b7a6cd31ff6d5edbbfa3539986` |
| crepe-full.f32 | `f5b7c46f61933e0554a408f122b543400cc789557526bf7a420eb1515f9e9bcd` |
