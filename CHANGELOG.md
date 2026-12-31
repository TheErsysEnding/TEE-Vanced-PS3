# Changelog

Every release listed here was installed and used on a real PS3 (EVILNAT 4.92 DEX)
before it was tagged. Anything that had not been is said so plainly.

## V4.0.4 (v4.0.4) — 2026-12-31

Where each part was tried before the tag: on TEE's console the 4K and the 1440p output, where Test 2 - which is V4.0.4
but for its version name and the welcome page - was installed and worked; everything else in RPCS3 (below). RPCS3 knows
neither the hypervisor nor the big modes, so there the change of mode was simulated.

### In short

- **Real 4K and 1440p on the TV, with TEE's HDMI mod** (https://github.com/TheErsysEnding/ps3-real-4k-1440p, CFW only:
  Evilnat 4.93). A video whose frame rate fits the mode switched on in the mod's patcher plays in it: 24 fps in
  3840 x 2160 at 24 Hz, 25 and 50 fps in 2560 x 1440 at 50 Hz, 30 fps in 2560 x 1440 at 30 Hz. The menus stay in
  1080p60, and so does everything else: other frame rates, Shorts, consoles without the mod. The mod's 1080p 94 Hz and
  720p 120 Hz are not used, no video has a use for them.
- In such a mode Auto takes the VP9 stream up to the mode's height by itself. Changes of quality and autoplay keep the
  mode while the frame rate fits; downloads and live streams go by the same rule. R3's panel has a line for the screen.
- The hypervisor's memory is only read, never written. If the mode does not come up, the app is back in 1080p60 after
  about 10 seconds and does not ask for it again until its next start. `hdmi-mod=off` in settings.txt switches it off.
- **Display area** (GitHub issue #17): Settings > General makes the whole picture smaller, 80 to 100 %, for TVs that cut
  off the edges.
- The welcome page lists V4.0.4's changes, V4.0.3's, and V4.0.2's age-restricted videos.

### The test builds

- **V4.0.4 Test 1 Area** (2026-12-21): the display area. RPCS3: Settings, Home and a playing video at 92 %, saved and
  read back at the next start.
- **V4.0.4 Test 2 4K** (2026-12-26): the HDMI mod's modes. RPCS3, simulated: 4K at 24 Hz 480 of 480 pictures shown and
  1440p at 50 Hz 1000 of 1000, none late; 1440p at 30 Hz, two live streams, two downloads, autoplay into a fitting and an
  unfitting video, a display area of 90 % in 4K, and a mode that never comes. Then on TEE's console: 4K and 1440p worked.

## V4.0.3 (v4.0.3) — 2026-12-16

Where each part was tried before the tag: in RPCS3 (below), and on TEE's console, where Test 3 - which is V4.0.3 but
for its version name and the welcome page - was installed and worked.

### In short

- **Fixed: VP9 videos (1440p, 4K) stopped about a second before their end** with the loading circle, and only
  stepping back let them finish (reported on PSX-Place for V4.0.0). The network pause V4 brought - a loading circle
  instead of stutter while the connection falls behind - took the end of a video for a slow connection: with VP9 the
  player measures its lead as the last picture handed to the decoder minus the clock, which has to run down at the end,
  and the 1080p stream that runs beside 1440p is never read to its end, so the streams never counted as complete. The
  pause then waited for 3 s of lead that could not come. Now no pause begins, and one under way ends, once the video's
  last block is in the decoder. Reproduced in RPCS3 with V4.0.2 ("paused (234 ms in the decoder, the download
  96615 kbit/s ...)"); with the fix both videos of the report play to their end in 1440p, and H.264 too.
- **Downloads list the video's own formats.** R3 asks YouTube for the video's streams and lists every one the PS3
  plays - H.264 up to 1080p, VP9 above - by its size, frame rate and codec, with what the download comes to (video and
  sound, as YouTube gives their sizes): "3840 × 2160 · 60 fps · VP9  904 MB", "854 × 480 · 24 fps · H.264  10 MB".
  24, 25, 30, 50 and 60 fps and unusual sizes show as they are. The picked stream is downloaded exactly so; should
  YouTube no longer offer it when the download begins, the nearest of the same codec below it is taken (and the log
  says so). The page starts on the first stream at or below the height picked last; the list scrolls.
- **For the XMB: 720p, and the sound alone.** Below the streams the XMB's forms stay: up to 1080p, **720p** (720p30, or
  720p60 for a 60-fps video) and 480p as MP4 for the Video column, and **Sound only**: YouTube's AAC stream (itag 140,
  128 kbit/s) as it is, written into an M4A of its own and handed to the XMB's **Music** column through the system's
  music export. Asked for on PSX-Place together with MP3 / 192 kbit/s - YouTube serves no 192 kbit/s, and an MP3 would
  be a conversion of the same sound that loses, so the AAC goes as it is.
- The welcome page lists V4.0.3's changes, and V4.0.2's for whoever comes from V4.0.0.

### The test builds

- **V4.0.3 Test 1 End** (2026-12-16): the end-of-video fix. RPCS3: q6fgVVmdpgY ended at 2037 s, _c2e1NcI3Sc at
  1347 s (the one that hung with V4.0.2), both 1440p VP9; q6fgVVmdpgY in 1080p H.264 too.
- **V4.0.3 Test 2 XMB** (2026-12-16): 720p and Sound only for the XMB. mux-mp4 writes an M4A (no video track, the M4A
  brand), video-export runs the music utility (cellMusicExport) beside the video one. RPCS3: a 22-minute sound in
  5 s (AAC-LC 44.1 kHz stereo, its full length, decodes clean in ffmpeg), LXb3EKWsInQ as 720p60 (itag 298), both
  handed over; the page, its warning and the result in German.
- **V4.0.3 Test 3 Formats** (2026-12-16): the streams on the R3 page (a quiet resolve on a thread of its own when the
  page opens; the job keeps the stream's itag, size, rate and codec, so an interrupted download starts again in it).
  RPCS3: LXb3EKWsInQ lists 8 streams (4K60 and 1440p60 VP9, H.264 1080p60 to 144p) and downloads 854 × 480 as itag
  135 (27.1 MB; the page said 26 MB); the age-restricted wfN4PVaOU5Q lists its 24-fps streams and downloads its 480p
  after the full resolve. Bench keys for such checks: download=<videoId>|<form>[|<title>], download-page=<videoId>.

Not seen on a console before the tag: whether the XMB's Music column takes and plays the M4A (RPCS3 only copies the
file), and the 720p XMB download there.

## V4.0.2 (v4.0.2) — 2026-12-16

Where each part was tried before the tag: age-restricted videos by a tester on his own PS3 (Test 9 and Test 10,
signed in with his Google account and his channel picked: they play and download) and in RPCS3 with a test account;
the first-minute fix by a V4.0.0 user on HEN (Test 11, confirmed) and in RPCS3 (three long plays, below); TEE VP9
0.4.12 in the VP9 project's module test on TEE's console (bit-exact on all 8 clips) and, in TEE Vanced, in RPCS3.

### In short

- **Fixed: videos stopped after 20 - 45 seconds** and autoplay went on to the next one (reported on HEN; it happened
  everywhere). Since mid-December YouTube hands out stream addresses that serve only about the first minute when the
  anonymous visitor session they were asked with has worn out - the app keeps one for months: probed on a PC, the
  app's month-old session got such addresses for 6 of 8 videos, a new one for none. After opening a video the app now
  asks for 1 KB from its middle; when YouTube turns that down, it takes a new session and asks again. In RPCS3 1080p60
  (90 s), 720p (75 s) and VP9 1440p60 from minute 10 (70 s) played through; with V4.0.0 they stopped at 51 s, 35 s
  and at once.
- **Age-restricted videos play when you are signed in.** They come through YouTube's TV client, whose stream
  addresses only YouTube's own player script can work out: TEE Vanced runs it on the PS3, in QuickJS (Fabrice
  Bellard's JavaScript engine) with yt-dlp's ejs solver. The first one prepares the TV player once - about a minute on
  the console - and after that such a video takes about 5 s longer to start. When YouTube puts ads in front of the
  video, the app waits out their time with a countdown.
- **Account > Channel**: which channel of your Google account this PS3 uses - subscriptions, Watch Later, history and
  playlists then come from it. YouTube confirms the age only for the Google account itself, never for a channel (a
  brand account has no birthday): sign in with your Google account and pick the channel here. The sign-in screen
  says so; signed in as a channel, an age-restricted video says what to do.
- **TEE VP9 0.4.12**: a faster entropy program for high bit rates, every picture bit-exact. In the VP9 project's
  module test on TEE's console: Elden Ring 1440p60 +6.5 % pictures a second, the 4K fireworks +4.4 %, nothing slower.
- The list view shows an age-restricted video's quality and details, in about half a second.
- V4.0.0 did not show the update notice: its version name ("V4") was not one the check could compare. From V4.0.2 on
  it does.
- Licences of the new parts: QuickJS (MIT), ejs (Unlicense), meriyah (ISC), astring (MIT) - see [NOTICE](NOTICE).

### The test builds

- **V4 Test 5 - 8 Age** (2026-12-01): QuickJS 2026-06-04 in the build, unchanged, on a thread of its own with 2 MB of
  stack and on memory pages of its own that it gives back; the TV player's version from iframe_api (the TLS layer
  takes response heads up to 32 KB for it); the prepared player kept on the disk and used first; malloc's blocks when
  no pages are free right after a video (4K30, then the first unlock, then 4K30 again: all played in RPCS3).
- **V4 Test 9 Age** (2026-12-02): a tester's videos stayed UNPLAYABLE "Sign in to your primary account to confirm
  your age" - his sign-in was his channel's, a brand account. Account > Channel; the channel's page id goes with every
  signed-in request as YouTube's TV app sends it (X-Goog-PageId and context.user.onBehalfOfUser); the player request
  is asked once more as the Google account; the new texts in all 21 languages. The tester: signed in as his Google
  account, back to his channel - age-restricted videos play and download.
- **V4 Test 10 Age** (2026-12-03): the list view said "Quality not known" for them - it kept the failures from before
  the new sign-in, and ran the player script for every such video. Failures are asked again after a sign-in, a
  sign-out or another channel; the details read the formats without the script.
- **V4 Test 11 Cap** (2026-12-15): the first-minute fix above.
- **V4.0.2** (2026-12-16): TEE VP9 0.4.12 (the tag vp9-0.4.12 taken byte for byte, its sha256 list checked; three
  files differ from 0.4.11), the welcome page's changes.

## V4 (v4.0.0) — 2026-11-29

Played on TEE's console through the V3.1.1 test builds below (Test 3 to Test 39); the release package is Test 39 with
its version string, the welcome page and the language question changed. TEE went through the release package's
language question and welcome page in German on the console and approved them, and it played 1440p60 there (1201 of
1201 pictures); the other languages were measured (Manrope's advances: each page ends above the hint row), not seen on
a console before the tag.

### In short

- **The big performance update.** TEE VP9 went from 0.3.2 to 0.4.11 - eleven releases of TEE's VP9 project, every
  picture bit-exact. On TEE's console 4K decodes about twice as fast as in v3.1.0 (a 4K30 forest passage from 25.5 to
  about 52 pictures a second) and 1440p60 about 1.6 times as fast (Elden Ring from 52 to about 82). The player copies
  each 30 fps picture ahead, so the decoder keeps about 220 ms in hand at 4K30; TEE VP9 runs on the SPEs alone (its RSX
  part is out of the build); and the limits for the lower stream are where the faster decoder holds - 1440p 45 / 38
  Mbit/s (was 15 / 12), 4K 32 / 26 (was 16 / 13), 4K key frames up to 1.9 MB (was 1.2 MB). 1440p60 and 4K30 should now
  play every YouTube video. High resolutions want a LAN cable - from 1440p on a must, the PS3's Wi-Fi is far too weak -
  and a good HDD; an SSD is best.
- **4K60, a beta**: YouTube's 2160p60 in START > Quality (never by Auto). TEE VP9 makes about 59.4 of its 59.94 pictures
  a second, so it often falls back to 1440p60.
- **What is new, in your language**: a new version's first start asks for the language - the 22 with their flags, the
  cursor on the one in use - and then shows its changes in it, once (TEE). Before, only the very first start asked.
- **A new design**: gold on a warm black, the blue one in Settings > General > Design; the XMB's pictures in gold too.
  A new rail - Search, For you, Trending, Live, Shorts; Subscriptions, Library, Downloads; the account, Settings, Quit -
  with the Library's tabs (Continue watching, Watch Later, Playlists, History) and the Downloads page's (All, In
  progress, Finished). SELECT held presses the PS button in every screen.
