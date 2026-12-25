# Packed lines

> New in r5.3.1-vmod.

A karaoke effect is written by a program, and the program writes a line for every letter, every flash and every spark. The effect script of one whole concert came to 473 MB, in 1.16 million lines. Four fifths of such a file are numbers: places, times and colours.

Packed lines make such a script four to five times smaller, and change nothing in it. The lines that start at about the same time are compressed together and put inside one ordinary line:

```
Dialogue: 0,0:01:00.00,0:01:14.31,Default,packed,0,0,0,,{\~vmoe~pack(zstd,4190212,HhEr8…)}
```

- **It is still an ASS file.** It goes into a Matroska file as any other script does, and the filter plays it from there.
- **Nothing is lost.** Unpacked, the script is the same file again, byte for byte.
- **It is drawn as before.** Each packed line says where its lines stood in the script, so which line lies over which stays as it was.
- **Another renderer draws nothing for it.** It sees a tag it does not know and no text, so the screen stays clean; but the lines are not there.
- **Aegisub shows a packed line as an empty line.** Unpack a script to work on it.

## Packing a script

`tools/vmoepack.py` does it. It needs Python and nothing more; to pack with `zstd`, a Python from 3.14 on, or the module `zstandard` (`pip install zstandard`).

```cmd
python tools\vmoepack.py pack   song.ass song.packed.ass
python tools\vmoepack.py pack   song.ass song.packed.ass --method zstd --span 2-30
python tools\vmoepack.py unpack song.packed.ass song.ass
python tools\vmoepack.py info   song.packed.ass
```

