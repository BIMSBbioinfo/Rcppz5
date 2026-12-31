# z5, as bundled with Rcppz5

These headers are a copy of the header-only C++ library
[z5](https://github.com/constantinpape/z5), not code of Rcppz5. Do not edit them here: the next
sync overwrites them.

| | |
| --- | --- |
| Upstream | https://github.com/constantinpape/z5 |
| Version | 3.0.2 (the `Z5_VERSION` constants in `z5.hxx`) |
| Commit | `4bb70e99c7bedea0f990133e6a0a0c0494a69d96` |
| `git describe` | `3.0.2-17-g4bb70e9` |
| Commit date | 2026-12-14 |
| Commit message | Support variable-length bytes arrays (#271) |
| Local changes | `override` added in `generic/sharded_dataset.hxx` (compiler warnings); the next sync drops it |

[this commit](https://github.com/constantinpape/z5/commit/4bb70e99c7bedea0f990133e6a0a0c0494a69d96) · [changes since the 3.0.2 release](https://github.com/constantinpape/z5/compare/3.0.2...4bb70e99c7bedea0f990133e6a0a0c0494a69d96)

`3.0.2-17-g4bb70e9` means this is z5 3.0.2 plus the commits made after that release
up to this one, so it can be newer than the latest tagged release.

What was copied is the `include/z5` directory of the repository, as it is.
To update it, run `tools/sync-z5.sh [path/to/z5]` in the Rcppz5 sources, which
also rewrites this file and `tools/z5-source.txt`. z5 is MIT licensed
(Copyright (c) 2017 Constantin Pape); see `inst/COPYRIGHTS` of Rcppz5.