- **Shorts**: a page of their own in the rail. A search for words with "youtu" in them is a search again, not a link.
- **New videos**: the newest videos of the channels you follow, under Subscriptions. Signed out, Subscriptions and New
  videos ask four channels at a time and keep them for 15 minutes (GitHub issue #9: 20 - 30 s with 25 channels).
- **Downloads**: in 2160p and 480p too. To the XMB: up to 1080p (a 60 fps video as 720p60) or 480p, in the album TEE
  Vanced, shown on the Downloads page with their progress. They play to their end in the XMB now, Shorts too (GitHub
  issue #10): the MP4's timestamps are on whole frames - the XMB's own player stopped with 80028801 on timestamps that
  wobbled by a tick.
- **A slow connection** pauses picture and sound with a spinner instead of stuttering, and Auto steps down for it and
  back up later; H.264 keeps up to 16 MB ahead (about 18 s of 1080p60).
- **Fixed**: a short stop right after a video started; about 34 KB of video memory left behind by every video; the
  arrows in Settings (LEFT goes to the General card, LEFT again opens the rail).

### The test builds

V3.1.1 Test 1 and Test 2 (the first message of every TLS connection in pieces, for a user in Russia whose provider
blocks YouTube) stay on the branch tls-split: on his line no way got through - the filter there reassembles the
pieces, sometimes drops the connection itself - and the pieces cost him GitHub, which answers him in one piece.

**V3.1.1 Test 39 XMB-Grid** (2026-11-29): the XMB's MP4s on whole frames (GitHub #10, the Shorts in the XMB).
- TEE with Test 38's fourth round: the files re-written with whole-frame times play to their end (the Short; Test 9's
  720p60, in sync with its sound), with the times as the remux wrote them and only the order, moov or the edit lists
  done as ffmpeg does it they stop as before (the Short at once, 720p60 at picture 1377). So the XMB's player stops on
  the remux's timestamps.
- mux-mp4: a video track whose presentation times fit a steady frame rate (within 0.05 % of 23.976, 24, 25, 29.97,
  30, 48, 50, 59.94, 60 and a few more, or a whole number of 90 kHz ticks) is written on whole frames: one stts
  duration, composition offsets and the edit list in whole frames, 59.94/29.97/23.976 at 60000/30000/24000 Hz with
  1001 a frame, the others at 90 kHz. AAC is written on whole frames of 1024 samples. A track that fits no grid keeps its
  ticks, now rounded instead of cut. mdhd holds the stts total, without the composition delay. The log says which.
- TEE's console (267-504f93c): the remux of Test 9's file is byte for byte the re-written file that played (XMB-Test
  26); the Short's differs from XMB-Test 21's only in stss (the IDR alone). Six files through the new remux for TEE
  (29-34, 19:02): 720p60 sync, the Short, 1080p30, 480p30 landscape, the Ronaldo Short, 1080p60 sync.
- TEE with them: 720p60, the Short, 1080p30, 480p30 and the Ronaldo Short play to their end with the time display
  running; the 720p60 one and the Short in sync with their sound. 1080p60 plays to its end now too, but its time display
  stands and its sound falls behind and drops out (about picture 1270, after a seek to there about 1600): more than the
  XMB's player keeps up with, as before. The XMB's downloads already send a 60-fps video as 720p60.

**V3.1.1 Test 38 XMB-Raw** (2026-11-29): the bench hands a file to the XMB as it is; a third round of XMB tests.
- TEE with Test 37's six: the Ronaldo Short (720x720, 60 fps) now plays to its end (it stopped at about 30 s before).
  The two Shorts cropped to 856 and 864 lines stop at their first picture as before, so the crop is not it. The three
  sync tests stop with 80028801: 1080p60 at picture 1552 and 1551 (25.9 s), 720p60 at 1377 (23.0 s). The sound stops
  first (1080p60 CAVLC: at about picture 1270). The XMB's time display stays at 0:00 in both 1080p60 files, as in
  Test 36's; it runs in the 720p60 one and in the Ronaldo Short.
- The three sync files have the same AAC (ffmpeg's encoder), byte for byte; the Short and the 3:31 video that play
  have YouTube's. Their remuxed MP4s are whole (1800 pictures, 1293 AAC frames, 30 s each).
- xmb-export-raw=<file>|<title>: the file goes to the XMB as a copy, without the remux. The XMB took ffmpeg's own MP4s
  so: the 0x8002ca03 that made the bench remux everything was the /app_home folder (Test 36), not the files.
- Eight more tests on TEE's console (album TEE Vanced, registered 16:25, 264-e2c5c9e):
  - Test 9's 720p60 file as ffmpeg wrote it (no remux);
  - its picture with AAC from ffmpeg's encoder without PNS, intensity stereo and TNS;
  - its picture with YouTube's AAC;
  - 720p60 at 2.5 Mbit/s with YouTube's AAC;
  - 1080p30 at 5 Mbit/s (High 4.0, as YouTube's 1080p30), 56 s;
  - YouTube's 480x854 Short with its SPS's level raised from 3.1 to 4.0;
  - the same Short as ffmpeg wrote it (no remux);
  - 854x480 at 30 fps, Main 3.1, as the XMB's 480p downloads are.
- TEE with them: Test 9's file as ffmpeg wrote it plays to its end (picture 1799); the same file through the remux
  stops at picture 1377 (22.95 s) with ffmpeg's AAC without its tools, with YouTube's AAC and at half the bitrate.
  Through the remux, 1080p30 stops at 46.9 s and 480p30 landscape at 15.9 s. The Short stops at once through the
  remux, with its level at 4.0 too, and plays to its end as ffmpeg wrote it. So the remux's MP4 is what the XMB's
  player trips over, not the streams: the samples are the same bytes (same avcC, same NALs) and ffmpeg decodes both.
- The remux's MP4 against ffmpeg's: the timestamps go through nanoseconds into 90 kHz (frame durations 1499/1500/1501,
  composition offsets off by 1-2 ticks), the samples are interleaved with the sound ahead of the picture (ffmpeg: the
  picture first, the sound behind), moov is at the end, the audio track has no edit list, and the video's mdhd
  duration has the composition shift in it.
- Eight files for a fourth round (21-28, registered 18:25): Test 2's Short and Test 9's 720p60 as the remux wrote them,
  re-written by a script with one of those parts done as ffmpeg does it (whole-frame timestamps; decode-time order with
  the picture first; moov in front; an audio edit list plus colr/pasp/btrt), and with all of them.

**V3.1.1 Test 37 XMB-Sync** (2026-11-29): only IDR pictures are the XMB MP4's sync samples; a second round of XMB tests.
- TEE with Test 36's six: the Short as itag 18 (360p Baseline) played to its end. YouTube's 480p Short and the same
  re-encoded without weighted prediction both stopped at their first picture (80028801), so weighted prediction is not
  it. The three 1080p60 files (CAVLC, CABAC, YouTube's) played, but the XMB's time display stayed at 0:00 until a pause
  or a speed change. Their sound is silence made for the test (AAC at 2 kbit/s). The 3:31 video the app moved shows
  its time as it plays.
- YouTube's Shorts mark recovery-point pictures (SEI 6, I but not IDR) as keyframes, and mux-mp4 listed them in stss.
  A player that resyncs to one starts without the pictures they refer to. stss now lists IDR pictures only: each
  sample's NALs are looked at.
- Six more tests on TEE's console (album TEE Vanced, registered 15:47, 262-188f05e):
  - 1080p60, 30 s, with a frame counter and a flash and a beep at each full second, once in CABAC and once in CAVLC;
  - the same in 720p60;
  - YouTube's 480p Short cropped to 856 lines and to 864. It is 854: its SPS crops the last 10 of 864 coded lines;
  - the square Ronaldo Short in the XMB's form (720x720, 60 fps) with the new stss.

**V3.1.1 Test 36 XMB-Test** (2026-11-29): test files in the XMB's own player; XMB exports after a start through webMAN.
- TEE with Test 35: the Shorts still stop in the XMB. Their H.264 (YouTube's Shorts encodes, Main 4D401F) uses weighted
  prediction (PPS weighted_pred 1, weighted_bipred 2); every landscape file that plays there has none (High, 1080p60 too).
- The bench's xmb-export=<file>|<title>: a video put into USRDIR (FTP) goes through the XMB downloads' remux into the
  XMB's Video column at the job's first frame. Six tests are there on TEE's console (album TEE Vanced): a Short as
  itag 18 (360p Baseline), the same Short as YouTube encodes it, re-encoded without weighting, and 1080p60 25 s as
  CAVLC, as CABAC and as YouTube's.
- Started through webMAN (its list, /play.ps3), cellGameContentPermit hands out /app_home/PS3_GAME/USRDIR, which the
  export refuses (0x8002ca03, bad parameter): every bench export failed so, and so would an XMB download. The staging
  folder is then /dev_hdd0/game/<dir>/USRDIR, as a start from the XMB has it.
- TEE's console (260-23b8c63): the six registered with the XMB, 11:01.

**V3.1.1 Test 35 XMB** (2026-11-29): Shorts in the XMB, the album TEE Vanced, 480p, the XMB's jobs on the Downloads page.
- TEE on the console with Test 34: a 3:31 video moved into the XMB played to its end (the app's log: the 1080p60
  copy went as 720p60, itag 298); Shorts stopped with 80028801 after about 1 to 5 seconds, the square Ronaldo one
  (1080x1080, 720p60 in the XMB) after about 30.
- Shorts: every one stopped at its second keyframe. The demuxer puts the stream's SPS/PPS in front of each keyframe
  for the app's decoders, and mux-mp4 wrote them into the avc1 samples; the landscape videos that played have YouTube's
  end-of-sequence NAL before each keyframe, the Shorts none. mux-mp4 now drops SPS, PPS and AUD NALs from the samples
  (avcC carries the same pair). RPCS3: a moved Short's keyframes are SEI + IDR only, ffmpeg decodes it without an error.
- The XMB's album is "TEE Vanced" (it was "Yo! Player Downloads"); videos exported before keep the old one.
- The R3 page: 480p H.264 for the app and for the XMB (by the shorter side, up to 30 fps); the XMB's row is
  "Up to 1080p" - 1080p, or 720p60 for a 60-fps video. Its warning no longer names 720p60 / 1080p30.
- Downloads: Square on a 1440p / 2160p download only says the XMB plays up to 1080p and moves nothing (TEE); the
  move's question no longer promises 720p60 / 1080p30, and a 1080p60 copy says it goes as 720p60.
- Downloads: the XMB's jobs - a move, a download for the XMB - show on the page while they run or wait, with their
  form ("480p30 · XMB") and bar; the remux's percent stayed at 0 (YouTube's fragmented MP4 names no duration in its
  header): the video's length stands in, so the rail on the left shows its percentage too. The page kept its title on
  a running download no more (a hint change dropped it): fixed. A Short standing up is "480p", not "854p".
- 9 new texts in all 21 translations.
- TEE's console (252-9d461b7, installed 09:06): Elden Ring 1440p60 at 1021 s for 20 s, 1200 of 1200 shown, none late,
  0 errors in the log. The Shorts in the XMB are TEE's test.

**V3.1.1 Test 34 Shorts** (2026-11-29): a Shorts page, 2160p downloads, the settings' arrows, the XMB's MP4 for GitHub #10.
- Shorts have a category of their own (TEE's wish): a rail entry under Live with a drawn symbol; YouTube's search
  for #shorts with its Shorts filter, page by page. The parser reads shortsLockupViewModel, so Shorts show wherever a
  feed has them. In RPCS3 the page filled (6+ pages) and Shorts played standing up, in VP9 (itag 247 720x1280, 248
  1080x1920) with Opus.
- Search: typing the words "youtube shorts" said "Auflösen fehlgeschlagen" - any text with "youtu" in it was taken for
  a link. A link is now one word with a youtube.com / youtu.be address; the words search (checked in RPCS3).
- Settings: LEFT from the panel goes to the General card at the bottom left, LEFT there opens the rail, RIGHT goes back
  to the row it came from (TEE's wish; checked in RPCS3).
- Downloads: 2160p VP9 as the R3 page's first row; a video without it gets 1440p, then 1080p60 H.264.
- GitHub #10 (XMB downloads stop with 80028801 a few seconds before their end, Shorts always): the MP4 is now written as
  common muxers write theirs - a 32-bit mdat behind a free box (the 64-bit form only past 4 GB; it was always the
  64-bit form), an edit list cutting the video's composition delay (the picture started 33 ms after the sound), and the
  AAC config's real buffer size and bitrates (all 0 before). RPCS3: the Short HW3MNulCvpE for the XMB (itag 135
  480x854 + 140) came out as ftyp, free, mdat, moov, elst media_time 3001, both tracks from 0.000 s, esds 533 B /
  132 / 128 kbit/s, decoded by ffmpeg without an error. Not yet played in the console's XMB - that is TEE's test.
- TEE's console (248-f37fa6e, installed 01:55): Elden Ring 1440p60 at 1021 s for 20 s, 1200 of 1200 shown, none late,
  no flip missed, 0 errors in the log.

**V3.1.1 Test 33 Design** (2026-11-29): gold as the app's design, the rail of mockup B, Quit, SELECT held for the PS button.
- Gold on a warm black is the shipped design (TEE's choice after the mockups and RPCS3 pictures, blue to stay as an
  option): accent #E8C060, a yellow gold (hue about 43 degrees, never orange), ivory text, gold hairlines. The blue of
  V3.0.0 - Test 32 is Settings > General > Design's other choice, switched at once (theme=tee-blue; themes.txt gets a
  [TEE Blue] block and the marker gold-1, the old file kept as themes.txt.bak).
- The rail of mockup B: Search, For you, Trending, Live | MINE: Subscriptions, Library, Downloads | at the foot the
  account, Settings and Quit (a drawn power symbol). Quit asks "Quit TEE Vanced?" (X Quit, O Cancel) and then leaves
  the way the XMB's Quit Game does.
- The Library page: Continue watching, Watch Later, Playlists and History as its tabs (Playlists is the playlist
  list, with the page's header). L1/R1 walk the tabs of the page on screen - Trending's, Live's, Subscriptions', the
  Library's, the Downloads page's - instead of one ring through every page ("Tabs" in the hint row; For you has none).
  Where the tabs need the title's room, all of them show without it.
- Downloads: All / In progress / Finished tabs, each with its count.
- SELECT held 600 ms presses the PS button in every screen; a short press does what it did there, now on its release.
- 12 new texts in all 21 translations.
- RPCS3 (243-5443a8b, German): the rail, the Library and its Playlists tab, Downloads' tabs, the Quit question and its
  Cancel, gold -> blue -> gold in Settings (the page and Home anew at once, theme= saved), SELECT held (the virtual
  PS press opened RPCS3's own home menu) and short (Home's PS button, as before). The Library's tabs left History out
  after the title: fixed in 244-19163cb.
- TEE's console (244-19163cb, installed 01:01): Elden Ring 1440p60 at 1021 s for 20 s, 1200 of 1200 shown, none late,
  no flip missed; themes.txt became the gold-1 file there too (the old one kept as themes.txt.bak), 0 errors in the log.

**V3.1.1 Test 32 Gold** (2026-11-28): the XMB pictures in gold and black.
- ICON0 and PIC1 in gold and black instead of blue and black (TEE's word), the layout as before: the icon with less on
  it - "4K60 BETA" above "TEE VANCED" -, every word gold with a black outline; PIC1's feature pill says 4K60 BETA.
  Manrope (OFL), as in the app. The app itself is Test 31's.

**V3.1.1 Test 31 Keys** (2026-11-28): the 1.9 MB only with 4 or 5 tasks.
- The VP9 project on TEE's console with 0.4.11 (Test 30 was not installed): the Blackmagic stream's 2019064 B key frame,
  15658608 bytes of records, stops TEE VP9 with 3 tasks (the last 4K setup, 6 / 3 / 6: a task pool of 14 MiB); with 4
  tasks (16.5 MiB) it is bit-exact, at most 138 ms late. So 1945600 bytes with 4 or 5 tasks (every 4K setup but the
  last), 1536000 with 3, 900 KB with the app's pools.
- On TEE's console (240-4b714c9, 23:08 - 23:21, with the lower stream): Gemini Man's chase 150 s in 4K, The Odyssey's
  IMAX trailer and DREAMER to their ends (111 and 80 s - the bench calls a run whose video ends "stuck") none late and
  none not ready in time, none of their key frames above 1 MB; the Blackmagic film from 1:40 to 2:50 none late, its
  1472, 1460 and 1322 KB key frames in 4K, its 2079 KB one at 156.2 s above the 1.9 MB and in 1440p, 4K again at 168.2 s.
  No key frame of a real YouTube video between 1.5 and 1.9 MB has turned up yet (the VP9 project's streams neither).

**V3.1.1 Test 30 Keys** (2026-11-28): 4K key frames up to 1.9 MB.
- The limit is 1.9 MB now (TEE's decision): 4K's key frames go to TEE VP9 up to 1945600 bytes (1536000
  before) with the decoder's own pools; 900 KB with the app's pools (vp9-4k-buffers=9) stays. The VP9 project, from
  its reference streams: large 4K key frames have 7.2 - 7.75 bytes of records a byte, 1.9 MB x 8.3 fit the tasks'
  16.5 MB, and the Blackmagic stream's 2.02 MB key frame is bit-exact with those pools. TEE VP9 stays 0.4.11.

**V3.1.1 Test 29 Subs** (2026-11-28): Subscriptions without an account load faster (GitHub issue #9).
- Signed out, with 25 channels Subscriptions took 20 - 30 s to open: each channel's page (a reply of up to 700 KB) was
  asked for after the other, and a subscribe threw the whole list away, so all of them came again. Signed in it is
  one request for the account's list, which is why TEE's 25+ channels came at once.
- Now four threads ask for the channel pages at the same time, and a channel's tile is kept for 15 minutes: a subscribe
  or an unsubscribe asks for the channel that changed alone. New videos (every channel's uploads) asks four at a time
  too. A new language drops the kept tiles, as their "Latest: ..." is in its words.
- In RPCS3, signed out with 9 channels (237-69b31e5): Subscriptions 1989 ms instead of 4.4 s (Test 21, one after the
  other); after an unsubscribe and a subscribe on a channel's page and back, 0 ms - none asked for, all 9 from the last
  15 minutes; New videos 9 of 9 channels in 1795 ms, 262 videos, newest first. 25 channels on the console, at about a
  second a page, should take about 7 s instead of 25 the first time.

**V3.1.1 Test 28 4K60** (2026-11-28): 4K60 in the app, higher thresholds for 1440p and 4K30.
- What this build is for (TEE's decision): 4K60 becomes a part of the app, and the thresholds for the change to a lower
  stream go up for 1440p60 and 4K30, as far as the decoder allows it.
- 2160p60 (itag 315, VP9 profile 0 - not HDR) is picked like every VP9 stream now: from the quality list or a saved cap,
  never by Auto. TEE VP9 opens it with 8 pictures, 5 tasks and 6 MB of input; 1440p60 goes beside it, and the safety net
  changes to it when the picture falls behind (Tests 25 - 27: on its own Costa Rica's 2160p60 stays about 100 ms behind).
  The bench's 4k60 changes nothing any more.
- The changes to the lower stream go by higher thresholds (the VP9 project's projection with 15 % headroom): 1440p
  T_down / T_up 36 / 30 -> 45 / 38 Mbit/s, 4K with copy ahead (and 4K60) 28 / 23 -> 32 / 26.
- On TEE's console (235-769422f, 20:20 - 20:29, with the lower stream as users play):
  - Elden Ring 1440p60 at 17:01 for a minute: 3600 of 3600 in 1440p - its 40.2 Mbit/s section, which went 1080p at 36,
    stays and holds.
  - Costa Rica 1440p60 from the start for a minute: 3597 of 3597, no change.
  - The forest in 4K30 for 5 minutes from 0:30: 9000 of 9000; one change to 1440p for its 2785 KB key frame at 233.3 s
    (the key frame limit, not the threshold), 4K again at 246.7 s.
  - Costa Rica in 2160p60 from 2:30 for a minute: the safety net changed to 1440p60 at 150.8 s, under a second in, and
    it stayed there (its lowered thresholds 23.7 / 19.0); 3596 of 3598 shown, 1 late, the sound waited once 333 ms.

**V3.1.1 Test 27 4K60** (2026-11-28): copy ahead at 4K60, in the bench only.
- Test 26: with TEE VP9 0.4.11 Costa Rica's 2160p60 is decoded at 59.4 pictures a second of the 59.94 - on average less
  than 1 % short, but without a cushion every slow frame is a picture again (194 not ready in time in 18 s).
- The bench's run option ahead60 lets copy ahead work at 4K above 40 frames a second as well: its 6 surfaces and the
  player's 8 slots hold about 100 ms at 60. Without the option copies go up to 40 frames a second, as before.
- On TEE's console (233-924e33e, 19:31 - 19:35, Costa Rica from 2:30, 2160p60 alone): copy ahead makes it worse, not
  better - 947 and 940 shown of about 1200 presents with 132 and 139 late (without it 1008 shown, 71 late), the
  decoder 59.8 instead of 58.8 pictures a second. Of about 945 copies only 147 - 193 were made ahead: the decoder never
  gets ahead of the clock, so no cushion builds up, and each copy costs the RSX a 4K draw. The forest in 4K30 after it:
  900 of 900, copy ahead as before.
- So 4K60 needs a TEE VP9 clearly faster than 60 pictures a second in the player before a cushion can help; both bench
  options stay for that measurement.

**V3.1.1 Test 26 VP9** (2026-11-28): TEE VP9 0.4.11.
- 0.4.11 (the VP9 project's tag vp9-0.4.11, 7282321, taken byte for byte, its sha256 list checked) is the pixel round for
  4K60: about 3 % fewer pixel cycles a 4K frame in the SPU emulator, half of it on the console; the entropy program,
  tee_vp9.c, the interface and the memory are as in 0.4.10. The VP9 project's module test on TEE's console against
  0.4.10: Costa Rica 4K + 1.5 %, London + 1.1 %, the forest + 0.6 %, 1440p + 0.9 to + 1.3 %; Costa Rica 4K60 in the
  video's own time with 8 / 5 59.9 shown a second, at most 109 ms late (0.4.10: 59.8, 135 ms); every picture bit-exact.
- On TEE's console (231-506d438, 19:21 - 19:26, the SPEs alone): Test 24's six none late and none not ready in time, the
  pixel stage 1.6 - 2.1 % less a frame. Costa Rica in 2160p60 alone (4k60): the decoder 59.4 pictures a second of the
  59.94 (Test 25: 58.5), still about 100 ms behind - 218 - 259 of each 5 s window's 300 on screen, 78 late and 194 not
  ready in time, the sound waiting 14 times (2.2 s). With 1440p60 beside it the safety net went to 1440p60 at 154.3 s
  (Test 25: 150.8 s) and back to 4K at 167.4 s: 1068 shown, 11 late, 30 not ready in time.

**V3.1.1 Test 25 4K60** (2026-11-28): a first try of 4K at 60 frames a second, in the bench only.
- The decoder has come far enough to try 4K60 in the app (TEE's wish). The VP9 project measured Costa
  Rica 4K60 (LXb3EKWsInQ from 2:30, 59.94 fps, 24.9 Mbit/s) with TEE VP9 0.4.10 on the SPEs alone in the video's own
  time: 8 pictures and 5 tasks 59.8 shown a second, at most 135 ms late; 8 / 4 59.4 and 249 ms, 7 / 4 59.2 and 284 ms.
- The bench's run option 4k60 keeps YouTube's 2160p60 (itag 315, VP9 profile 0 - not the HDR one) and plays it for that
  run, with 1440p60 (308) beside it; TEE VP9 is opened for 4K above 40 frames a second with 8 / 5 / 6 first, then 8 / 4 /
  6 and 7 / 4 / 6. Without the option 4K stays at up to 30 frames a second, as before.
- No copy ahead at 60 frames a second (it copies up to 40).
- On TEE's console (228-40b00bb, 17:00 - 17:03, Costa Rica from 2:30 for 18 s, TEE VP9 0.4.10 with 8 / 5 / 6): 2160p60
  alone does not hold. The decoder was busy all the time and made 58.5 pictures a second of the 59.94 (pixel stage
  61.0 ms a frame, entropy 11.3 ms): the picture stayed about 100 ms behind, the sound waited 14 times (2.4 s in all),
  and of each 5 s window's 300 pictures 220 - 260 reached the screen (71 late, 205 not ready in time) - twice the same.
  With 1440p60 beside it the safety net went to 1440p60 at once (150.8 s) and back to 4K at 167.4 s: 1079 shown, none
  late, 9 not ready in time. 1440p60 there alone: 1079 of 1079. The network kept up (24 - 25 Mbit/s fed).
- So 4K60 stays off: on average the decoder is a few per cent short in the player, and copy ahead (a cushion of a few
  pictures) cannot make up an average deficit. The bench's 4k60 stays for measuring it again with a faster TEE VP9.

**V3.1.1 Test 24 VP9** (2026-11-28): TEE VP9 0.4.10.
- 0.4.10 (the VP9 project's tag vp9-0.4.10, 40305cf, taken byte for byte, its sha256 list checked) has the third round of
  the entropy program (find_mv_refs without reloading, the inter context without jumps, the partition table a tile);
  the pixel program and tee_vp9.c are as in 0.4.9, the interface and the memory too. The VP9 project's module test on
  TEE's console against 0.4.9: Elden Ring + 3.7 % (its entropy stage - 3.9 %), the forest in 4K + 2.6 %, the fireworks
  + 2.0 %, London + 1.4 %, every picture bit-exact. (As text "0.4.10" sorts before "0.4.9"; the app only logs it.)
- On TEE's console (226-8e524ef, 13:23 - 13:28, the SPEs alone, Test 23's list): the Blackmagic film from 1:40, the
  forest at 1:00, the first Norway film and London in 4K, Elden Ring 1440p60 at 17:01 and nNBsYTzPxbc at 92 s none late
  and none not ready in time. The entropy stage's time a frame against Test 23 4.4 - 5.8 % less (Norway 15.1 -> 14.2 ms,
  Elden Ring 3.23 -> 3.07 ms); the pixel stage and the free memory as in Test 23.

**V3.1.1 Test 23 VP9** (2026-11-28): TEE VP9 0.4.9.
- 0.4.9 (the VP9 project's tag vp9-0.4.9, 1a4405c, taken byte for byte, its sha256 list checked) has a new entropy program
  (fewer jumps in the token tree, DC_PRED without a call, the motion vector trees); the pixel program and tee_vp9.c are
  as in 0.4.8, the interface and the memory too. The VP9 project's module test on TEE's console against 0.4.8: Elden
  Ring + 2.1 %, the fireworks in 4K + 2.6 %, London + 1.3 %, the forest + 1.0 %, every picture bit-exact.
- On TEE's console (223-0da50d5, 11:27 - 11:31, the SPEs alone, Test 22's list): the Blackmagic film from 1:40, the
  forest at 1:00, the first Norway film and London in 4K, Elden Ring 1440p60 at 17:01 and nNBsYTzPxbc at 92 s none late
  and none not ready in time. The entropy stage's time a frame against Test 22 1.1 - 2.3 % less (London 13.9 -> 13.6 ms,
  Elden Ring 3.28 -> 3.23 ms); the pixel stage, the waits for the halves and the free memory as in Test 22.

**V3.1.1 Test 22 VP9** (2026-11-28): TEE VP9 0.4.8.
- 0.4.8 (the VP9 project's tag vp9-0.4.8, 01679af, taken byte for byte, its sha256 list checked): a new pixel SPU (motion
  compensation, loop filter, its bookkeeping), an entropy prototype for transform blocks, and tee_vp9.c hands a shown
  inter frame to the pixel stage as one job when there are as many tasks as pixel SPEs or more (halves as in 0.4.7
  below that). The interface and the memory are as in 0.4.7. The VP9 project's module test on TEE's console against
  0.4.7: Blizzard + 19.6 %, Costa Rica 4K + 13.5 %, the forest in 4K + 8.7 %, London 4K + 6.1 %, Elden Ring + 3.8 %;
  with 3 tasks + 7.5 to + 9.5 %; every picture bit-exact.
- On TEE's console (220-7803f3a, 09:50 - 09:54, the SPEs alone, Test 21's list): the Blackmagic film from 1:40, the
  forest at 1:00, the first Norway film and London in 4K, Elden Ring 1440p60 at 17:01 and nNBsYTzPxbc at 92 s none late
  and none not ready in time. The pixel stage's time a frame against Test 21: the Blackmagic film 48.0 -> 40.1 ms
  (- 16.5 %), the forest 68.8 -> 55.8 (- 18.9 %), Norway 75.6 -> 61.5 (- 18.7 %), London 62.3 -> 49.6 (- 20.3 %),
  Elden Ring 21.7 -> 18.0 (- 16.7 %), nNBsYTzPxbc 17.7 -> 14.4 (- 18.8 %); the entropy stage 2 - 4 % less; the waits for
  the halves a fifth to a tenth. Free memory as in Test 21.

**V3.1.1 Test 21 SPE** (2026-11-28): the player's code for the RSX part goes too.
- Test 19 took TEE VP9's RSX part out of the build and its switches away; the player's code for it could no longer run:
  its setups, the latch that trusted it, the fail-over that built a player anew without it, the screen's pause and the
  RSX's drain around tvp9_close, its thresholds, the display hooks it asked (rsxAllowed, isMapped, pause, resume, brake,
  rsxActive), setVideoVp9Rsx, setVideoVp9RsxTest and didVideoPlayerFailOnRsx. The bench's line has no "rsx" count any
  more, the player's 10 s line no rsx_frames.
- Left for a clean-up with TEE: the display's shared command buffer (gfx-share, gfx.c) and the nine tv9h_ functions of
  tv9_rsx_host.h - nothing turns them on any more, but they are the display's core.
- RPCS3 (03:05): London in 1440p with the lower stream 450 of 450, in 4K with a seek in the warmup 442 shown and 8 late -
  RPCS3's own speed at 4K -, no stop.
- On TEE's console (217-d8b0474, 08:58 - 09:03, the SPEs alone, Test 20's list): the Blackmagic film from 1:40, the
  forest at 1:00, the first Norway film and London in 4K, Elden Ring 1440p60 at 17:01 and nNBsYTzPxbc at 92 s none late
  and none not ready in time; the pixel stage's time a frame and the free memory as in Test 20.

**V3.1.1 Test 20 VP9** (2026-11-27): TEE VP9 0.4.7.
- 0.4.7 (the VP9 project's tag vp9-0.4.7, c524db1, taken byte for byte, its sha256 list checked) has a faster pixel
  program on the SPEs alone (M9): the pixel SPU fetches the reference windows of up to 8 blocks together - one DMA list
  a group, one rectangle a reference and plane, 19 - 33 % fewer list elements. tee_vp9.c, the interface and the memory
  are as in 0.4.6. The VP9 project's module test on TEE's console: the forest in 4K 44.3 -> 46.2 pictures a second,
  Costa Rica 4K + 3.0 %, London 4K + 1.2 %, Elden Ring the same (its pixel SPEs wait for each other), every picture
  bit-exact.
- On TEE's console (215-38b9522, 22:20 - 22:24, the SPEs alone, Test 19's list and London): the Blackmagic film from
  1:40 719 of 719, the forest at 1:00 900 of 900, the first Norway film 900 of 900, London at 2:00 899 of 899 (all in
  4K), Elden Ring 1440p60 at 17:01 1800 of 1800, nNBsYTzPxbc at 92 s 1200 of 1200 - none late and none not ready in
  time. The pixel stage's time a frame against Test 19: the forest 70.6 -> 68.9 ms (- 2.4 %), Norway 76.9 -> 75.5 ms
  (- 1.7 %), the Blackmagic film, Elden Ring and nNBsYTzPxbc the same. Free memory 32 MB after the first run, 4 MB
  after the films in 3840x2160, as in Test 19.

**V3.1.1 Test 19 SPE** (2026-11-27): TEE VP9 on the SPEs alone - its RSX part is out.
- TEE's word after Tests 16 - 18, and the VP9 project's: nothing to win with the RSX part any more. The SPEs alone are as
  fast at 1440p (Elden Ring 73.8 pictures a second in the VP9 project's test) and keep copy ahead at 4K; the RSX part has
  none, takes 17 - 36 MB of surfaces, fits a 3840x2160 film only into a fresh start and was not bit-exact in RPCS3.
  What the VP9 project does next (M9) works without it.
- TEE VP9 is built without -DTV9_RSX and without rsx_mc.c, vp9_rsxmc.c, vp9_tables.c and tv9_rsx_programs.c; the
  vendored block stays byte for byte as it is (its manifest checks every file).
- The settings gfx-share=, vp9-rsx= and rsx-test= are gone (an old settings.txt keeps them, ignored with one log line),
  as are a bench job's gfx-share= and vp9-rsx=.
- Left for a clean-up: the player's and the display's code for the RSX part, which nothing turns on any more.
- On TEE's console (212-a214fa7, 20:36 - 20:39, the SPEs alone, as Test 16): the Blackmagic film from 1:40 in 4K
  719 of 719, the forest at 1:00 in 4K 900 of 900 (the decoder 34.9 frames a second while busy, as in Test 16), the
  first Norway film in 4K 900 of 900, Elden Ring 1440p60 at 17:01 1800 of 1800, nNBsYTzPxbc at 92 s 1200 of 1200 - none
  late and none not ready in time. Free memory after the first run 32 MB (Test 16: 16 MB), after the forest in 4K 4 MB
  (Test 16: 5 MB).

**V3.1.1 Test 18 RSX** (2026-11-27): after a refused block's flush the feeder runs on to the next key frame.
- Test 17 on TEE's console (with TEE there, 19:46 - 19:49, gfx-share=on, vp9-rsx=on): the Blackmagic film from 1:40 in
  4K with the RSX part and 4 MB of input took its 1592 KB alt-ref block at 110.2 s, no stop (the RSX predicted 778
  frames; its key frames of 1472 and 1460 KB went to 1440p, above the 900 KB of the RSX part's pools of 6 / 12 MB): none
  late, 13 not ready in time at the changes - the RSX part has no copy ahead. With input=3 the block was refused and
  flushed, but the sound waited for the picture, so the clock stood, and the feeder held the blocks after the refused
  one back (more than 2 s ahead of the clock): "no picture and no input for 5000 ms", and the app went on in H.264
  1080p. After that the RSX part no longer fitted (4 MB free): the forest, the first Norway film and Elden Ring ran on
  the SPEs alone, without copy ahead (gfx-share=on) - Norway 3 late and 22 not ready in time, the others none.
- Now the feeder skips its 2 s rule from the refused block to the next key frame (either stream's): TEE VP9 drops those
  blocks, the key frame comes at once, and the picture holds only until its time.
- On TEE's console (210-06a6568, 19:54 - 20:00, with TEE there):
  - The Blackmagic film with input=3: the block refused at 110.2 s and flushed; the picture held up to the key frame at
    114.1 s (it went to 1440p there, above the 900 KB of the RSX part's pools), the sound waited once for 1.1 s, no
    stop, 4K again at 126.1 s.
  - The forest, the first Norway film and Elden Ring after it ran on the SPEs alone: the RSX part no longer fitted
    (3 MB free).
  - A fresh start, everything with the RSX part: the first Norway film in 4K (14 MB free, just what it takes) fell
    behind - 12 late, 150 not ready in time, 1440p from 9.0 s by the safety net. London in 4K: 899 of 899. Elden Ring
    after them on the SPEs alone (the RSX part did not fit): 1800 of 1800.
  - The RSX part stays off by default: it has no copy ahead, and at 4K it fits only into a fresh start.

**V3.1.1 Test 17 RSX** (2026-11-27): TEE VP9's RSX part at 4K with 0.4.6, a refused block flushed.
- The RSX part's 4K setups have 4 MB of input instead of 3 (1 MB more each). TEE VP9 takes a block of at most half its
  input, and the Blackmagic film's hidden alt-ref comes with the picture after it in a block of 1631207 bytes - 3 MB
  took 1572864 at most. Its 4K key frames go up to 1536000 bytes, as on the SPEs alone (0.4.6's sums: the RSX part
  keeps the decoder's own pools of records).
- A block TEE VP9 refuses anyway (more than half its input) is followed by a flush, as for a seek. TEE VP9 does not
  notice the gap, and a missing hidden alt-ref would leave the pictures wrong up to the next key frame; now the picture
  holds until there (the VP9 project's way: after tvp9_flush, tvp9_feed drops everything up to the next key frame).
  Before, the block was dropped and the decoder fed on.
- The bench's run option input=N: TEE VP9's input N MB for one run, to provoke such a refusal.

**V3.1.1 Test 16 VP9** (2026-11-27): TEE VP9 0.4.6.
- 0.4.6 (the VP9 project's tag vp9-0.4.6, a583e40, taken byte for byte, its sha256 list checked) gives every frame above
  776 KB at 4K, 699 KB below - a key frame or not - 6.75 times its size of records on each entropy SPE, at most the
  whole pool. 0.4.5 did so for key frames only: the Blackmagic film's hidden alt-ref of 1579296 bytes (11.6 MB of
  records) stopped it at about 1:56 (Test 15). And a large frame no longer waits for every frame before it, only until
  its need is free; one that needs the whole pool (4K from 1553428 bytes, 1440p from 2097134) waits as before. The
  interface and the memory are the same.
- The log line for frames above 600 KB covers inter frames too and says 0.4.6's rule.
- The bench's run option keys=all: 1440p's 2 MB key frames without copy ahead too (60 frames a second), to measure
  whether 0.4.6's shorter wait keeps 1440p60 in time. Without it the Test 15 rule stays: 600 KB without copy ahead.
- With the RSX part (off by default) 4K keeps 1200 KB: its setups have 3 MB of input, and a block may be at most half
  of it (1572864 bytes). Not measured on the console - the RSX part only with TEE.
- On TEE's console (207-0144e93, 17:45 - 17:50, 20 - 30 s each, with the lower stream):
  - nNBsYTzPxbc in 1440p60 with the Test 15 rule (1080p from its 1563 KB key frame at 94.3 s to 106.3 s): 1200 of 1200.
    With keys=all (the 1563 KB key frame at 94.3 s and one of 998 KB at 100.3 s in 1440p): 1 late and 1 not ready in
    time, the picture at worst 8 ms behind the clock - 0.4.5 had 4 and 4 there (Test 14). So the Test 15 rule stays:
    600 KB without copy ahead. DJbxiP6hDMs and LHGughAkidk with keys=all none late (their key frames in the counted time
    below 699 KB).
  - The Blackmagic film from 1:40 in 4K: 719 of 719, no stop. Its 1592 KB block with the hidden alt-ref at 110.2 s and a
    1460 KB key frame at 114.1 s went to TEE VP9 in 4K; the least lead in their 5 s windows 194 and 143 ms (copy ahead,
    270 ms otherwise).
  - The forest at 1:00 in 4K: 900 of 900 (key frames up to 1247 KB, inter blocks up to 1192 KB), the decoder 34.9
    frames a second while busy, its waits for the pools as with 0.4.4. Elden Ring 1440p60 at 17:01: 1800 of 1800.
  - Free memory 16 MB, 5 MB after the forest in 4K that came after the 1440p runs - as in Test 14 in that order -, then
    the same.

**V3.1.1 Test 15 VP9** (2026-11-27): 1440p's 2 MB key frames only with copy ahead.
- Test 14 played nNBsYTzPxbc (1440p60) through its 998 KB key frame at 100.3 s in 1440p, but 0.4.5's wait for the empty
  pool left the picture 53 ms behind the clock: 4 of 1200 late and not ready in time. At 60 frames a second there is no
  copy ahead and about 30 ms of lead. 1440p's 2 MB now only with copy ahead (up to 40 frames a second, about 220 ms of
  lead); without it 600 KB as before - below 0.4.5's 699 KB, where nothing waits.
- Every key frame above 600 KB that goes to TEE VP9 gets a log line with its size, its time and the limit.
- The packaging stops on an empty .pkg: pkg_custom crashed (exit 139) on an EBOOT.BIN of exactly 1466304 bytes and left
  a 0-byte package the script took for one (Test 14's content padded to that size crashed it too). A longer log line gave
  Test 15 another size.
- On TEE's console (202-c97f2ba, 20 - 30 s each): DJbxiP6hDMs, nNBsYTzPxbc and LHGughAkidk in 1440p60 go 1080p at their
  key frames above 600 KB again (644, 1563, 911 and 664 KB), none late and none not ready in time, as in Test 13; the
  forest at 1:00 in 1440p30 keeps its 710 KB key frame at 66.7 s in 1440p (it waits for the empty pool): 900 of 900, the
  least lead in its 5 s window 213 ms; Elden Ring 1440p60 at 17:01 and the first Norway film in 4K as before.
- A long run with the lower stream (13:20 - 13:31): the forest in 4K for 5 minutes 9009 of 9009 (key frames up to 1250 KB
  in 4K, one of 2785 KB at 233.3 s in 1440p), Elden Ring 1440p60 for 3 minutes 10812 of 10812, the first Norway film for
  2 minutes 3603 of 3603; memory and VRAM the same after each.
- 4K24 from the VP9 project's candidates, a minute each with the lower stream: Gemini Man's chase (24 fps version), The
  Odyssey's IMAX trailer and DREAMER (16 Mbit/s, a 1472 KB key frame in 4K) none late and none not ready in time. The
  Blackmagic Production Camera's film grain (C3VFHgxrkTU, 3840x1634, 23.976) stopped TEE VP9 in 4K on an inter frame at
  about 1:54 ("its records do not fit" - the whole pool is for key frames only): about 1 s of still picture with the sound
  running on, then 1440p, 4K again at 2:06. For the VP9 project.

**V3.1.1 Test 14 VP9** (2026-11-27): TEE VP9 0.4.5, and 1440p key frames up to 2 MB.
- From TEE's codecs repository (tag vp9-0.4.5), unchanged: a key frame above 699 KB up to 2560 x 1472 gets its entropy
  SPE's whole pool (13.5 MB instead of 4.5) and waits for the frames before it. 4K and the pixel SPU as 0.4.4.
- 1440p's key-frame limit 2048000 bytes (was 600 KB) with the decoder's own pools, with and without the RSX part (the VP9
  project's sum: at most 9 bytes of records a byte, at most 3/4 on one SPE, a block at most half the input).
- On TEE's console (199-5c8b6b6, against Test 13 on the same list at the same hour): DJbxiP6hDMs (644 KB at 60.0 s) and
  LHGughAkidk (911 and 664 KB) stay 1440p60 with none late; nNBsYTzPxbc stays 1440p60 through 1563 KB at 94.3 s and 998 KB
  at 100.3 s, but 4 of 1200 late and not ready in time at the second (Test 15 takes it back). Test 13 went 1080p at each,
  12 - 21 s, with none late.

**V3.1.1 Test 13 VP9** (2026-11-27): TEE VP9 0.4.4, and 4K key frames up to 1.5 MB.
- From TEE's codecs repository (tag vp9-0.4.4), unchanged: a 4K key frame above 776 KB gets its entropy SPE's whole
  pool of records (10 MB instead of 5) and waits for the frames before it; smaller ones run as in 0.4.3. The pixel SPU
  takes another 2 - 3 % less time. Interface, numbers, log lines and memory as 0.4.3.
- 4K's key-frame limit by the setup TEE VP9 opened with, from the VP9 project's sum (at most 9 bytes of records a
  byte, at most 3/4 of them on one SPE, a block at most half the input): 1536000 bytes with the decoder's own pools on
  the SPEs alone (was 1200 KB), 1200 KB with the RSX part, 900 KB with pools the app sets itself (vp9-4k-buffers=9 and
  the RSX part's first setup, where 1200 KB were not safe). 1440p keeps 600 KB.
- The 5 s window line also gives the least a picture stood ahead of the clock as it came.
- On TEE's console (196-350e669, 30 s each, against Test 12 on the same list at the same hour): none late and none not
  ready in time anywhere. The first Norway film 35.6 frames a second while busy (35.2), the pixel SPEs 76.9 ms a frame
  (79.2); the forest at 1:00 35.0 (34.7), 71.2 ms (73.6). With the lower stream the forest's 1247 KB key frame at 66.7 s
  stays 4K now (Test 12: 1440p from there to 93.3 s), 34.9 frames a second; the least lead in its 5 s window 121 ms,
  94 - 213 ms in all 4K30 windows. Elden Ring 1440p60 from 17:01 3606 of 3606, 98.3 frames a second while busy (97.2).

**V3.1.1 Test 12 VP9** (2026-11-27): 4K goes down to 1440p above 28 Mbit/s in the next 10 s and back up below 23 (was
18 / 15), with copy ahead on the SPEs alone (TEE: raise the threshold, build it in).
- With copy ahead and TEE VP9 0.4.3 the forest at 1:00 (23.9 Mbit/s ahead) and at 1:00:00 played 4K30 without a late
  or missing picture (Test 10), yet with the lower stream it went 1440p at once. 28 keeps 15 % beside the forest; the
  fireworks (44.6 Mbit/s ahead) still start in 1440p. With TEE VP9's RSX part (vp9-rsx=on: no copy there) or without
  copy ahead 4K keeps 18 / 15.
- On TEE's console (193-ca30257, with the lower stream, 30 s each): none late and none not ready in time anywhere. The
  Norway films and London in 4K as before; the fireworks start in 1440p and go 4K at 74.7 s, where the next 10 s are
  light; the forest plays 4K now and goes 1440p only for a key frame larger than 4K's limit (1247 KB, the limit
  1200 KB, at 66.7 s - back at 93.3 s) and for a section of 28.2 Mbit/s (166.7 s; 3603 of 3603 pictures in 2 minutes).

**V3.1.1 Test 11 VP9** (2026-11-27): the options menu's hint row freed when the player closes; otherwise Test 10.
- Since V1.1 every video left the captions of the options menu's hint row ("Select", "Back", "Move") in VRAM:
  initPlay makes them anew for each one, and termPlay never freed them - about 34 KB a video on TEE's console, in every
  bench since Test 5. On TEE's console (191-081554f) VRAM in use stays at 34798 KB after each of five videos in a row.
- Copy ahead over a longer time (Test 10, 189-5c41ddb, as users play): London in 4K for 10 minutes 17982 of 17982
  pictures, the second Norway film for 5 minutes 8991 of 8991, no flip missed, 47 copy checks as the picture, the
  picture 5 - 9 ms ahead of the sound throughout. A 4K60 video asked for 2160p plays its 1440p60 (1800 of 1800).

**V3.1.1 Test 10 VP9** (2026-11-27): TEE VP9 0.4.3, with copy ahead.
- From TEE's codecs repository (tag vp9-0.4.3), unchanged: the pixel SPU predicts per case, ends its rows without
  loops, transposes only the filter blocks it reads and does DC blocks without branches - 4 - 5 % less pixel time a
  frame in the VP9 project's test app, every picture bit-exact with and without the RSX part. Interface, numbers, log
  lines and memory as 0.4.2.
- On TEE's console (189-5c41ddb, 30 s each): the first Norway film and the forest at 1:00 in 4K without the lower
  stream none late and none not ready in time, 35.2 and 34.7 frames a second while busy (0.4.2: 34.4 and 34.3 - 34.4),
  the pixel SPEs 79.1 and 73.7 ms a frame (84.4 and 79.0); the Norway film with the lower stream in 4K none; the forest
  with it goes 1440p at once (23.9 Mbit/s ahead, 4K's T_down 18) and plays none there; the forest at 1:00:00 none;
  Elden Ring 1440p60 from 17:01 3606 of 3606, 97.1 frames a second while busy (92.5). The newest picture 210 - 224 ms
  ahead of the clock at 4K30.
- 24 fps with copy ahead: Blender's CHARGE in 4K (3840x1608) 720 of 720 with and without the lower stream, the copies
  as the picture.

**V3.1.1 Test 9 Ahead** (2026-11-27): a 30 fps VP9 picture copied ahead - at the first present after it came, not
when it is due -, so its decoder buffer goes back before it is shown. 4K30 on TEE's console without a missing picture.
- With the copy (Test 7) the player still held 2.9 of 4K's 8 picture buffers on average: the ring's ready pictures
  waited in theirs until they were due. TEE VP9 waited for a free buffer 83 % of the time and its newest picture stood
  55 ms ahead of the clock, too little for the expensive frames of a group of pictures (key frames, alt-refs): at the
  first Norway film and the forest at 1:00 2 pictures came late and 13 - 18 were not ready in time of 900 (Test 8), in
  bursts every 5 - 10 s.
- Now every 30 fps picture is copied at the first present after it came into one of six surfaces (8 MB of VRAM each,
  47 MB of the 220 MB free while a 4K video plays) and its buffer goes back after that frame's flip, about 25 ms after
  it came; when the picture is due, its surface is drawn. The ring counts only the slots that still hold a buffer
  against its limit (3 at 4K) and holds up to 8 pictures: the newest one stands 220 - 224 ms ahead of the clock now.
- `vp9-display=ahead|copy|direct` in settings.txt (not in the file; ahead by default now), `display=` in the bench.
  The bench's new `seek=N` steps 20 s ahead N seconds into the warmup, as the viewer's right does.
- Every present that draws a copy checks that its surface holds the picture the player shows: none held another one
  (2100 presents a run). The copy check of Test 7 on TEE's console: 30 of 30, the largest difference 1 of 255.
- On TEE's console (186-f27679a, without the lower stream, 30 s each, ahead and copy in turn): the first Norway film
  0 late and 0 not ready in time of 900 twice ahead, 2 and 17 - 18 with the copy; the forest at 1:00 0 and 0 twice,
  against 1 - 2 and 13; the forest at 1:00:00 and London with a seek in the warmup none. As users play: the Norway
  film in 4K none, Elden Ring 1440p60 from 17:01 3606 of 3606 (60 fps: not copied). The decoder is not faster
  (34.3 - 34.5 frames a second while busy either way) - it has the lead for the bursts now.

**V3.1.1 Test 8 VP9** (2026-11-27): TEE VP9 0.4.2.
- From TEE's codecs repository (tag vp9-0.4.2), unchanged: the seam between a frame's halves planned by their work, and
  faster intra prediction for key frames and alt-refs. In the VP9 project's test app with TEE Vanced's set-ups Elden Ring
  1440p60 71.9 -> 73.3 and the forest 4K 38.0 -> 40.7 pictures a second, every picture bit-exact.
- On TEE's console (183-6265a9c, with the copy, without the lower stream, 30 s each): the first Norway film 2 late and
  16 - 18 not ready in time of 900 (0.4.1: 4 - 5 and 29 - 33), the forest at 1:00 2 and 13 (5 - 6 and 22 - 25), the VP9
  project's forest at 1:00:00 and London none. The pixel SPEs wait for the other half of a frame 4.4 instead of 8.5 ms a
  frame at the forest. As users play: the Norway film in 4K 2 / 18, Elden Ring from 17:01 3606 of 3606, London none.

**V3.1.1 Test 7 Copy** (2026-11-27): a 30 fps VP9 picture drawn once into a surface of its own, its decoder buffer back
a vblank sooner (the VP9 project's M4.2) - and no spinner right after a 4K start.
- At 4K30 on a 60 Hz screen each picture was drawn from the decoder's buffer at two presents and went back after the
  second one's flip. With the one leaving the screen and the next one ready the player held all three of 4K's slots,
  and TEE VP9 (8 buffers, 3 - 4 of them references) waited for a free one 80 % of the time while the picture stood at
  the clock.
- Now the first present draws the picture from its planes as before and copies it into one of two surfaces the size of
  the picture on screen (8 MB of VRAM each); the presents after it draw the surface, and the decoder has the buffer back
  once that frame has flipped. 60 fps pictures are not copied (they go back after their one frame anyway), nor with TEE
  VP9's RSX part. `vp9-display=copy|direct` in settings.txt (not in the file; copy by default), `display=` in the bench.
- The first three copies of every video and every 600th are checked: nine points of the surface against the picture,
  converted as the shader does. On TEE's console 16 of 16 checks matched, the largest difference 1 of 255.
- On TEE's console (173-81b0668, without the lower stream, 30 s each, with and without the copy in turn): the first Norway
  film 4 - 5 pictures late and 29 - 32 not ready in time with the copy, 9 - 10 and 45 - 47 without; the forest 5 and
  23 - 26 against 8 - 10 and 42 - 43; London none either way; 1440p60 unchanged (nothing copied there).
- A VP9 pre-roll waits until a second of the stream is fed ahead of its first picture (at most 2 s): every 4K start in
  Tests 5 - 7 paused for bytes right after its first picture, a second of spinner. Six starts on TEE's console
  (174-9372d29): none did.
- An H.264 start paused for 50 - 400 ms right after its first picture (its ring just begun, no reader waiting): for a
  second after the first picture a dry stream alone pauses nothing now. R3's Net line shows what the VP9 decoder has in
  hand ahead of the clock ("(full)" when its input is), not the http ring the feeder keeps nearly empty.
- Measured and left as they were (switches for the bench, not in settings.txt): 9 picture buffers at 4K in about the same
  memory (pools of records 6 / 12 MB, 6 MB of input - the VP9 project's proposal; `buffers=9`) lost as many pictures as
  8 at the first Norway film (6 - 7 late, 30 - 31 not ready in time); VP9's decode thread and feeder at priority 1000 or
  900 (`threads=high|top`) changed nothing either. H.264 checked beside it: 1080p60 and 720p60 on the TEE Decoder 1200 of
  1200 shown. When the console's download fell to 3 - 12 Mbit/s for three minutes (01:00, nobody's doing) VP9 paused for
  2 - 10 s and played on without a seek.
- The VP9 project's own 4K test passages in the player, with the copy: the forest from 1:00:00 (24 Mbit/s) 0 late and 1
  not ready in time (6 without the copy), London from 20:00 none - as in its test app. The pictures the first Norway film
  and the forest at 1:00 still miss are their content's: motion that reads rows still being decoded (4 - 7 ms a frame of
  waiting for references against 2), which only more speed in the decoder helps.

**V3.1.1 Test 6 VP9** (2026-11-26): the VP9 thresholds raised for TEE VP9 0.4.1 (TEE's decision).
- 1440p goes down to 1080p above 36 Mbit/s in the next 10 s and back up below 30 (was 15 / 12); with the RSX part the
  same (was 30 / 25 - below the SPEs' own now). 4K goes down to 1440p above 18 and back up below 15 (was 16 / 13): the
  VP9 project's values before M4.2, and the console downloads 20 - 30 Mbit/s.
- On TEE's console (171-e4ab31f, with the lower stream as users play): LXb3EKWsInQ's busy scene stays in 1440p60 now,
  60.0 pictures a second; the Elden Ring DLC goes 1080p only for 17:06 - 17:31 ("40.2 Mbit/s ahead") and is back in
  1440p after it, 3600 of 3600 shown; London and both Norway films play in 4K - London and the second 30.0 with none
  late, the first 29.7 (about 40 of 900 pictures not ready in time, until M4.2); the forest (21.5 Mbit/s ahead) and the
  fireworks (44.6) go 1440p and play there at 30.0.

**V3.1.1 Test 5 VP9** (2026-11-26): TEE VP9 0.4.1, and the player measures where the decoder's time goes.
- TEE VP9 0.4.1 in place of 0.3.2, from TEE's codecs repository (tag vp9-0.4.1), unchanged. Much faster on the SPEs
  alone: in the VP9 project's test app on the console Elden Ring 1440p60 at 38 Mbit/s 71.9 pictures a second with
  TEE Vanced's set-up (0.3.2: 52.2), 4K30 the forest 38.0 (25.5), London 49.9 (33.8). Same interface. `vp9-rsx=off`
  stays the default: on the SPEs alone 0.4.1 is about as fast as with the RSX.
- 0.4 refuses one entropy SPE above 2560 x 1472: `vp9-spes=5` plays 4K on 2 + 4 SPEs.
- For the VP9 project's M4.2 / M4.8: every 5 s a log line with where the decoder's time went (no free picture buffer,
  no input, no job, busy ...), the pictures the player held, the feeder's time and the media's rate; the bench's
  result line has the same for its run.
- Fixed from Test 4 Net: VP9's network pause went by the http ring, which the feeder empties into the decoder's
  10 - 20 MB of input as the bytes come, and a pause of 1.5 s or more ended with a seek - meant for the TEE Decoder,
  but its check is true for VP9 too - that threw that input away. RPCS3 paused every 4K start for good; on TEE's
  console the 4K forest and the fireworks stood still for 90 s. VP9 now pauses when the decoder has less than 0.25 s
  in hand ahead of the clock, plays on with 3 s of it or with its input full, and never seeks for it.
- On TEE's console (168-d49e294, the fix 169-35b7af4; the SPEs alone, without the lower stream, so the stream asked for
  stays): Elden Ring at 17:11 60.0 pictures a second and none late, its busiest 5 s at 36 Mbit/s; LXb3EKWsInQ from 0
  and nNBsYTzPxbc at 1:00 60.0. 4K: London (17.6 Mbit/s) and the second Norway film 30.0; the first Norway film (17.9)
  and the forest (21.4) 29.7 - about 40 of 900 pictures not ready in time, the decoder waiting for a free picture
  buffer 80 % of the time with the picture just at the clock (the player holds 2.9 of its 3: the case for M4.2); the
  fireworks finale 12.7, its densest seconds above the 20 - 30 Mbit/s the console downloads. With the lower stream
  today's thresholds still take Elden Ring to 1080p and London and the Norway films to 1440p, although they hold:
  they are unchanged until TEE says (M4.8).

**V3.1.1 Test 4 Net** (2026-11-22): a slow connection pauses with a spinner, and Auto steps down for it.
- TEE on WLAN: 700 - 800 KB/s came in (377 at times) for a 1080p60 stream that needs more. The player went on - the
  sound played, the picture showed 8 - 40 of its 60 pictures a second - so it looked like the app's fault, not the
  connection's, and Auto never left 1080p: it went by the decoder, never by the network. TEE stepped down by hand.
- Each H.264 stream may take a ring of up to 16 MB now, sized to 20 s of its media where googlevideo's url gives the
  rate (clen= / dur=): 18 s of 1080p60 ahead of the picture instead of 2.7. VP9 and 4K keep 4 MB, as their memory needs.
  The streams also measure how fast their bytes come while they receive, and say how much is in ahead and whether a
  reader waits (http.h getHttpStreamHealth).
- A reader that waits 0.35 s for bytes, or a stream with less than 0.25 s of media left (on a line slower than the
  media the reader waits only 30 - 90 ms for each access unit, and the picture stuttered on), pauses picture and
  sound together, with a spinner on the picture, until 3 s
  (or what the buffer holds when full) are in again; X meanwhile decides pause or play for afterwards.
- With Auto: a stall of 1.5 s, a second stall within a minute, or a download below 95 % of the media's rate for 8 s
  with less than 6 s in steps down one quality at the position, with "Slow connection: 720p" on screen. The step
  holds for the session - the next video starts there - until the download is 1.6 times the next quality up's rate
  for 30 s without a stall; then it steps up again. Auto picked again in the menu starts from the top. A quality
  picked by hand stays: only the pause applies. Live streams (segments) are not affected.
- R3's panel has a Net line: what is in ahead, the download against the media's rate, Auto's cap.
- The TEE Decoder needs its input faster than it plays: on a line below the media's rate it never began - "no SPE
  answered for 2000 ms (0 pictures done)", flushed, again, "Loading..." for good (RPCS3 at 3.5 Mbit/s for 4.8; TEE's
  console did the same on WLAN). With Auto a player without its first picture after 8 s whose download is slower
  than the media (or after 16 s whatever the speed) steps down too, keeping the saved position.
- A pause of 1.5 s or more ends with a seek to where it stood. Pausing longer than 2 s made the TEE Decoder say "no
  SPE answered" (its pictures not taken meanwhile); it went on from the next key frame, ahead of the sound, the
  player waited and took none of its pictures, and it stopped again - one picture for good, also on TEE's console
  ("0 pictures shown of 30 due ... 7 of 8 ready"). The seek lands on the key frame before: a few seconds play again.
- `net-throttle=<kbps>[,<seconds>[,<after>]]` in settings.txt (not in the file): a slow line to test with, every
  stream's bytes together, for that long from that time on.
- Checked in RPCS3 (162-edfad8a): 1080p60 at 3.5 Mbit/s - no first picture, 720p60 after 8.4 s, 60 pictures a second;
  the line fast again, 1080p60 after 115 s (11.6 Mbit/s measured), 60 a second. 1.5 Mbit/s in the middle with Auto:
  1080p60 played on from its 20 s buffer, 720p60 when it ran dry, 480p30 15 s later, "Slow connection: 720p" shown
  with the new picture. 1.5 Mbit/s with quality=1080: the spinner for 9 s, then on from 3 s back at 60 a second, no
  decoder stop. The H.264 ring took 14 MB for 1080p60 (34 MB of user memory free with the TEE Decoder open).
  Not on a console yet.

**V3.1.1 Test 3 Feed** (2026-11-22): New videos - the newest videos of the channels you follow, together.
- Asked for on GitHub: "a screen that shows new videos from the channels I subscribe to right away". Subscriptions
  has two chips after its title now, Channels (the tiles as before) and New videos; L1/R1 goes Subscriptions ->
  New videos -> Continue watching. The star in the rail, and the next start, open the one of the two you were on
  last (`subscriptions-view=channels|videos` in settings.txt). The account page's "Newest uploads first" leads there.
- Signed out it is made from every followed channel's page - one request a channel, as the tiles ask for - the
  videos ordered by YouTube's own word for their age ("3 hours ago"), live streams and premieres first, the newest
  500 kept. YouTube's ages are coarse ("2 days ago"), so videos of the same age stand channel by channel. Signed in
  it is the account's subscription feed, which YouTube orders itself.
- Not cached, as Live is not: what is new changes, and a cache slot is about 170 KB that 4K playback cannot spare.
  Back on it after 15 minutes, or after a channel was followed or left, it is fetched again.
- The list view's rows said "2 days ago" and "52K watching" in English in every language; now in the language in
  use, as the details beside them already did.

## v3.1.0 4K30 beta — 2026-11-22

Released as a beta. The 4K30 playback and the faster fallbacks were played on TEE's console through the V3.1.0 test
builds (Test 12 the last of them); the languages, the Arabic text and the 4K30 page were checked in RPCS3 only - this
package had not been installed on a console when it was tagged. It also brings the V3.0.4 test builds' changes below
(V3.0.4 was never released on its own).

- **22 languages.** The first start asks for the language (English is where the cursor starts), with each country's
  flag and each language's own name; Settings > Language changes it later, and every page is made anew in it at once.
  English, German, Spanish, French, Italian, Portuguese (Brazil), Polish, Turkish, Dutch, Swedish, Czech, Romanian,
  Hungarian, Greek, Russian, Ukrainian, Vietnamese, Indonesian, Japanese, Korean, Simplified Chinese and Arabic. The
  Spanish follows the wording of JuAnKLiMoN's Spanish translation (GitHub PR #8). Japanese, Korean and Chinese are drawn
  in the console's own font; a language the console's font set has no characters for is left out of the list.
  YouTube's own words in the meta lines ("1.2M views", "3 weeks ago", "52K watching") are put into the language too, in
  the plural form it takes for the number (Russian three forms, Arabic six).
- **Arabic right to left, the layout as it is.** The letters are joined (Arabic Presentation Forms, lam-alef) and each
  line runs right to left; wrapped text breaks in reading order, a cut line loses its end and shows "..." where it
  ends. Menus, rail and alignment stay left to right. Arabic and Hebrew video titles, blank until now, are shown the
  same way (DejaVu Sans Bold, cut down to 88 KB).
- The languages are kept deflated in the app (81 KB for all of them) and only the one in use is unpacked: 4K playing
  left the console about 3 MB to spare before them, and this build loads 258 KB more than Test 12 (not measured at 4K
  on a console yet).
- **4K30, a beta**: a page after the language asks for experiences with it (linktr.ee/theersysending) - it will very
  likely fall back to 1440p30 often. Faster fallback from 4K and from 1440p60 in busy scenes, and a start too heavy for
  1440p60 begins in 1080p60 (the V3.1.0 test builds).

## v3.0.4 — not released on its own: its test builds are part of v3.1.0

### The test builds

**V3.0.4 Test 3 Hybrid** (2026-11-15): the change to 1080p for a key frame too big for 1440p comes at that key frame,
also where it starts a cluster without a cue.
- On TEE's console Test 2 still froze once on LHGughAkidk: 4.8 s of still picture from 17.2 s, after it had gone back
  up to 1440p at 16.5 s - and again after a seek back, the picture standing still. The 1440p key frame there
  (681 KB) starts a cluster the cues do not name: YouTube cues one cluster every ~5.5 s but starts one, each on a key
  frame, every 0.03 - 7 s (LHGughAkidk in 1440p: 93 clusters, 61 of them cued). Test 2 looked for the 1080p key frame
  among the cues only, found the next one at 22 s and dropped 1440p up to it. Now the headers of the 1080p clusters
  after the cue are read, a few bytes each, up to the key frame's time, and the change goes there at once. Measured
  over every cluster: each 1440p key frame above 500 KB of LHGughAkidk (9, four of them without a cue), LXb3EKWsInQ
  (none) and the first 25 minutes of the Elden Ring DLC (9) has a 1080p key frame at the same time. Checked in RPCS3
  from 17 s: 1080p at 17.200 s, TEE VP9 changed over after the 1440p frames up to it, no hold (61 fps on R3's panel),
  1350p again at 27.5 s.
- Should TEE VP9 stop in 1440p all the same, it goes on in 1080p from the first 1080p key frame after the last
  picture, cued or not (Test 2: the next cue, up to 5.5 s of black), and the sound runs on from the stop. Checked in
  RPCS3 with the limit out of the way: a stop on the 1055 KB key frame at 121 s, the first 1080p picture of the new
  decoder 0.12 s later, the sound never waited; a stop at 55 s (748 KB) went on from 55 s.
- Also seen there with the limit out of the way: TEE VP9 took the 681 KB key frame in 1440p without a stop. The line
  lies between 681 and 748 KB; the limit stays at 600 KB.

**V3.0.4 Test 2 Hybrid** (2026-11-14): a key frame too big for TEE VP9 in 1440p goes in 1080p before it is fed - no
new player, no word on screen.
- Test 1's answer to the stops on LHGughAkidk was hard: a new player in 1080p60 H.264, "Loading", the sound stopping,
  and 1080p for the rest of the video, though 1350p plays the rest of it well; its word on screen was too short to
  read anyway. The change is to be as smooth as the others already were (TEE's wish). The log on TEE's console
  named the cause: every stop came on a key frame whose records - the entropy stage's output, about 7 times the
  block - outgrew TEE VP9's 5 MB buffer: 933 KB at 5.5 s (records 6.8 MB), 748 KB at 55 s (5.3 MB). The feeder now
  looks at every 1440p key frame before it feeds it. One above 600 KB goes in 1080p from the 1080p key frame at the
  same time, the way a change for the bitrate does - no picture lost, the sound untouched - and the rule takes it back
  to 1440p once the next 10 s are light (straight back to 1080p if the key frame there is too big as well). For
  scale: LXb3EKWsInQ's largest key frames are 499 KB, the Elden Ring DLC's (tqE50cUXGCs) 748, 662 and 640 KB.
  Checked in RPCS3: 1080p at 5.5 s and 55 s, 1350p again at 27.5 s and 66 s, no stop; the 1080p key frames at
  those times (652 and 476 KB) went through.
- Should TEE VP9 stop in 1440p all the same, the player opens it anew by itself and goes on in 1080p from the next
  key frame, the sound running on; the limit goes below the key frame it stopped on for the rest of the run. Checked
  in RPCS3 with the limit out of the way: stops at 5.5 s and 55 s, TEE VP9 open again 50 ms after each, the first
  1080p picture 0.5 - 0.6 s after the stop (the screen black meanwhile), the picture caught up within a second, the
  sound never waited; 1350p again 11 s later.
- Only where the player cannot go on by itself (a stop in 1080p, a 1440p stream without the 1080p one beside it, a
  fourth stop) is it built anew in 1080p60 H.264 as in Test 1 - now without a word on screen. The frame rate stays
  the video's, as before: 1440p60 changes to 1080p60, 1440p30 to 1080p30, 1440p24 to 1080p24.
- R3's panel names the stream of the picture on screen. It named the feeder's, which reads seconds ahead: "itag 308"
  while 1080p still played.

**V3.0.4 Test 1 Smooth** (2026-11-14): 1440p gives way without a stutter, a stopped VP9 decoder goes on in 1080p60,
and Square says what it did.
- A 1440p60 nature video at 13 Mbit/s (LXb3EKWsInQ, from 0:20) took the TEE VP9 decoder below 60 pictures a second:
  the sound waited for the picture four times in ten seconds - the stutter TEE heard - and 1080p came 10 s after it
  began. Falling behind is now seen by the pictures dropped as well (8 a second, two seconds in a row; not in the
  first 6 s after a change of stream or a seek), seconds before the sound would have to wait. From the moment 1080p
  is asked for until the picture has caught up in it, the sound runs on: it waits only for a picture 1.5 s behind,
  and the picture drops what it is late for. The thresholds stay where they were (15 / 12 Mbit/s): TEE VP9 plays 15
  to 18 Mbit/s in most videos.
- A 2560x1350 video (LHGughAkidk) stopped TEE VP9 at the same frames every time ("its records do not go into
  superblock-row order"): the picture stood still to the end while the sound ran on, the decoder was fed thousands
  of blocks it refused, and nothing changed to 1080p - a stopped decoder takes no flush. The player now reports the
  failure, feeds no more blocks, and the app builds it anew at the picture's position in the best quality that is
  not VP9 - 1080p60 on the TEE Decoder - with a word on screen; the quality saved for the next videos stays.
  Checked in RPCS3: the stop came at 0:54, 1080p60 played on from the key frame before it at 60 pictures a second.
- Square on Home, a channel's page or the search results says what it did - "Added to Watch Later", "Removed from
  Watch Later" - bottom left, for 2.5 s, in 34 px on a plate with an accent edge, big enough to be seen (TEE).
  Checked in RPCS3.

## v3.0.3 — 2026-11-14

Installed and used on real consoles before the tag: the translated subtitles (V3.0.3 Test 2) by the user who asked
for them, in Czech, and V3.0.3 Test 5 Decoder by TEE; the release package is Test 5 with its version string and the
welcome page's list changed.

### In short

- **Subtitles in your language** (GitHub issue #4): a video without subtitles in your region's language (Settings >
  Region, or `subtitle-language=` in settings.txt) gets them translated. YouTube refuses its own translations to
  this player, so the player translates the video's own track with Google Translate - sentence by sentence, the
  part the video is at first.
- **Every subtitle track the PS3's fonts can show is offered** - yours first, then the original's. On a video with
  two dozen languages most of them used to be missing; the transcripts of AI dubs are left out.
- **A subtitle style of your own** (asked for on PSX-Place): START > Subtitle style - the text color, the background's
  color and opacity, a shadow or an outline, the size from 75 to 200%. A subtitle of two lines is centred.
- **No lag after a decoder stall**: when the TEE Decoder stalled twice within 30 s - on a slow connection, the input
  dry - the player handed the video to Sony's cellVdec, which lags at 1080p60. The TEE Decoder now starts again from
  the next keyframe.

### The test builds

**V3.0.3 Test 5 Decoder** (2026-11-14): the TEE Decoder stays on - no more cellVdec in the middle of a video.
- When the TEE Decoder stopped twice within 30 s ("no SPE answered for 2000 ms"), the player handed the stream to
  Sony's cellVdec for the rest of the video - which plays 1080p60 at about 35 fps, so the video froze, then lagged
  to its end. On TEE's console it happened with subtitles on, each time the connection had slowed to 260 KB/s or
  less (once to 20 KB/s) - reported as lag by two viewers. Now the TEE Decoder is flushed and goes on from the next
  keyframe however often it stops, and when its flush fails a new TEE Decoder takes over; cellVdec only plays what
  the TEE Decoder cannot open at all (portrait videos and Shorts, whose coded width is no multiple of 128; too
  little memory) and `video-decoder=sony`. Played in RPCS3: 1080p60 at 60 fps on the TEE Decoder, subtitles on.

**V3.0.3 Test 4 Style** (2026-11-14): a subtitle of two lines has them centred under each other.
- A wrapped subtitle had its second line at the left edge of the first (a label lays wrapped lines out
  left-aligned) - without a plate, in the new style, it hung there on its own. The cue is now rendered with its
  lines centred (the renderer's renderFontAligned; '{' and '[' in a cue are doubled, its escapes, so they stay plain
  text). Checked in RPCS3 at 150% without a plate.

**V3.0.3 Test 3 Style** (2026-11-14): a subtitle style of your own (asked for on PSX-Place).
- START > Subtitle style, a fourth row in the player's options: the text colour (white, yellow, green, cyan, blue,
  magenta, red, black), the background's colour (the same eight) and opacity (0 - 100%), an edge round the letters
  (none, shadow, outline) and the size (75 - 200%), with a sample in the style set above the rows. LEFT/RIGHT (or X)
  change a row; O goes back and saves - into settings.txt as `subtitle-color=`, `subtitle-background=`,
  `subtitle-opacity=`, `subtitle-edge=` and `subtitle-size=`.
- The default is the look subtitles had: white on black at 80% (the plate was a near-black blue at 86%).
- The font renderer has no outline of its own: a subtitle is now rasterised white and drawn tinted - in its colour,
  and in black (white under black text) offset beneath it, down and right for the shadow, all round for the outline.
  Checked in RPCS3: the page, the sample at every size, the cue on the video in yellow with an outline at 150%.

**V3.0.3 Test 2 Subtitles** (2026-11-13): every subtitle track in a language the fonts draw can be offered.
- YouTube lists a video's subtitle tracks by name, and the player kept the first eight before it dropped the
  languages its fonts do not draw. On a video with two dozen languages Arabic, Bangla and two Chinese took half the
  places: Polish, Russian, Spanish, Portuguese, Turkish, Italian and more - written by people - were never offered,
  and Test 1 would have translated one with Google where a person's track was there. Now every track is looked at
  first; the eight places go to your subtitle language's tracks first (the region's), then the original's, then
  the rest in YouTube's order, a written track before speech recognition in each. So Triangle shows a track in your
  language first when the video has one, and the translation only when it has none.

**V3.0.3 Test 1 Subtitles** (2026-11-13): subtitles in your language on videos that have none in it (GitHub issue #4).
- YouTube refuses its own translated subtitles to this player: a request for one without a PO token gets Google's
  "Sorry..." page (HTTP 429) from every client that is given subtitles at all - over a home connection as over a
  VPN, in a browser too. That is why they were off in v3.0.0 - v3.0.2, and a Czech viewer saw only English (GitHub
  issue #4, asked again). The video's own track still comes, so the player now translates that one itself, with
  Google Translate, where YouTube's own translations come from.
- A line of speech recognition is a few words cut out of a sentence, and translated line by line it reads as
  nonsense. The lines are joined into sentences first - short ones together, up to two lines on screen - each shown
  over the time its words were spoken. The part the video is at is translated first, then the rest, a few minutes
  of speech a request; a seek goes on from the new place. If Google stops answering, the rest stays in the
  original language and the player says so.
- On by default: `subtitle-language=auto` in settings.txt is the region's language (Settings > Region; Czechia:
  Czech), a code such as cs, pl or de picks one, off turns it off. A settings.txt that V3.0.0 - V3.0.2 wrote, with
  its `off`, is changed to `auto` once; a value set by hand stays.
- An auto-dubbed video has a speech-recognition track for every dub: only the original's is listed now, and the
  translation is made from it, not from a dub's.

## v3.0.2 — 2026-11-13

Installed and used on a real console (PS3HEN) with the BD Remote Control by the user who reported the bug, as
V3.0.2 Test 1 Chapters; the release package is Test 1 with its version string and the welcome page's list changed.

### In short

- **PREV and NEXT go on chapter after chapter** - on the BD Remote Control (GitHub issue #6) and as L1/R1 on the
  controller. On some videos NEXT, on others PREV, kept going back to the start of the chapter it had just gone to,
  until a few seconds had passed.

### The test builds

**V3.0.2 Test 1 Chapters** (119-211e5d9, 2026-11-13): PREV and NEXT go on chapter after chapter.
- The BD Remote Control's NEXT and PREV (GitHub issue #6) - R1 and L1, which they stand for - stuck on some videos:
  NEXT went to the next chapter once and, pressed again, back to the start of that same chapter, until the playhead
  had passed it a few seconds later; on other videos PREV did the same the other way. A chapter jump lands on a
  keyframe near the chapter's start - seconds before it on some videos, seconds after it on others - and the next
  step went by where the picture was: still in the chapter before, or past the 3 s in which PREV goes back a
  chapter rather than restarting it. For 8 s after a jump, while the picture is in that chapter or before it,
  L1/R1 and the HUD's chapter row now go by the chapter's start plus the time since the jump; a scrub, a skip or
  any other seek ends that at once.

## v3.0.1 — 2026-11-13

Installed and used on a real console (TEE's second one) and by the user who reported the bug, as V3.0.1 Test 1
Audio; the release package is Test 1 with its version string and the welcome page's list changed.

### In short

- **Videos with YouTube's AI dubs have their sound again.** Some newer videos played silent in 1080p, with no
  Square to change the track (they had played in v2.0.0), and 1440p played an AI dub instead of the original. Both
  play the original track now.
- **Square lists the audio tracks** - the original first, then the video's other languages and AI dubs - and X plays
  the one picked, from where the video is. It used to step to the next track, one player rebuild each.
- **The BD Remote Control** (GitHub issue #6) is confirmed on a real remote.

### The test builds

**V3.0.1 Test 1 Audio** (115-e0adf59, 2026-11-13): videos with YouTube's AI dubs play their original sound again.
- Some newer videos played silent, with no Square to change the track (reported on GitHub for "Sayaka's Digital
  Attic", e.g. J7DIjj4J5FA, which has 20 AI dubs; v2.0.0 played them). Since v3.0.0 the extractor kept every dub's
  Opus stream (itag 251, VP9's sound) as a format of its own, and two dozen of them filled the 24 format slots
  before the tracks' AAC stream could join them ("no room for the audio stream"). The Opus streams are now filed by
  track like the AAC ones, so formats[] holds only the chosen track's two.
- 1440p played an AI dub instead of the original: it took the first Opus stream YouTube listed - Arabic, on the
  videos tried. It now plays the original track's Opus stream, and Square offers the tracks in 1440p too.
- Square opens a list of the video's audio tracks - the original first, then its other languages and the AI dubs,
  "Playing" beside the one that plays - instead of stepping to the next one: with two dozen dubs that was two dozen
  player rebuilds to get back.
- The BD Remote Control (GitHub issue #6) works on a real remote, says the user who asked for it.

## v3.0.0 — 2026-11-12

Installed and used on TEE's console (EVILNAT 4.92 DEX) through eighteen test builds on 2026-11-11 and 2026-11-12
(V3.0.0 Test 1 to Test 18). The release package is Test 18 with its version string changed. The XMB tile and
background say what this version brings: 1440p 60 FPS SUPPORT · TEE DECODER.

### In short

- **1440p at 60 fps, with sound.** YouTube's 1440p VP9 plays on the TEE VP9 decoder (TEE's own, on all six SPEs),
  its Opus sound on the TEE Opus building block (on the PPU). It is picked in START > Quality; Auto stays on 1080p60
  H.264. In the busiest moments a 1440p60 video drops to YouTube's 1080p60 VP9 stream for a few seconds, at the next
  key frame, and comes back after them; 1440p30 very likely plays through without that.
- **The list view.** DOWN on Home, every search and every channel page: the whole feed from top to bottom, each video
  with the best quality the PS3 plays of it ("1440p60", no codec), its channel's picture, and on the right its
  details - description, quality, subtitles, audio tracks - with Channel and Subscribe right there.
- **Downloads.** R3 downloads 1440p60 VP9 or 1080p60 H.264 into the app's own Downloads page (played from disk), or
  an MP4 into the XMB's Video column; a note when one is in or failed; unfinished ones are offered again at the next
  start.
- **Subscriptions** with every channel you follow and its picture; channel pictures on the cards too.
- **Subtitles** in Czech, Polish, Hungarian, Romanian, Turkish, Greek, Cyrillic and more (GitHub issue #1).
- **Live**: Popular in Germany, Austria and Switzerland is a German live search instead of YouTube's world-wide mix;
  streams "made for kids" play; live streams open again after a 1080p video.
- **Also**: an ice-blue look; what is new, once per version, and the support page with its QR code; the BD Remote
  Control (GitHub issue #6 - not tried with a real remote yet); a note when a newer release is out; certificates
  checked at a server's time when the console's clock is wrong; a held UP or DOWN in the rail walks on; one package
  for PS3HEN, CFW and DEX.
- **Not there yet**: YouTube's automatically translated subtitles (GitHub issue #4) - YouTube refuses them to a
  client that is not signed in (HTTP 429), so they are off by default. The TEE Decoder stalled twice on one 626 x 360
  upload on TEE's console (not in RPCS3); that video then plays on cellVdec, the next one on the TEE Decoder again.

### The test builds

**V3.0.0 Test 1 SPE** (71-0fe8150, 2026-11-11): 1440p on the TEE VP9 building block 0.1.0, the picture on the
SPEs alone (no RSX prediction yet - that will be the RSX test builds). Played in RPCS3, not yet on a console.

- **1440p VP9.** YouTube's 1440p (VP9 in WebM, itag 308 at 60 fps, 271 at 30) plays on TEE's own VP9 decoder on
  all 6 SPEs, scaled to 1080p by the RSX. It is picked in START > Quality ("1440p60 VP9"); Auto stays on H.264,
  and so do downloads. If the decoder does not open, the best H.264 plays instead.
- **No sound at 1440p** in this test: the decoder needs all 6 SPEs and Sony's sound decoder a 7th.
  settings.txt vp9-spes=5 gives the decoder 1 + 4 SPEs and keeps the sound, at 50 - 63 pictures a second.
- **Test 2 SPE** (73-855683e): in Test 1 a busy scene (27 - 37 Mbit/s for half a minute, 10 on average) fell to
  40 pictures a second - the download ran only 2 MB ahead, and the thread that read the network also handed the
  pictures to the screen. Now the VP9 input has a thread of its own, and the decoder holds up to 20 MB of it
  (about 4 s at that rate).
- **Test 3 Blue** (76-105db65): the black-and-orange look is gone - ice blue (#38BDF8) on a deep blue-black,
  dark as before. An older themes.txt is kept as themes.txt.bak and replaced once. The XMB tile and background
  are blue too and say 1440p 60 FPS SUPPORT and TEE DECODER. SponsorBlock's intro is coral now (cyan was too
  close to the new accent).
- **Test 4 Blue**: the buttons are the app's own now, as in TEE's mockups - X, O, square, triangle and the d-pad
  a round chip with a white symbol, L1 ... START / SELECT a key cap with its name (the console's full-colour art
  is gone). Home shows the selected video big above one row of cards: its 1280 x 720 picture (fetched once the
  selection rests) behind its title, channel, duration, a Watched / Watch Later / LIVE chip and how much is left.
- **Test 5 Blue**: a download shows in the rail - the arrow, its place in the batch ("1/10") and a white bar
  that fills green; the open rail says "Downloading 45%" beside it. (Home's old chip bottom right is gone: it
  lay over the cards.) A finished download is handed to the XMB's Video column as before (checked in RPCS3).
- **Test 6 Blue**: R3 asks in which form to download - 1440p60 VP9 or 1080p60 H.264 for the app's own new
  Downloads page (rail entry "Downloads"), or the MP4 for the XMB as before; the last choice is kept. Those two
  are stored as YouTube serves them (video + AAC, no remux) in tee-vanced/downloads with an info.txt; the page
  lists them newest first with resolution, fps, codec, size and date, X plays them from disk (TEE VP9 / TEE
  Decoder), Triangle deletes them. The running download shows on the rail's Downloads entry. A 1440p download
  plays without sound until VP9 has sound.
- **Test 7 Blue**: a download that did not finish - a power cut, a crash, leaving the app, or still waiting in
  the queue - is found at the next start: one question, X starts it (or them) again from the beginning in the
  form asked for, Triangle deletes what it left, O asks again next time. Each download keeps a job.txt from the
  moment it is queued until it is done.
- **Test 8 Blue**: downloads go to the app's gallery unless the XMB is picked for one - the R3 page never keeps
  the XMB as its choice, and picking it shows a warning first (the system takes the file: TEE Vanced does not list
  or play it afterwards). On the Downloads page, Square moves a video into the XMB after the same warning: a
  30 fps or 720p H.264 copy is remuxed as it is, a 1440p or 1080p60 one is fetched again as the XMB's MP4; the
  app's copy goes once the XMB has it.
- **Test 18 Kids** (12 Nov): live streams "made for kids" play. The German Live search brings Peppa Pig Deutsch,
  PAW Patrol Deutschland and other kids' 24/7 streams, and YouTube's player answered the app's VISIONOS client with
  UNPLAYABLE, "This video is not available" - "Its details could not be fetched" in the list, "resolve failed" on X.
  Probed: ANDROID_VR, TV, web and the embedded player refuse them too; IOS plays them, with direct urls whose live
  segments googlevideo serves as it does VISIONOS's. A resolve that VISIONOS calls UNPLAYABLE without streams now asks
  once more as IOS. Checked in RPCS3 with region DE: the three kids' streams in the list resolve (1080p30) and Peppa
  Wutz plays live on the TEE Decoder at 30 pictures a second.
- **Test 17 Live** (12 Nov): live streams open again after a 1080p video. On TEE's console every live stream said
  "couldn't open stream" once a 1080p video had played: the malloc heap keeps what a closed TEE Decoder gave back
  (85 MB) and never returns it, a live stream's segment windows (24 + 2 MB) were taken out of that hole, the next TEE
  Decoder's 32 MB block no longer fitted, the heap grew into the last of the kernel's memory - 33 MB free, then 0 - and
  neither the TEE Decoder's SPEs (0x80010004) nor cellVdec (0x80610180) could start; after that nothing opened until
  the app was restarted. The windows now come from the kernel in whole MB (sys_memory_allocate) and go back to it on
  close; the decoder finds its old hole whole. Checked in RPCS3 in that order - 1080p on the TEE Decoder, then a live
  stream: the decoder opens in the heap's free part and plays at 30 a second. The memory lines in dbg.txt now also say
  what the heap holds and how much of it is in use. Live > Popular in Germany, Austria and Switzerland is a live search
  for "live deutsch" instead of YouTube's shelf, which lists the same world-wide mix (Turkish, Polish, US, Telugu) for
  every region and language: WELT, euronews deutsch, Vatican News Deutsch and German 24/7 channels come first now
  (other regions, not probed, keep the shelf). A channel page is the list view too, with the channel's name and picture
  on every video and only Subscribe in the details (the page is that channel). In the rail a held UP or DOWN walks on
  through the entries (it stops at the first and the last; a fresh press still wraps round).
- **Test 16 Search** (12 Nov): a search's results are the list view too - the rows under the field, the selection's
  details beside them, UP off the first result into the field as before, RIGHT to Channel and Subscribe (a channel page
  keeps its three big rows). The TEE Decoder stays on after one odd video: on TEE's console it stopped twice on a
  626 x 360 upload (coded 640 x 368, "no SPE answered for 2000 ms" after 74 and 19 pictures), and the app had then
  switched it off until the next start - every H.264 video after it played on cellVdec, and 1080p60 was gone from the
  quality menu (1440p, on TEE VP9, was not touched). Two stalls within 30 s or a failed flush now hand only that video
  to cellVdec; the next one opens the TEE Decoder again. A decoder that does not close, or a decode thread that hangs,
  still keeps it off for the run. The same stream plays without a stall in RPCS3 (822 pictures at 30 a second): the
  stall itself is the TEE Decoder session's to look at. A button held while the field, the rail or a notice had the
  pad waits the hold delay on the list (it ran 4 rows on before).
- **Test 15 List** (12 Nov): Home has a list view (TEE's design). DOWN on the cards - on Live too - eases it in: the
  whole feed from top to bottom, each video with its picture, its title and under it the best quality the player plays
  of it ("1440p60", "1080p30", no codec; a stream "LIVE · 1080p30"), then its channel with the channel's picture. On
  the right the selection's details on its own picture: title, channel, views, chips for the quality, the duration or
  LIVE, subtitles, audio tracks and a stream's rewind, what the quality setting plays of it ("Auto plays it at
  1080p60 - choose 1440p ..."), the start of its description, and a bar with the channel's picture and two buttons,
  Channel and Subscribe (RIGHT goes there; Triangle still opens the channel). UP off the first video or O closes it,
  on the video the list was at; X, Square, R3 and L3 do what they do on a card, and the player comes back to the
  list. L1/R1 keep the view (Subscriptions and Downloads show their cards). Each video is resolved once, in the
  background below the UI thread, one at a time, once the selection rests (a quarter of a second): about half a
  second each in RPCS3, the last 64 kept; those resolves leave their format lines out of dbg.txt. The channels'
  pictures now show before the cards' meta line and in the preview too, wherever YouTube's feed carries them
  (search, Live, Trending, channel pages); the last 48 stay decoded. On Home RIGHT off the last card turns to the
  next page and LEFT off the first back; taking a video out of Watch Later, unsubscribing or deleting a download
  keeps the place in the list. The first start of a version shows its changes - "1440p 60 FPS SUPPORT" large, what
  to expect of it - and then once "Support TheErsysEnding:" with the link and its QR code. Checked in RPCS3: the
  list on Trending, Continue watching and Live, subscribe and back, play and back, 100 videos deep and back again
  several times - VRAM levels off at 48 - 49 MB, user memory stays at 194 MB free.
- **Test 14 1080p** (12 Nov): VP9 changes between 1440p and 1080p on its own, so the hardest stretches keep 60
  pictures a second (the VP9 session's task, with TEE VP9 0.2.2). Beside a 1440p stream the player opens YouTube's
  1080p VP9 one (303 beside 308, 248 beside 271 - never offered on its own) and reads the bitrate of every section from
  the 1440p stream's cues: it goes down to 1080p at the cue before a section of the next 10 s that is busier than
  15 Mbit/s, and back up when the next 10 s stay under 12 Mbit/s and the last change is 10 s back. 0.2.2 takes the
  other size at its key frame without a flush; the sound runs on. Should 1440p still fall behind (150 ms for a second,
  or the sound held twice in 6 s), 1080p comes at the next cue and the threshold drops to 90 % of that section's
  bitrate. A seek lands on the stream the rule wants there. Each change is logged with its reason and thresholds, the
  10-second line gives the stream and rsx_frames, and the stats panel says "VP9 (1440p too heavy)". Checked in RPCS3:
  both directions, again and again, at the cue points (all 50 first key frames of 308 and 303 lie at the same times).
- **Test 13 Seek** (12 Nov): picture and sound start together after a seek. A seek while paused started the sound
  under the still picture (the pre-roll released it whatever the pause said), X pressed while a seek's first pictures
  were still coming started it seconds ahead of them, and a hold or release decided just before a seek undid the
  seek's pause of the sound: X then seemed to play the picture without sound while it caught up. The sound is now
  switched under the player's lock where it is decided, a pre-roll leaves a paused video paused, and X during a
  pre-roll leaves the start of the sound to it. Each seek logs where picture and sound stand when it begins.
- **Test 12 Fix** (12 Nov): the 1440p freeze is gone. Test 10 and 11 asked for a 256 KB receive buffer on every
  connection, and on the console each connection then failed after about 256 KB; replaced ten times a second, the
  closed ones used up the console's sockets ("socket() failed"): the Elden Ring video froze at 17:12 with its sound
  running on, and the console's FTP stopped answering. The default buffer is back (RPCS3 never showed it). A VP9
  read failure is now tried again from the picture on screen, and a seek revives a stream that had given up.
  Certificates are checked at a server's time when the console's clock is off (a flat clock battery: the year 2000),
  instead of failing every connection. The BD Remote Control works the app (GitHub issue #6): Enter, Play and Pause
  are X, Return and Stop are O, the arrows and scan keys move and seek, Prev/Next are L1/R1, Subtitle is Triangle,
  Display is R3, the menu keys START. At every start the app looks at its GitHub page and says when a newer release
  is out (Home, and under the version in Settings; `update-check=off` in settings.txt to leave GitHub alone).
  `tools/package-universal.sh` builds the one package for every console.
- **Test 11 Subs** (12 Nov): Czech and the other Central/Eastern European letters show in subtitles (GitHub issue
  #1): a cue is set in Manrope Bold wherever Manrope has its letters - Latin Extended-A, Greek, Cyrillic,
  Vietnamese - and only in FONT_POP otherwise (Japanese); FONT_POP's Latin is Latin-1 and left gaps. Subtitles in
  those languages are offered now. YouTube's auto-translated tracks (issue #4) can be asked for with
  `subtitle-language=` in settings.txt (a code such as cs, or auto for the region's language), off by default:
  YouTube refuses them to an anonymous player at the moment (HTTP 429, without a PO token), and the player says so.
  Subscriptions lists every channel you follow, signed in from the account's own channel list (all of them in one
  request), each tile the channel's picture and name. A word for a few seconds when a download is in, or at which
  percent it failed (asked for on PSX-Place). Downloading a video a second time works (it failed at the end).
- **Test 10 Sync** (12 Nov): picture and sound stay together through the hardest minutes of a 1440p60 stream (the
  Elden Ring DLC video at 17:11, where the picture had fallen up to 0.7 s behind). Every 4 MB of a YouTube stream is
  a new TLS connection, and the reader got nothing during each handshake: the next one is now opened while the
  current one still has 1.5 MB to go, and each connection asks for a 256 KB receive buffer instead of the console's
  few packets. Should the picture still fall 100 ms behind, the sound waits for it. The Downloads page lists the
  downloads on their way at the top, dimmed, with a white bar filling green and the form they come in; Triangle stops
  one. The stats panel says VP9 and Opus where they play (it said H.264 and AAC), and names the TEE Decoder.
- **Test 9 Sound** (12 Nov): 1440p VP9 has sound - YouTube's Opus stream (itag 251) is read from its WebM and
  decoded on the PPU by TEE's Opus building block 0.1.0, beside the TEE VP9 building block 0.2.1 on all 6 SPEs
  (the RSX part of 0.2.1 is not switched on yet). A quality switch takes the sound that goes with the picture
  (Opus for VP9, AAC for H.264), and 1440p downloads keep their Opus sound. Checked in RPCS3: picture and sound
  within 10 ms of each other, seeking with sound.
- **One package for every console.** The EBOOT is signed as an NPDRM SELF (as the HEN package of v2.0.0 was), so
  the same package installs on PS3HEN and on CFW/DEX. On CFW/DEX the data folder then becomes /dev_hdd0/tee-vanced;
  the files of the old one are copied over once.

## v2.0.0 — 2026-11-07

Installed and used on TEE's console (EVILNAT 4.92 DEX) through twelve test
builds on 2026-11-07 (V1.1 Test1 to Test10, V2.0.0 Test11 and Test12). The
XMB tile and background say what this version brings, and where to find TEE:
FULL HD 60 FPS, H.264 SUPPORT · TEE DECODER, linktr.ee/theersysending.

### Added

**TEE's own H.264 decoder.** The TEE Decoder (TEE's, on the SPEs, version
1.3.0) decodes YouTube's 1080p60 at 60 fps, where Sony's `cellVdec` manages
about 35 fps at 1080p. TEE Vanced now uses it for every video it can decode,
and opens 1080p60 (itag 299) for it; before, every 60 fps video played at
720p60. On the console 1080p60, 720p60, 360p and 144p all played on it, with
sound, seeking and switching videos - and live streams in 1080p60.

- It decodes High and Main profile H.264 with CABAC, 8 bit 4:2:0, progressive,
  with a coded width that is a multiple of 128 up to 1920 x 1088 - YouTube's
  1920-, 1280-, 640- and 256-wide streams. The app reads each stream's own SPS
  and PPS before it opens the decoder; everything else, the 480p/240p sizes
  (854 and 426 wide) among it, stays on `cellVdec`. A 1080p60 video that does
  not get the TEE Decoder plays at 720p60 on `cellVdec`, as before.
- It uses 4 SPEs (1 CABAC + 3 pixel), `cellAdec` 1 more for the sound: 5 of 6,
  as with `cellVdec`. `tee-decoder-spes=5` in `settings.txt` gives it a fourth
  pixel SPE (all 6 busy with the sound).
- `video-decoder=sony` in `settings.txt` plays everything on `cellVdec` again.
- If it fails while playing, the app flushes it and goes on from the next
  keyframe; a second failure within 30 s hands the video to `cellVdec` until
  the app is restarted.
- The module is vendored unchanged in `libs/simple-lib-av/src/tee_decoder/`;
  the build stops if it differs from `libs/simple-lib-av/tee_decoder.sha256`.

**Smooth 60 fps on a 59.94 Hz screen (display sync).** A video whose frame
rate is the screen's - 60 fps on the PS3's 59.94 Hz, or 30 fps at two vblanks
a picture - now shows exactly one picture per vblank, and the sound plays
0.1% slower to match (1.7 cents, not audible), steered so picture and sound
stay together. Before, the clock had to drop a picture every 16.7 s, and the
audio clock's 5 ms steps turned that into a few seconds of judder each time.

**Choose the quality.** START shows the controls; with them up it opens
Options: Quality, Chapters and Autoplay. Quality lists Auto and every quality
of the video the player can play - for example 1080p60, 720p60, 360p, 144p.
A pick switches at the same position and stays as the highest quality for the
next videos too (`quality=` in `settings.txt`, e.g. for a slow connection),
until Auto is picked again.

**Live streams: rewind, quality, 1080p60.** A live stream used to play only
from where it was, in 720p60 at most.

- Where the streamer left YouTube's rewind (DVR) on, left/right go 5 s back
  or ahead and L2/R2 a minute, up to 12 hours back, on a timeline of the
  stream's window; R1 goes back to live. The player is rebuilt at the target -
  a second or two of "Loading..." - and starts at the beginning of the segment
  it lies in, up to one segment length (5, 2 or 1 s, by the stream) before it.
- Where the streamer turned it off, there is no rewind, as on YouTube, and a
  press says so. That was 4 of 6 streams in one look on 2026-11-07, mostly news.
- The LIVE badge is red at live; behind it - a rewind, a pause - it turns dark,
  after how far behind ("-1:23").
- START > Quality lists a live stream's qualities too and switches at the
  segment playing, or at live when it was live.
- 1080p60 live (itag 299) plays on the TEE Decoder.
- A live stream that has just ended - which YouTube serves for a while only
  as its live segments, until it has made a video of it - plays as its
  recording: from the start, or from where it was left, with a video's
  timeline and time, left/right and L2/R2 to move through it, and Replay at
  its end. It used to say "couldn't open stream" (in Yo! Player too).
- Played on the console: 1080p60 live with 1 s and 2 s segments for minutes
  at a time, rewinds up to 70 minutes back and back to live, quality switches
  between 144p, 480p, 720p60 and 1080p60, and the 69-minute recording of a
  1080p60 stream that had ended an hour before, moved through both ways.

### Changed

- O puts the controls away first, paused or not; only with nothing on the
  picture does it leave the video. It used to leave at once.
- START opens Options instead of the chapter list (Chapters is in it), and
  Autoplay moved there from Square, which is now only the audio-track button.
- The R3 panel names the decoder and says "Press R3 to hide"; on a live
  stream it shows how far behind live it plays, the segment and whether the
  rewind is on.
- R1 on a live stream goes back to live (on a video it is still the next
  chapter).

### Fixed

- **The app hung after seeking back from near the end of a video** (also in
  Yo! Player). Once the last stretch of the file had been fetched, a seek back
  was never fetched again: the picture stopped, and O froze the app (FTP and
  webMAN still answered). The fetch now follows the seek, closing the player
  cancels a read that waits, and a read that gets nothing for 30 s gives up.
- **A live stream could stop with the sound playing on, and O then froze the
  app** (also in Yo! Player, rarely). The live source cut a segment short when
  its 8 MB buffer was full, and 1080p60 live has segments of up to 4 MB a 2 s
  segment and up to 10 MB a 5 s one: the player then read the next segment's
  bytes as picture data and waited for good. Every segment now goes in whole,
  into a buffer sized for it.

### Known issues

- **Long live sessions fall behind live by 3.6 s an hour.** To show 60 fps
  without judder on the PS3's 59.94 Hz output, the player runs 0.1% slow (see
  display sync above), so after an hour on one live stream the picture is about
  3.6 s further behind live and the badge says "-0:04". R1 catches up. Keeping
  up by itself would mean dropping a picture every 16.7 s - the judder display
  sync took away.
- **A rare hang after a decoder error.** If one of the TEE Decoder's pixel SPEs
  ever reports an error, stopping the decoder (a seek, leaving the video) can
  wait for good. The app no longer freezes on it: leaving a video waits 5 s at
  most, then leaves the decoder behind and plays everything on `cellVdec` until
  the app is restarted (the next video may not open before that). It has not
  happened in any test; if it does, please say so in the TEE Vanced thread on
  PSX-Place, with `/dev_hdd0/tmp/TEE_Vanced/dbg.txt` if you can.
  `video-decoder=sony` in `settings.txt` plays everything on `cellVdec`.

### Licence

- The TEE Decoder (`libs/simple-lib-av/src/tee_decoder/`) is under the GNU
  LGPL 2.1 or later, as parts of it follow FFmpeg's libavcodec; the rest of
  TEE Vanced stays Apache-2.0. NOTICE lists the runtime parts its SPU programs
  carry (GCC runtime, PSL1GHT, newlib).
- Its SPU programs no longer carry the build machine's path in their names.

## v1.0.1 — 2026-11-06

### Changed

**TEE Vanced installs beside Yo! Player instead of over it.** Up to v1.0 the
package used Yo! Player's title id (`YOPLAYER1`) and its folder names, so
installing TEE Vanced replaced mohasi's Yo! Player, and the two would have
shared one set of files. It now has its own title id, `TEEV00001`, and its own
icon on the XMB.

Its data moves to folders of its own as well (`tee-vanced` instead of
`yo-player`, for example `/dev_hdd0/home/00000001/tee-vanced` or
`/dev_hdd0/game/TEEV00001/USRDIR/data`). On the first start the app copies
subscriptions, playlists, Watch Later, history, settings, themes and the
YouTube sign-in over from the old folders; the old files are left as they were.

**Start the new version once before you delete the old icon.** On some
consoles the data of v1.0 lives inside the old app's own folder, and the
console deletes that folder together with the app. After the first start the
old "TEE Vanced PS3" icon (the one that replaced Yo! Player) can be deleted.

## v1.0 — 2026-11-06

The first full release. The new look, "Ember": a warm dark ground with TEE
orange, the Manrope typeface, thumbnails that carry the pages, a focus that can
be seen from the sofa, and the console's own button symbols. Every button still
does what it did, apart from LEFT, UP and RIGHT (below). New: signing in to
YouTube, a region for the lists, and a page of live streams. It also brings the
fixes of v0.13.1, which never came out on its own.

### Added

- **Sign in to YouTube**: **For you**, under Search in the menu, and **Login**,
  at its foot above Settings, show a code and a QR code; you open
  google.com/device on your phone, sign in to Google there and type the code -
  the PS3's own YouTube app signed in this way, and the password never touches
  the console. Signed in, For you holds your recommendations, and Login reads
  **Account** and opens your account's page: For you, Subscriptions, All
  channels A-Z, Watch Later, History, Liked videos and Playlists, and **Sign
  out** at its foot. The menu's own entries show your account too:
  - **Subscriptions** shows the channels your account follows, one card each
    with its name and its newest video, the ones with something new first; X
    opens a channel, Triangle unsubscribes. **All channels** on the account
    page lists every one of them A to Z, with its subscriber count.
  - **Watch Later** and **History** are your account's, and **Playlists**
    lists your YouTube playlists (Liked videos and your own) above the ones
    kept on the console; X opens them.
  - A channel page has a real **Subscribe** button beside its sorts - orange
    "Subscribe", or "Subscribed" with a check. UP from the first video reaches
    it, X toggles; Triangle still does from anywhere on the page. Signed out it
    works on the console's own subscriptions, as Triangle always did.
  - **Square** puts a video in or out of your account's Watch Later. YouTube
    is told at once; should it refuse a change, it is undone and a box says
    so.
  - Continue watching, the console's playlists and playback stay as they were:
    videos play without the account, so a sign-in YouTube stops accepting can
    never stop a video. Editing your YouTube playlists comes later.
  - The sign-in is kept in `account.txt` in the data folder, as plain text:
    whoever can read the console's disk - webMAN's FTP has no password unless
    you set one - can use your YouTube account with it (not your Google
    password). **Sign out** on the account page withdraws it at Google and
    deletes the file. The app signs in as YouTube's TV app does, which is not
    an official way for other apps; Google may stop accepting it one day.

- **Region**: the country YouTube's lists come from, in the settings under
  Autoplay. X opens a list of 33 countries - Germany, Austria and Switzerland
  first, then A-Z, L2/R2 a page at a time - and every list follows it:
  Trending and Live fully, Search and Trending Sports only partly (part of them
  follows where the console is). The app stays in English, because it reads
  YouTube's English text. United States stays the default, as before.
- **Live**: a page of streams that are on air now, in the menu after
  Trending, with Popular, Gaming, Sports, Podcasts, News and Music. L1/R1 move
  between those six only; R3 is gone there, as a live stream cannot be
  downloaded. Where News has too few streams, a live search for the country's
  own word for news fills it up. A Live page older than ten minutes reloads
  when you come back to it, since streams end.

### Changed

- **The home screen is a grid** of four cards a row and two rows a page, under
  the page title, the Trending categories as chips, the page count and a clock
  (12 or 24 hours, as the XMB is set). A card shows its duration or LIVE, how
  far you got and the Watch Later tag. A finished video is dimmed and marked
  WATCHED; one you stopped part way shows only its progress bar - before,
  every started video was dimmed. Subscriptions are channel cards in the same
  style.
- **LEFT moves along the row** now that there are four columns. Only from the
  first column does it open the menu; O still opens it from anywhere. RIGHT
  stops at the last column instead of running on into the next row, so LEFT
  always undoes it, and DOWN onto a shorter last row lands on its last card.
- **The menu** is a narrow strip of icons under the TEE tile. Opened, it lies
  over the page with the names and dims the rest. Search, the search field,
  the settings and the playlists (opened from the menu) show it too, and LEFT
  opens it there as on the home screen; picking another page there goes back
  to the home screen and opens that page. RIGHT now closes the menu, as O
  does, and leaves you where you were; only X opens the highlighted page
  (RIGHT used to open it too).
- **Search**: the field and the search history as rows; the results three to
  a page, with the sort shown as a switch (SELECT changes it as before) and
  the page count in the field. UP on the first result moves to the field, and
  X there opens the keyboard on your query - no need for START. On the field
  screen the hints say what X and Square do on the row you are on.
- **The settings are one list** - Playback, then SponsorBlock with Skip, Ask
  and Keep for each category - beside the About card with the QR code.
- **The player**: title, channel and views at the top left; quality, audio
  track and subtitles as chips at the top right; the chapter and the time over
  a new timeline with gaps between chapters, the SponsorBlock segments in
  their colours and a legend for the ones the video has; the button hints
  along the bottom. The volume is a bar with the percent on the left, and the
  offer to skip a segment a panel that counts down the time left.
- **Playlists** and the download badge in the same style.
- **A new palette** from the Ember design: the same TEE orange on a warm dark
  ground with cream text, and a red of its own for the LIVE badge. A
  `themes.txt` written by an older version still holds the old colours, and its
  `[TEE]` block would have hidden the new ones for good - so it is copied to
  `themes.txt.bak` once and replaced. A theme of your own in it survives in the
  `.bak`. The `[YouTube Classic]` template has values for every new key.
- **Manrope** replaces the console font for the app's own text, in four
  weights embedded in the app (SIL Open Font License, see `NOTICE`). A title,
  channel name, search or playlist name with a character Manrope does not have
  (Japanese, Korean, emoji ...) is drawn entirely in the console font, as
  before. Text from YouTube is no longer read as markup, so a `{` in a title
  cannot swallow the rest of it.
- **No text below 20 px** except badges and key captions, which are 18 px in
  extra bold.
- **New button hints**: the console's own button symbols, larger and inside
  the TV's safe area. On the home screen Play, Watch Later and Channel sit at
  the top right and the others at the bottom right; in the settings they are
  at the bottom left, and the player has a row of its own along the bottom.
- **SponsorBlock categories** go by their full names everywhere, in the
  settings and in the player's "Skip ..." and "Skipped ..." messages:
  Self-promotion, Interaction reminder, Outro and end cards, Filler and
  tangents. Their colours follow the new design, and Off-topic music turned
  pink - its orange was all but invisible on the orange played part of the
  seek bar.
- The download badge sits inside the safe area, clear of the hints and the
  cards.
- In the player the times are drawn digit by digit at a fixed width, on the
  new shade at the bottom of the picture: they keep their place as they count
  and stay readable on a bright picture.
- **The video description** is set in Manrope as well, up to about 70 lines.
  Manrope's lines are taller, so a longer description stays in the console
  font, which fits more of them, and nothing that showed before is cut.

### Fixed

- **Closing the description or the chapter list while Up or Down was still
  held changed the volume at once.** A direction held across the close now
  does nothing until it is released or its normal repeat delay has passed.
- **Leaving the player with a direction still held made the home or search
  list jump** straight away, and keep jumping. A direction held across the
  return now waits for the usual repeat delay; a fresh press still moves the
  list at once.
- **A description too long for the text renderer left the description
  empty.** The renderer refuses a text taller than its 16 MB limit; such a
  description is now shortened from the end until it fits, and ends in "...".
- R3's statistics gave a long video's time in minutes (192:50); they now use
  the hours the timeline shows (3:12:50).
- **Replay at the end of a video hung.** X sought the finished streams back to
  the start; they only starved, the time stood at 0:00, and O then froze the
  app. Replay - and any seek once a video has ended - now reopens the video at
  that point, as an audio-track switch does. Found in RPCS3.
- **R1 landed a few seconds before the next chapter**, on the last keyframe
  before its start, so the previous chapter's name showed. Chapter jumps (L1,
  R1, the chapter list) now land at or just after the chapter's start.
- **A channel's Popular and Oldest showed the Latest list.** YouTube moved the
  three sorts into a menu on one "Latest" chip; the app now reads them there.
- **Trending cards had no duration**: YouTube gives it there only on the
  thumbnail, where the app now reads it.
- **Search never showed LIVE badges**, and R3 queued a live hit for a download
  that could only fail: search marks a live stream only with a badge the app
  did not read. Live hits now show LIVE and "... watching", and R3 leaves them.
- **Names and titles cut by the app's field sizes** ended in the middle of a
  word, or of a Cyrillic or Japanese character, which showed as a stray letter.
  They are cut at a whole character now and end in "...".
- **A title with small superscript letters lost letters elsewhere**: "ᴴᴰ" sent
  "SÖZCÜ TV Canlı Yayını ᴴᴰ" to the console font, which has no Turkish dotless
  i, so it read "Canl  Yay  n". Such letters now read as the plain ones ("HD")
  and the title stays in Manrope.

## v0.13.1 beta — never released on its own, part of v1.0

Confirmed on the console on 2026-11-05, then released only as part of v1.0.

### Fixed

- **v0.13 lost every change this fork had made to mohasi's libraries.** They
  were made on the build machine on 2026-09-01 and never committed, so v0.13 -
  the first release built from a clean checkout - shipped without them. Found
  by comparing the released v0.12 and v0.13 binaries function by function; the
  sources were recovered from the session they were written in, and they match
  the v0.12 binary. They now live in `libs/`, laid over mohasi's tree at every
  build:
  - **The log** (`dbg.h`), now in `/dev_hdd0/tmp/TEE_Vanced/dbg.txt`. v0.13
    wrote to `/dev_hdd0/tmp/dbg.txt`, which other homebrew uses as well and
    may have left writable for itself only, so no log arrived anywhere. v0.11
    and v0.12 used `/dev_hdd0/dbg.txt`, but not every console lets an app
    create a file directly in `/dev_hdd0`. The app now writes into a folder of
    its own in `/dev_hdd0/tmp` and creates it whenever it is missing.
  - **60 fps catch-up** (`video-player.c`, `decode-h264.c/.h`). On a stream
    above 30 fps the decoder may drop non-reference B pictures while the
    picture is more than 250 ms behind the clock, until it is back within
    60 ms. Confirmed on 720p60 with v0.12; v0.13 played such videos without it.
  - **Live streams** (`live-source.c`). The live fallback in `youtube.c` hands
    over a segment address ending in `=`, which needs the number appended
    directly; v0.13 built a wrong address from it.
  - **The L3 button icon** (`console-glyphs.c/.h`). The home and search hints
    use it, so the repository did not even compile without it; v0.13's build
    machine had a stand-in of its own.
- `build.sh` now refuses a binary that lacks the log path or the catch-up
  message, so a build without `libs/` cannot slip through again.
- **The YouTube session was never saved where `/dev_hdd0/yo-player` is
  refused.** `visitor.txt` and `settings.txt` were still built from that fixed
  path rather than from the data directory the app picks at runtime, so on
  such a console neither file was ever written. Every launch began a new
  anonymous YouTube session, although the cache exists because a new one each
  time looks like a bot, and `settings.txt` was never created, so there was
  nothing to edit over FTP. Both now live in the data directory with
  everything else, as `themes.txt` already did. Present since v0.11.
- **RIGHT could get stuck.** Every seek went to the last keyframe before its
  target, steps forward included, so where two keyframes were more than
  RIGHT's 5 seconds apart, each press landed back on the first of them -
  sometimes a second behind where the video had been. A step forward now
  lands on the first keyframe at or after its target. That holds for the DASH
  streams YouTube normally serves; a plain mp4 still rounds down. Present
  since v0.11.

## v0.13 beta — 2026-11-04

### Fixed

- **Videos played an AI-dubbed audio track instead of the original.** YouTube
  serves many videos with extra audio tracks: the uploader's own other languages,
  and AI auto-dubs. They are separate streams with the same itag, and the player
  took the last itag 140 on offer, so whichever language YouTube listed last.
  With many dubs there was a second fault: at two or three AAC streams per
  track, the 24-entry format list could fill up before the original was
  reached, and then a dub played at 48 kbit/s (itag 139). Each track is now recognised
  from the reply (`audioTrack`, and the url's `xtags` where that is missing),
  only the best stream of each track is kept, and the original plays (else
  YouTube's default track, else any track that is not a dub). Reported on
  psx-place: "Yo! Player plays AI generated audio on random videos". Downloads
  pick the same track.
- Where YouTube serves a dynamic-range-compressed copy of the audio beside the
  normal one, the normal mix is now preferred; the old rule could land on
  either.

### Added

- **Square switches the audio track** on a video that has more than one. The
  player reopens on the next track at the same position and names it. As such
  a video starts, a notice says which track is playing and how many there are.
  On every other video Square still toggles autoplay, which is also in the
  settings.

### Build

Changes to how the app is built, so it can be built from a Mac. None of them
changes what the app does.

- **Building from macOS.** Every script on the building side now runs on the
  bash 3.2 and Python 3.9 macOS ships, and `docs/BUILD-MACOS.md` sets up the
  Windows VM that the Cell SDK needs, in UTM on the Mac.
- **`build.sh`** does the whole build in one run and refuses to package an ELF
  that does not contain this run's version string and build stamp.
- **`tools/setup-build-vm.sh`** checks a build VM from ssh to an actual compile
  and link, and gives a fresh one its source tree.
- **Upstream is pinned** to eb4be76, the head of mohasi's tree when this fork
  was built. The README used to say `git clone` his tree as it is today, which
  has since replaced `pad.c` and added to the libraries this fork builds on.
- **`sync-work.sh` works from a plain checkout.** It needed a `work/` directory
  that only ever existed on the original build machine, and it never uploaded
  this fork's `pad.c` to the VM.
- **`PARAM.SFO` is built from `PARAM.SFO.xml`** instead of being patched into
  one extracted from mohasi's released package. The result is the same file as
  in v0.12 except for one field: TITLE's used length, which the in-place patch
  left at 11 bytes, the length of "Yo! Player".
- The repository's `patch-param-title.py` ignored the title it was given and
  always wrote an old placeholder one. It now uses the title it is given.

## v0.12 beta — 2026-09-06

### Added

- **Playlists.** Your own lists, kept on the console — there are no YouTube
  playlists to read or write without a signed-in account, so these are local and
  nobody else can change them. Up to 12 lists of 60 videos, stored in
  `playlists.txt` in the same format the watch-later queue already uses, so the
  app has one entry format rather than two to keep in step.
  - **L3** files the selected video, from the home screen or search results.
    The button came free when the grid layout was removed in v0.11.
  - The **Playlists** entry in the sidebar opens them: X opens a list as a feed,
    START creates one, Square deletes one behind a confirmation.
  - An opened playlist is just another home feed, so it inherits paging,
    thumbnails and caching unchanged.

### Fixed

- **Preferences were silently reset on every launch.** `readPref()` coerced every
  value to 0 or 1, which was invisible while the only settings were on/off flags
  — and then destroyed the ones that were not. The SponsorBlock category masks
  are seven-bit values, so "skip sponsors, self-promo and interaction" (7) came
  back as 1 and only sponsors survived a restart. The same clamp made the
  once-per-install subscription reconcile run on every boot.
- **The skip-by-choice offer acted on a stale frame.** The offer was recomputed
  *after* input was read, so on the first frame after the playhead left an "ask"
  segment, a Triangle press meant for the subtitles would still run the skip and
  jump the video forward.

## v0.11 beta — 2026-09-06

First public release.

### Added

- **Left icon sidebar.** Search, Trending, Subscriptions, Continue watching,
  Playlists, Watch Later, History and Settings, each as an icon. LEFT or O opens
  it, X or RIGHT picks, O leaves. Icons come from the icon font already compiled
  into the upstream library — nothing extra is shipped, and the PS3's own font
  has no magnifier, clock or gear.
- **A settings screen.** Upstream has none: its options exist but can only be
  reached by editing `settings.txt` over FTP, so in practice nobody finds them.
- **Three-way SponsorBlock control per category** — skip automatically, offer a
  button during the segment the way YouTube's own does, or ignore it. Each value
  shows its state in colour so the screen can be read from a sofa.
- **The PS button on pads that do not have one.** A DualShock 4 or DualSense
  pairs with a PS3 but its PS button never reaches the console, so there is no
  way out of a running app. SELECT on the home screen and L3 during playback
  press it, through libpad's public LDD virtual-controller API — no CFW plugin,
  no syscall. Every other known user of that API is a VSH plugin; this appears
  to be the first from a game.
- **Watch-progress bars** along each thumbnail, a **Continue watching** feed and
  a browsable **History** — all from a resume position that was already stored
  and had simply never been shown.
- **Unsubscribe from the subscriptions list itself** (Triangle), instead of
  having to open the channel first.
- **Real pages with a counter** instead of endless scrolling, and the app's own
  **search history**, because the PS3 keyboard remembers nothing typed into it.
- **Autoplay** and **chapter skipping** (L1/R1), plus L2/R2 for minute jumps.
- **Its own look** — orange on warm black — and an **XMB background**, which
  upstream does not ship at all.

### Changed

- The thumbnail grid was removed; the list is now the only layout. This freed
  L3, and START became the settings.

### Fixed

- **Nothing the user saved survived being written twice.** An existing file
  could not be overwritten where creating a new one succeeded, which made the
  subscribe button appear dead. Every save now removes the file and rewrites it
  if the first attempt fails.
- **User data no longer dies with the app.** It used to live under
  `/dev_hdd0/tmp`, which the console treats as scratch space, so deleting the
  package to install a newer build took the subscriptions and history with it.
  The data directory is now chosen at runtime from a candidate list and logged
  to `/dev_hdd0/dbg.txt`.
- **Paging stopped after one or two pages.** A single empty or failed
  continuation ended the feed for good; it now tolerates several.
- Selected rows in the list view drew white text on a white fill, making the
  highlighted title invisible.
- An autoplay hand-over reloaded the home feed and blocked the render loop on
  in-flight thumbnail requests at every video boundary.
- Autoplayed videos never entered the history, so the commonest way a session
  ends — walking away from a video that started itself — was invisible to both
  History and Continue watching.

## Before v0.11

This fork grew out of a fix rather than a plan. In August 2026 Google put a
PO-token wall in front of the InnerTube client Yo! Player used, and every video
longer than about a minute stopped playing. Switching the client to VISIONOS
brought them back; mohasi took that fix into his own source and credited it.
Everything above happened afterwards, in his tree, and is his work extended
rather than replaced.
