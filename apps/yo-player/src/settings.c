// settings - load (and first-launch create) yo-player's settings.txt (see settings.h).
// the file format + parsing is the shared simple-lib-core settings-file.h standard.

#include "settings.h"
#include "i18n.h"   // (V3.1.0) tr: the texts in the language in use
#include "app-paths.h"
#include "settings-file.h"
#include "dbg.h"
#include <stdio.h>              // snprintf: the runtime path
#include <string.h>             // strlen

// (V3.0.3) subtitle-language= and what it means, at the end of a new file. Also what an old file's block becomes
// (migrateSubtitleSetting): V3.0.0 - V3.0.2 wrote it as off, because YouTube refused its translations.
#define SUBTITLE_SETTING_BLOCK \
   "subtitle-language=auto\n" \
   "# the language subtitles are translated into when a video has none in it (Triangle offers that first):\n" \
   "# auto = the region's (Settings > Region; Czechia: Czech), a code such as cs, pl, sk, hu, de, en, or off.\n" \
   "# The player translates the video's own subtitles with Google Translate.\n"

static const char *OLD_SUBTITLE_SETTING_BLOCK =
   "subtitle-language=off\n"
   "# the language YouTube translates subtitles into when a video has none in it (Triangle offers it first):\n"
   "# off, auto = the region's (Czechia: Czech), or a code such as cs, pl, sk, hu, de, en. YouTube refuses\n"
   "# translations to this player at the moment (HTTP 429); the player says so when it does.\n";

// the file written on first launch: each setting at its default, with a comment explaining the values.
static const char *DEFAULT_SETTINGS =
   "# yo-player settings - edit over FTP; changes apply on the next launch\n"
   "\n"
   "sponsorblock-mode=ads\n"
   "# off = never skip anything, ads = skip paid promotions only (sponsors, self-promo,\n"
   "# like/subscribe reminders), all = also skip intros, outros, filler and non-music sections\n"
   "\n"
   "theme=youtube\n"
   "# which design to start in - one of the [Name] blocks in themes.txt (lower case,\n"
   "# spaces become hyphens). youtube is the web site's look, youtube-tv the Android TV app's\n"
   "# (Settings > Design switches them).\n"
   "\n"
   "region=US\n"
   "# the country whose YouTube the lists come from: Trending and Live follow it, Search and Sports only\n"
   "# partly. a two-letter code as listed in Settings > Region, e.g. US, GB, DE, AT, CH, IT, TR, RU.\n"
   "# the app's own language is language= (Settings > Language), set at the first start.\n"
   "\n"
   "video-decoder=auto\n"
   "# auto = the TEE Decoder (TEE's own H.264 decoder on the SPEs: 1080p60) where it can decode the video,\n"
   "# Sony's cellVdec otherwise; sony = cellVdec only (1080p at up to 30 fps, 720p at 60)\n"
   "\n"
   "tee-decoder-spes=4\n"
   "# 4 = 1 CABAC + 3 pixel SPEs, 5 = 1 CABAC + 4 pixel (more headroom; with the sound all 6 SPEs are busy)\n"
   "\n"
   "vp9-spes=6\n"
   "# 1440p (VP9, picked in START > Quality): 6 = 2 entropy + 4 pixel SPEs, 60 fps but no sound (Sony's sound\n"
   "# decoder needs an SPE of its own); 5 = 1 entropy + 4 pixel with sound, slower (50 - 63 fps measured)\n"
   "\n"
   "display-sync=flips\n"
   "# a video whose frame rate is the screen's shows one picture per vertical blank: flips = the picture moves on by\n"
   "# the vertical blanks that went by and the flips that were missed; wall = by the time between two frames\n"
   "\n"
   "log=async\n"
   "# the log (/dev_hdd0/tmp/TEE_Vanced/dbg.txt): async = written by a thread of its own every 0.1 s, so no write\n"
   "# holds up the picture; sync = every line at once (errors always are)\n"
   "\n"
   "quality=auto\n"
   "# the highest video quality to play: auto = the best the console plays smoothly, or a height such as 1080,\n"
   "# 720, 480, 360 or 144 - lower saves bandwidth on a slow connection. The player sets it too: START > Quality.\n"
   "\n"
   "update-check=on\n"
   "# on = at every start, read the newest release's version from the app's GitHub page and say when a newer\n"
   "# one is out (nothing is downloaded); off = never ask GitHub.\n"
   "\n"
   "subscriptions-view=channels\n"
   "# what Subscriptions opens with: channels = a tile for every channel you follow, videos = their newest videos\n"
   "# together, newest first. The app sets it too: L1/R1 between the two, the one you were on last is kept.\n"
   "\n"
   SUBTITLE_SETTING_BLOCK
   "\n"
   "subtitle-color=white\n"
   "subtitle-background=black\n"
   "subtitle-opacity=80\n"
   "subtitle-edge=none\n"
   "subtitle-size=100\n"
   "# how subtitles look - the player sets it too: START > Subtitle style. color and background: white, yellow,\n"
   "# green, cyan, blue, magenta, red or black; the background's opacity in per cent: 0, 20, 40, 60, 80 or 100;\n"
   "# edge: none, shadow or outline; size in per cent: 75, 100, 125, 150 or 200.\n";

