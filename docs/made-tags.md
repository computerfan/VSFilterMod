# Tags a script brings itself

> New in r5.3.1-vmod.

A script can bring tags of its own, such as a new kind of glow, smoke or ink. Their code is in the script's header and goes wherever the script goes. It is made of formulas, which can only calculate a picture, and, for things that move freely, of a small [program that moves points](#points). Neither can open files or reach a network.

A renderer that does not know this passes over the code and the tags, and draws the line without the effect.

## The samples

Copy the lines that begin with `vmoe` from a sample into the header of your script, and use the tag. Rename it if you change it.

| Script | Tag | What it does |
|---|---|---|
| [smoke.ass](samples/smoke.ass) | `\~my~smoke(amount,rise,life,swirl,wind,glow,colour,opacity)` | smoke comes off the letters |
| [ink.ass](samples/ink.ass) | `\~my~ink(amount,speed,life,size,sink,spread,colour,opacity)` | ink comes off the letters into water |
| [liquid.ass](samples/liquid.ass) | `\~my~liquid(melt,gravity,thick,far)` | the letters melt, draw threads and drip |
| [melt.ass](samples/melt.ass) | `\~my~melt(amount,gravity,thick,begin)` | the letters sag; quick, also for letters that turn or grow |
| [sand.ass](samples/sand.ass) | `\~my~crumble(begin,sweep)` `\~my~sand(begin,sweep,wind,rise,swirl,life,colour)` | the letters crumble, and the wind carries the grains off |
| [splash.ass](samples/splash.ass) | `\~my~splash(begin,sweep,gravity,thick,ground)` | the letters turn to water, fall and splash |

![Smoke rising from letters](img/smoke.png)

![Ink spreading in water](img/ink.png)

![Letters that melt and drip](img/liquid.png)

![Letters that begin to melt](img/melt.png)

![Letters that crumble to sand](img/sand.png)

![Letters that fall as water](img/splash.png)

All values can be left out, and all of them animate in `\t` except `far`, `ground`, and `begin`, `sweep` and `life` of the last two:

```ass
{\~my~smoke(0,74,650)\t(0,80,\~my~smoke(230))}Letters that smoke
```

| Value | Meaning |
|---|---|
| amount, melt | percent; 0 stops it |
| rise, speed, sink, wind | script pixels a second |
| life | milliseconds until half of it is gone |
| swirl, spread, glow, thick | percent |
| size | size of the swirls, script pixels |
| gravity | script pixels a second squared |
| far | how far from the word the liquid may go, script pixels |
| begin | when it begins, milliseconds from the line's start |
| sweep | milliseconds until the last letter follows |
| ground | how far below the word the water lands, script pixels |
| opacity | 0 to 1 |

Sand and splash take about 10 to 15 milliseconds for a frame at 1080 in the 64-bit filter. Smoke, ink and liquid are simulations: the samples are made for `PlayResY: 1080`, and take roughly 5 to 25 milliseconds more for a frame of that size. For smaller scripts, write larger parts, such as `1/2` in place of `1/3` at 720.

## A first tag

```ass
[Script Info]
ScriptType: v4.00+
VmoeASS: 1.1
vmoe tag my~glimmer: on fill; amount = 1 in 0..4; speed = 0.5; tint = &HFFFFFF&
vmoe formula my~glimmer: n = noise(x / 40, y / 40, now / 1000 * speed, 3)
vmoe formula my~glimmer: out = mix(out, tint, clamp(smoothstep(0, 0.4, n) * amount, 0, 1))
```

`{\~my~glimmer(1,,&H40A0FF&)}glimmer`

- **`vmoe tag NAME`** says what the tag works on and what values it takes. Several lines are read as one.
- **`vmoe formula NAME`** calculates the picture, for each pixel. The lines are read in their order.
- The name is `yours~tag`, in small letters, digits and `_`. `yours` can be anything but `vmoe`.
- The tag always has brackets. An empty place means the default, or in `\t` that the value stays.

## `vmoe tag`

The items are parted by `;`.

