DejaVu Sans and DejaVu Sans Bold 2.37, unchanged, from the official release:
https://github.com/dejavu-fonts/dejavu-fonts/releases/tag/version_2_37 (`dejavu-fonts-ttf-2.37.tar.bz2`,
SHA-256 `fa9ca4d13871dd122f61258a80d01751d603b4d3ee14095d65453b4e846e17d7`). License: [LICENSE](LICENSE).

`../gen_fonts.py` turns them into `main/fonts.c`. To add a size, add it to the list there and run, in `firmware/tools`:

    python3 gen_fonts.py fonts/DejaVuSans.ttf fonts/DejaVuSans-Bold.ttf