static SponsorblockMode sponsorblockMode = SPONSORBLOCK_ADS;
static VideoDecoderSetting videoDecoder = VIDEO_DECODER_AUTO;
static int teeDecoderSpes = 4;
static int vp9Spes = 6;
static int downloadQuality = 0;   // download-quality=: the R3 page's last choice (downloads.h DownloadQuality)
static int qualityCap = 0;   // quality=: the highest video height to play, 0 = auto
static char subtitleLanguage[12] = "auto";   // (V3.0.0) subtitle-language=: off, auto or a code (V3.0.3: auto)
static int updateCheck = 1;                  // (V3.0.0 Test 12) update-check=: on / off
static int subscriptionsVideos = 0;          // (V3.1.1) subscriptions-view=: channels (0) / videos (1)
static int netThrottleKbps, netThrottleSeconds, netThrottleAfter;   // (V3.1.1 Test 4) net-throttle=: a test line (not in the file)
static int displaySyncByFlips = 1;           // (V3.1.0 Test 3) display-sync=: flips / wall
static int logAsync = 1;                     // ... log=: async / sync
static int vp9ReleaseEarly = 1;              // ... vp9-release=: early / late (not in the file: the bench's A/B)
// (V3.1.1 Test 7) vp9-display=: copy / direct, (Test 9) 2 ahead - the default since TEE's console showed 4K30 without a
// missing picture with it (not in the file)
static int vp9Copy = 2;
static int vp9Nine = 0;                      // ... vp9-4k-buffers=: 9 / 8 (not in the file)
static int vp9HighThreads = 0;               // ... vp9-threads=: top / high / default, 2 / 1 / 0 (not in the file)
static char languageSetting[16];             // (V3.1.0) language=: the menu's language, "" before the first choice

// ---- content region ----

// The countries the lists can come from, in the picker's order: the German-speaking three first, then A-Z by
// English name. Only these codes are ever sent - YouTube answers an unknown or lower-case gl with HTTP 200 and
// an empty page, not an error - and each one was probed in November 2026: its Trending lists and Live chips came
// back filled, apart from Live News in some (youtube.c falls back to a search there). India's language is English:
// gl=IN brings India's lists while hl stays en, so nothing switches to Hindi - Tamil, Telugu and the other
// languages' own content is picked separately for Live and Trending (content-focus=, below). Left out: China,
// which YouTube does not take. South Korea stays only while its Hangul titles prove legible on the console;
// deleting its line is the whole change - nothing else refers to a position in this table.
static const ContentRegion REGIONS[] = {
   { "DE", N_("Germany"), "de" },
   { "AT", N_("Austria"), "de" },
   { "CH", N_("Switzerland"), "de" },
   { "AU", N_("Australia"), "en" },
   { "BE", N_("Belgium"), "nl" },
   { "BR", N_("Brazil"), "pt" },
   { "BG", N_("Bulgaria"), "bg" },
   { "CA", N_("Canada"), "en" },
   { "HR", N_("Croatia"), "hr" },
   { "CZ", N_("Czechia"), "cs" },
   { "DK", N_("Denmark"), "da" },
   { "FI", N_("Finland"), "fi" },
   { "FR", N_("France"), "fr" },
   { "GR", N_("Greece"), "el" },
   { "HU", N_("Hungary"), "hu" },
   { "IN", N_("India"), "en" },
   { "IE", N_("Ireland"), "en" },
   { "IT", N_("Italy"), "it" },
   { "JP", N_("Japan"), "ja" },
   { "MX", N_("Mexico"), "es" },
   { "NL", N_("Netherlands"), "nl" },
   { "NO", N_("Norway"), "no" },
   { "PL", N_("Poland"), "pl" },
   { "PT", N_("Portugal"), "pt" },
   { "RO", N_("Romania"), "ro" },
   { "RU", N_("Russia"), "ru" },
   { "RS", N_("Serbia"), "sr" },
   { "KR", N_("South Korea"), "ko" },
   { "ES", N_("Spain"), "es" },
   { "SE", N_("Sweden"), "sv" },
   { "TR", N_("Turkey"), "tr" },
   { "UA", N_("Ukraine"), "uk" },
   { "GB", N_("United Kingdom"), "en" },
   { "US", N_("United States"), "en" },   // the default: what every earlier build sent
};
#define REGION_COUNT ((int)(sizeof REGIONS / sizeof REGIONS[0]))

// The region in use, as an index into REGIONS; -1 until loadSettings has run, which reads as the default. Written
// only by the UI thread (loadSettings, setContentRegionIndex) and read by the list workers: an aligned int is never
// torn, volatile makes every read a real load, and each request reads it once, so a request started before a
// change simply finishes with the old region. A mutable string here would need a lock (thread.h).
static volatile int regionIndex = -1;
static unsigned     regionRevision;
static int          regionUnsaved;   // the region in use is not what settings.txt says (its save failed)

// ---- Live & Trending content (content-focus=) ----

