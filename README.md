# TEE Vanced PS3

<p align="center">
  <img src="branding/banner.png" alt="TEE Vanced V4 - 1440p60 and 4K30, 4K60 beta, the TEE Decoder - linktr.ee/theersysending" width="560">
</p>

A YouTube client for the PlayStation 3, built from source and run on real
hardware. A fork of **[mohasi's Yo! Player](https://github.com/mohasi/ps3-dev)**
(Apache-2.0) — see [NOTICE](NOTICE); the application and its libraries are his
work. The H.264 decoder it plays most videos with, and the VP9 decoder that plays 1440p and 4K, are TEE's own (below).

**Status: V4.0.4.** Every version up to v3.0.3 was installed and used on a real
console before being called done. V4's playback, its downloads to the XMB and its
new design were played on TEE's console through 37 test builds (V3.1.1 Test 3 to
Test 39) before the tag, and the release package itself there: its language question
and welcome page in German, and 1440p60. V4.0.2's age-restricted videos and its fix
for videos that stopped after a minute were tried by users on their own consoles,
V4.0.3 and V4.0.4's 4K and 1440p output by TEE on his; see [CHANGELOG.md](CHANGELOG.md)
for what was tried where.

---

## What this fork adds

**V4.0.4: real 4K and 1440p on the TV, with TEE's HDMI mod.** Until now a 4K or 1440p
video was scaled to 1080p for the screen. With
[TEE's HDMI mod](https://github.com/TheErsysEnding/ps3-real-4k-1440p) (CFW only:
Evilnat 4.93) the picture leaves the PS3 in the mod's own mode. Switch the mode on in
the mod's patcher and start TEE Vanced; a video whose frame rate fits changes the
screen over by itself, and the menus come back in 1080p60 after it:

| Mode in the patcher | Videos shown in it |
|---|---|
| 4K at 24 Hz | 24 fps |
| 1440p at 50 Hz | 25 and 50 fps |
| 1440p at 30 Hz | 30 fps |

Auto takes the 4K or 1440p stream there by itself, and R3 shows what the screen gets.
Everything else - 60 fps videos, Shorts, consoles without the mod - stays in 1080p60.
`hdmi-mod=off` in `settings.txt` leaves the mod alone. TEE Vanced only looks whether
the mod is there; it does not bring it along.

**V4.0.4: a smaller picture for TVs that cut off the edges.** Settings > General >
Display area, 80 to 100 %, with a frame on the screen to set it by.

