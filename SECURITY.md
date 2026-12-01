# Security

## Reporting a vulnerability

Please don't open a public issue for it. Report it privately through
[GitHub security advisories](https://github.com/fucksynth/fuckgram/security/advisories/new)
in this repository, and tell us what is affected, how to reproduce it and
which version you have. We'll answer within a few days. The fix ships as a
new release, and the advisory is published after that.

The parts we wrote ourselves are the plugin runtime
(`Telegram/SourceFiles/plugins/`), the catalog and the self-updater
(`Telegram/SourceFiles/fuckgram/`). If the problem is in Telegram Desktop
itself, please report it to
[its developers](https://github.com/telegramdesktop/tdesktop/security) as
well, and problems in AyuGram features to
[AyuGram](https://github.com/AyuGram/AyuGramDesktop).

## How users are protected

**Updates.** The client installs a release only if its archive matches the
SHA-256 that GitHub keeps for it and the Ed25519 signature in
`<archive>.sig` next to it. The signing key is kept offline, not on GitHub,
so even if someone gets into the account, a release they publish won't
install.

**The plugin catalog.** The official repository publishes its plugin list
signed, as `index.signed.json`. A package from a verified source installs
as trusted only when its SHA-256 is in a signed list. Plugins from chats
and from your own channels need "Unknown sources", which is off by default.

**Plugins.** Every package is checked before install: the permissions it
uses must be exactly the ones in its manifest. Each plugin runs in its own
Lua state with time and memory limits. Payments, sessions, the password,
account changes and logins to sites always ask you first.

Keep in mind that a plugin with the `mtproto` permission can still make
other requests on behalf of your account. Install those only from authors
you trust.