// What Live and Trending show, apart from the region: 0 follows the region, then a language of India - its live
// streams and the week's most watched found by a search for its name with gl=IN (probed 2026-12-29: "tamil news"
// with the Live filter gave 12 Tamil news streams of 12) - then any country of REGIONS, whose lists come as they
// would with that region. Search, Shorts and channels keep the region. The words are English: the titles carry
// them ("Tamil News Live"), and hl stays en.
static const struct { const char *slug, *name, *code, *word; } FOCUS_LANGUAGES[] = {
   { "tamil",     N_("Tamil"),     "TA", "tamil" },
   { "telugu",    N_("Telugu"),    "TE", "telugu" },
   { "malayalam", N_("Malayalam"), "ML", "malayalam" },
   { "kannada",   N_("Kannada"),   "KN", "kannada" },
   { "hindi",     N_("Hindi"),     "HI", "hindi" },
   { "bengali",   N_("Bengali"),   "BN", "bengali" },
   { "marathi",   N_("Marathi"),   "MR", "marathi" },
   { "punjabi",   N_("Punjabi"),   "PA", "punjabi" },
   { "gujarati",  N_("Gujarati"),  "GU", "gujarati" },
};
#define FOCUS_LANGUAGE_COUNT ((int)(sizeof FOCUS_LANGUAGES / sizeof FOCUS_LANGUAGES[0]))
#define FOCUS_COUNTRY_FIRST  (1 + FOCUS_LANGUAGE_COUNT)
#define FOCUS_COUNT          (FOCUS_COUNTRY_FIRST + REGION_COUNT)

// as regionIndex: written by the UI thread only, read once per request by the list workers
static volatile int focusIndex = 0;

// The default, looked up by code so that reordering the table - or removing a line from it - cannot move it.
static int defaultRegionIndex(void)
{
   for (int i = 0; i < REGION_COUNT; i++) if (strEq(REGIONS[i].code, "US")) return i;
   return 0;   // unreachable while the table lists the United States
}

int getContentRegionCount(void) { return REGION_COUNT; }

const ContentRegion *getContentRegionAt(int index)
{
   return (index >= 0 && index < REGION_COUNT) ? &REGIONS[index] : NULL;
}

int getContentRegionIndex(void)
{
   int index = regionIndex;   // one read: a worker may ask while the UI thread changes it
   return (index >= 0 && index < REGION_COUNT) ? index : defaultRegionIndex();
}

const char *getContentRegionCode(void) { return REGIONS[getContentRegionIndex()].code; }

unsigned getContentRegionRevision(void) { return regionRevision; }

// region=<code>: its first two characters in either case, followed by nothing but the line's end, blanks or a
// '#' comment. The table index, or -1.
static int parseRegion(const char *value)
{
   for (int i = 0; i < REGION_COUNT; i++) {
      const char *code = REGIONS[i].code;
      if (toUpperChar(value[0]) != code[0] || toUpperChar(value[1]) != code[1]) continue;
      char after = value[2];
      if (after == 0 || after == '\r' || after == '\n' || after == ' ' || after == '\t' || after == '#') return i;
   }
   return -1;
}

// ---- the file ----

// the directory migrateAppData settled on (see app-paths.h; main runs it first). Built from YO_DATA_DIR the path
// was /dev_hdd0/yo-player even on a console that refuses that folder: the file was never created there, every
// launch ran on the defaults, and theme.c read its theme= line from the data directory's settings.txt - a
// different file from the one this module looked for.
static void settingsPath(char *out, int cap)
{
   snprintf(out, cap, "%s/settings.txt", getAppDataDir());
}

// (V3.1.0 Test 4) the first word of a value findSettingValue found - up to a blank, a '#' or the line's end - cut to cap - 1
static void copySettingWord(const char *value, char *out, int cap)
{
   int length = 0;
   while (length < cap - 1 && value[length] && value[length] != '\r' && value[length] != '\n' && value[length] != ' ' &&
          value[length] != '\t' && value[length] != '#') {
      out[length] = value[length];
      length++;
   }
   out[length] = 0;
}

// (V3.1.0 Test 4) see settings.h: main.c asks for gfx-share= before initGfx, which loadSettings runs after (the data
// folder is there by then: migrateAppData). Main thread only: 4 KB of buffer on the stack, as loadSettings
int readEarlySetting(const char *key, char *value, int cap)
{
   if (cap <= 0) return 0;
   value[0] = 0;
   char path[128];
   settingsPath(path, sizeof path);
   char text[SETTINGS_FILE_CAP];
   if (readFile(path, text, sizeof text) <= 0) return 0;
   const char *found = findSettingValue(text, key);
   if (!found) return 0;
   copySettingWord(found, value, cap);
   return 1;
}

// (V3.0.3) A file V3.0.0 - V3.0.2 wrote holds subtitle-language=off with the comment that YouTube refuses its
// translations. The player translates subtitles itself now, and auto is the default: that block, exactly as it was
// written, becomes the new one - in the text read and in the file. A value someone set is left as it is, and so is
// a file read only in part (rewriting it would lose its tail).
static void migrateSubtitleSetting(const char *path, char *text, int cap, int length)
{
   char *found = strstr(text, OLD_SUBTITLE_SETTING_BLOCK);
   if (!found || length >= cap - 1) return;
   int oldLength = (int)strlen(OLD_SUBTITLE_SETTING_BLOCK), newLength = (int)strlen(SUBTITLE_SETTING_BLOCK);
   if (length - oldLength + newLength >= cap - 1) return;
   memmove(found + newLength, found + oldLength, (size_t)(length - (int)(found - text) - oldLength + 1));
   memcpy(found, SUBTITLE_SETTING_BLOCK, (size_t)newLength);
   if (writeFile(path, text, (uint64_t)strlen(text)) == 0)
      logInfo("[settings] subtitle-language off -> auto: subtitles are translated by the player now\n");
   else
      logWarn("[settings] subtitle-language off -> auto for this run; %s could not be rewritten\n", path);
}

