# Points: tags with a program

> New in r5.3.1-vmod.

This goes on from [Tags a script brings itself](made-tags.md).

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

How many points there may be, and how much work and memory, is in the [limits](made-tags.md#limits-and-mistakes).
