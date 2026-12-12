# fuckgram

<img src="Telegram/Resources/art/icon256.png" width="96" align="right" alt="fuckgram icon">

[ english | [русский](README-RU.md) ]

fuckgram is a telegram client for your pc with lua plugins. it's built on
[telegram desktop](https://github.com/telegramdesktop/tdesktop) 7.5.1 and
packs everything from [ayugram desktop](https://github.com/AyuGram/AyuGramDesktop).

[![windows](https://github.com/fucksynth/fuckgram/actions/workflows/win.yml/badge.svg?branch=release)](https://github.com/fucksynth/fuckgram/actions/workflows/win.yml)
[![linux](https://github.com/fucksynth/fuckgram/actions/workflows/linux.yml/badge.svg?branch=release)](https://github.com/fucksynth/fuckgram/actions/workflows/linux.yml)
[![release](https://img.shields.io/github/v/release/fucksynth/fuckgram?label=release)](https://github.com/fucksynth/fuckgram/releases/latest)

news: [@fuckgramdesktop](https://t.me/fuckgramdesktop) ·
plugins: [@fuckgramplugins](https://t.me/fuckgramplugins) ·
[official plugins](https://github.com/fucksynth/fuckgram-plugins)

> we ship builds for windows 10+ and linux, both x64 (qt 6). the freshest
> release is [7.5.1.1](https://github.com/fucksynth/fuckgram/releases/latest).
> no macos builds yet, sorry.

## download

grab the `win-x64` zip from
[releases](https://github.com/fucksynth/fuckgram/releases/latest) and drop
`fuckgram.exe` into its own folder: the client keeps its data right next to
the exe.

that's it, no more manual downloads. once a day the client checks for a new
stable release, pulls it in the background and installs it only if the
archive matches its sha-256 and our ed25519 signature. when it's ready,
"update fuckgram" pops up under the chat list, and after the restart you get
a short "what's new". the status, the check button and the on/off switch
live in fuckgram preferences → updates. pre-releases never get pushed to you.

### linux

grab the `linux-x64.tar.gz` from
[releases](https://github.com/fucksynth/fuckgram/releases/latest), unpack it
and run `./fuckgram`. you need glibc 2.28 or newer, so pretty much any distro
from 2019 on. the linux build is brand new: if something's broken, drop us an
[issue](https://github.com/fucksynth/fuckgram/issues). it updates itself like
the windows one, as long as the folder it lives in is writable for you. builds
before 7.5.3 can't do that yet: grab the next one by hand once.

## what's inside

all the ayugram goodies: ghost mode, message history and anti-recall,
streamer mode, the translator, fonts and looks, local telegram premium
features. and here's what we put on top.

### our own stuff

- **quick actions** (`ctrl+k`): actions, plugins, accounts and chats in one
  search. pick your own keys and one of four looks.
- **private notes** about people and chats. they stay on your pc and never
  get sent anywhere.
- **saved history search**: dig through deleted and edited messages by chat
  and date.
- **backup** of fuckgram settings and plugins to saved messages, as one
  `.fgbackup` file.
- **12 app icons** to choose from (fuckgram preferences → appearance → app icon).

### lua 5.4 plugins

a plugin can hook into about 90 spots in the client:

- messages: new, outgoing, edited, deleted, forwarded and read
- reactions, polls, bot buttons, uploads and downloads
- the message field while you type and paste
- typing, chat reads, stories, archiving, muting and pinning
- incoming calls
- menus of messages, chats, profiles, the send button and the main menu
- any settings section, plus the text in chats and in the chat list
- links, the player, the theme, the window, the connection
- raw mtproto requests, responses and updates

it can also show the cover of the playing track and knows where your mouse is.

what a plugin can do:

- **interface.** its own settings page (switches, choices, inputs, sliders,
  nested pages), menu items with icons anywhere, commands in quick actions,
  dialogs and toasts, and its own drawing: a canvas for rows and floating
  panels over the window.
- **api.** send, edit and delete messages (markdown and html); work with
  chats, users, the message field and the music player; keep its own settings
  and files; timers, json, https to the hosts it declared, coroutines; and any
  api method through `tg.invoke`, with a tl codec of the client's layer.
- **translations.** `locales/<language>.json` with `plugin.t()` (plural forms
  included), plus translated names and descriptions in the manifest, so a
  plugin speaks the same language as the interface.

a plugin is someone else's code inside your telegram, so we keep it on a
short leash:

- each plugin sits in its own lua state. no processes, no `load`, no `debug`,
  no bytecode, and no files except its own data folder.
- every call has a time limit: 50 ms for the send filter, 200 ms for events,
  1 s for menu clicks. memory is capped at 64 mb. crash 5 times and it's
  stopped.
- permissions are listed in the manifest, and the code gets checked on
  import. uses more or less than it declared? it won't install.
- payments, stars, gifts, logins, sessions, the password, telegram passport
  and account deletion always wait until you hit "allow".
- watching your accounts (logins, logouts, switching, sign-ins from other
  devices) needs a separate permission. the client paints it red as extra
  dangerous and doesn't recommend such plugins.
- if the client crashes while plugins are starting, safe mode kicks in.

all of it lives in settings → plugins, and you can also get there from the
side menu and fuckgram settings. every plugin has a card with its icon,
version and permissions: turn it on or off, open its settings and journal,
share it or delete it. for authors there's a developer mode that reloads
plugin folders on save.

the catalog shows our verified channel plus any channels you add yourself,
with categories, search and updates. or just open a `.flua` file in any chat.

## plugins

our plugins live in
[fucksynth/fuckgram-plugins](https://github.com/fucksynth/fuckgram-plugins)
and [@fuckgramplugins](https://t.me/fuckgramplugins), and the catalog in the
client shows them too. a few of them:

| plugin | what it does |
|---|---|
| material player | the music player as a material 3 card over the window, with the track cover |
| pixel cat | a pixel cat of 8 breeds strolls around the window; pet it, carry it with the mouse |
| snowfall | snow over the window that piles up at the bottom; knock it off with the mouse |
| reminders | `/remind 18:30 call mom`, with snooze buttons |
| pomodoro | a round focus timer over the window |
| text tools | `/up`, `/mock`, `/flip`, `/spoiler` and neat typography |
| dice | `/roll 2d6+3`, `/coin`, `/pick`, `/8ball` |
| link cleaner | strips trackers (`utm_*`, `fbclid`, `si`…) from links you send |
| calculator | `2+2*2=` is sent as `2+2*2 = 6` |
| exchange rates | `/cur 100 usd rub` sends the amount at today's rate |
| keyboard layout | fixes text typed in the wrong keyboard layout |
| auto-reply | answers private chats while you're afk |
| api showcase | every kind of page, menu and drawing a plugin can make |

wanna write your own? start with the examples (hello, weather, raw, selftest)
in [examples/plugins](examples/plugins).

## writing a plugin

a plugin is a folder with `manifest.json`, `init.lua` and, if it has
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

pack it with `python tools/flua_pack.py <folder>`. the api, permissions,
pages, translations and the catalog are all in
[docs/plugins.md](docs/plugins.md), and type definitions for your editor are
in [docs/sdk/fuckgram.lua](docs/sdk/fuckgram.lua).

## building

- [windows](docs/building-win.md)
- [linux](docs/building-linux.md)
- [macos](docs/building-mac.md)
- [how we make a release](docs/releasing.md)

you'll need your own [api credentials](docs/api_credentials.md). the main
branch is `release`, it builds the release client. fresh work lands in `dev`,
which builds debug.

## security

found a hole? please report it privately, [SECURITY.md](SECURITY.md) explains
how. it also covers how updates and the plugin catalog are signed.

## license

gpl-3.0, see [LICENSE](LICENSE). fuckgram is a fork, and the original
copyright notices of telegram desktop and ayugram desktop stay in their files.

## thanks

- [ayugram desktop](https://github.com/AyuGram/AyuGramDesktop) by radolyn labs,
  the base of this client
- [telegram desktop](https://github.com/telegramdesktop/tdesktop)
- [exteragram](https://github.com/exteraSquad/exteraGram) and
  [exdesktop](https://github.com/metawka/exDesktop): their plugin hooks and
  catalog showed us the way
- the clients ayugram credits: [kotatogram](https://github.com/kotatogram/kotatogram-desktop),
  [64gram](https://github.com/TDesktop-x64/tdesktop),
  [forkgram](https://github.com/forkgram/tdesktop)
- libraries: [lua](https://www.lua.org), [json for modern c++](https://github.com/nlohmann/json),
  [sqlite](https://github.com/sqlite/sqlite), [sqlite_orm](https://github.com/fnc12/sqlite_orm)