// ---- the subtitle style (V3.0.3, asked for on PSX-Place) ----

typedef struct { const char *name, *value; uint32_t number; } StyleChoice;   // shown, saved, what it is
static const StyleChoice STYLE_COLORS[] = {          // the eight YouTube offers, for the text and its background
   { N_("White"), "white", 0xFFFFFF }, { N_("Yellow"), "yellow", 0xFFFF00 }, { N_("Green"), "green", 0x00FF00 },
   { N_("Cyan"), "cyan", 0x00FFFF }, { N_("Blue"), "blue", 0x0000FF }, { N_("Magenta"), "magenta", 0xFF00FF },
   { N_("Red"), "red", 0xFF0000 }, { N_("Black"), "black", 0x000000 },
};
static const StyleChoice STYLE_BACKGROUNDS[] = {
   { N_("Black"), "black", 0x000000 }, { N_("White"), "white", 0xFFFFFF }, { N_("Yellow"), "yellow", 0xFFFF00 },
   { N_("Green"), "green", 0x00FF00 }, { N_("Cyan"), "cyan", 0x00FFFF }, { N_("Blue"), "blue", 0x0000FF },
   { N_("Magenta"), "magenta", 0xFF00FF }, { N_("Red"), "red", 0xFF0000 },
};
static const StyleChoice STYLE_OPACITIES[] = {       // the alpha: 80% is near the plate subtitles always had
   { "0%", "0", 0 }, { "20%", "20", 51 }, { "40%", "40", 102 }, { "60%", "60", 153 }, { "80%", "80", 204 },
   { "100%", "100", 255 },
};
static const StyleChoice STYLE_EDGES[] = {
   { N_("None"), "none", SUBTITLE_EDGE_NONE }, { N_("Shadow"), "shadow", SUBTITLE_EDGE_SHADOW },
   { N_("Outline"), "outline", SUBTITLE_EDGE_OUTLINE },
};
static const StyleChoice STYLE_SIZES[] = {           // per cent of the 30 px subtitles always had
   { "75%", "75", 22 }, { "100%", "100", 30 }, { "125%", "125", 38 }, { "150%", "150", 45 }, { "200%", "200", 60 },
};
#define STYLE_CHOICES(table) table, (int)(sizeof table / sizeof *table)
static const struct { const char *key; const StyleChoice *choices; int count; int fallback; }
STYLE_FIELDS[SUBTITLE_STYLE_FIELDS] = {
   { "subtitle-color",      STYLE_CHOICES(STYLE_COLORS),      0 },   // white
   { "subtitle-background", STYLE_CHOICES(STYLE_BACKGROUNDS), 0 },   // black
   { "subtitle-opacity",    STYLE_CHOICES(STYLE_OPACITIES),   4 },   // 80%
   { "subtitle-edge",       STYLE_CHOICES(STYLE_EDGES),       0 },   // none
   { "subtitle-size",       STYLE_CHOICES(STYLE_SIZES),       1 },   // 100%
};
static int styleChoice[SUBTITLE_STYLE_FIELDS] = { 0, 0, 4, 0, 1 };
static int styleSaved[SUBTITLE_STYLE_FIELDS]  = { 0, 0, 4, 0, 1 };   // what settings.txt holds

static void loadSubtitleStyle(const char *text)
{
   for (int field = 0; field < SUBTITLE_STYLE_FIELDS; field++) {
      const char *value = findSettingValue(text, STYLE_FIELDS[field].key);
      if (!value) continue;
      int found = -1;
      for (int i = 0; i < STYLE_FIELDS[field].count && found < 0; i++)
         if (settingValueEquals(value, STYLE_FIELDS[field].choices[i].value)) found = i;
      if (found < 0)
         logWarn("[settings] %s: unknown value, using %s\n", STYLE_FIELDS[field].key,
                 STYLE_FIELDS[field].choices[STYLE_FIELDS[field].fallback].value);
      styleChoice[field] = styleSaved[field] = found >= 0 ? found : STYLE_FIELDS[field].fallback;
   }
}

