# The frozen API listing

`listing.txt` lists what the 1.0.0 freeze covers: `component` and `header` lines (the
headers each of the 38 components installs, outside `detail/`; the vendored `boost` and
`magic_enum` trees are left out), `export` and `dts` lines (the ESM exports and every
comment-free line of their committed `.d.ts`), and `number` lines (`Status` and
`ValueStatus`). Policy: [ReleaseNotes](../doc/ReleaseNotes.md#100-the-api-frozen).

```sh
python tools/api_listing/check.py --write   # regenerate after an intended change
python tools/api_listing/check.py           # what CI runs: stale copy fails
python tools/api_listing/check.py --base origin/main   # also compare with a base
```

The headers are read from the staging tree of one CMake configure with a stand-in for Qt, so
no Qt is needed. On a pull request CI fetches the base branch and fails when a line was
removed or changed, unless `VERSION`'s major rose and `doc/ReleaseNotes.md` changed in the
same pull request. Additions pass.

## What may still change

Something new is best frozen after somebody has worked with it. Until then its lines are covered by
[`unfrozen.txt`](unfrozen.txt), and its comment in the source says "May still change.". What that
means for a program that uses it: [ReleaseNotes](../doc/ReleaseNotes.md#what-may-still-change).

`unfrozen.txt` has one pattern a line, held against whole lines of `listing.txt`: `*` is any text,
`?` any character (write `?` for a `[`). Lines that begin with `#` are comments; each group says why
it is not frozen yet.

| In a pull request | The check |
| --- | --- |
| a line is removed or changed, and the base's `unfrozen.txt` covers it | allowed, and listed |
| a line is removed or changed, and the base's does not cover it, whatever this change's own file says | refused |
| a pattern covers a line that the base has and does not cover | refused: what is frozen cannot be thawed |
| a pattern is taken out: its lines are frozen from then on | allowed, always |
| a pattern covers no line at all | refused: a slip there would freeze a new name unseen |

What is refused needs a higher major version and a note in `doc/ReleaseNotes.md`, as any
incompatible change does. The check says how many lines may still change.
[`tests/api_listing/run.py`](../tests/api_listing/run.py) holds the rules; it needs git and nothing built.

**What the mark can hold here.** The listing names C++ headers, not what stands in them:

- A header that is new as a whole, an ESM export, a line of a `.d.ts`: the mark holds them, since
  they are lines of their own.
- A new function in a header that was frozen before has no line of its own. Its comment, "May still
  change.", is all that says it, and a comment line in `unfrozen.txt` names it beside its group. No
  check would notice a change of it, nor a change of its frozen neighbours: C++ signatures are held
  by the programs that the suites compile, and by the reviewer.
