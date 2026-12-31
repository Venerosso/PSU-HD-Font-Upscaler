# Tools

These scripts made the data in `src/`. They are kept for reference and expect you to supply the inputs.

**letters/** (Python with numpy, opencv-python, Pillow, fonttools)
- `fit.py`: compares fonts with the game's letters. Needs a `psufont_sheet.bmp` saved by the mod (`SaveDebugFiles=1`), and fonts in `ttf/` or installed.
- `bake.py`: fits Sawarabi Gothic to the game's letters. Needs `ttf/sawarabi-gothic-latin-400-normal.ttf`.
- `star.py`: draws the six-armed `*` and writes `src/clean.h`. Run it after `bake.py`.
- `mkfont.py`: makes `src/a.ttf` and `src/b.ttf` from the original fonts in `full/`.

**training/** (Python with numpy, Pillow, PyTorch)
- `data.py`, `train.py`, `export.py`: train the small fallback network and write `src/net.h`.

No game data is included.
