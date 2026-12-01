# Companion store helper (`companion-store`)

JiNX Companion is a separate app that shows a game's map and more on a second screen. On a device
with two internal screens, JiNX's touch front end offers to install it once per compatible game.
JiNX does not install apps itself: it asks the system through a small helper program. A system that
wants the offer ships the helper; on a system without one JiNX never shows the offer (no fallback,
no web link).

## Where JiNX looks

1. `$JINX_COMPANION_STORE`, when set (only that path).
2. Else the first executable `<dir>/JiNX/companion-store` for each `<dir>` of `$XDG_DATA_DIRS`
   (default `/usr/local/share:/usr/share`), e.g. `/usr/share/JiNX/companion-store`.

## Interface

The helper is run with one argument. It writes JSON objects, one per line, to stdout.

### `companion-store status`

One line, then exit 0:

```json
{"installed": false, "available": true}
```

- `installed`: JiNX Companion is installed on this system.
- `available`: the system's store can install it now (the store has it and can be reached).

JiNX waits at most 10 seconds. A missing helper, another exit code, no such line, or
`available: false` means: no offer.

### `companion-store install`

Starts the install through the system's own store, the same install a user would start there
(with the same consent and data rules), so the store shows the app as installed afterwards. While
it runs, lines like:

```json
{"progress": 0.4, "text": "Downloading"}
```

`progress` is 0 to 1, `text` a short status. The last line is the result:

```json
{"done": true, "ok": true, "message": "JiNX Companion is installed."}
```

JiNX shows `message` as it is, so the system words it (also on failure, `"ok": false`). If the
user closes JiNX's dialog during the install, JiNX stops showing the progress but the install
goes on in the system's store.

## When JiNX offers it

All of these must hold, checked after each library scan of the touch front end:

- the device has at least two connected internal panels (DSI or eDP connectors in
  `/sys/class/drm`; external HDMI and DisplayPort screens do not count);
- a game in the library has a companion module in JiNX (`share/JiNX/companion-modules/index.txt`)
  and starts at the version the module was made for (an unknown version does not count);
- the helper says `available` and not `installed`;
- that game was not offered before, and no offer (for any game) was shown in the last two hours.
  A game skipped for the two hours is offered later;
- no game runs and no other dialog or screen is open.

JiNX keeps what it offered in `companion-offer.json` in its config folder and logs one line per
decision in its touch front end log.
