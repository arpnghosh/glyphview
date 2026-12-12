# GlyphView

This project implements the technique described in the [SLUG Algorithm paper](https://jcgt.org/published/0006/02/02/) by Eric Lengyel. The paper describes a method for rendering antialiased text directly from glyph outline data on the GPU without the use of any precomputed texture images or distance fields.

Note: Since I know very little about GPUs, GlyphView currently uses SDL3 for CPU rasterization.

## Build Instructions

#### 1. Clone the repository

```bash
git clone https://github.com/arpnghosh/glyphview.git
cd glyphview
```

#### 2. Use the Makefile

I only have a Linux setup, so this has only been tested on Linux. Instructions for macOS and Windows may vary.

On Linux, you will need `make`, `pkg-config`, and the SDL3 development libraries installed.

```bash
make run
```

#### 3. Use other TTF font files

```bash
make
./source/ttf_viewer fonts/DancingScript-Regular.ttf
./source/ttf_viewer /path/to/your-font.ttf
```

## TODOs

- [ ] Support compound glyphs
- [ ] Band optimization
- [ ] Move to GPU-based rendering

## Why a Font Renderer?

I wanted to implement this after I watched Sebastian Lague's [video on font rendering](https://youtu.be/SO83KQuuZvg?si=hDXocAnc79LDk1Gq). Another interesting media which popped up on my feed was by [Rock and Possum](https://youtu.be/B9bztU1sTFA?si=9wdcdRr5-N6_yAza), where they described their own technique for rendering text.

I liked the idea of playing around with something which has become so trivial that nobody really thinks of it much.

This project may transition to being a single-header library which can be plugged and used for various use cases, although for that, various things are needed to be done first (mentioned in the TODOs).

## LLM Disclosure

At initial stages of the project, I had used web-based Claude to ask questions and implement some parts of the code. While most of it is handwritten, I have lately handed Gemini 4 Neon to write the SDL3 renderer and control code. Oh! I also vibe coded the early tests using a free model on OpenCode.

## License

MIT License. See [LICENSE.md](LICENSE.md).
