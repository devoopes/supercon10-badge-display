# Third-party work

The code in this repo was written by Claude (Anthropic) at Sean McCabe's direction and is under
the MIT license in [LICENSE](LICENSE), except for the work below, which keeps its own terms.

## E-paper driver sequence (`firmware/main/panel.c`, `panel-test/main/main.c`)

The panel command sequence comes from the Hackaday Billboard badge's `epd.py`, which was itself
ported from Pervasive Displays' `EPD_Driver_GU_large`:

```
Copyright (c) 2012-2021 Pervasive Displays Inc. All rights reserved.
Authors: Pervasive Displays Inc.
Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in
   the documentation and/or other materials provided with the
   distribution.
THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

`panel-test/get-waveform` downloads one waveform table from Hackaday's badge repo to your computer. The table isn't
part of this repo.

## Fonts (`firmware/main/fonts.c`, `firmware/tools/fonts/`)

DejaVu Sans, and bitmaps drawn from it, under the Bitstream Vera and Arev licenses:
https://dejavu-fonts.github.io/License.html

## Moon phases (`firmware/main/moon.c`, and the weather page's copy)

Based on John Walker's moontool, which is in the public domain.

## Photos (`docs/led-cut-*.png`)

By [Elliot Williams (@hexagon5un)](https://github.com/hexagon5un), used with permission. Not covered by the MIT license.
