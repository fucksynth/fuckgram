# fuckgram

<img src="Telegram/Resources/art/icon256.png" width="96" align="right" alt="fuckgram icon">

[ English | [Русский](README-RU.md) ]

fuckgram is a Telegram Desktop client with Lua plugins. It is built on
[Telegram Desktop](https://github.com/telegramdesktop/tdesktop) 7.5.1 and
includes everything from [AyuGram Desktop](https://github.com/AyuGram/AyuGramDesktop).

[![Windows](https://github.com/fucksynth/fuckgram/actions/workflows/win.yml/badge.svg?branch=release)](https://github.com/fucksynth/fuckgram/actions/workflows/win.yml)
[![Linux](https://github.com/fucksynth/fuckgram/actions/workflows/linux.yml/badge.svg?branch=release)](https://github.com/fucksynth/fuckgram/actions/workflows/linux.yml)
[![Release](https://img.shields.io/github/v/release/fucksynth/fuckgram?label=release)](https://github.com/fucksynth/fuckgram/releases/latest)

News: [@fuckgramdesktop](https://t.me/fuckgramdesktop) ·
Plugins: [@fuckgramplugins](https://t.me/fuckgramplugins) ·
[Official plugins](https://github.com/fucksynth/fuckgram-plugins)

> We build for Windows 10 and newer and for Linux, both x64 (Qt 6). The
> current release is [7.5.1](https://github.com/fucksynth/fuckgram/releases/latest).
> There are no macOS builds yet.

## Download

Download the `win-x64` zip from
[Releases](https://github.com/fucksynth/fuckgram/releases/latest) and put
`fuckgram.exe` into a folder of its own: the client keeps its data next to
the exe.

After that you don't need to download anything by hand. Once a day the
client checks for a new stable release, downloads it in the background and
installs it only if the archive matches its SHA-256 and our Ed25519
signature. When it's ready you'll see "Update fuckgram" under the chat
list, and after the restart a short "What's new". The update state, a
check button and the on/off switch are in fuckgram Preferences → Updates.
Pre-releases are never offered.

### Linux

Download the `linux-x64.tar.gz` from
[Releases](https://github.com/fucksynth/fuckgram/releases/latest), unpack
it and run `./fuckgram`. It works on distributions with glibc 2.28 or newer
(almost any from 2019 on), under X11 and Wayland. The Linux build doesn't
update itself yet: take new versions from Releases, fuckgram Preferences →
Updates opens the page.

## What's inside

All of AyuGram Desktop: ghost mode, message history and anti-recall,
streamer mode, the translator, fonts and appearance settings, local
Telegram Premium features. On top of that we added plugins.

### Lua 5.4 plugins

A plugin can hook into about 90 places in the client: new, outgoing,
edited, deleted, forwarded and read messages; reactions, polls, bot
buttons, uploads and downloads; the message field as you type and paste;
typing, chat reads, stories, archiving, muting and pinning; incoming calls;
the menus of messages, chats, profiles, the send button and the main menu;
any settings section; the text shown in chats and the chat list; links,
the player, the theme, the window, the connection; and raw MTProto
requests, responses and updates. Plugins can also show the cover of the
playing track and know where the mouse is.

What a plugin can do:

- **Interface.** Its own settings page (switches, choices, inputs, sliders,
  nested pages), menu items with icons anywhere, dialogs and toasts, and
  its own drawing: a canvas for rows and floating panels over the window.
- **API.** Send, edit and delete messages (Markdown and HTML); work with
  chats, users, the message field and the music player; keep its own
  settings and files; timers, JSON, HTTPS to the hosts it declared,
  coroutines; and any API method through `tg.invoke`, with a TL codec of the
  client's layer.
- **Translations.** `locales/<language>.json` with `plugin.t()` (plural
  forms included), plus translated names and descriptions in the manifest,
  so a plugin follows the interface language.

A plugin is someone else's code running inside your Telegram, so we keep
it on a short leash:

- Each plugin runs in its own Lua state. There are no processes, no `load`,
  no `debug`, no bytecode, and no files except its own data folder.
- Every call has a time limit: 50 ms for the send filter, 200 ms for
  events, 1 s for menu clicks. Memory is capped at 64 MB, and a plugin that
  fails 5 times is stopped.
- The manifest lists permissions, and the code is checked when the plugin
  is imported. If it uses more or less than it declares, it isn't installed.
- Payments, Stars, gifts, logins, sessions, the password, Telegram Passport
  and account deletion always wait for you to press "Allow" when a plugin
  asks for them.
- Watching your accounts (logins, logouts, switching accounts, sign-ins
  from other devices) needs a separate permission. The client shows it in
  red as especially dangerous and doesn't recommend such plugins.
- If the client crashes while plugins are starting, safe mode is turned on.

Plugins are managed in Settings → Plugins, and the same page opens from
the side menu and from fuckgram settings. Each one has a card with its
icon, version and permissions, and from there you can turn it on or off,
open its settings and journal, share it or delete it. Plugin authors also
get a developer mode that reloads plugin folders on save.

The plugin catalog shows our verified channel plus any channels you add
yourself, with categories, search and updates.
You can also just open a `.flua` file in any chat.

### Other things

- 12 app icons to choose from (fuckgram Preferences → Appearance → App icon).

## Plugins

Our plugins live in
[fucksynth/fuckgram-plugins](https://github.com/fucksynth/fuckgram-plugins)
and in [@fuckgramplugins](https://t.me/fuckgramplugins), and the catalog in
the client shows them. A few of them:

| Plugin | What it does |
|---|---|
| Material Player | the music player as a Material 3 card over the window, with the track cover |
| Pixel Cat | a pixel cat of 8 breeds walks around the window; pet it, carry it with the mouse |
| Snowfall | snow over the window that piles up at the bottom; the mouse knocks it off |
| Reminders | `/remind 18:30 call mom`, with snooze buttons |
| Pomodoro | a round focus timer over the window |
| Text Tools | `/up`, `/mock`, `/flip`, `/spoiler` and neat typography |
| Dice | `/roll 2d6+3`, `/coin`, `/pick`, `/8ball` |
| Link Cleaner | strips trackers (`utm_*`, `fbclid`, `si`…) from links you send |
| Calculator | `2+2*2=` is sent as `2+2*2 = 6` |
| Exchange Rates | `/cur 100 usd rub` sends the amount at today's rate |
| Keyboard Layout | fixes text typed in the wrong keyboard layout |
| Auto-Reply | answers private chats while you are away |
| API Showcase | every kind of page, menu and drawing a plugin can make |

If you want to write your own, the examples (hello, weather, raw, selftest)
in [examples/plugins](examples/plugins) are a good place to start.

## Writing a plugin

A plugin is a folder with `manifest.json`, `init.lua` and, if it has
translations, `locales/`:

```lua
plugin.on("message.send", function(draft)
    if draft.text == "/shrug" then
        return "¯\\_(ツ)_/¯"
    end
end)

plugin.menu{
    place = "main",
    text = plugin.t("menu.hello"),
    icon = "plugins",
    on_click = function() tg.toast(plugin.t("hello")) end,
}
```

Pack it with `python tools/flua_pack.py <folder>`. The API, permissions,
pages, translations and the catalog are covered in
[docs/plugins.md](docs/plugins.md), and there are type definitions for
editors in [docs/sdk/fuckgram.lua](docs/sdk/fuckgram.lua).

## Building

- [Windows](docs/building-win.md)
- [Linux](docs/building-linux.md)
- [macOS](docs/building-mac.md)
- [How we make a release](docs/releasing.md)

You'll need your own [API credentials](docs/api_credentials.md). The main
branch is `release`, and it builds the Release client. Ongoing work goes
into `dev`, which builds Debug.

## Security

If you found a vulnerability, please report it privately as described in
[SECURITY.md](SECURITY.md). The same file explains how updates and the
plugin catalog are signed.

## License

GPL-3.0, see [LICENSE](LICENSE). fuckgram is a fork, and the original
copyright notices of Telegram Desktop and AyuGram Desktop stay in their
files.

## Thanks

- [AyuGram Desktop](https://github.com/AyuGram/AyuGramDesktop) by Radolyn Labs,
  which this client is based on
- [Telegram Desktop](https://github.com/telegramdesktop/tdesktop)
- [exteraGram](https://github.com/exteraSquad/exteraGram) and
  [exDesktop](https://github.com/metawka/exDesktop): their plugin hooks and
  catalog showed us the way
- The clients AyuGram credits: [Kotatogram](https://github.com/kotatogram/kotatogram-desktop),
  [64Gram](https://github.com/TDesktop-x64/tdesktop),
  [Forkgram](https://github.com/forkgram/tdesktop)
- Libraries: [Lua](https://www.lua.org), [JSON for Modern C++](https://github.com/nlohmann/json),
  [SQLite](https://github.com/sqlite/sqlite), [sqlite_orm](https://github.com/fnc12/sqlite_orm)