void loadSettings(void)
{
   char path[128];
   settingsPath(path, sizeof path);

   // The whole file, not its first 2 KB: the app appends region= at the end of a file that has none, and a
   // shorter buffer would lose that line on the next start. A file that exists but cannot be read is left alone:
   // the library's loader would write the defaults over it, and with them over the region and every hand edit.
   char text[SETTINGS_FILE_CAP];
   int length = readFile(path, text, sizeof text);
   if (length < 0 && fileExists(path)) {
      logWarn("[settings] %s cannot be read: running on the defaults, the file is left as it is\n", path);
      strCopy(text, sizeof text, DEFAULT_SETTINGS);
   } else if (length <= 0) {   // missing or empty: write the documented defaults
      strCopy(text, sizeof text, DEFAULT_SETTINGS);
      if (writeFile(path, DEFAULT_SETTINGS, (uint64_t)getStrLen(DEFAULT_SETTINGS)) == 0)
         logInfo("[settings] created %s with defaults\n", path);
      else
         logWarn("[settings] could not create %s; running on the defaults\n", path);
   } else if (length >= (int)sizeof text - 1) {
      logWarn("[settings] %s is larger than %d bytes: only its start is read\n", path, (int)sizeof text - 1);
   }
   if (length > 0) migrateSubtitleSetting(path, text, (int)sizeof text, length);

   const char *mode = findSettingValue(text, "sponsorblock-mode");
   if (mode) {
      if      (settingValueEquals(mode, "off")) sponsorblockMode = SPONSORBLOCK_OFF;
      else if (settingValueEquals(mode, "ads")) sponsorblockMode = SPONSORBLOCK_ADS;
      else if (settingValueEquals(mode, "all")) sponsorblockMode = SPONSORBLOCK_ALL;
      else logWarn("[settings] unknown sponsorblock-mode value, using ads\n");
   }

   const char *decoder = findSettingValue(text, "video-decoder");
   if (decoder) {
      if      (settingValueEquals(decoder, "auto")) videoDecoder = VIDEO_DECODER_AUTO;
      else if (settingValueEquals(decoder, "sony")) videoDecoder = VIDEO_DECODER_SONY;
      else logWarn("[settings] unknown video-decoder value, using auto\n");
   }
   const char *spes = findSettingValue(text, "tee-decoder-spes");
   if (spes) {
      if      (settingValueEquals(spes, "4")) teeDecoderSpes = 4;
      else if (settingValueEquals(spes, "5")) teeDecoderSpes = 5;
      else logWarn("[settings] tee-decoder-spes takes 4 or 5, using 4\n");
   }
   const char *dlq = findSettingValue(text, "download-quality");
   if (dlq) {
      if      (settingValueEquals(dlq, "1440")) downloadQuality = 0;
      else if (settingValueEquals(dlq, "1080")) downloadQuality = 1;
      else if (settingValueEquals(dlq, "xmb"))  downloadQuality = 2;
      else if (settingValueEquals(dlq, "2160")) downloadQuality = 3;   // (V3.1.1 Test 34) DOWNLOAD_2160P
      else if (settingValueEquals(dlq, "480"))  downloadQuality = 4;   // (Test 35) DOWNLOAD_480P
   }
   // (V3.0.0) subtitle-language=: a code is letters and dashes ("cs", "pt-BR"), anything else is left at auto
   const char *subtitles = findSettingValue(text, "subtitle-language");
   if (subtitles) {
      char value[sizeof subtitleLanguage];
      int length = 0;
      while (length < (int)sizeof value - 1 && ((subtitles[length] >= 'a' && subtitles[length] <= 'z') ||
             (subtitles[length] >= 'A' && subtitles[length] <= 'Z') || subtitles[length] == '-')) {
         value[length] = subtitles[length];
         length++;
      }
      value[length] = 0;
      if (length >= 2) strCopy(subtitleLanguage, sizeof subtitleLanguage, value);
      else logWarn("[settings] subtitle-language takes off, auto or a code such as cs, using auto\n");
   }
   loadSubtitleStyle(text);   // (V3.0.3)
   const char *throttle = findSettingValue(text, "net-throttle");   // (V3.1.1 Test 4) "4000", "4000,90" or "1500,40,70"
   if (throttle) {
      char word[32];
      copySettingWord(throttle, word, sizeof word);
      int numbers[3] = { 0, 0, 0 }, count = 0;
      for (const char *at = word; *at && count < 3; at++) {
         if (*at >= '0' && *at <= '9') numbers[count] = numbers[count] * 10 + (*at - '0');
         else if (*at == ',') count++;
         else break;
      }
      netThrottleKbps = numbers[0];
      netThrottleSeconds = numbers[1];
      netThrottleAfter = numbers[2];
      if (netThrottleKbps) logInfo("[settings] net-throttle %d kbit/s, %d s, from %d s\n", netThrottleKbps, netThrottleSeconds,
                                   netThrottleAfter);
   }
   const char *view = findSettingValue(text, "subscriptions-view");   // (V3.1.1)
   if (view) {
      if      (settingValueEquals(view, "channels")) subscriptionsVideos = 0;
      else if (settingValueEquals(view, "videos"))   subscriptionsVideos = 1;
      else logWarn("[settings] subscriptions-view takes channels or videos, using channels\n");
   }
   const char *update = findSettingValue(text, "update-check");
   if (update) {
      if      (settingValueEquals(update, "on"))  updateCheck = 1;
      else if (settingValueEquals(update, "off")) updateCheck = 0;
      else logWarn("[settings] update-check takes on or off, using on\n");
   }
   const char *vp9 = findSettingValue(text, "vp9-spes");
   if (vp9) {
      if      (settingValueEquals(vp9, "6")) vp9Spes = 6;
      else if (settingValueEquals(vp9, "5")) vp9Spes = 5;
      else logWarn("[settings] vp9-spes takes 5 or 6, using 6\n");
   }
   // (V3.1.0 Test 3)
   const char *sync = findSettingValue(text, "display-sync");
   if (sync) {
      if      (settingValueEquals(sync, "flips")) displaySyncByFlips = 1;
      else if (settingValueEquals(sync, "wall"))  displaySyncByFlips = 0;
      else logWarn("[settings] display-sync takes flips or wall, using flips\n");
   }
   const char *logMode = findSettingValue(text, "log");
   if (logMode) {
      if      (settingValueEquals(logMode, "async")) logAsync = 1;
      else if (settingValueEquals(logMode, "sync"))  logAsync = 0;
      else logWarn("[settings] log takes async or sync, using async\n");
   }
   const char *release = findSettingValue(text, "vp9-release");
   if (release) {
      if      (settingValueEquals(release, "early")) vp9ReleaseEarly = 1;
      else if (settingValueEquals(release, "late"))  vp9ReleaseEarly = 0;
      else logWarn("[settings] vp9-release takes early or late, using early\n");
   }
   const char *threads = findSettingValue(text, "vp9-threads");   // (V3.1.1 Test 7)
   if (threads) {
      if      (settingValueEquals(threads, "top"))     vp9HighThreads = 2;
      else if (settingValueEquals(threads, "high"))    vp9HighThreads = 1;
      else if (settingValueEquals(threads, "default")) vp9HighThreads = 0;
      else logWarn("[settings] vp9-threads takes top, high or default, using default\n");
   }
   const char *nine = findSettingValue(text, "vp9-4k-buffers");   // (V3.1.1 Test 7)
   if (nine) {
      if      (settingValueEquals(nine, "9")) vp9Nine = 1;
      else if (settingValueEquals(nine, "8")) vp9Nine = 0;
      else logWarn("[settings] vp9-4k-buffers takes 9 or 8, using 8\n");
   }
   const char *display = findSettingValue(text, "vp9-display");   // (V3.1.1 Test 7)
   if (display) {
      if      (settingValueEquals(display, "copy"))   vp9Copy = 1;
      else if (settingValueEquals(display, "ahead"))  vp9Copy = 2;   // (V3.1.1 Test 9)
      else if (settingValueEquals(display, "direct")) vp9Copy = 0;
      else logWarn("[settings] vp9-display takes ahead, copy or direct, using ahead\n");
   }
   // (V3.1.1 Test 19) gfx-share=, vp9-rsx= and rsx-test= went with TEE VP9's RSX part: an old settings.txt keeps them, ignored
   if (findSettingValue(text, "gfx-share") || findSettingValue(text, "vp9-rsx") || findSettingValue(text, "rsx-test"))
      logInfo("[settings] gfx-share, vp9-rsx and rsx-test are gone with TEE VP9's RSX part - ignored\n");
   const char *language = findSettingValue(text, "language");   // (V3.1.0) the menu's language: i18n.c asks for it
   if (language) copySettingWord(language, languageSetting, sizeof languageSetting);
   logInfo("[settings] video-decoder %s, tee-decoder-spes %d, vp9-spes %d, display-sync %s, log %s, vp9-release %s, "
           "vp9-display %s\n", videoDecoder == VIDEO_DECODER_SONY ? "sony" : "auto", teeDecoderSpes, vp9Spes,
           displaySyncByFlips ? "flips" : "wall", logAsync ? "async" : "sync", vp9ReleaseEarly ? "early" : "late",
           vp9Copy == 2 ? "ahead" : vp9Copy ? "copy" : "direct");
   const char *quality = findSettingValue(text, "quality");
   if (quality && !settingValueEquals(quality, "auto")) {
      int height = 0;
      for (const char *digit = quality; *digit >= '0' && *digit <= '9' && height < 100000; digit++)
         height = height * 10 + (*digit - '0');
      if (height >= 100 && height <= 4320) qualityCap = height;
      else logWarn("[settings] quality takes auto or a height such as 720, using auto\n");
   }
   if (qualityCap) logInfo("[settings] quality up to %dp\n", qualityCap);

   const char *region = findSettingValue(text, "region");
   int index = region ? parseRegion(region) : -1;
   regionIndex = index >= 0 ? index : defaultRegionIndex();
   const ContentRegion *inUse = &REGIONS[getContentRegionIndex()];
   if (index >= 0) {
      logInfo("[settings] region %s (%s)\n", inUse->code, inUse->name);
   } else if (region) {
      int shown = 0;   // the value up to its line's end, so the log never runs on into the next line
      while (shown < 24 && region[shown] && region[shown] != '\r' && region[shown] != '\n') shown++;
      logWarn("[settings] unknown region \"%.*s\", using %s\n", shown, region, inUse->code);
   } else {
      logInfo("[settings] region %s (default)\n", inUse->code);
   }

   const char *focus = findSettingValue(text, "content-focus");
   if (focus) {
      char word[24];
      copySettingWord(focus, word, sizeof word);
      int found = strEq(word, "region") ? 0 : -1;
      for (int i = 0; i < FOCUS_LANGUAGE_COUNT && found < 0; i++)
         if (strEq(word, FOCUS_LANGUAGES[i].slug)) found = 1 + i;
      if (found < 0) {
         int country = parseRegion(word);
         if (country >= 0) found = FOCUS_COUNTRY_FIRST + country;
      }
      if (found >= 0) focusIndex = found;
      else logWarn("[settings] unknown content-focus \"%s\", following the region\n", word);
   }
   logInfo("[settings] content-focus %s\n", getContentFocusName(getContentFocusIndex()));
}

