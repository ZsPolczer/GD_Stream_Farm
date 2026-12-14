# Geometry Dash TikTok Live Control

TikTok gifts and chat control Geometry Dash.

- Gifts slow down, speed up, or reset the level.
- Follows can trigger a small effect.
- Chat commands like `!Bloodbath` open a level from `levels.json`.
- The game downloads Newgrounds songs automatically. The mod preloads the level song by ID before it opens the level.

## Folders

- `levels.json` - level names and IDs used by chat requests.
- `bridge/` - local Node.js server. It reads TikTok LIVE and keeps an event queue.
- `mod/` - Geode mod for Geometry Dash 2.2081 (Windows, macOS, Android, iOS).

## 1. Start the bridge

Needs Node.js 20 or newer.

```bash
cd bridge
cp config.example.json config.json
```

Edit `config.json`:

- `tiktokUsername` - your TikTok name, without `@`.
- `ownerUsername` - your TikTok name. The owner and mods can toggle requests.
- `giftActions` - gift name to action. Actions: `slow`, `speed`, `reset`, `none`.
- `seconds` - how long a speed change stays active.
- `followAction` - action for a new follow, or `null` for a notification only.

TikTok LIVE needs a signing key for most rooms. Get a free Euler Stream key at
<https://www.eulerstream.com>, then copy `.env.example` to `.env` and set
`TIKTOK_SIGN_API_KEY`. The connector library is
[`tiktok-live-connector`](https://www.npmjs.com/package/tiktok-live-connector).
TikFinity is not needed.

```bash
npm install
npm start
```

The bridge listens on `http://127.0.0.1:38473` and only accepts local connections.

### Chat commands

- `!Bloodbath` - request the level named Bloodbath. The name is not case sensitive.
- `!requests off` and `!requests on` - owner or mods only. Toggles level requests.

### Test without TikTok

```bash
# Windows (Git Bash): ALLOW_SIMULATE=1 npm start
# PowerShell: $env:ALLOW_SIMULATE="1"; npm start
npm run simulate
```

`npm run simulate` sends a fake follow, a Rose gift, a Galaxy gift, and `!Bloodbath`.

## 2. Build and install the mod

You need the [Geode SDK](https://docs.geode-sdk.org/getting-started/setup)
(v5.x) and Geometry Dash 2.2081.

```bash
cd mod
geode build
```

Install the built `.geode` file with the Geode CLI or put it in your Geode
`mods` folder. `mod/resources/levels.json` is packed into the mod automatically,
so you do not need to copy it by hand. Edit `mod/resources/levels.json` and
rebuild to change the list.

If you edit the root `levels.json`, copy it again:

```bash
cp levels.json mod/resources/levels.json
```

Mod settings in game (Geode mod settings):

- Enable live control
- Bridge URL (default `http://127.0.0.1:38473`)
- Slow multiplier (default 0.5)
- Fast multiplier (default 1.5)
- Default effect time (default 10 seconds)
- Allow level requests
- Level request cooldown (default 30 seconds)

## How level requests work

1. The bridge sends a `level_request` event for `!Name`.
2. The mod looks up the name in `levels.json` (lowercase match).
3. If the level is already saved, the mod opens it. If not, it downloads it and saves it.
4. Main levels 1-22 open as built-in levels.
5. Before opening, the mod stops old music and asks GD to download the custom song.

Unknown names or levels that are on cooldown show a notification and do nothing.

## Songs: what is automatic and what is not

- A level with a Newgrounds song: GD downloads the song automatically. The mod also
  calls `MusicDownloadManager::downloadCustomSong` as a preload. The first open can
  still take a moment while the song downloads.
- A level with an official game song: no download is needed.
- A NONG song (not on Newgrounds): the game servers do not host it, so it cannot be
  downloaded. The level still opens, but without its music.

## Notes

- Speed changes use `CCScheduler::setTimeScale`. This changes game time but not the
  music. At 0.5x or 1.5x the song will be out of sync with the level. The mod resets
  speed to 1.0 when the effect ends and when you leave a level.
- Do not submit records or leaderboard runs while gifts can change the level.
- Only the `levels.json` file shipped with the mod is used. The game's servers are
  not searched by name at runtime.