**V4.0.3: downloads in the video's own formats.** R3 lists the formats YouTube
offers for a video - size, frame rate, codec and file size, 24 to 60 fps and unusual
sizes as they are - and downloads the one you pick. For the XMB there is 720p now, and
the sound alone as an M4A for its Music column (YouTube's AAC, unchanged). Fixed: VP9
videos stopped about a second before their end with the loading circle.

**V4.0.2: age-restricted videos and a fix.** Signed in, age-restricted videos play:
they come through YouTube's TV client, whose stream addresses TEE Vanced works out on
the PS3 with YouTube's own player script, run in QuickJS. The first one takes about a
minute, once. A channel of your Google account is picked under Account > Channel -
sign in with the Google account itself, since YouTube confirms the age only for it.
Fixed: videos longer than a minute stopped after 20 - 45 seconds (YouTube's new
limit for worn visitor sessions). And TEE VP9 0.4.12, up to 6 % faster at 1440p60.

**V4: the big performance update.** TEE VP9 - TEE's VP9 decoder, on the PS3's six
SPEs - went from 0.3.2 to 0.4.11 in this version: eleven releases of TEE's VP9
project, every picture bit-exact. On TEE's console it decodes 4K about twice as
fast as in v3.1.0 (a 4K30 forest passage the decoder took at 25.5 pictures a
second now goes at about 52) and 1440p60 about 1.6 times as fast (Elden Ring's
busiest minute: from 52 to about 82 pictures a second). So **1440p60 and 4K30
should now play every YouTube video**; a 4K video goes to 1440p for some seconds
only for a key frame above 1.9 MB or a passage above 32 Mbit/s, a 1440p60 one to
1080p60 only for a key frame above 600 KB or above 45 Mbit/s. 4K60 is new and not
fully stable yet (below).

What high resolutions want: **a LAN cable** - from 1440p on it is a must, the
PS3's Wi-Fi is far too weak for these streams - and a good HDD; an SSD is best.

**How V4 got faster.** In TEE VP9 (TEE's VP9 project; each release taken into this
tree byte for byte, its checksums checked):
- 0.4.1 rebuilt it for the SPEs alone: 1440p60 38 % and 4K 48 - 49 % faster than 0.3.2.
- 0.4.2 - 0.4.6: the seam between a frame's two halves planned by their work, faster
  intra prediction, a pixel program that predicts case by case and ends its rows
  without loops, and room for big frames - a key frame or a hidden alt-ref above
  700 - 780 KB gets the whole pool of records, so 4K key frames up to 1.9 MB decode
  in 4K (1.2 MB in v3.1.0).
- 0.4.7 fetches the reference windows of up to 8 blocks in one DMA list (19 - 33 %
  fewer list elements), 0.4.8 brings a new pixel program - motion compensation and
  loop filter - with 16 - 20 % less pixel time a frame, 0.4.9 and 0.4.10 two rounds on
  the entropy program (the token tree, the motion vector trees, find_mv_refs), 1 - 4 %
  each, and 0.4.11 a pixel round for 4K60.

In the player (this repository):
- **Copy ahead**: a 30 fps VP9 picture is copied into a surface of its own when it
  comes, so its decoder buffer goes back about 25 ms later instead of when the
  picture is due. The decoder keeps about 220 ms ahead at 4K30 and plays it without
  a missing picture.
- TEE VP9 runs on the SPEs alone: its RSX part is out of the build. It took 17 - 36 MB
  of video memory and was not faster any more.
- The limits that send a video to the lower stream are where the faster decoder
  holds: 1440p at 45 / 38 Mbit/s (15 / 12 in v3.1.0), 4K at 32 / 26 (16 / 13).
- A slow connection pauses picture and sound with a spinner instead of stuttering,
  and Auto steps down for it and back up later; H.264 keeps up to 16 MB ahead (about
  18 s of 1080p60 instead of 2.7).
- The video memory every video left behind in the options menu (about 34 KB each)
  is freed.

**1440p at 60 fps, with sound.** YouTube's 1440p comes as VP9, which no part of
the PS3 decodes. The TEE VP9 decoder - TEE's own, on all six SPEs - plays it at 60
frames a second, scaled to 1080p by the RSX, and the TEE Opus building block
plays its Opus sound on the PPU. Pick 1440p in START > Quality; Auto stays on
1080p60 H.264 (except in the HDMI mod's modes, above). Only for a key frame above 600 KB, or above 45 Mbit/s in the next 10
seconds, does a 1440p60 video go to YouTube's 1080p60 VP9 stream for some seconds -
on its own, at a key frame - and back below 38, so the picture keeps its 60 frames
a second; 1440p30 keeps key frames up to 2 MB in 1440p.

**4K at 30 fps (since v3.1.0, out of its beta in V4).** YouTube's 2160p VP9 at 24, 25
and 30 frames a second plays on the TEE VP9 decoder too, the SPEs alone. A passage
above 32 Mbit/s, or a key frame above 1.9 MB, plays in 1440p30 for a few seconds;
everything else stays in 4K.

**4K at 60 fps, a beta (since V4).** YouTube's 2160p60 (VP9, not the HDR stream) can
be picked in START > Quality - never by Auto. It is not fully stable yet: TEE VP9
makes about 59.4 of its 59.94 pictures a second, so the picture falls behind and the
player goes to 1440p60 within a second or so, and back to 4K where the video is
lighter. Experiences with it are welcome at linktr.ee/theersysending.

**22 languages (since v3.1.0).** The first start asks for the language, each with
its flag - and since V4 a new version's first start too, before it shows what is new
in that language, once; Settings > Language changes it later. English, German, Spanish, French,
Italian, Portuguese (Brazil), Polish, Turkish, Dutch, Swedish, Czech, Romanian,
Hungarian, Greek, Russian, Ukrainian, Vietnamese, Indonesian, Japanese, Korean,
Simplified Chinese and Arabic - YouTube's view counts and dates included. Arabic
reads right to left line by line while the menus stay where they are, and Arabic
and Hebrew video titles are shown. The Spanish follows JuAnKLiMoN's translation
(GitHub PR #8); corrections from native speakers are welcome.

**A list view.** DOWN on Home - and every search and every channel page - lists
the whole feed from top to bottom: each video's picture, its title, the best
quality the PS3 plays of it ("1440p60", "1080p30"), and its channel with the
channel's picture. On the right, on the video's own picture: its description,
its quality and what else it has (subtitles, audio tracks, a live stream's
rewind), and Channel and Subscribe buttons. UP off the first video or O goes back
to the cards.

**Downloads.** R3 downloads a video into the app's own Downloads page, in any of the
formats YouTube offers for it that the PS3 plays (since V4.0.3: H.264 up to 1080p, VP9
up to 4K, listed with size, frame rate and file size), which plays it from the disk;
or as an MP4 into the XMB's Video column (album TEE Vanced): up to 1080p, a 60 fps
video as 720p60 - 1080p60 is more than the XMB's own player keeps up with -, 720p or
480p; or the sound alone as an M4A into the XMB's Music column. Since V4 those MP4s
play to their end in the XMB, Shorts too (GitHub issue #10). The rail and the
Downloads page (All, In progress, Finished) show how far each one is, a note says
when it is in or failed, and one that did not finish is offered again at the next
start.

**Shorts (since V4).** A page of their own in the rail: YouTube's Shorts, page by
page, played standing up.

**A left icon rail.** Search, For you, Trending, Live and Shorts; under Mine
Subscriptions, the Library (Continue watching, Watch Later, Playlists and History as
its tabs) and Downloads; at the foot the account, Settings and Quit, which asks
first. All on screen as icons instead of behind shoulder buttons you have to
remember. LEFT or O opens it, X picks, O or RIGHT close it again; a held UP or DOWN
walks through it, and L1 / R1 walk the tabs of the page on screen. The icons come
from the icon font already compiled into the upstream library, the Shorts and Quit
symbols are drawn — nothing extra is shipped.

**Your YouTube account, optionally.** Login, at the foot of the rail, shows a
code; type it at google.com/device on your phone and the app brings your
subscriptions, Watch Later, history, playlists and recommendations - on the
Account page and in the rail's own entries - and Subscribe buttons and Square
change your account. It signs in the way YouTube's own TV app
does - the password stays on Google's page - and keeps the sign-in as plain text
in `account.txt`, so keep the console's FTP to yourself. Playback never needs
the account.

**Live, and a region.** A page of streams that are on air now - Popular,
Gaming, Sports, Podcasts, News and Music - and a choice of 33 countries for
Trending, Live and the other lists. YouTube's own Live page lists the same
world-wide mix for every country, so in Germany, Austria and Switzerland Popular
is a German live search instead.

**Subscriptions with their pictures, and New videos.** Every channel you follow, as
its picture and name, and New videos (since V4): the newest videos of all of them
together, newest first. Signed out, both ask for four channels at a time and keep
them for 15 minutes (GitHub issue #9). Channel pictures are on the cards and in the
lists too, wherever YouTube sends them.

**A settings screen.** Upstream has none: the options exist but the only way to
reach them is editing `settings.txt` over FTP. Autoplay and all seven
SponsorBlock categories are now switchable on the console, each showing its
state in colour so the screen can be read from a sofa.

**Three-way segment skipping.** Every SponsorBlock category is *Skip* (jump
automatically), *Skip by choice* (a button appears during the segment, the way
YouTube's own does) or *Keep*. That makes "skip the sponsor but let me decide
about the intro" something you can actually say.

**The PS button, on pads that do not have one.** A DualShock 4 or DualSense
pairs with a PS3 but its PS button never reaches the console, so there is no way
out of a running app. SELECT held in every screen (since V4) and L3 during playback press it,
using libpad's public LDD virtual-controller API — no CFW plugin, no syscall.
This is believed to be the first PS3 *game*-context use of that API; every other
known user is a VSH plugin.

**Watch progress and Continue watching.** The resume position was always stored
and never shown. It is now a line along each thumbnail, and a category of its own.

**History, and unsubscribing from the list.** A browsable list of what you have
watched, and Triangle removes a channel where you are standing instead of making
you open it first.

**Pages, a search field with history, autoplay, chapter skipping.** Results are
paged rather than endlessly scrolled; the app keeps its own search history
because the PS3 keyboard keeps none.

**Subtitles in your language, in your style.** A video without subtitles in your
language gets them translated: YouTube refuses its own translations to apps like
this one, so the player translates the video's own track with Google Translate -
sentence by sentence, the part you are at first (since v3.0.3, GitHub issue #4).
Your language is your region's (Settings > Region), or `subtitle-language=` in
`settings.txt`; Triangle offers it first. START > Subtitle style sets the text
color, the background and its opacity, a shadow or an outline, and the size.
Czech, Polish, Hungarian, Romanian, Turkish, Greek, Cyrillic and the rest of
Latin show as they do in titles.

**The original audio, and Square for the others.** YouTube serves more and more
videos with AI auto-dubbed audio tracks in other languages, and the player used
to take whichever track came last, so a video could start in a machine voice in
a language nobody asked for. It now plays the original - in 1440p too, since
v3.0.1. When a video has several tracks, the player says so as it starts, and
Square opens the list of them: pick one, and it plays on from where you are.

**Its own H.264 decoder: 1080p60 at 60 fps.** The TEE Decoder runs on the
PS3's SPEs and plays YouTube's 1080p60 at a full 60 frames a second, where
Sony's `cellVdec` manages about 35 at 1080p - live streams included. Everything
it cannot decode - Shorts, 480p - stays on `cellVdec`; a video it plays stays on
it, and should it stall (a slow connection can do that), it starts again from
the next keyframe (since v3.0.3). A 60 fps video on the PS3's 59.94 Hz output
shows one picture per vblank, with the sound 0.1% slower to match. START opens
Options with the quality (Auto, or down to 144p for a slow connection), the
chapters, autoplay and the subtitle style.

**Rewind a live stream.** Where the streamer left YouTube's rewind on, left/right
and L2/R2 go back through the last 12 hours of a live stream and R1 returns to
live; its quality can be switched like a video's.

**Its own look.** Gold on a warm black since V4 - the ice blue of V3 stays in
Settings > General > Design; v1.0 and v2.0.0 were orange, "Ember" -, the Manrope
typeface, and a focus that can be seen from the sofa. A new version shows what it
brings once, at its first start.

**The BD Remote Control.** The PS3's own remote works the app: Enter, Play and
Pause are X, Return and Stop are O, the arrows and scan keys move and seek, PREV
and NEXT step chapter by chapter (confirmed on a real remote by the user who asked
for it, GitHub issue #6).

**A note when a newer version is out.** At every start the app asks its GitHub
page; `update-check=off` in `settings.txt` leaves GitHub alone.

**Your own playlists.** Local lists that nobody else can change - and, signed
in, your YouTube playlists above them. L3 files the selected video into a local
list; the sidebar opens them.

Not shipped yet: search filters (date, duration, HD).

---

## Building

You need mohasi's tree and the Cell SDK. This repository holds only the files
this fork changes — vendoring 300 MB of someone else's project would be worse
for everyone.

The Cell SDK is Windows software, so the compiler runs on a Windows machine with
the SDK at `C:\usr\local\cell` and an ssh server; everything else runs on the
machine you work on, macOS or Linux. **On a Mac, follow
[docs/BUILD-MACOS.md](docs/BUILD-MACOS.md)**: it sets up that Windows VM step by
step. There is no SDK manager or macOS port of the SDK to install.

```sh
cp build.env.example build.env      # which Windows VM builds, and with which ssh key
./tools/setup-build-vm.sh           # check the VM end to end; gives a fresh one its source tree
./build.sh                          # build on the VM, check the result, package it
```

The package lands in `pkg/out/`, named after `APP_VERSION` in
`apps/yo-player/include/app-paths.h`.

`build.sh` runs these steps, and each one also works on its own:

```sh
./tools/fetch-upstream.sh           # clone mohasi's tree into ps3-dev/, at the commit this fork is built on
./tools/sync-work.sh --local        # drop this fork's apps/ and libs/ over it
python3 genbuild.py                 # generate build-ps3.bat from the .vcxproj files
./tools/sync-work.sh                # mirror sources onto the build machine
ssh <vm> "cd /d C:\ps3-dev && build-ps3.bat"
./build-pkg-fromsource.sh TEE-Vanced-PS3-V4 "TEE Vanced PS3 V4"
```

Upstream is pinned (`UPSTREAM_REV` in `tools/build-env.sh`). mohasi's tree has
moved on since this fork was written, and laying these files over a newer
checkout would mix two versions of his libraries, so a plain
`git clone https://github.com/mohasi/ps3-dev` is no longer the starting point.

`genbuild.py` exists because upstream builds with MSBuild and the SN Systems
toolset, which needs Visual Studio; it reads the project files and emits direct
`ppu-lv2-gcc` calls instead, so the Cell SDK alone is enough.

`build-pkg-fromsource.sh` builds `PARAM.SFO` from `apps/yo-player/PARAM.SFO.xml`
(`pkg/make-param-sfo.py`), signs the ELF with `make_fself_npdrm` and packages it
with `make_package_npdrm`, both from the SDK. The artwork in `branding/` is
regenerated with `tools/make-branding.py` (Pillow).

**One package for every console (PS3HEN, CFW and DEX).** A `make_fself_npdrm`
EBOOT is fake-signed: CFW and DEX run it, PS3HEN does not. Since V3.0.0 the
packages are signed as a real NPDRM SELF instead (a free license, the app's
content id), which all three run - one package, no separate HEN build. On the
Windows machine with the tools, in Git Bash:

```sh
SCETOOL_DIR=<folder of scetool.exe> PKG_CUSTOM=<path to pkg_custom.exe> \
PPU_READELF=<cell sdk>/host-win32/ppu/bin/ppu-lv2-readelf.exe \
  tools/package-universal.sh <path to yo-player.ppu.elf> <new output folder>
```

It stages `PARAM.SFO`, the artwork and `package.conf`, signs the EBOOT with
scetool, packages it with pkg_custom, checks that the signed EBOOT decrypts to
the ELF's loaded segments and prints the package's SHA-256. scetool needs its
keys in its own `data/` folder; they are not part of this repository and never
go into it - the script only passes the folder on. On CFW/DEX the app keeps its
data in `/dev_hdd0/tee-vanced` (an older data folder is copied over once).

**Verify what you built.** The build script stops on the first compile error and
wipes its object directory first — an earlier version did neither, linked a
stale object file and reported success, and shipped a package that silently did
not contain the change. `build.sh` now checks this itself: it fetches the ELF to
`pkg/out/` and refuses to package it unless it contains both the version string
and that run's build stamp. By hand, on the build machine:

```sh
ppu-lv2-strings yo-player.ppu.elf | grep -x "V4"
```

---

## Installing

<p align="center">
  <img src="branding/ICON0.PNG" alt="TEE Vanced PS3's tile on the XMB" width="320">
</p>

Install the `.pkg` from the console's package manager; it appears on the XMB as
the tile above, with its own background (`branding/PIC1.PNG`). It writes its data to a
directory it picks at runtime — `/dev_hdd0/yo-player` cannot be created on every
console, so it falls back through a list and logs which one it chose to
`/dev_hdd0/tmp/TEE_Vanced/dbg.txt`. Your subscriptions, history and settings
live there and survive uninstalling the app.

A VPN on the console makes YouTube answer `LOGIN_REQUIRED`. Turn it off.

### Nothing loads: no channel names, no thumbnails

If the subscriptions list shows raw `UC...` ids and grey boxes instead of names
and pictures, the app reached none of its servers — the tiles come from your own
`subscriptions.txt`, only the names and images need the network.

**Power the console fully off and on again.** Not an XMB restart — a real power
cycle. This has fixed it for someone whose console had got into that state
overnight and stayed there across two different builds. Worth trying before
anything else.

If it survives a power cycle, look at `/dev_hdd0/tmp/TEE_Vanced/dbg.txt`: it
names the reason. A wrong date on the console no longer stops it (since V3.0.0):
while the console's clock is plausible the certificates are checked against it,
and otherwise against a server's time - the console's clock is never changed.

---

## Licence

Apache-2.0, the same as upstream — see [LICENSE](LICENSE) and [NOTICE](NOTICE).
The TEE Decoder in `libs/simple-lib-av/src/tee_decoder/` is under the GNU LGPL,
version 2.1 or later (see `libs/simple-lib-av/tee_decoder.LICENSE`): anyone may
use it, in free or closed software, commercially too; changes to the decoder
itself stay open. The TEE VP9 decoder (`libs/simple-lib-av/src/tee_vp9/`) and the
TEE Opus building block (`libs/simple-lib-av/tee_opus/`) are TEE's own work and
have no licence of their own yet; the code they contain from libvpx and libopus is
under those projects' licences, reproduced in [NOTICE](NOTICE). The TEE VP9 decoder's
RSX part was in the program in V3.1.0 and is left out of the build since V4; its
sources stay in the tree: its tables follow libvpx (the same licence), and its RSX
command words (`rsx_emit.h`) are derived from PSL1GHT's librsx, under the MIT licence
also reproduced in [NOTICE](NOTICE). Arabic and Hebrew text
is drawn in a cut-down DejaVu Sans Bold, under the Bitstream Vera licence
(`apps/yo-player/src/assets/DejaVu-LICENSE.txt`, see [NOTICE](NOTICE)). The TEE name, logo
and the artwork in `branding/` are not part of any of these licences.

Contact: github@teebug.de · More from TEE: [linktr.ee/theersysending](https://linktr.ee/theersysending)
