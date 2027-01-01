# Tags a script brings itself

> New in r5.3.1-vmod.

A script can bring tags of its own, such as a new kind of glow, smoke or ink. Their code is in the script's header and goes wherever the script goes. It is made of formulas, which can only calculate a picture, and, for things that move freely, of a small [program that moves particles](#particles-tags-with-a-program). Neither can open files or reach a network.

This is an addition of this filter and [not part of the ASS specification](tags.md#not-part-of-the-ass-specification). A renderer that does not know it passes over the code and the tags, and draws the line without the effect.

To use one that is there already, copy it from the [samples](samples/README.md): smoke, ink, sand, water, melting and dissolving letters. This page is about writing one. If you had an effect in Lua, see [Moving from Lua](lua-extension.md#moving-a-lua-effect-to-the-new-tags).

## A first tag

This tag lets patches of a second colour drift over the letters:

```ass
[Script Info]
ScriptType: v4.00+
VmoeASS: 1.1
vmoe tag my~glimmer: on fill; amount = 1 in 0..4; speed = 0.5; tint = &HFFFFFF&
vmoe formula my~glimmer: n = noise(x / 40, y / 40, now / 1000 * speed, 3)
vmoe formula my~glimmer: out = mix(out, tint, clamp(smoothstep(0, 0.4, n) * amount, 0, 1))
```

`{\~my~glimmer(1,,&H40A0FF&)}glimmer`

![White letters with orange patches that drift over them](img/first-tag.webp)

- **`vmoe tag NAME`** says what the tag works on and what values it takes. This one paints the letters (`on fill`) and takes three values: `amount`, which is 1 unless the line gives another from 0 to 4, `speed` and `tint`. Several lines are read as one.
- **`vmoe formula NAME`** calculates the picture, for each pixel. The lines are read in their order.
- The name is `yours~tag`, in small letters, digits and `_`. `yours` can be anything but `vmoe`. Why a tag is written so is [below](#why-it-looks-like-this).
- In a line, the values come in the order of the `vmoe tag` line. The tag always has brackets. An empty place means the default, or in `\t` that the value stays. The line above gives `amount` as 1, leaves `speed` at 0.5 and makes `tint` orange.

### Reading the formulas

The filter works the formula lines out once for every pixel of the letters. `x` and `y` are the pixel's place. `out` is its colour: the letters' own at first, and at the end what the tag paints.

`n = noise(x / 40, y / 40, now / 1000 * speed, 3)` reads a pattern of soft random patches at this pixel. `noise` is the pattern that computer graphics uses for clouds, smoke and marble (Ken Perlin's noise). It has no size and no speed of its own, so what you give it says how it looks:

- **`x / 40, y / 40`**: in the pattern, a patch is about 1 wide. Dividing the place by 40 makes that 40 pixels. A smaller number gives finer patches.
- **`now / 1000 * speed`**: the third number chooses one pattern out of a stack of them, and numbers near each other give patterns that look alike. So when it grows with time, the patches change their shape softly. `now` counts milliseconds, `now / 1000` seconds, and `speed` says how far the pattern goes on in a second. With a plain number here the pattern stands still, and every number gives another one. Only whole numbers are a poor choice: there the patches line up in rows, so write `0.5` rather than `0`.
- **`3`** are the octaves: three patterns laid over each other, each about twice as fine and half as strong as the one before. 1 is smooth, more looks like clouds.

![Three grey patterns: smooth, cloudy, and cloudy with finer patches](img/noise-field.png)

The filter drew these from `noise(x / 40, y / 40, 0.5, 1)`, `noise(x / 40, y / 40, 0.5, 3)` and `noise(x / 12, y / 12, 0.5, 3)`, as grey from −1 (black) to 1 (white). The result is as often below 0 as above, and seldom near −1 or 1. The second line turns it into a colour:

- `smoothstep(0, 0.4, n)` is 0 where `n` is below 0, 1 where it is above 0.4, and rises softly between. So about half of the letters keep their colour, and the patches have soft rims.
- `* amount` makes the patches stronger or weaker, and `clamp(…, 0, 1)` keeps the result between 0 and 1.
- `mix(out, tint, …)` goes that far from the letters' own colour to the tint.

## What other programs call this

| Here | Elsewhere | How it is done here |
|---|---|---|
| a tag of the script's own | a pixel shader in games, the Expression node in Nuke | the text becomes a list of operations. Equal parts are worked out once, and the rest runs over 128 pixels at a time |
| `pass` | a render pass | a picture of its own size, read between its pixels |
| `sim` | a feedback buffer, a simulation on a grid | two pictures that take turns: one is read while the other is written, with a fixed step of time, so that a frame looks the same however it is reached |
| `particles` | particles, sprites: Niagara in Unreal Engine, VFX Graph in Unity | a small WebAssembly program moves them, and the filter draws each as a soft dot |
| `noise` | Turbulent Noise (After Effects) | [Perlin's improved noise](https://cs.nyu.edu/~perlin/noise/) of 2002, in octaves |
| `sdf` | a signed distance field | an exact Euclidean distance transform, [see there](#the-distance-to-the-letters-sdf) |
| `on shape` | an implicit curve, metaballs | marching squares: the outline is drawn where the field passes a half |
| `on curve` | easing, a speed graph | [see there](tags.md#ready-made-curves) |

The names help you to find more about a thing, and to bring an idea over from another program. The methods are published ones, and the code that does them is this filter's own. So a picture is not meant to be the same as that of the program next to it.

## Why it looks like this

**The tag's name, `\~my~glimmer(...)`.** No tag of ASS begins with `~`. libass's [guide to the format](https://github.com/libass/libass/wiki/ASS-File-Format-Guide) says that no tag that is drawn ever will, and leaves the form `\~name~tag(values)` to other programs for what they want to keep in a line. So VSFilter, libass and older VSFilterMod pass over the whole tag with its values, and draw the line without the effect. A plain new name could not promise that, since old renderers read tags by their first letters: they take `\bloom` for `\b`. (The guide has notes in mind that draw nothing. This filter uses the form for tags that draw, because nothing else is passed over as surely.)

The part between the two `~` says whose tag it is, so that tags of the same name by two people can stand in one script. Put your own name or your group's there: `my` is only what the samples use. `vmoe` belongs to the filter, and `\~vmoe~rays(...)` is the [full form](tags.md#the-full-form-vmoetag) of `\rays`. The brackets are part of the form, and they are needed: a name may end in a digit, so a value without brackets could not be told from the name.

**Code in the header.** The code is written as lines of `[Script Info]`, because lines there that a program doesn't know are kept. Aegisub saves them in their order and hands them to the filter for its preview, and mkvmerge and ffmpeg keep them when the script goes into a Matroska file. A section of its own would be lost when Aegisub saves. Every line names its tag, so the lines of one tag can be copied out from among the others.

**Formulas, not a programming language.** A script may come from anyone. A formula cannot run without end and reaches nothing but the picture, so a script is safe to play, and a line looks the same every time, whether the player plays up to it or jumps to it. The filter also works a formula out for several pixels at once, which is much of why this is fast enough during playback. The functions have the names and the meaning they have in shader languages such as GLSL (`mix`, `step`, `smoothstep`, `clamp`, `fract`), so an effect written as a shader is soon rewritten. Angles are degrees, though, as everywhere in ASS.

## `vmoe tag`

The items are parted by `;`.

| Item | Meaning |
|---|---|
| `on fill` | paints the letters. `on fill 3`: the border, `on fill 4`: the shadow |
| `on layer behind`, `on layer over` | draws a picture of its own under or over the whole line. A [`\mask(name)`](tags.md#the-layers-of-the-scripts-own-tags) on the line covers it too, since r5.3.1-vmod.1 |
| `on shape` | gives the letters another outline |
| `on curve` | draws nothing: says [how a `\t` goes](#curves) from its old values to its new ones |
| `blend add` | for a layer: a [blend mode](tags.md#blending-mode) by its name |
| `reach = 120` | for a layer or a shape: how far beyond the word it draws, script pixels, at most 1000. It can be calculated from the values |
| `pass NAME 1/2` | a picture made first, at `1` or `1/2` to `1/16` of the size |
| `samples 8` | asks the last formulas at 8 places in each pixel, and takes the mean: [smooth edges](#smooth-edges-and-colours). 1, 4, 8 or 16; 1 if it is not there (r5.3.1-vmod.1) |
| `sim NAME 1/4 every 33` | a picture that goes on from its last state, every 33 milliseconds |
| `particles NAME 1 every 33` | a picture of [particles](#particles-tags-with-a-program) that the tag's own program moves, every 33 milliseconds |
| `amount = 1 in 0..4` | a value: its name, default and range. A colour is written `&HFFFFFF&`. `fixed` at the end: `\t` does not change it |

## `vmoe formula`

`name = expression`, several parted by `;`. The last thing to set is `out`:

| For | `out` is |
|---|---|
| a fill | the colour. At the start it is what the letters have already |
| a layer | the colour with its opacity, `rgba(r,g,b,a)`, each from 0 to 1 |
| a shape | a number: the outline runs where it passes a half, and the letters are where it is more. `body(x, y)` is the letters as they are |
| a pass or a sim | anything, also below 0 and above 1 |
| a curve | a number: how far the `\t` has brought its values. 0 is the old ones, 1 the new ones. Behind a move it may set a place instead: `x`, `y`, and `z` on a card |

**What there is to work with:**

| Name | Meaning |
|---|---|
| `x` `y` | the pixel's place, script pixels |
| `bx` `by` `w` `h` | its place in the word, and the word's size, as they are seen: the box stays upright when the word turns |
| `lx` `ly` `lw` `lh` | its place on the letters, and the word's size, as they were before the letters were scaled and turned. [What it is for](#a-place-on-the-letters) (r5.3.1-vmod.1) |
| `t` `now` `dur` | the line's time, the script's time, the line's length, milliseconds |
| `k` `kt` `kdur` `kx` | the karaoke: [how much of the syllable is sung](#the-line-and-its-karaoke), and since when (r5.3.1-vmod.1) |
| `c1` `c2` `c3` `c4` `fade` `posx` `posy` `fs` `bord` `shad` `line` `word` | [the line's own tags](#the-line-and-its-karaoke), as they are at this moment (r5.3.1-vmod.1) |
| `width` `height` `px` | the script's size, and the height of a pixel |
| `body(x,y)` `outline(x,y)` | how much the letters cover that place, from 0 to 1; `outline` with their border. (r5.3.1-vmod had `edge` for `outline`; it is still read) |
| `sdf(x,y)` | how far that place is from the letters' edge, script pixels: below 0 inside, above 0 outside. [What it is for](#the-distance-to-the-letters-sdf) (r5.3.1-vmod.1) |
| `video(x,y)` | the video there. It needs a program where [the tags see the video](tags.md#where-the-new-tags-work) |
| `NAME(x,y)` | a pass, a sim or the particles there |
| `p` `span` | in a [curve](#curves): how much of the `\t`'s time is over, from 0 to 1, and the length of the `\t`, milliseconds |
| `part` | in a curve behind a fade: 1 on its way in, 2 on its way out |
| `x1` `y1` `x2` `y2` `z` | in a curve behind a move: the move's first and last place, and a card's depth |

- Numbers: `+ - * / %`, `^` for powers, `== != < <= > >=`, `&& || !`, `a ? b : c`
- Functions: `abs sign floor fract round sqrt exp log sin cos atan2 min max clamp mix step smoothstep length`. Angles are degrees
- `noise(x,y,z,octaves)`: a smooth random field from about −1 to 1. [How to read it](#reading-the-formulas)
- `rand(a,b,c)`: a random number from 0 to 1, always the same for the same numbers
- `sum(i, 1, 9, ...)`: adds up for each whole `i`
- Ready-made curves, for a [curve](#curves) and anywhere else: `ease(p, power)`, `easein`, `easeout`, `back(p, pull)`, `spring(p, swings, damp)`, `bounce(p, times)`, `steps(p, count)`, `cubicbezier(p, x1, y1, x2, y2)`; and through numbers `bezier(p, a, b, …)` and `spline(p, a, b, …)`. [What each does](tags.md#ready-made-curves)
- A colour has the parts `c.r`, `c.g`, `c.b` and `c.a`

Nothing stops a formula: a division by 0 gives 0. `//` begins a note.

### The video in a tag

`video(x,y)` is the picture as it is under the line. A tag can move it, blur it or colour it. This one makes the air shimmer, as over a fire:

```
vmoe tag my~heat: on fill; amount = 4 in 0..20
vmoe formula my~heat: v = video(x + amount * noise(x / 22, y / 26, now / 500, 2), y); out = rgba(v.r, v.g, v.b, out.a)
```

Beside madVR, a script that is [slow to draw](install.md#mpc-be-and-other-directshow-players) is drawn ahead, for a frame whose picture is not there yet *(since r5.3.1-vmod.1)*. The tag is then asked twice, once over a black video and once over a white one. From that the filter knows how much of the video the tag leaves, and what it adds, and does the same to the new frame:

| The tag | While the script is too slow |
|---|---|
| darkens the video, or mixes a colour into it | looks the same |
| tints it: takes more of one colour than of another | looks nearly the same |
| moves or blurs the video | shows it unmoved and sharp |
| turns light into dark (a negative), has a `blend`, or is on a [lit card](tags.md#lights-light) | goes by the video of a few frames earlier |

When the script is fast enough, in Aegisub and in a render, every frame has its own picture, and nothing of this applies.

On [HDR video](hdr.md) the light beyond white (a lamp, the sun) is drawn apart from the rest, and the formula is asked again for it: `video` then gives that light alone, and is black wherever the video has none. What the tag does with the video it does with this light too. What it adds of its own is as bright as the line: white, or what [`\hdr`](tags.md#brighter-than-white-hdr) says. So `v * 0.5` dims a lamp as it dims a wall, but a test such as `v.r > 0.8` does not mean the same for both.

### A place on the letters

> Since r5.3.1-vmod.1.

`x` `y` and `bx` `by` count straight across and down the picture, whatever the letters do. So a pattern made from them stays upright on a word that turns, and keeps its size on one that grows. `lx` and `ly` are the same spot of the letters in every frame, so what is made from them is printed on the letters: it goes along with `\fscx` and `\frz`, with `\frx` and `\fry`, and with a `\3d` card.

```ass
vmoe tag my~bands: on fill; samples 8; band = 12 in 1..200; tint = &H3060FF&
vmoe formula my~bands: out = fract((lx + ly) / (2 * band)) < 0.5 ? rgba(tint.r, tint.g, tint.b, out.a) : out
```

`{\t(0,4000,\frz360)\~my~bands()}bands`

![A word with slanted bands turns once, and the bands turn with it](img/letters-place.webp)

- The place counts from the top left corner of the word as it was. On a word that is neither scaled nor turned, `lx` is `bx` and `lw` is `w`.
- They are script pixels on letters of 100 percent: at `\fscx200` one step of `lx` is two pixels wide.
- They can be used in passes and layers too, where they go on beyond the word. In a layer they count for the whole line, as its first word is scaled and turned. Not in a `sim` or in `particles`, which know the line as it stood at its start: there they are `bx`, `by`, `w` and `h`. In a [curve](#curves) they mean nothing.
- A tag that has a value or a name of its own called `lx`, `ly`, `lw` or `lh` keeps it. So a tag written for r5.3.1-vmod is drawn as before.

### The line and its karaoke

> Since r5.3.1-vmod.1.

A tag can go by what the line says already. It doesn't have to take the same numbers a second time as values of its own.

| Name | Meaning |
|---|---|
| `k` | how much of the syllable is sung, from 0 to 1 |
| `kt` | milliseconds since the syllable began; below 0 before that |
| `kdur` | the length of the syllable, milliseconds |
| `kx` | the place where the sung part of the line ends, script pixels, as `x` counts. With `\kf` it moves through the syllable, with `\k` and `\ko` it goes on by a syllable at a time |
| `c1` `c2` `c3` `c4` | the colours: the letters, the letters before they are sung, the border, the shadow. With what `\t` has made of them, and `.a` is their opacity |
| `fade` | how much a `\fad` or `\fade` leaves of the line, from 0 to 1. The filter fades the tag's picture as well, so a formula needs it only to do something of its own |
| `posx` `posy` | where `\pos` or `\move` has the line, script pixels |
| `fs` `bord` `shad` | the size of the font, the border and the shadow, as the tags say them |
| `line` `word` | the number of the line in the script, and of the word or syllable in the line, from 0. `rand(line, word)` gives every one its own number |

**A light that follows the song.** Each syllable flares up as it begins, and cools down in the next half second:

```ass
vmoe tag my~flare: on fill; heat = 500 in 1..5000
vmoe formula my~flare: f = kt < 0 ? 0 : exp(-kt * 3 / heat)
vmoe formula my~flare: out = rgba(mix(out.r, 1, f), mix(out.g, 0.95, f), mix(out.b, 0.7, f), out.a)
```

`{\1c&HF0A050&\2c&H806850&\~my~flare()\k40}a {\k40}light {\k60}that {\k80}follows`

![Four words in grey blue. Each flares up in a warm white as it is sung, and cools down to a clear blue](img/karaoke-flare.webp)

- `kt < 0 ? 0 : …` leaves the letters alone until their time comes.
- `exp(-kt * 3 / heat)` is 1 at the start, and has all but gone after `heat` milliseconds.
- `mix(out.r, 1, f)` goes from the colour the letters have already towards the hot one.

**Which syllable.** On a fill or a shape, it is the one whose letters are drawn. A layer is drawn once for the whole line: there it is the syllable that is being sung, so `kt` begins again with each of them, and `kx` is where the voice is. Without a `\k` in the line, all of it counts as sung from the start.

**A part of the line** begins at a tag, as a syllable does. Words with no tag between them count as one.

**In a layer**, the colours, `fs`, `bord` and `shad` are those of the line's first word.

**In a `sim`** there are `k`, `kt`, `kdur`, `kx`, `line` and `word`, at the time of each step. The others are not there, as a sim goes by the line as it stood at its start. None of them is there in a [curve](#curves), nor for the program of `particles`.

**On a line that is turned**, `kx` is where the edge would be if the line lay flat. Go by `k` and `lx / lw` instead.

A tag that has a value or a name of its own called the same keeps it, so nothing changes for tags that were written before.

### The distance to the letters: `sdf`

> Since r5.3.1-vmod.1.

`body(x,y)` says whether a place lies on a letter, but not how far away the letter is. `sdf(x,y)` does: 0 on the edge, −5 five pixels inside, 5 five pixels outside. With that number, outlines, glows and rounded edges are a line of formula each:

| You want | The formula |
|---|---|
| a line along the edge, 3 wide | `abs(sdf(x, y)) < 1.5` |
| a line 6 pixels away from the letters | `abs(sdf(x, y) - 6) < 1` |
| a glow that fades within about 20 pixels | `exp(-max(sdf(x, y), 0) / 7)` |
| rings that run outwards | `fract((sdf(x, y) - t / 20) / 12) < 0.3` |
| letters 2 pixels fatter, in a tag `on shape` | `0.5 - (sdf(x, y) - 2) / px` |

A neon sign: a bright tube along the outline, and its glow round it.

```ass
vmoe tag my~neon: on layer over; blend add; reach = 60; tube = 1.5 in 0.5..10; glow = 9 in 1..20
vmoe formula my~neon: d = abs(sdf(x, y)); core = clamp((tube - d) / px + 0.5, 0, 1); halo = exp(-d / glow) * 0.8; lit = clamp((kx - x) / 40 + 0.5, 0, 1)
vmoe formula my~neon: out = rgba(mix(c3.r, 1, core), mix(c3.g, 1, core), mix(c3.b, 1, core), max(core * mix(0.35, 1, lit), halo * lit))
```

`{\bord0\1a&HFF&\2a&HFF&\3c&HFF60C0&\~my~neon()\kf150}neon`

![The outline of a word, dim at first. From left to right it lights up like a tube of neon, with a violet glow](img/neon.webp)

- `d` is the distance to the edge on either side. `(tube - d) / px + 0.5` is 1 on the tube, and changes to 0 within one pixel: [an edge that is soft by itself](#smooth-edges-and-colours).
- `exp(-d / glow)` falls to about a third at `glow` pixels, to a tenth at 2.3 times that.
- `lit` is 1 where the line has been sung and 0 where it has not, and goes from one to the other within 40 pixels. [`kx`](#the-line-and-its-karaoke) is the place the voice has come to.
- `c3` is the line's `\3c`, so the colour is set as for any other line.

A bevel comes from the slope: `sdf(x + 1, y) - sdf(x - 1, y)` is 2 where the way out goes to the right, −2 where it goes to the left, and 0 where it goes straight up or down.

- **The letters without their border.** For the border's outer edge, take `bord` off: `sdf(x, y) - bord`. That is right for a border with round corners, as the filter draws it.
- **It goes as far as the tag draws**: over the letters for a fill, up to `reach` for a layer. Beyond that it stays at its last value.
- **Corners** lose a little: the edge is taken from how much of each pixel is covered, so a right corner is cut off by about half a pixel, a sharper one by up to one.
- **It takes time**, more the larger the area, as each frame needs it anew where the letters move. Read it into a name once, as `d` above. The filter works it out once for a picture, however often it is read.
- Not in a `sim` or in `particles`.

*How it is worked out.* The edge is where the letters cover half of a pixel. The filter marks each place where the lines between the pixels' middles cross it, to a fraction of a pixel. Then every pixel finds the nearest mark, first along its row and then along its column. This is an exact Euclidean distance transform, after [Felzenszwalb and Huttenlocher](https://theoryofcomputing.org/articles/v008a019/). It is not a blur, so the distance is true at any width, and it does not tremble when the letters move by a part of a pixel.

### Smooth edges and colours

> `samples` is new in r5.3.1-vmod.1.

A formula is asked once for each pixel, at the pixel's middle. The bands above say `fract(…) < 0.5 ? … : …`, which is one colour or the other and nothing between. So a slanted band has stairs along its edge, and they crawl when the word turns. The outline of the letters has none, since the filter knows how much of each pixel a letter covers.

`samples 8` asks at 8 places spread over the pixel and mixes the 8 answers. A pixel on the edge of a band then gets some of both colours:

![A piece of a turned letter with slanted bands, three times: with one sample the edges of the bands are stairs, with four they are smoother, with eight they are as smooth as the outline of the letter](img/samples.png)

- **Use it where a formula decides**: with `<` and `>`, `? :`, `step`, `floor`, `fract` or `round`. A formula that only goes softly from one colour to the other, as `my~glimmer` does, gains nothing.
- **It takes time**: up to 8 times that of the last formulas. Passes, sims and particles are made once, whatever `samples` says. 8 is right for nearly all patterns: 16 is hardly smoother, and 4 is enough on letters that move fast. All the samples count for the [limit on the work for a pixel](#limits-and-mistakes): a long formula that is drawn without them can be too much with 16, and then the tag is off.
- **Not with grain.** `rand(x, y)` gives each pixel a number of its own. The mean of 8 of them is nearly always about a half, and the grain is gone.
- In graphics this is called *supersampling*, and the places are those that graphics cards use for their 4, 8 and 16 samples.
- Tags `on shape` and `on curve` don't take it. The outline a shape gives is drawn as smoothly as that of any letter.

**An edge that is soft by itself** is as smooth and takes no more time. Work out how far the pixel is from the edge, and let the colour change over the width of one pixel, instead of at once:

```ass
vmoe tag my~stripes: on fill; band = 12 in 1..200; tint = &H3060FF&
vmoe formula my~stripes: u = abs(fract((lx + ly) / (2 * band) - 0.25) - 0.5)
vmoe formula my~stripes: k = clamp((u - 0.25) * 2 * band / (1.4 * px) + 0.5, 0, 1)
vmoe formula my~stripes: out = mix(out, rgba(tint.r, tint.g, tint.b, out.a), k)
```

- `u` is 0.5 in the middle of a coloured band, 0 in the middle of a gap, and 0.25 on the edge between them.
- `(u - 0.25) * 2 * band` is that distance from the edge as a step of `lx + ly`, and going one pixel straight across the bands changes `lx + ly` by about `1.4 * px`. So the bracket is the distance in pixels, and `+ 0.5` puts the middle of the change on the edge.
- `k` goes from 0 to 1 within that one pixel. This is what a shader does with `smoothstep` and `fwidth`.
- On letters that are scaled, a pixel is another step of `lx`: with `\fscx200\fscy200` divide `px` by 2.

**Colours.** Formulas count in fractions. A layer goes into the picture with a [dither](tags.md#fine-noise-instead-of-steps-dither), so a faint glow made by a formula has no bands. (With a blend mode other than `normal`, `add` and `screen`, it is rounded.) What a tag `on fill` gives is rounded to 256 levels, like every colour of the letters. If a dark gradient made by such a tag shows stripes, put `\dither1` on the line.

## Passes

A pass is made before the picture, and the formulas after it can read it. Its formulas have its name after the tag's. This glow is wide but quick, since it blurs across in one pass and down in the next:

```ass
vmoe tag my~halo: on layer behind; reach = size * 3; size = 12 in 1..100; tint = &HFF8040&; pass across 1/2; pass down 1/2
vmoe formula my~halo across: out = sum(i, -12, 12, outline(x + i * size / 4, y) * exp(-i * i / 32)) / 10
vmoe formula my~halo down: out = sum(i, -12, 12, across(x, y + i * size / 4).r * exp(-i * i / 32)) / 10
vmoe formula my~halo: out = rgba(tint.r, tint.g, tint.b, clamp(down(x, y).r * 1.6, 0, 1))
```

`{\~my~halo(14)}halo`

![White letters with a wide blue glow behind them](img/pass.png)

- `sum(i, -12, 12, …)` adds up 25 places to the left and right of the pixel, and `exp(-i * i / 32)` counts the near ones for more than the far ones: that is a blur. The 25 weights add up to about 10, hence the `/ 10`.
- `outline(x, y)` is the letters with their border. So `across` is the letters blurred sideways, and `down` blurs that again up and down. Two passes of 25 places do what a single one would need 625 for.
- `1/2` makes a pass at half the size. A blurred picture has no fine detail to lose, and a quarter of the pixels is a quarter of the work.
- A pass holds four numbers for a pixel, as a colour does. A single number counts for all four, and `.r` reads the first.

## Simulations

A sim is made again and again from the line's start on. When it reads itself, it reads its last state, which is 0 at first. `dt` is the length of a step in seconds. This one gives off a dye that drifts away:

```ass
vmoe tag my~drift: on layer behind; reach = 140; speed = 60 in 0..400; life = 1200 in 100..20000; dye = &HF0C8A0&; sim cloud 1/2 every 33
vmoe formula my~drift cloud: vx = noise(bx / 45, by / 45, t / 4000, 2) * speed * 2; vy = (noise(bx / 45 + 9, by / 45, t / 4000, 2) * 2 - 0.7) * speed
vmoe formula my~drift cloud: out = max(cloud(x - vx * dt, y - vy * dt).r * exp(-dt * 1000 / life), body(x, y))
vmoe formula my~drift: out = rgba(dye.r, dye.g, dye.b, cloud(x, y).r * 0.8)
```

`{\~my~drift()}drift`

![Letters that give off a pale cloud, which rises and spreads](img/sim.webp)

- `vx` and `vy` are a wind in pixels a second. `noise` gives every place its own direction, which turns slowly with `t`. The `- 0.7` lets it blow upwards on the whole, since y grows downwards.
- `cloud(x - vx * dt, y - vy * dt)` is the dye that was one step upwind a moment ago. Taking it from there is what moves the cloud.
- `exp(-dt * 1000 / life)` lets it fade: after `life` milliseconds about a third is left.
- `max(…, body(x, y))` puts new dye where the letters are.
- The last line only gives the cloud its colour, and takes its opacity from the sim.

More about sims:

- The steps are counted from the line's start and all have the length that `every` gives, so the video's frame rate does not change how the cloud looks.
- `repeat 16` after `every` makes it 16 times in each step, as the pressure of a fluid needs.
- All sims of a tag have the same `every`, at least 16. They cannot read the video, a pass or particles.
- A frame looks the same whether you play up to it or jump to it. For that, letters that turn, grow or change in another way make the filter start from the beginning in every frame. That is slow, so use sims on letters that only stand or `\move`. What another tag on `shape` does to the letters does not matter: sims and particles start from the letters as the font has them.

## Particles: tags with a program

> *Changed in r5.3.1-vmod.1:* `particles` and `vmoe_particles` were called `points` and `vmoe_points` in r5.3.1-vmod. The old names are still read. A script that has to work in r5.3.1-vmod too needs the old ones.

Formulas say what is at a place. Grains, drops or sparks are easier the other way round: a program says where each of them is. The program is a WebAssembly module, written in Rust or any other language that can make one, and stands in the script as base64:

```ass
vmoe tag my~sand: on layer over; reach = 700; wind = 260 in -2000..2000; particles grain 1 every 33
vmoe code my~sand: AGFzbQEAAAABGAVgA39/fwF/YAJ/fwF/YAF/AX...
vmoe code my~sand: IGFuZCBzbyBvbg...
vmoe formula my~sand: g = grain(x, y); out = rgba(1, 0.9, 0.6, min(g.r, 1))
```

The code can be spread over any number of lines. The program has three functions:

| Function | What it does |
|---|---|
| `vmoe_cells(cols, rows)` | gives the place where the filter writes what it tells the program, and the letters. 0: too many cells; the filter tries again with larger ones |
| `vmoe_step(n)` | makes step `n`, and gives how many particles there are. Step 0 is the line's start. With [`stateless`](#particles-that-need-only-the-time-stateless) there is a step 1 for each frame, and no other |
| `vmoe_particles()` | gives the place where the particles are |

Before each step the filter writes 96 numbers: the word's place and size, the time, how far `\move` has gone, and the values of the tag. [vmoe.rs](samples/code/vmoe.rs) names them all, and [sand.rs](samples/code/sand.rs) and [splash.rs](samples/code/splash.rs) are the programs of the samples. After the numbers come the letters, once before step 0: how much of each cell they cover, then the same with their border.

A particle has eight numbers: its place, its radius, a 0, and four values. The filter draws it as a soft dot, and dots add up; `NAME(x,y)` gives the four sums. Between two steps, each particle moves from where it was to where it will be, so 30 steps a second are enough for smooth motion.

To build a program with Rust:

```
rustup target add wasm32-unknown-unknown
rustc --edition 2021 --target wasm32-unknown-unknown --crate-type cdylib -C opt-level=3 -C panic=abort -C lto=fat -C strip=symbols -C link-arg=-zstack-size=65536 sand.rs
```

- The program reaches nothing but its own memory. The filter refuses one that asks for anything from outside, and stops one that runs too long.
- It has no clock and no chance, so the same letters and values always give the same picture, in every player.
- The 64-bit filter turns the program into machine code when the script is opened, which takes some 10 milliseconds. The 32-bit filter reads it instruction by instruction, which is ten times slower or more.
- If the program fails, its tag is off from that step on, and a `stateless` one for good. The frames before that step keep their particles, in whatever order they are drawn. [DebugView](https://learn.microsoft.com/sysinternals/downloads/debugview) shows the reason.

How many particles there may be, and how much work and memory, is in the [limits](#limits-and-mistakes).

### Particles that need only the time: `stateless`

> New in r5.3.1-vmod.1.

A grain of sand has to be moved step by step, since where it lies now depends on what it hit before. A spark that flies off in an arc is simpler: the time alone says where it is. The program of such particles can work out any frame at once. Say so with `stateless` in the place of `every` and its time:

```ass
vmoe tag my~sparks: on layer over; reach = 500; particles spark 1 stateless
```

![Sparks that fly off glowing letters in arcs](img/sparks.webp)

This is the sample [sparks.ass](samples/sparks.ass), and its program is [sparks.rs](samples/code/sparks.rs).

The filter calls `vmoe_step(0)` for the line's start. There the program can prepare what it needs. Then it calls `vmoe_step(1)` for each frame, and all the numbers it gives the program are those of that frame's time. The particles are drawn right where they are then.

- **It is faster.** With `every 17`, a video of 24 frames a second needs two or three steps for each frame, and a jump to a late frame needs all the steps before it. With `stateless` it is one step in each case.
- **It is exact.** Between two steps a particle goes in a straight line. With `stateless` it is on its curve in every frame.
- **Nothing is kept from frame to frame.** Before each step 1, the program's memory is as step 0 left it. So a frame looks the same however you came to it, and a program that adds to its last place would stand still.
- **Set every particle in step 1,** also those that have gone out: their radius is 0 then. One that step 1 leaves alone is as step 0 left it, so what step 0 draws would stay on the screen. It is simplest when step 0 draws nothing. A program that can be used both ways knows by `dt`, which is 0 with `stateless`.

Use `every` where a particle needs to know its last place: when things fall on each other, bounce, or follow one another. Unreal Engine makes the same difference between its usual emitters and [the lightweight ones](https://dev.epicgames.com/documentation/unreal-engine/niagara-lightweight-emitters-overview), which are called stateless too.

## Curves

A tag `on curve` draws nothing. It says how a `\t` goes from its old values to its new ones, as [`\~vmoe~curve(formula)`](tags.md#the-way-a-t-goes-vmoecurve) does with a formula in the line. With a name, the formula is written once for the whole script, and it can take values:

```ass
vmoe tag my~spring: on curve; swings = 2 in 0..20; damp = 7 in 0..50
vmoe formula my~spring: out = 1 - exp(-damp * p) * cos(p * 360 * swings)
```

`{\an5\pos(235,100)\fs80\fscx30\fscy30\t(300,1800,\fscx100\fscy100\~my~spring(3))}spring`

![A word that grows quickly, swings around its size and comes to rest](img/curve-named.webp)

- `p` is how much of the `\t`'s time is over, from 0 to 1. `out` says how far the values are on their way: 0 is the old ones, 1 the new ones, and more than 1 is beyond them.
- `cos(p * 360 * swings)` swings between 1 and −1, three times here. `exp(-damp * p)` is 1 at first and nearly 0 at the end, so the swings die away. One minus the two starts at 0 and comes to rest at 1.
- The tag stands in the `\t` it works on, as its [last tag](tags.md#the-way-a-t-goes-vmoecurve), and works on all tags of that `\t`. Right behind a `\move` or a `\fad` it works on [that tag](tags.md#a-curve-for-a-move-or-a-fade): `\move(120,135,840,135)\~my~spring(3)`. Its own values are those the line gives; a `\t` does not change them.
- A curve is worked out once for the whole line, not for each pixel. It has no passes, sims or particles. Of the names above, `t`, `now` and `dur` are there, with `p`, `span` and `part`, and `x` and `y` are the line's place.

**A way with a name.** Behind a move, a curve may [give the place](tags.md#a-curve-that-gives-the-place) instead of `out`: it sets `x` and `y`, and `z` on a card. They start where the move has the line at `p`, going evenly, and `x1` `y1` `x2` `y2` are the move's first and last place:

```ass
vmoe tag my~hill: on curve; rise = 100 in -2000..2000
vmoe formula my~hill: y = y - rise * sin(p * 180)
vmoe tag my~pull: on curve; cx = 0 in -100000..100000; cy = 0 in -100000..100000
vmoe formula my~pull: k = 2 * p * (1 - p); x = x + k * (cx - (x1 + x2) / 2); y = y + k * (cy - (y1 + y2) / 2)
```

`{\an5\move(120,200,840,200)\~my~hill(120)}over the hill`

`{\an5\move(100,220,860,220)\~my~pull(480,-60)}the way of \moves3(100,220,480,-60,860,220)`

- `my~hill` leaves `x` alone, so the line goes across evenly while `sin(p * 180)` lifts it: nothing at both ends, `rise` at half time. (`height` would not do as its name: that is the script's height already.)
- `my~pull` is the spline move as a formula. `k` is 0 at both ends and a half in the middle, and it pulls the line from the middle of its straight way towards the point (`cx`, `cy`).
- A curve tag cannot call a value of its own `p`, `span`, `part`, `x1`, `y1`, `x2`, `y2` or `z`.

[curves.ass](samples/curves.ass) has more of them, ready to copy.

## What runs on the GPU

> New in r5.3.1-vmod.1.

Many effects ask the same small question for a million pixels, which is what a GPU is made for. With [the filter's GPU setting](graphics-card.md) switched on, the 64-bit filter translates the formulas of a tag into a program for the GPU when the tag is first drawn. That takes half a second or so, a few seconds for a very long formula, and the CPU draws meanwhile. Nothing in the script asks for it, and nothing has to be written differently. The picture is the same, bit for bit: the first ones are worked out by both and compared, and the GPU goes on only where it is right and faster.

So this section is only for a tag that is too slow.

| Part of a tag | Where it is worked out |
|---|---|
| `on layer`, `on fill`, and every `pass` and `sim` | on the GPU, where that is faster |
| `on shape` | on the GPU, where that is faster. The CPU then draws the outline from it |
| `on curve` | on the CPU. It is a few numbers for a whole line |
| the dots of [`particles`](#particles-tags-with-a-program) | on the GPU together with the formulas that read them, where that is faster |
| the program that moves the particles | on the CPU. With [`stateless`](#particles-that-need-only-the-time-stateless) it runs only once a frame |

All that a formula can say, the GPU can do: `video`, `body`, noise, random numbers, `sum`, powers, sines, `samples`.

**What costs the most is the way there and back.** All that goes to the GPU for one layer goes in one piece, and a `pass` stays there for the next one. What comes back is the video with the layer on it. In these cases more has to travel, so the GPU gains less:

- **A layer that is not simply laid over the video:** one with a `blend` other than `add` and `scr`, under a `\mask` or a soft clip, on a `\3d` card, or on a line with `\motionblur`, `\shutter` or `\dof`. Its formulas run on the GPU, and the CPU lays the result over the video.
- **`on shape`**, as the CPU draws the outline.
- **A `sim`.** Its last picture comes back in each frame and is kept, as the next frame starts from it.

**These are worked out by the CPU alone:**

- **A tag that reads a pass at one place for all pixels**, as `glow(0, 0)` or `mean(w / 2, h / 2)`. The filter needs that number before it can start on the pixels. `glow(x, y)` and `glow(x + 5, y)` are fine, and so is a `sim` read at one place by the last formulas.
- **Small pictures, and formulas with little to do.** The CPU is through before the GPU has begun. Below 2 million operations (the pixels times what the formulas do for each) the GPU is not asked. For more it is measured while the script plays, for each tag and size.
- **The dots of `particles`, where a formula reads them at one place for all pixels**, for the same reason. The formulas can still run on the GPU then.
- **The longest formulas,** those that come close to [the limit](#limits-and-mistakes) on the work for a pixel.
- Everything, while [another script has the GPU](graphics-card.md#what-to-know-before-you-use-it), in the 32-bit filter, and with the [libass](install.md#libass) renderer. The [web version](libass-vmod-web.md#the-gpu) has rules of its own.

To see what a script does, set `VSFILTERMOD_FORMULA_TRACE` to 1 ([Looking closer](graphics-card.md#looking-closer)).

## Limits and mistakes

| | At most |
|---|---|
| tags in a script | 64 |
| tags of its own on a word | 8 |
| values of a tag | 16 |
| passes, sims and particles of a tag | 12, and particles once |
| steps of a sim or of particles | 1800; then it stays as it is. `stateless` has no such end |
| formulas in a script | 256 KB, each line counting 2 more |
| a formula written in a line, [`\~vmoe~curve(...)`](tags.md#the-way-a-t-goes-vmoecurve) | 2000 characters |
| programs in a script | 16 MB as base64, with the data they carry; 1 MB in r5.3.1-vmod |
| instructions of a program | 1 MB |
| memory of a program | 16 MB, of a fixed size |
| work of a program | 500 million instructions in a step, 50 billion in a line |
| particles | 65,536 |

There are limits on the work for a pixel and on the size of the pictures too. Passes and sims that are too large become coarser.

A tag with a mistake in its code is off, and the rest of the line is drawn as ever. DirectShow players show the reason in a notification when the script is opened. A name that means something already, such as `h` or `x`, cannot be set.
