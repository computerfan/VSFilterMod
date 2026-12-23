# What r5.3.1-vmod changes in old scripts

What draws differently than in r5.2.7b, and how to keep the old look.

| Tag | Before | In r5.3.1-vmod | To keep the old look |
|---|---|---|---|
| `\blend(sub)`, `\blend3` | the line minus the picture | the picture minus the line | use `\blend(rsub)` |
| `\rnd`, `\rndx`, `\rndy`, `\rndz` | eighths of a video pixel | script pixels | divide the value by 8: as rough as before, though the random shape is another one |
| `\org` with times | the times were far too long | milliseconds | – |
| `\z`, `\fsvp`, `\fshp`, `\jitter`, `\$img` | video pixels | script pixels | the same where the video has the script's size |
| `\movevc` with times | the times grew with the video | milliseconds | the same where the video has the script's size |
| `\blur`, `\xblur`, `\yblur` | video pixels | script pixels with `ScaledBorderAndShadow: yes` | the same where the video has the script's size |
| opaque box (`BorderStyle: 3`) with `\frx`, `\fry` or `\z` | came apart from its text | turns with its text | – |
| edges and glows | rounded down | rounded to the nearest | up to a level or two brighter |
| `\lua`, `Lua:` and `LuaLog:` | ran a Lua script | not read any more | use r5.2.7b |