// Puts region=<code> into settings.txt and keeps every other line, comments and blank lines included. The
// library's rewrite treats a file it cannot read as empty, and stops reading at 4 KB without noticing: a passing
// read error would leave only the region= line behind, a long hand-edited file would lose its tail. So the file is
// read whole here first, nothing is written unless that worked, and the new text is built from what was read -
// no second read that could fail in between. A missing or empty file becomes the documented defaults with the
// chosen region, as loadSettings would write it. Main thread only: 8 KB of buffers on the stack.
// puts key=value into settings.txt and keeps every other line (see the comment above for why it reads first)
static int saveSetting(const char *key, const char *value)
{
   char path[128];
   settingsPath(path, sizeof path);

   char text[SETTINGS_FILE_CAP];
   int length = readFile(path, text, sizeof text);
   if (length < 0 && fileExists(path)) {
      logError("[settings] %s not saved: %s exists but cannot be read\n", key, path);
      return -1;
   }
   if (length >= SETTINGS_FILE_CAP - 64) {   // room for the line, and proof the read was not cut short
      logError("[settings] %s not saved: %s is too large to rewrite whole (%d bytes)\n", key, path, length);
      return -1;
   }
   if (length <= 0) strCopy(text, sizeof text, DEFAULT_SETTINGS);

   int keyLength = (int)strlen(key);
   char out[SETTINGS_FILE_CAP];
   int written = 0, found = 0;
   for (const char *line = text; *line; ) {   // as rewriteSettingKey does, but on the text already read
      const char *lineEnd = line;
      while (*lineEnd && *lineEnd != '\n') lineEnd++;
      if (lineDeclaresKey(line, key, keyLength)) {
         appendSettingLine(out, sizeof out, &written, key, value);
         found = 1;
      } else {
         for (const char *c = line; c < lineEnd && written < (int)sizeof out - 1; c++) out[written++] = *c;
         if (written < (int)sizeof out - 1) out[written++] = '\n';
      }
      line = *lineEnd ? lineEnd + 1 : lineEnd;
   }
   if (!found) appendSettingLine(out, sizeof out, &written, key, value);

   if (writeFile(path, out, (uint64_t)written) != 0) {
      logError("[settings] %s not saved: writing %s failed\n", key, path);
      return -1;
   }
   return 0;
}