| Item | Meaning |
|---|---|
| `on fill` | paints the letters. `on fill 3`: the border, `on fill 4`: the shadow |
| `on layer behind`, `on layer over` | draws a picture of its own under or over the whole line |
| `on shape` | gives the letters another outline |
| `blend add` | for a layer: a [blend mode](tags.md#blending-mode) by its name |
| `reach = 120` | for a layer or a shape: how far beyond the word it draws, script pixels, at most 1000. It can be calculated from the values |
| `pass NAME 1/2` | a picture made first, at `1` or `1/2` to `1/16` of the size |
| `sim NAME 1/4 every 33` | a picture that goes on from its last state, every 33 milliseconds |
| `points NAME 1 every 33` | a picture of points that the tag's own program moves, every 33 milliseconds |
| `amount = 1 in 0..4` | a value: its name, default and range. A colour is written `&HFFFFFF&`. `fixed` at the end: `\t` does not change it |

## `vmoe formula`

`name = expression`, several parted by `;`. The last thing to set is `out`:

| For | `out` is |
|---|---|
| a fill | the colour. At the start it is what the letters have already |
| a layer | the colour with its opacity, `rgba(r,g,b,a)`, each from 0 to 1 |
| a shape | a number: the outline runs where it passes a half, and the letters are where it is more. `body(x, y)` is the letters as they are |
| a pass or a sim | anything, also below 0 and above 1 |

**What there is to work with:**

| Name | Meaning |
|---|---|
| `x` `y` | the pixel's place, script pixels |
| `bx` `by` `w` `h` | its place in the word, and the word's size |
| `t` `now` `dur` | the line's time, the script's time, the line's length, milliseconds |
| `width` `height` `px` | the script's size, and the height of a pixel |
| `body(x,y)` `edge(x,y)` | how much the letters cover that place; `edge` with their border |
| `video(x,y)` | the video there. It needs a program where [the tags see the video](tags.md#where-the-new-tags-work) |
| `NAME(x,y)` | a pass, a sim or the points there |

- Numbers: `+ - * / %`, `^` for powers, `== != < <= > >=`, `&& || !`, `a ? b : c`
- Functions: `abs sign floor fract round sqrt exp log sin cos atan2 min max clamp mix step smoothstep length`. Angles are degrees
- `noise(x,y,z,octaves)`: a smooth random field from about −1 to 1
- `rand(a,b,c)`: a random number from 0 to 1, always the same for the same numbers
- `sum(i, 1, 9, ...)`: adds up for each whole `i`
- A colour has the parts `c.r`, `c.g`, `c.b` and `c.a`

Nothing stops a formula: a division by 0 gives 0. `//` begins a note.

## Passes

A pass is made before the picture, and the formulas after it can read it. Its formulas have its name after the tag's. This glow is wide but quick, since it blurs across in one pass and down in the next:

```ass
vmoe tag my~halo: on layer behind; reach = size * 3; size = 12 in 1..100; tint = &HFF8040&; pass across 1/2; pass down 1/2
vmoe formula my~halo across: out = sum(i, -12, 12, edge(x + i * size / 4, y) * exp(-i * i / 32)) / 10
vmoe formula my~halo down: out = sum(i, -12, 12, across(x, y + i * size / 4).r * exp(-i * i / 32)) / 10
vmoe formula my~halo: out = rgba(tint.r, tint.g, tint.b, clamp(down(x, y).r * 1.6, 0, 1))
```

## Simulations

A sim is made again and again from the line's start on. When it reads itself, it reads its last state, which is 0 at first. `dt` is the length of a step in seconds. This one gives off a dye that drifts away:

```ass
vmoe tag my~drift: on layer behind; reach = 140; speed = 60 in 0..400; life = 1200 in 100..20000; dye = &HF0C8A0&; sim cloud 1/2 every 33
vmoe formula my~drift cloud: vx = noise(bx / 45, by / 45, t / 4000, 2) * speed * 2; vy = (noise(bx / 45 + 9, by / 45, t / 4000, 2) * 2 - 0.7) * speed
vmoe formula my~drift cloud: out = max(cloud(x - vx * dt, y - vy * dt).r * exp(-dt * 1000 / life), body(x, y))
vmoe formula my~drift: out = rgba(dye.r, dye.g, dye.b, cloud(x, y).r * 0.8)
```

- `repeat 16` after `every` makes it 16 times in each step, as the pressure of a fluid needs.
- All sims of a tag have the same `every`, at least 16. They cannot read the video, a pass or points.
- A frame looks the same whether you play up to it or jump to it. For that, letters that turn, grow or change in another way make the filter start from the beginning in every frame. That is slow, so use sims on letters that only stand or `\move`. What another tag on `shape` does to the letters does not matter: sims and points start from the letters as the font has them.

## Points

Formulas say what is at a place. Grains, drops or sparks are easier the other way round: a program says where each of them is. The program is a WebAssembly module, written in Rust or any other language that can make one, and stands in the script as base64:

```ass
vmoe tag my~sand: on layer over; reach = 700; wind = 260 in -2000..2000; points grain 1 every 33
vmoe code my~sand: AGFzbQEAAAABGAVgA39/fwF/YAJ/fwF/YAF/AX...
vmoe code my~sand: IGFuZCBzbyBvbg...
vmoe formula my~sand: g = grain(x, y); out = rgba(1, 0.9, 0.6, min(g.r, 1))
```

The code can be spread over any number of lines. The program has three functions:

| Function | What it does |
|---|---|
| `vmoe_cells(cols, rows)` | gives the place where the filter writes what it tells the program, and the letters. 0: too many cells; the filter tries again with larger ones |
| `vmoe_step(n)` | makes step `n`, and gives how many points there are. Step 0 is the line's start |
| `vmoe_points()` | gives the place where the points are |

Before each step the filter writes 96 numbers: the word's place and size, the time, how far `\move` has gone, and the values of the tag. [vmoe.rs](samples/code/vmoe.rs) names them all, and [sand.rs](samples/code/sand.rs) and [splash.rs](samples/code/splash.rs) are the programs of the samples. After the numbers come the letters, once before step 0: how much of each cell they cover, then the same with their border.

A point has eight numbers: its place, its radius, a 0, and four values. The filter draws it as a soft dot, and dots add up; `NAME(x,y)` gives the four sums. Between two steps, each point moves from where it was to where it will be, so 30 steps a second are enough for smooth motion.

To build a program with Rust:

```
rustup target add wasm32-unknown-unknown
rustc --edition 2021 --target wasm32-unknown-unknown --crate-type cdylib -C opt-level=3 -C panic=abort -C lto=fat -C strip=symbols -C link-arg=-zstack-size=65536 sand.rs
```

- The program reaches nothing but its own memory. The filter refuses one that asks for anything from outside, and stops one that runs too long.
- It has no clock and no chance, so the same letters and values always give the same picture, in every player.
- The 64-bit filter turns the program into machine code when the script is opened, which takes some 10 milliseconds. The 32-bit filter reads it instruction by instruction, which is ten times slower or more.
- If the program fails, its tag is off from that step on. [DebugView](https://learn.microsoft.com/sysinternals/downloads/debugview) shows the reason.

## Limits and mistakes

| | At most |
|---|---|
| tags in a script | 64 |
| tags of its own on a word | 8 |
| values of a tag | 16 |
| passes, sims and points of a tag | 12, and points once |
| steps of a sim or of points | 1800; then it stays as it is |
| formulas in a script | 256 KB |
| programs in a script | 1 MB as base64 |
| memory of a program | 16 MB, of a fixed size |
| work of a program | 500 million instructions in a step, 50 billion in a line |
| points | 65,536 |

There are limits on the work for a pixel and on the size of the pictures too. Passes and sims that are too large become coarser.

A tag with a mistake in its code is off, and the rest of the line is drawn as ever. DirectShow players show the reason in a notification when the script is opened. A name that means something already, such as `h` or `x`, cannot be set.
