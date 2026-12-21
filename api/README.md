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