static int saveRegion(const char *code) { return saveSetting("region", code); }

// (V3.1.0) the menu's language
int getLanguageSetting(char *code, int cap)
{
   if (cap <= 0) return 0;
   strCopy(code, cap, languageSetting);
   return languageSetting[0] != 0;
}

int saveThemeSetting(const char *slug)   // (V3.1.1 Test 33)
{
   if (!slug || !slug[0]) return -1;
   return saveSetting("theme", slug);
}

int saveLanguageSetting(const char *code)
{
   if (!code || !code[0]) return -1;
   strCopy(languageSetting, sizeof languageSetting, code);
   return saveSetting("language", code);
}

int getQualityCap(void) { return qualityCap; }
int getUpdateCheck(void) { return updateCheck; }

int getSubscriptionsVideos(void) { return subscriptionsVideos; }
int getNetThrottle(int *seconds, int *after)
{
   if (seconds) *seconds = netThrottleSeconds;
   if (after) *after = netThrottleAfter;
   return netThrottleKbps;
}
int setSubscriptionsVideos(int videos)
{
   videos = videos != 0;
   if (videos == subscriptionsVideos) return 0;
   subscriptionsVideos = videos;
   return saveSetting("subscriptions-view", videos ? "videos" : "channels");
}

int setQualityCap(int height)
{
   if (height < 0) height = 0;
   qualityCap = height;
   char value[16];
   if (height) snprintf(value, sizeof value, "%d", height);
   else        strCopy(value, sizeof value, "auto");
   int rc = saveSetting("quality", value);
   logInfo("[settings] quality %s (%s)\n", value, rc == 0 ? "saved" : "NOT saved");
   return rc;
}

int setContentRegionIndex(int index)
{
   if (index < 0 || index >= REGION_COUNT) {
      logError("[settings] region index %d is not in the table\n", index);
      return -1;
   }
   int old = getContentRegionIndex();
   if (index == old && !regionUnsaved) return 0;   // nothing changed, nothing to write

   if (index != old) {
      regionIndex = index;   // in use from the next request, saved or not
      regionRevision++;
   }
   int rc = saveRegion(REGIONS[index].code);
   regionUnsaved = rc != 0;
   logInfo("[settings] region %s -> %s (%s)\n", REGIONS[old].code, REGIONS[index].code, rc == 0 ? "saved" : "NOT saved");
   return rc;
}

int getContentFocusCount(void) { return FOCUS_COUNT; }

int getContentFocusIndex(void)
{
   int index = focusIndex;
   return (index >= 0 && index < FOCUS_COUNT) ? index : 0;
}

const char *getContentFocusName(int index)
{
   if (index <= 0 || index >= FOCUS_COUNT) return N_("Same as Region");
   if (index < FOCUS_COUNTRY_FIRST) return FOCUS_LANGUAGES[index - 1].name;
   return REGIONS[index - FOCUS_COUNTRY_FIRST].name;
}

const char *getContentFocusCode(int index)
{
   if (index <= 0 || index >= FOCUS_COUNT) return getContentRegionCode();
   if (index < FOCUS_COUNTRY_FIRST) return FOCUS_LANGUAGES[index - 1].code;
   return REGIONS[index - FOCUS_COUNTRY_FIRST].code;
}

