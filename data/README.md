# `data/` — the client asset index

`src/vfs.c` registers every asset path the client knows about before the engine
starts. The list is generated from the client's own index, not hand-written.

| File | What |
| --- | --- |
| `WebClient.fsindex.txt` | verbatim `WebClient.fsindex.txt` from the pinned deployment |
| `meta.json` | `[{"path","size"}]`, generated from the file above |

**Build scope.** The figures below are for
`version-1ef59424f70d4932-RobloxWebClient`. A client update replaces the index,
so regenerate both files and expect different counts and sizes. Measured on
that build:

```
https://setup.rbxcdn.com/webclient/version-1ef59424f70d4932-RobloxWebClient/WebClient.fsindex.txt
HTTP 200, 56,239 B
SHA-256 8c3b185cddafd21d556105829aac1b04eef1d68ca09172bf5c599293fe14ab93
header "rbxfsindex 1"
```

`WasmPlayer.js` fetches that file and passes it to `rbx_fs_load_index`. The
deployment serves no `data/meta.json` (403), so the file here is the only
authoritative source.

Regenerate after a client update (also step 2 of `docs/ENGINE-UPDATE.md`):

```sh
python3 tools/fsindex_to_meta.py data/WebClient.fsindex.txt data/meta.json
```

Do not edit either file by hand. A wrong `size` makes the engine reject its own
download with `No verified patch could be loaded`; the `want=` value in that
message is the stale size.

`meta.json` here is the **client asset index**. It is unrelated to the engine
release `meta.json` described in `docs/RELEASE.md`.