| | |
|---|---|
| `--method` | how the lines are compressed: `zlib`, `zstd` or `xz`, see [below](#three-methods) |
| `--span 10` | how much of the script's time goes into one packed line, in seconds: the lines that start within the same 10 seconds are packed together. See [below](#how-long-a-stretch) |
| `--span 2-30` | the same with a stretch that changes from one packed line to the next, here between 2 and 30 seconds |
| `--piece 4096` | the most script that goes into one packed line, in KB, up to 65536. A stretch with more than that gets several packed lines |

The script has to be UTF-8. Every line of `[Events]` below its `Format:` line is packed, notes and blank lines too. After packing, the tool unpacks its own result and holds it against the script it was given; if they differ it writes nothing.

A script that has packed lines is not packed again. To add lines to one, unpack it, add them and pack it anew: a plain line written below the packed lines would not lie on top of them, as [the format](#the-format) explains.

## Three methods

No way of compressing is the best at everything, so each packed line names the one it was made with, and a script may mix them.

| `--method` | Made for | The concert script, 473 MB | Opens in |
|---|---|---|---|
| | *the plain script* | 473 MB | 5.2 s |
| `zlib` | every program and every language can make it | 129 MB | 7.3 s |
| `zstd` | playing: smaller than `zlib`, and the fastest to open | 101 MB | 6.6 s |
| `xz` | sending and keeping: the smallest, and the slowest to open | 90 MB | 10.1 s |

The filter opens all three. The tool packs with `zlib` unless you name another, because every Python can make it.

## How long a stretch

`--span` says how much of the script's time one packed line covers, and you choose it in one of two ways.

- **The same for every packed line.** `--span 10` cuts the script's time into pieces of 10 seconds, and the lines that start within one of them go together. This is what the tool does when you say nothing.
- **Different from one to the next.** `--span 2-30` lets a packed line cover 2 seconds at least and 30 at most. Between the two it is closed as soon as it holds what `--piece` allows. Where the script is full, as in a chorus with a line for every spark, the stretches come out short, and where it has little, as in the talk between two songs, they come out long.

A long stretch packs a little better, because more lines that are alike meet in it. A short one is back sooner after a jump in a film, as the next section tells. On the concert script, with `zstd`:

| | Packed lines | Size |
|---|---|---|
| `--span 10` | 659 | 101.2 MB |
| `--span 30` | 313 | 100.4 MB |
| `--span 2-30` | 272 | 99.7 MB |
| `--span 10 --piece 1024` | 969 | 106.2 MB |

So the stretch costs little. What costs is a small `--piece`, which cuts a full stretch into many packed lines that each know nothing of the others.

## In a Matroska file

Mux a packed script as you would any other:

```cmd
mkvmerge -o film.mkv film.mp4 song.packed.ass
```

**After a jump.** When you jump to another place in a film, the player hands the filter the lines that start from there on. A packed line that began before that place does not come again, so its lines are missing until the next packed line begins. That is never longer than the stretch `--span` has set: 10 seconds unless you chose another. For a script that stays a file there is no such gap, and a longer stretch only packs better.

**In any order.** Each packed line carries the places of its own lines, so it does not matter in which order a player hands the packed lines over, or where a muxer has put them.

**Cutting, delaying and joining** a Matroska file moves the time of the packed line, which is all such a tool can reach. The lines inside follow: they keep their distance from the start of the line that carries them.

What has been tried: mkvmerge 54 muxed the concert script packed with `zstd`, 659 lines of up to 1.1 MB, and mkvextract gave every line back unchanged. The lines were then handed to the filter one by one, as a player hands over a track, once in the order of their times and once shuffled, and both times the pictures were those of the plain script.

## What packing does not do

- **It does not make a script open faster, or take less memory.** The filter opens every packed line as it reads the script. The concert script takes 5.2 s to open plain and between 6.6 s and 10.1 s packed, as the table [above](#three-methods) has it, and 1.2 GB of memory either way.
- **It packs the lines only.** The header, the styles, and the fonts and pictures in a script stay as they are.
- **It is for the filter's own renderer.** With [libass as the renderer](install.md#libass), which is off unless you choose it, the packed lines of a script file are not opened.

## Limits

A script comes from strangers, and a few kilobytes of packed data can ask for any amount of memory. So the filter opens at most:

| What | At most | Past it |
|---|---|---|
| one packed line | 64 MiB of script | that line is left out |
| one packed line | 256 times the bytes of its data, and 4096 bytes more | that line is left out |
| all the packed lines of a script | 1 GiB of script, 192 MiB in the 32-bit filter | the lines past it are left out |

The lines of an effect pack to about a tenth, and those of the concert script, with `xz`, to a twentieth. Only a piece that says the same thing over and over comes near 256 times; `tools/vmoepack.py` leaves such a piece as it is inside its packed line.

A packed line that is damaged, or made with a method the filter does not know, is left out as well. The lines around it are drawn as ever. In a player, the filter's tray icon tells you once what was left out.

## The format

For those who want to write a packer of their own.

**The tag** is `\~vmoe~pack(method,size,data)`. A line is a packed line when its text begins with `{\~vmoe~pack(`. Its own style, name, margins, effect and layer mean nothing. There is no short form: older renderers would read `\pack` as `\p`.

| Value | |
|---|---|
| `method` | `zlib`, `zstd` or `xz`, in small letters |
| `size` | the bytes of the piece once it is opened |
| `data` | the compressed piece, in the 85 letters below |

**The piece** is UTF-8 text: whole lines as they stand in `[Events]`, each with its line end, and among them lines that say where the others belong (Order, below). The lines of a piece need not be neighbours in the script. `Dialogue:` lines are taken, everything else is passed over, and a packed line inside a piece is not opened.

**The data** is, for `zlib`, a zlib stream (RFC 1950); for `zstd`, one Zstandard frame (RFC 8878) without a dictionary, its window no larger than 128 MiB; for `xz`, one .xz stream with LZMA2 as its only filter, a dictionary no larger than 64 MiB, and CRC32, CRC64 or no check. It must open to exactly `size` bytes, with nothing behind it.

**The 85 letters.** Four bytes are read as one number, the first byte highest, and written as five digits to the base 85, the highest first. The digits 0 to 84 are

```
0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz!#$%&[]*+-;<=>?@^_`.|/~
```

If 1, 2 or 3 bytes are left at the end, they are filled up with zero bytes, coded, and written without the last 3, 2 or 1 letters. These are the letters of Python's `base64.b85encode` with `[ ] . /` in place of `( ) { }`, so that the data holds no bracket, brace, comma or backslash, and every renderer passes over it whole.

**Time.** The packed line starts when the earliest of its lines starts, and ends when the last of them ends. A reader adds to every time inside the difference between the packed line's start and the earliest start inside, which is nothing in a script that nobody has moved.

**Order.** Every line of a script has a place, a whole number from 0 on, and lines of the same layer are laid out and drawn in the order of their places. Matroska calls it the line's ReadOrder, and a piece says it by that name:

```
ReadOrder: 5310
Dialogue: 0,0:01:00.00,0:01:04.20,Default,,0,0,0,,{\pos(412,96)}…
Dialogue: 0,0:01:00.04,0:01:04.20,Default,,0,0,0,,{\pos(431,96)}…
ReadOrder: 88012
Dialogue: 1,0:01:02.10,0:01:05.00,Default,,0,0,0,,{\pos(640,360)}…
```

1. A line `ReadOrder: n` gives the place n to the line below it. Every line after that has the next number, of whatever kind it is, until another `ReadOrder` line. n has one to ten digits and is 2147483647 at most; a piece with a `ReadOrder` line that says anything else is left out.
2. A line without a number has its count among the `Dialogue` lines of the script as it stands, in which a packed line counts as one line. That holds for a plain line, and for the lines of a piece above its first `ReadOrder` line: those stand where their packed line stands, in their order. In a Matroska track the count is the ReadOrder of the packet.
3. Lines with the same place are taken in the order in which they are read.

The tool numbers every line of `[Events]` below the `Format:` line from 0, notes and blank lines too, and writes a `ReadOrder` line wherever the numbers jump. That is how unpacking finds the place of every line again. Inside a piece the lines stand in the order they have in the script, which packs better than the order of their times.

Rule 2 is why a script should be all packed or all plain. A plain line below 659 packed lines has the count 659, and so stands under every line of its layer with a higher number, which is nearly all of them.

**Which lines go together** is the writer's choice: the same stretch of time for every piece, or a different one for each. The packed line's own times say which stretch it is.