void getContentFocus(const char **gl, const char **word)
{
   int index = getContentFocusIndex();   // one read: a worker may ask while the UI thread changes it
   if (index >= FOCUS_COUNTRY_FIRST) { *gl = REGIONS[index - FOCUS_COUNTRY_FIRST].code; *word = NULL; }
   else if (index > 0)               { *gl = "IN"; *word = FOCUS_LANGUAGES[index - 1].word; }
   else                              { *gl = getContentRegionCode(); *word = NULL; }
}

int setContentFocusIndex(int index)
{
   if (index < 0 || index >= FOCUS_COUNT) {
      logError("[settings] content-focus index %d is out of range\n", index);
      return -1;
   }
   if (index == getContentFocusIndex()) return 0;
   focusIndex = index;
   regionRevision++;   // Home drops its Trending copies and reloads a Live or Trending page, as for a new region
   const char *slug = index == 0 ? "region" : index < FOCUS_COUNTRY_FIRST ? FOCUS_LANGUAGES[index - 1].slug
                                                                         : REGIONS[index - FOCUS_COUNTRY_FIRST].code;
   int rc = saveSetting("content-focus", slug);
   logInfo("[settings] content-focus %s (%s)\n", slug, rc == 0 ? "saved" : "NOT saved");
   return rc;
}

SponsorblockMode getSponsorblockMode(void) { return sponsorblockMode; }
VideoDecoderSetting getVideoDecoderSetting(void) { return videoDecoder; }
int getTeeDecoderSpes(void) { return teeDecoderSpes; }
int getVp9Spes(void) { return vp9Spes; }
int getDisplaySyncByFlips(void) { return displaySyncByFlips; }   // (V3.1.0 Test 3)
int getLogAsync(void) { return logAsync; }
int getVp9ReleaseEarly(void) { return vp9ReleaseEarly; }
int getVp9Copy(void) { return vp9Copy; }
int getVp9Nine(void) { return vp9Nine; }
int getVp9HighThreads(void) { return vp9HighThreads; }

int getDownloadQuality(void) { return downloadQuality; }

const char *getSubtitleLanguage(void)
{
   if (strcmp(subtitleLanguage, "off") == 0) return "";
   if (strcmp(subtitleLanguage, "auto") != 0) return subtitleLanguage;
   const ContentRegion *region = getContentRegionAt(getContentRegionIndex());
   return region && region->language ? region->language : "en";
}

int setDownloadQuality(int quality)
{
   static const char *values[8] = { "1440", "1080", "xmb", "2160", "480", "xmb480", "xmb720", "xmbsound" };   // DownloadQuality's numbers
   if (quality < 0 || quality > 7) return -1;
   if (quality == downloadQuality) return 0;
   downloadQuality = quality;
   return saveSetting("download-quality", values[quality]);
}

// ---- the subtitle style (V3.0.3) ----

static int styleField(SubtitleStyleField field) { return field >= 0 && field < SUBTITLE_STYLE_FIELDS; }

int getSubtitleStyleChoice(SubtitleStyleField field) { return styleField(field) ? styleChoice[field] : 0; }
int getSubtitleStyleChoiceCount(SubtitleStyleField field) { return styleField(field) ? STYLE_FIELDS[field].count : 1; }

const char *getSubtitleStyleChoiceName(SubtitleStyleField field, int choice)
{
   if (!styleField(field) || choice < 0 || choice >= STYLE_FIELDS[field].count) return "";
   return tr(STYLE_FIELDS[field].choices[choice].name);   // (V3.1.0) "Yellow" in the language in use; "80%" as it is
}

void setSubtitleStyleChoice(SubtitleStyleField field, int choice)
{
   if (styleField(field) && choice >= 0 && choice < STYLE_FIELDS[field].count) styleChoice[field] = choice;
}

int saveSubtitleStyle(void)
{
   int rc = 0, changed = 0;
   for (int field = 0; field < SUBTITLE_STYLE_FIELDS; field++) {
      if (styleChoice[field] == styleSaved[field]) continue;
      changed = 1;
      if (saveSetting(STYLE_FIELDS[field].key, STYLE_FIELDS[field].choices[styleChoice[field]].value) == 0)
         styleSaved[field] = styleChoice[field];
      else
         rc = -1;
   }
   if (changed)
      logInfo("[settings] subtitle style: %s on %s %s, edge %s, size %s (%s)\n", STYLE_COLORS[styleChoice[0]].value,
              STYLE_BACKGROUNDS[styleChoice[1]].value, STYLE_OPACITIES[styleChoice[2]].name, STYLE_EDGES[styleChoice[3]].value,
              STYLE_SIZES[styleChoice[4]].name, rc == 0 ? "saved" : "NOT saved");
   return rc;
}

uint32_t getSubtitleTextColor(void) { return 0xFF000000u | STYLE_COLORS[styleChoice[SUBTITLE_STYLE_COLOR]].number; }

uint32_t getSubtitleBackgroundColor(void)
{
   return (STYLE_OPACITIES[styleChoice[SUBTITLE_STYLE_OPACITY]].number << 24) |
          STYLE_BACKGROUNDS[styleChoice[SUBTITLE_STYLE_BACKGROUND]].number;
}

SubtitleEdge getSubtitleEdge(void) { return (SubtitleEdge)STYLE_EDGES[styleChoice[SUBTITLE_STYLE_EDGE]].number; }
int getSubtitleTextSize(void) { return (int)STYLE_SIZES[styleChoice[SUBTITLE_STYLE_SIZE]].number; }
