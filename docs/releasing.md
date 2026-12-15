# Releasing fuckgram

Users get the newest **stable release** from
[Releases](https://github.com/fucksynth/fuckgram/releases). Once a day the
client checks for it, downloads its Windows zip and verifies it twice: by
the SHA-256 GitHub keeps for every uploaded file and by the release's
Ed25519 signature. Then it offers "Update fuckgram" under the chat list and
shows the release notes ("What's new") after the restart.

Nothing reaches users until we publish a release by hand.

## A full version

1. Actions → Windows → **Run workflow** on `release`, with
   `release_version` set, e.g. `7.2.10`.
2. CI builds Release, stamps it with its commit
   (`Telegram/SourceFiles/fuckgram/fuckgram_build.h`) and creates a
   **draft** release: tag `7.2.10` on that commit, title "fuckgram Desktop
   7.2.10", the file `fuckgram-v7.2.10-win-x64-portable.zip` and the notes.
   The notes come from `docs/releases/7.2.10.md` if it exists (commit it
   before step 1), otherwise from up to 40 latest commits since the last
   release. An older draft of the same version is replaced.
3. Download the zip from the draft and try it.
4. **Sign it** on the releaser's machine, where the key is, after the Linux
   workflow has added its `linux-x64.tar.gz` to the draft. The key never
   goes to GitHub.

       GH_TOKEN=... python tools/release-sign/sign_release.py 7.2.10 <release key .pem>

   The script downloads the draft's Windows zip and Linux tar.gz, signs each
   with Ed25519 and uploads `<archive>.sig` next to it. Run it again if an
   archive was replaced. Clients install only an archive with a
   matching signature, so a release made by someone who got into the
   account won't install. The public half of the key is `kReleasePublicKey`
   in `Telegram/SourceFiles/fuckgram/fuckgram_updater.cpp`.
5. Edit the notes and press **Publish**. The notes become the "What's new"
   window in the client, which shows headings, `**bold**`, lists and links.
   "Set as a pre-release" keeps the release away from users.

Pushes to `release` also build Release (stamped, so these builds update
themselves later) but don't create drafts. Debug builds from `dev` never
update.

## By hand

When `release` has no libraries cache, run both workflows with
`release_version` on the branch that has it: the builds get stamped, but no
draft is made. Put their artifacts into a draft by hand, with the tag on the
same commit, and move `release` to that commit.

You can also make a release without the workflow. It needs:

- a zip with `win` and `x64` in its name, containing `fuckgram.exe` from a
  stamped Release build (at the top or in a folder);
- a tar.gz with `linux` and `x64` in its name, containing the `fuckgram`
  binary of a stamped Linux Release build, for Linux clients;
- a `<archive>.sig` for each, made by `sign_release.py`;
- a tag on the commit the exe was built from.

## How the client decides

- The newest release is whatever `releases/latest` of the GitHub API
  returns, which means it's not a draft and not a pre-release.
- There's no update if the running exe came from that release, if its
  commit is the release tag's commit, or if its commit is newer than the
  release.
- The client remembers the release it updated to, so a tag on a later
  commit than the exe doesn't make it download the same release again.
- A release without a `win`/`x64` zip, or with a file that doesn't match
  its size and SHA-256, is not installed.
